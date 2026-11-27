/**
 * @file app_control.c
 * 统一输出控制、风扇策略和屏幕电源状态机；不在运行层初始化硬件。
 * EN: Unified output control, fan policy and screen power progression without hardware
 *     initialization here.
 */

#include "app_control.h"
#include "debug_config.h"

/*
 * 仅主循环访问。
 * EN: Main-loop access only.
 */
static uint32_t s_screen_last_activity_ms = 0U;
static uint8_t s_screen_alarm_red = APP_DISABLED;

/*
 * 屏幕转换的临时调度状态，不是第二套硬件输出状态。
 * control只初始化一次，这些记录从静态初值开始使用。
 * EN: Transient screen scheduling state, not a second source of hardware output truth. Control
 *     initializes once and starts from these static defaults.
 */
static uint8_t s_screen_ui_quiet = APP_DISABLED;
static uint8_t s_screen_panel_pending = APP_DISABLED;
static uint8_t s_screen_wake_pending = APP_DISABLED;

/* 背光成功恢复的时刻，不复用会被用户操作更新的空闲计时。 / Separate visible-start clock. */
static uint32_t s_screen_port_visible_since_ms = 0U;

static uint8_t s_screen_panel_retry_wait = APP_DISABLED;
static uint32_t s_screen_panel_retry_since_ms = 0U;

static drv_lcd_panel_state_t s_screen_panel_target = LCD_PANEL_ACTIVE;

static uint8_t s_control_initialized = APP_DISABLED;

static app_control_state_t s_control_state;

static uint32_t s_fan_last_check_ms = 0U;
static uint8_t s_fan_recheck = APP_ENABLED;

/*
 * 超温回差记忆，仅由主循环访问。
 * control只初始化一次，从静态初值开始使用。
 * 切换模式不直接清除；
 * 只有常关模式使用它覆盖实际输出。
 * EN: Main-loop-owned overtemperature hysteresis memory. Initialization happens once; changing
 *     modes does not clear the latch, and only ALWAYS_OFF uses it to override output.
 */
static uint8_t s_fan_off_protect_active = APP_DISABLED;

typedef struct
{
    /*
     * AUTO等效温度门限，单位0.1°C；stop < start < full，OFF保护另看真实NTC。
     * min_pwm_percent是启动后的最低PWM，回差区间内保持此值，与停转0%分开。
     * EN: AUTO effective-temperature thresholds use 0.1 C with stop < start < full; OFF
     *     protection uses actual NTC separately. Keep minimum running PWM throughout the
     *     hysteresis band, distinct from the stopped zero-percent output.
     */
    uint16_t start_decic;
    uint16_t stop_decic;
    uint16_t full_decic;
    uint8_t min_pwm_percent;
} app_fan_profile_t;

static const app_fan_profile_t s_fan_profiles[] = {
    [APP_FAN_CURVE_QUIET] = { APP_FAN_QUIET_START_DECIC,
        APP_FAN_QUIET_STOP_DECIC,
        APP_FAN_QUIET_FULL_DECIC,
        APP_FAN_QUIET_MIN_PWM_PERCENT },

    [APP_FAN_CURVE_AGGRESSIVE] = { APP_FAN_AGGRESSIVE_START_DECIC,
        APP_FAN_AGGRESSIVE_STOP_DECIC,
        APP_FAN_AGGRESSIVE_FULL_DECIC,
        APP_FAN_AGGRESSIVE_MIN_PWM_PERCENT }
};

/**
 * @brief 枚举参数也需要验证，避免接受非法值。
 * EN: Validate enum values as well as numeric parameters; arbitrary integers are not valid
 *     switch states.
 */
static uint8_t app_control_switch_is_valid(app_switch_state_t state)
{
    return (state == APP_SWITCH_OFF) || (state == APP_SWITCH_ON);
}

/**
 * @brief 校验并复制 main 提供的完整控制状态，不执行硬件初始化。
 * EN: Validate and copy complete control state supplied by main without hardware initialization.
 */
status_t app_control_init(const app_control_state_t *initial_state)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (initial_state == NULL)
    {
        return STATUS_INVALID_PARAM;
    }

    if (s_control_initialized != APP_DISABLED)
    {
        return STATUS_BUSY;
    }

    if (!app_control_switch_is_valid(initial_state->sd_state) ||
        !app_control_switch_is_valid(initial_state->audio_state))
    {
        return STATUS_INVALID_PARAM;
    }

    if ((initial_state->backlight_state != LCD_BACKLIGHT_OFF) &&
        (initial_state->backlight_state != LCD_BACKLIGHT_PWM))
    {
        return STATUS_INVALID_PARAM;
    }

    if ((initial_state->lcd_panel_state != LCD_PANEL_DISPLAY_OFF) &&
        (initial_state->lcd_panel_state != LCD_PANEL_ACTIVE) &&
        (initial_state->lcd_panel_state != LCD_PANEL_SLEEP))
    {
        return STATUS_INVALID_PARAM;
    }

    if ((initial_state->screen_mode != APP_SCREEN_MODE_AUTO) &&
        (initial_state->screen_mode != APP_SCREEN_MODE_ALWAYS_ON))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 启动时只接受正常亮屏或关背光，不恢复在途业务阶段。
     * EN: Startup accepts normal visibility or backlight-OFF only, not a partially completed
     *     screen transition.
     */
    if ((initial_state->screen_phase != APP_SCREEN_PHASE_NORMAL) &&
        (initial_state->screen_phase != APP_SCREEN_PHASE_OFF))
    {
        return STATUS_INVALID_PARAM;
    }

    if ((initial_state->backlight_state == LCD_BACKLIGHT_OFF) !=
        (initial_state->screen_phase == APP_SCREEN_PHASE_OFF))
    {
        return STATUS_INVALID_PARAM;
    }

    if (initial_state->screen_alarm_hold != APP_DISABLED)
    {
        return STATUS_INVALID_PARAM;
    }

    if ((initial_state->fan_mode != APP_FAN_MODE_AUTO) &&
        (initial_state->fan_mode != APP_FAN_MODE_ALWAYS_ON) &&
        (initial_state->fan_mode != APP_FAN_MODE_ALWAYS_OFF))
    {
        return STATUS_INVALID_PARAM;
    }

    if ((initial_state->fan_curve != APP_FAN_CURVE_QUIET) &&
        (initial_state->fan_curve != APP_FAN_CURVE_AGGRESSIVE))
    {
        return STATUS_INVALID_PARAM;
    }

    if ((initial_state->fan_output_state != FAN_OFF) &&
        (initial_state->fan_output_state != FAN_PWM) &&
        (initial_state->fan_output_state != FAN_MAX))
    {
        return STATUS_INVALID_PARAM;
    }

    if ((initial_state->brightness_percent > 100U) || (initial_state->backlight_percent > 100U) ||
        (initial_state->fan_pwm_percent > 100U))
    {
        return STATUS_INVALID_PARAM;
    }

    if ((initial_state->fan_output_state == FAN_PWM) && (initial_state->fan_pwm_percent < 20U))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 全部字段通过检查后才整体接纳外部启动状态。
     * APP 接续 main 已经完成的硬件设置，不在这里按默认值重新开关负载。
     * EN: Accept the supplied startup state only after every field validates. Continue main
     *     hardware settings instead of reapplying default load states here.
     */
    s_control_state = *initial_state;

    /* 唤醒展示不从启动参数恢复。 / Never restore a pending visual transition at startup. */
    s_control_state.screen_port_reveal_mask = 0U;
    s_control_state.screen_port_previous_active_mask = 0U;

    s_fan_last_check_ms = 0U;
    s_fan_recheck = APP_ENABLED;

    s_screen_last_activity_ms = bsp_systick_getTick();
    s_screen_alarm_red = APP_DISABLED;

    s_control_initialized = APP_ENABLED;

    return STATUS_OK;
}

/**
 * @brief 将 SD 逻辑开关传给 Driver，并保存已配置状态。
 * EN: Set the SD switch through Driver and store its configured state.
 */
status_t app_control_set_sd(app_switch_state_t state)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (!s_control_initialized)
    {
        return STATUS_NO_DATA;
    }

    if (!app_control_switch_is_valid(state))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * APP 与 Driver 使用各自的开关枚举，在接口边界做显式转换。
     * 保存的是下发的配置，不据此推断 SD 芯片或卡片已经健康工作。
     * EN: Translate APP switch enums explicitly at the Driver boundary. Store commanded
     *     configuration, not inferred SD-chip/card health.
     */
    drv_sd_card_set_state(state == APP_SWITCH_ON ? SWITCH_ON : SWITCH_OFF);

    s_control_state.sd_state = state;

    return STATUS_OK;
}

/**
 * @brief 将音频逻辑开关传给 Driver，并保存已配置状态。
 * EN: Set the audio switch through Driver and store its configured state.
 */
status_t app_control_set_audio(app_switch_state_t state)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (!s_control_initialized)
    {
        return STATUS_NO_DATA;
    }

    if (!app_control_switch_is_valid(state))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 先执行 Driver 控制，再同步保存 APP 已配置的音频状态。
     * 状态栏和实体键都通过同一份控制状态取得结果。
     * EN: Apply Driver control before storing configured audio state in APP, giving the status
     *     bar and physical keys the same source of truth.
     */
    drv_audio_set_state(state == APP_SWITCH_ON ? SWITCH_ON : SWITCH_OFF);

    s_control_state.audio_state = state;

    return STATUS_OK;
}

/**
 * @brief 根据当前配置翻转 SD 开关，复用统一设置接口。
 * EN: Toggle SD from current state through the shared setter.
 */
status_t app_control_toggle_sd(void)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (!s_control_initialized)
    {
        return STATUS_NO_DATA;
    }

    return app_control_set_sd(
        s_control_state.sd_state == APP_SWITCH_ON ? APP_SWITCH_OFF : APP_SWITCH_ON);
}

/**
 * @brief 根据当前配置翻转音频开关，复用统一设置接口。
 * EN: Toggle audio from current state through the shared setter.
 */
status_t app_control_toggle_audio(void)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (!s_control_initialized)
    {
        return STATUS_NO_DATA;
    }

    return app_control_set_audio(
        s_control_state.audio_state == APP_SWITCH_ON ? APP_SWITCH_OFF : APP_SWITCH_ON);
}

/**
 * @brief 只同步实际配置，不覆盖用户正常亮度。
 * EN: Read actual Driver configuration without overwriting the user's normal brightness setting.
 */
static void app_control_sync_lcd_state(void)
{
    s_control_state.backlight_percent = drv_lcd_backlight_get_backlight();

    s_control_state.backlight_state = drv_lcd_backlight_get_state();

    s_control_state.lcd_panel_state = drv_lcd_get_panel_state();
}

/**
 * @brief 向上取整，正常亮度为正时预暗结果至少为1%。
 * EN: Round upward so a positive normal brightness dims to at least one percent.
 */
static uint8_t app_control_screen_dim(uint8_t normal_percent)
{
    return (uint8_t)(((uint32_t)normal_percent * APP_SCREEN_DIM_PERCENT + 99U) / 100U);
}

/**
 * @brief 仅修改实际CCR，不修改用户正常亮度。
 * 不能在背光关闭时调用Driver设置亮度，避免其写入后返回错误。
 * EN: Change the actual CCR setting only. Do not call the brightness setter while backlight is
 *     OFF: this Driver can write the CCR before returning an error.
 */
static status_t app_control_screen_apply(uint8_t percent)
{
    status_t status;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((s_control_state.backlight_state != LCD_BACKLIGHT_PWM) ||
        (s_control_state.lcd_panel_state != LCD_PANEL_ACTIVE))
    {
        return STATUS_BUSY;
    }

    if (s_control_state.backlight_percent == percent)
    {
        return STATUS_OK;
    }

    status = drv_lcd_set_backlight(percent);
    app_control_sync_lcd_state();

    return status;
}

/**
 * @brief 记录 UI 是否已释放帧和结果，供面板命令调度使用。
 * EN: Record UI frame/result release for safe panel command scheduling.
 */
void app_control_screen_set_ui_quiet(uint8_t quiet)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (s_control_initialized == APP_DISABLED)
    {
        return;
    }

    s_screen_ui_quiet = (quiet == APP_ENABLED) ? APP_ENABLED : APP_DISABLED;
}

/**
 * @brief 判断当前业务阶段及面板事务是否允许 UI 生成和发送画面。
 * EN: Check whether the screen phase and panel transaction allow UI drawing/submission.
 */
uint8_t app_control_screen_can_render(void)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((s_control_initialized == APP_DISABLED) || (s_screen_panel_pending != APP_DISABLED) ||
        (drv_lcd_get_panel_state() != LCD_PANEL_ACTIVE))
    {
        return APP_DISABLED;
    }

    return ((s_control_state.screen_phase == APP_SCREEN_PHASE_NORMAL) ||
               (s_control_state.screen_phase == APP_SCREEN_PHASE_DIM) ||
               (s_control_state.screen_phase == APP_SCREEN_PHASE_WAKING))
               ? APP_ENABLED
               : APP_DISABLED;
}

/**
 * @brief UI 静默后提交面板状态请求，未受理时由后续主循环重试。
 * EN: Submit a panel-state request after UI quiet; defer unaccepted work to later iterations.
 *
 * @note UI静默后才提交。
 * BUSY只是尚不能受理，不打印成连续故障。
 * EN: Submit only after UI reports quiet. BUSY means not yet accepted, not a repeated hardware
 *     fault.
 */
static status_t app_control_screen_request_panel(drv_lcd_panel_state_t target)
{
    status_t status;
    uint32_t now_ms;

    /*
     * 面板命令必须等 UI 帧、像素发送和结果全部释放后提交。
     * 这里返回 OK 可能只是“本轮尚未提交”，是否已受理以 panel_pending 标志为准。
     * EN: Wait for UI frames, pixel transmission and results to be released before panel
     *     commands. OK here may mean deferred; panel_pending records actual acceptance.
     */
    if (s_screen_ui_quiet != APP_ENABLED)
    {
        return STATUS_OK;
    }

    now_ms = bsp_systick_getTick();

    if ((s_screen_panel_retry_wait == APP_ENABLED) &&
        ((uint32_t)(now_ms - s_screen_panel_retry_since_ms) < APP_SCREEN_PANEL_RETRY_MS))
    {
        return STATUS_OK;
    }

    s_screen_panel_retry_wait = APP_DISABLED;

    /*
     * 调用非阻塞 Driver 请求；成功后才记录事务所有权及目标状态。
     * BUSY 不消费别人的结果；真实失败按重试间隔退避。
     * EN: Use the nonblocking Driver request and record ownership/target only on acceptance.
     *     BUSY never consumes another caller result; actual errors use retry backoff.
     */
    status = drv_lcd_panel_request(target);

    if (status == STATUS_OK)
    {
        s_screen_panel_target = target;
        s_screen_panel_pending = APP_ENABLED;
    }
    else if (status != STATUS_BUSY)
    {
        s_screen_panel_retry_wait = APP_ENABLED;
        s_screen_panel_retry_since_ms = bsp_systick_getTick();

        return status;
    }

    return STATUS_OK;
}

/**
 * @brief 这里只消费由本模块成功提交的面板事务。
 * 像素和BSP DMA结果仍归renderer/Driver像素路径所有。
 * EN: Consume only panel transactions accepted from this module. Pixel/BSP DMA results still
 *     belong to the renderer and Driver pixel path.
 */
static status_t app_control_screen_panel_step(void)
{
    status_t status;

    drv_lcd_panel_step();

    if (s_screen_panel_pending != APP_ENABLED)
    {
        return STATUS_OK;
    }

    /*
     * 只有本模块存在已受理事务时才取结果。
     * 未完成则交回主循环；完成后释放 pending，并从 Driver 同步最终面板状态。
     * EN: Consume results only for an owned accepted transaction. Yield while incomplete; on
     *     completion release pending and synchronize final Driver state.
     */
    status = drv_lcd_panel_get_result();

    if (status == STATUS_BUSY)
    {
        return STATUS_OK;
    }

    s_screen_panel_pending = APP_DISABLED;
    app_control_sync_lcd_state();

    /*
     * 既然曾成功受理，本应取得最终结果；异常 NO_DATA 或目标不一致按错误处理。
     * 失败仍保持背光关闭，避免不确定的旧画面突然可见。
     * EN: An accepted transaction must eventually yield a result; unexpected NO_DATA or a target
     *     mismatch is an error. Keep backlight off on failure to avoid exposing an uncertain old
     *     image.
     */
    if (status == STATUS_NO_DATA)
    {
        status = STATUS_ERROR;
    }

    if ((status == STATUS_OK) && (s_control_state.lcd_panel_state != s_screen_panel_target))
    {
        status = STATUS_ERROR;
    }

    if (s_screen_panel_target == LCD_PANEL_SLEEP)
    {
        if (s_screen_wake_pending == APP_ENABLED)
        {
            /*
             * 入睡过程中已有唤醒意图，随后恢复ACTIVE。
             * EN: A wake request arrived during sleep entry; restore ACTIVE after the accepted
             *     sleep transaction completes.
             */
            s_control_state.screen_phase = APP_SCREEN_PHASE_WAKING;
        }
        else
        {
            s_control_state.screen_phase =
                (status == STATUS_OK) ? APP_SCREEN_PHASE_SLEEP : APP_SCREEN_PHASE_ENTERING_SLEEP;
        }

        s_screen_wake_pending = APP_DISABLED;
    }
    else
    {
        /*
         * 面板就绪后，仍要等UI完成新的HOME整帧。
         * EN: Even with the panel ACTIVE, wait for UI to finish a new full HOME frame.
         */
        s_control_state.screen_phase = APP_SCREEN_PHASE_WAKING;
    }

    if (status == STATUS_OK)
    {
        s_screen_panel_retry_wait = APP_DISABLED;
    }
    else
    {
        (void)app_control_set_backlight(LCD_BACKLIGHT_OFF);

        s_screen_panel_retry_wait = APP_ENABLED;
        s_screen_panel_retry_since_ms = bsp_systick_getTick();
    }

    DEBUG_LOG_D(APP_CONTROL,
        "panel target=%u state=%u status=%s phase=%u",
        (unsigned int)s_screen_panel_target,
        (unsigned int)s_control_state.lcd_panel_state,
        status_to_string(status),
        (unsigned int)s_control_state.screen_phase);

    return status;
}

/**
 * @brief 记录有效操作，恢复预暗亮度或合并一次屏幕唤醒请求。
 * EN: Record activity and restore dimmed brightness or coalesce a wake request.
 */
status_t app_control_screen_activity(uint32_t now_ms)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (s_control_initialized == APP_DISABLED)
    {
        return STATUS_NO_DATA;
    }

    s_screen_last_activity_ms = now_ms;
    app_control_sync_lcd_state();

    /* 用户操作/通用唤醒立即结束旧颜色展示；端口唤醒在本调用成功后单独设置。 */
    /* EN: Activity/general wake cancels old colors; a port wake arms them after this succeeds. */
    s_control_state.screen_port_reveal_mask = 0U;
    s_control_state.screen_port_previous_active_mask = 0U;

    /*
     * 同一活动通知在不同阶段含义不同：预暗只恢复正常亮度，
     * 息屏/深睡请求新 HOME 唤醒，已受理入睡事务则先记住反向请求再等待收尾。
     * EN: Activity restores brightness in DIM, requests a new HOME wake from OFF/SLEEP, and
     *     records a reverse request while an accepted sleep transaction finishes.
     */
    switch (s_control_state.screen_phase)
    {
    case APP_SCREEN_PHASE_OFF:
    case APP_SCREEN_PHASE_SLEEP:
        s_control_state.screen_phase = APP_SCREEN_PHASE_WAKING;

        s_screen_ui_quiet = APP_DISABLED;
        s_screen_panel_retry_wait = APP_DISABLED;
        s_screen_wake_pending = APP_DISABLED;
        break;

    case APP_SCREEN_PHASE_ENTERING_SLEEP:
        if (s_screen_panel_pending == APP_ENABLED)
        {
            /*
                 * 已受理的入睡事务先完成。
                 * 重复唤醒来源合并为一个标志。
                 * EN: Finish an already accepted sleep transaction first. Coalesce multiple wake
                 *     sources into one pending flag.
                 */
            s_screen_wake_pending = APP_ENABLED;
        }
        else
        {
            s_control_state.screen_phase = APP_SCREEN_PHASE_WAKING;

            s_screen_ui_quiet = APP_DISABLED;
            s_screen_panel_retry_wait = APP_DISABLED;
            s_screen_wake_pending = APP_DISABLED;
        }
        break;

    case APP_SCREEN_PHASE_DIM:
        RETURN_IF_ERROR(app_control_screen_apply(s_control_state.brightness_percent));

        s_control_state.screen_phase = APP_SCREEN_PHASE_NORMAL;
        break;

    case APP_SCREEN_PHASE_NORMAL:
    case APP_SCREEN_PHASE_WAKING:
        break;

    default:
        return STATUS_ERROR;
    }

    return STATUS_OK;
}

/**
 * @brief 屏幕短按键在亮屏/预暗时请求深睡，其他阶段请求唤醒。
 * EN: Screen-key short press requests deep sleep from NORMAL/DIM and wake from other phases.
 */
status_t app_control_screen_toggle(uint32_t now_ms)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (s_control_initialized == APP_DISABLED)
    {
        return STATUS_NO_DATA;
    }

    app_control_sync_lcd_state();

    if ((s_control_state.screen_phase == APP_SCREEN_PHASE_NORMAL) ||
        (s_control_state.screen_phase == APP_SCREEN_PHASE_DIM))
    {
        /*
         * 正常亮屏和预暗均直接关背光，保留正常亮度设定和CCR。
         * EN: NORMAL and DIM both switch backlight OFF immediately, retaining normal brightness
         *     and CCR.
         */
        RETURN_IF_ERROR(app_control_set_backlight(LCD_BACKLIGHT_OFF));

        s_screen_last_activity_ms = now_ms;
        s_control_state.screen_port_reveal_mask = 0U;
        s_control_state.screen_port_previous_active_mask = 0U;

        /*
         * 不沿用之前的静默反馈。
         * 由UI安全收尾在途画面，再提交面板休眠事务。
         * EN: Discard an earlier quiet indication; let UI finish its in-flight pixels safely
         *     before submitting the sleep transaction.
         */
        s_screen_ui_quiet = APP_DISABLED;
        s_screen_wake_pending = APP_DISABLED;
        s_screen_panel_retry_wait = APP_DISABLED;

        s_control_state.screen_phase = APP_SCREEN_PHASE_ENTERING_SLEEP;

        return STATUS_OK;
    }

    /*
     * 息屏/深睡请求HOME唤醒，并恢复原设定亮度。
     * 在途事务的反向请求由已有状态机处理。
     * EN: OFF/SLEEP requests a new HOME wake with the saved brightness. The existing state
     *     machine serializes reverse requests during a transaction.
     */
    return app_control_screen_activity(now_ms);
}

/**
 * @brief 设置自动或常亮，并按一次有效操作重启无操作计时。
 * EN: Select AUTO or ALWAYS_ON and restart inactivity timing as an accepted action.
 */
status_t app_control_set_screen_mode(app_screen_mode_t mode, uint32_t now_ms)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (s_control_initialized == APP_DISABLED)
    {
        return STATUS_NO_DATA;
    }

    if ((mode != APP_SCREEN_MODE_AUTO) && (mode != APP_SCREEN_MODE_ALWAYS_ON))
    {
        return STATUS_INVALID_PARAM;
    }

    RETURN_IF_ERROR(app_control_screen_activity(now_ms));

    s_control_state.screen_mode = mode;

    return STATUS_OK;
}

/**
 * @brief 新 HOME 整帧完成后恢复保存的背光亮度并开放正常阶段。
 * EN: Restore saved brightness and enter NORMAL after a complete new HOME wake frame.
 */
status_t app_control_screen_finish_wake(uint32_t now_ms)
{
    status_t status;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (s_control_initialized == APP_DISABLED)
    {
        return STATUS_NO_DATA;
    }

    app_control_sync_lcd_state();

    if ((s_control_state.screen_phase != APP_SCREEN_PHASE_WAKING) ||
        (app_control_screen_can_render() != APP_ENABLED))
    {
        return STATUS_BUSY;
    }

    /*
     * 新HOME已完整发送，才恢复背光。
     * EN: Restore backlight only after the new full HOME image has been sent.
     */
    RETURN_IF_ERROR(app_control_set_backlight(LCD_BACKLIGHT_PWM));

    /*
     * 背光模式打开后再恢复保存的正常 CCR。若亮度设置失败，立即再关背光；
     * 只有全部成功才进入 NORMAL 并重启无操作计时。
     * EN: Enable the backlight channel before restoring saved normal CCR. If brightness fails,
     *     turn light off again; enter NORMAL and restart inactivity only after full success.
     */
    status = app_control_screen_apply(s_control_state.brightness_percent);

    if (status != STATUS_OK)
    {
        (void)app_control_set_backlight(LCD_BACKLIGHT_OFF);

        return status;
    }

    s_control_state.screen_phase = APP_SCREEN_PHASE_NORMAL;

    /*
     * 到这里才真的可见，不能从插拔检测或DMA启动时开始200ms计时。
     * EN: Start the visual hold only after successful backlight restoration, not detection/DMA.
     */
    s_screen_port_visible_since_ms = bsp_systick_getTick();
    s_screen_last_activity_ms = now_ms;

    DEBUG_LOG_I(APP_CONTROL,
        "screen state=HOME_READY restored_pct=%u",
        (unsigned int)s_control_state.brightness_percent);

    return STATUS_OK;
}

/**
 * @brief 观察已确认的端口插入和拔出。
 * 首次只建立基线，持续状态不重复触发。
 * 返回变化端口位图，previous_active_mask输出变化前活跃的位；私有调用方保证指针有效。
 * 仅主循环调用，不保存sensor指针。
 * EN: Return changed port bits and output the prior-active bits through a valid private output.
 *     The first pass establishes a baseline and steady levels do not retrigger. Main-loop only;
 *     never retain sensor pointers.
 */
static uint8_t app_control_screen_poll_ports(const app_sensor_snapshot_t *sensor,
    uint8_t *previous_active_mask)
{
    static uint32_t last_activation[APP_PORT_COUNT] = { 0 };

    /*
     * 仅保存上次观察值，端口状态仍由sensor判定。
     * EN: Store observation history only; sensor still owns usage classification.
     */
    static uint8_t last_usage[APP_PORT_COUNT] = { APP_PORT_USAGE_UNKNOWN };

    static uint8_t baseline_ready = APP_DISABLED;

    uint8_t changed = 0U;
    uint8_t valid;
    uint8_t i;

    /* 私有调用方保证输出指针有效；位号与端口ID一致。 / Caller supplies a valid mask output. */
    *previous_active_mask = 0U;

    if (sensor == NULL)
    {
        /*
         * 缺少快照时撤销拔出观察基线。
         * EN: Missing snapshots invalidate the removal observation baseline.
         */
        for (i = 0U; i < APP_PORT_COUNT; ++i)
        {
            last_usage[i] = APP_PORT_USAGE_UNKNOWN;
        }

        return APP_DISABLED;
    }

    for (i = 0U; i < APP_PORT_COUNT; ++i)
    {
        const app_sensor_port_t *port = &sensor->ports[i];

        valid = ((port->has_value == APP_ENABLED) && (port->valid == APP_ENABLED) &&
                    (port->last_status == STATUS_OK))
                    ? APP_ENABLED
                    : APP_DISABLED;

        /*
         * 观察层只根据有效、稳定的数据识别边沿，不重新用电流阈值判定插拔。
         * 初次或无效数据只维护基线；UNKNOWN 恢复本身不是边沿，有效的新活跃序号另行判断。
         * EN: Observe valid stable sensor states without reclassifying current thresholds.
         *     Initial/invalid data maintains history; UNKNOWN recovery alone is not an edge,
         *     while a valid new activation sequence is checked separately.
         */
        if ((baseline_ready == APP_ENABLED) && (valid == APP_ENABLED))
        {
            /*
             * 插入继续使用原有的稳定活跃序号。
             * EN: Insertion uses the stable activation sequence already maintained by sensor.
             */
            if ((port->usage == APP_PORT_USAGE_ACTIVE) &&
                (port->activation_sequence != last_activation[i]))
            {
                changed |= (uint8_t)(1U << i);
            }

            /*
             * 仅有效、稳定的ACTIVE -> IDLE作为拔出。
             * EN: Only a valid, stable ACTIVE-to-IDLE transition counts as removal.
             */
            if ((last_usage[i] == APP_PORT_USAGE_ACTIVE) && (port->usage == APP_PORT_USAGE_IDLE))
            {
                changed |= (uint8_t)(1U << i);
                *previous_active_mask |= (uint8_t)(1U << i);
            }
        }

        /*
         * 亮屏时同样消费变化，避免息屏后重放旧事件。
         * 无效数据清除观察基线，恢复时不伪造拔出。
         * EN: Consume changes while lit too, avoiding replay after screen-off. Invalid data
         *     clears the observation baseline so recovery cannot fabricate removal.
         */
        last_activation[i] = port->activation_sequence;

        last_usage[i] =
            (valid == APP_ENABLED) ? (uint8_t)port->usage : (uint8_t)APP_PORT_USAGE_UNKNOWN;
    }

    baseline_ready = APP_ENABLED;

    return changed;
}

/**
 * @brief 非阻塞推进端口/报警唤醒、预暗、息屏和面板深睡。
 * EN: Advance port/alarm wake, dimming, backlight-off and panel sleep without blocking waits.
 */
status_t app_control_screen_step(uint32_t now_ms, const app_sensor_snapshot_t *sensor)
{
    uint8_t red;
    uint8_t previous_hold;
    uint8_t port_changes;
    uint8_t previous_active_mask;
    uint8_t reveal_mask;
    uint8_t i;
    uint8_t target_percent;
    uint32_t idle_ms;
    status_t status;

    if (s_control_initialized == APP_DISABLED)
    {
        return STATUS_NO_DATA;
    }

    app_control_sync_lcd_state();

    /*
     * 所有阶段持续消费序号，避免醒来后重放旧插入。
     * EN: Continue consuming sequences in every screen phase so old insertions are not replayed
     *     after waking.
     */
    port_changes = app_control_screen_poll_ports(sensor, &previous_active_mask);

    red = s_screen_alarm_red;

    /*
     * 有快照时按 INA 已确认报警重新汇总红警；没有快照时保持上次红警状态。
     * 这里不累计通信失败次数，也不把普通温度无效升级为红警。
     * EN: With a snapshot, summarize confirmed INA alarms; without one, preserve prior red
     *     state. Do not recount communication failures or promote ordinary invalid temperature
     *     to red.
     */
    if (sensor != NULL)
    {
        red = APP_DISABLED;

        for (i = 0U; i < APP_INA_COUNT; ++i)
        {
            if (sensor->ina[i].alarm_active != APP_DISABLED)
            {
                red = APP_ENABLED;
                break;
            }
        }
    }

    /*
     * 新插拔/红警优先显示最新状态；计时仅在已可见的NORMAL/DIM推进。
     * 到期清掉展示位即可让UI比较发现变化，即使此时没有新的传感器采样。
     * EN: New port edges/alarms cancel stale colors. Count only in visible NORMAL/DIM using
     *     wrap-safe elapsed time; clearing the mask triggers UI comparison without a new sample.
     */
    if ((s_control_state.screen_port_reveal_mask != 0U) &&
        ((port_changes != 0U) || (red == APP_ENABLED) ||
            (((s_control_state.screen_phase == APP_SCREEN_PHASE_NORMAL) ||
                 (s_control_state.screen_phase == APP_SCREEN_PHASE_DIM)) &&
                ((uint32_t)(now_ms - s_screen_port_visible_since_ms) >= APP_SCREEN_PORT_REVEAL_MS))))
    {
        s_control_state.screen_port_reveal_mask = 0U;
        s_control_state.screen_port_previous_active_mask = 0U;
    }

    /*
     * 红警以非红→红触发，端口以已确认变化触发，且分别受配置开关控制。
     * 端口变化仅在息屏/入睡/深睡时请求唤醒，持续 ACTIVE 不反复重置亮屏计时。
     * EN: Wake on a non-red-to-red edge or confirmed port change under their separate switches.
     *     Port changes wake OFF/ENTERING_SLEEP/SLEEP, not steady ACTIVE levels.
     */
    if (((red == APP_ENABLED) && (s_screen_alarm_red == APP_DISABLED) &&
            (APP_SCREEN_ALARM_WAKE_ENABLE == APP_ENABLED)) ||
        ((port_changes != 0U) && (APP_SCREEN_PORT_WAKE_ENABLE == APP_ENABLED) &&
            ((s_control_state.screen_phase == APP_SCREEN_PHASE_OFF) ||
                (s_control_state.screen_phase == APP_SCREEN_PHASE_ENTERING_SLEEP) ||
                (s_control_state.screen_phase == APP_SCREEN_PHASE_SLEEP))))
    {
        DEBUG_LOG_I(APP_CONTROL,
            "screen wake_request source=%s",
            ((red == APP_ENABLED) && (s_screen_alarm_red == APP_DISABLED) &&
                (APP_SCREEN_ALARM_WAKE_ENABLE == APP_ENABLED))
                ? "ALARM"
                : "PORT_CHANGE");

        /*
         * 只为本次真正由插拔发起的暗屏唤醒保存旧颜色；已有按键/触摸唤醒不补动画。
         * UFP有效时始终正常显示，继续排除它的灰/亮过渡。先成功受理唤醒再发布展示位。
         * EN: Arm only for a new port-originated dark wake, not an already pending user wake.
         *     UFP retains its always-normal valid style. Publish masks after wake acceptance.
         */
        reveal_mask = ((APP_SCREEN_PORT_REVEAL_MS != 0U) && (red == APP_DISABLED) &&
                          (s_screen_wake_pending == APP_DISABLED))
                          ? (uint8_t)(port_changes & ~(1U << APP_PORT_UP_USB_C_VERTICAL))
                          : 0U;
        RETURN_IF_ERROR(app_control_screen_activity(now_ms));
        s_control_state.screen_port_reveal_mask = reveal_mask;
        s_control_state.screen_port_previous_active_mask = previous_active_mask & reveal_mask;
    }

    s_screen_alarm_red = red;
    previous_hold = s_control_state.screen_alarm_hold;

    /*
     * 保持亮屏不等于允许自行唤醒。
     * 黑屏阶段只有已经存在唤醒意图才允许保持。
     * EN: Holding an already lit screen is distinct from initiating wake. Dark phases may hold
     *     only an existing wake intention.
     */
    s_control_state.screen_alarm_hold =
        ((APP_SCREEN_ALARM_HOLD_ENABLE == APP_ENABLED) && (red == APP_ENABLED) &&
            ((s_control_state.screen_phase == APP_SCREEN_PHASE_NORMAL) ||
                (s_control_state.screen_phase == APP_SCREEN_PHASE_DIM) ||
                (s_control_state.screen_phase == APP_SCREEN_PHASE_WAKING) ||
                (s_screen_wake_pending == APP_ENABLED)))
            ? APP_ENABLED
            : APP_DISABLED;

    /*
     * 红警保持结束后从当前时刻重新计时，给用户完整的正常可见时段。
     * 否则可能因报警期间积累的空闲时间而立即再次息屏。
     * EN: Restart inactivity when red hold clears, giving a full normal interval instead of
     *     immediately blanking from idle time accumulated during the alarm.
     */
    if ((previous_hold == APP_ENABLED) && (s_control_state.screen_alarm_hold == APP_DISABLED) &&
        (red == APP_DISABLED))
    {
        s_screen_last_activity_ms = now_ms;
    }

    /*
     * 优先推进已受理面板事务；pending 未结束前不提交新的睡醒命令。
     * UI 的像素事务仍由 renderer 管理，两种结果不混用。
     * EN: Advance accepted panel work first and serialize further sleep/wake commands until
     *     pending clears. Pixel transaction results remain owned by the renderer.
     */
    status = app_control_screen_panel_step();

    if (status != STATUS_OK)
    {
        return status;
    }

    if (s_screen_panel_pending == APP_ENABLED)
    {
        return STATUS_OK;
    }

    if (s_control_state.screen_phase == APP_SCREEN_PHASE_ENTERING_SLEEP)
    {
        return app_control_screen_request_panel(LCD_PANEL_SLEEP);
    }

    if (s_control_state.screen_phase == APP_SCREEN_PHASE_WAKING)
    {
        if (s_control_state.lcd_panel_state != LCD_PANEL_ACTIVE)
        {
            return app_control_screen_request_panel(LCD_PANEL_ACTIVE);
        }

        /*
         * 面板可用，继续等待本次HOME整帧。
         * EN: The panel is available; keep waiting for this wake sequence's full HOME frame.
         */
        return STATUS_OK;
    }

    if (s_control_state.screen_phase == APP_SCREEN_PHASE_SLEEP)
    {
        return STATUS_OK;
    }

    if ((s_control_state.screen_mode == APP_SCREEN_MODE_ALWAYS_ON) ||
        (s_control_state.screen_alarm_hold == APP_ENABLED))
    {
        if (s_control_state.screen_phase == APP_SCREEN_PHASE_OFF)
        {
            return app_control_screen_activity(now_ms);
        }

        RETURN_IF_ERROR(app_control_screen_apply(s_control_state.brightness_percent));

        s_control_state.screen_phase = APP_SCREEN_PHASE_NORMAL;

        return STATUS_OK;
    }

    /*
     * 预暗、息屏、深睡都从最后一次有效活动累计计时，并使用无符号差支持回绕。
     * 进入下一阶段不会重新起一段相同计时；状态机每轮只推进到当前可执行步骤。
     * EN: Measure dim/off/sleep from the same last-activity timestamp using unsigned elapsed
     *     time. Entering a phase does not restart the timer; advance only currently executable
     *     transitions per call.
     */
    idle_ms = (uint32_t)(now_ms - s_screen_last_activity_ms);

    if (s_control_state.screen_phase == APP_SCREEN_PHASE_OFF)
    {
        if (idle_ms >= APP_SCREEN_SLEEP_AFTER_MS)
        {
            /*
             * 先等UI报告静默，下一轮才能提交面板事务。
             * 不沿用亮屏期间可能留下的静默反馈。
             * EN: Clear old quiet feedback and wait for UI to report quiet again before a later
             *     iteration submits the panel request.
             */
            s_screen_ui_quiet = APP_DISABLED;
            s_screen_wake_pending = APP_DISABLED;
            s_screen_panel_retry_wait = APP_DISABLED;

            s_control_state.screen_phase = APP_SCREEN_PHASE_ENTERING_SLEEP;
        }

        return STATUS_OK;
    }

    if (idle_ms >= APP_SCREEN_OFF_AFTER_MS)
    {
        RETURN_IF_ERROR(app_control_set_backlight(LCD_BACKLIGHT_OFF));

        s_control_state.screen_phase = APP_SCREEN_PHASE_OFF;

        return STATUS_OK;
    }

    if (idle_ms >= APP_SCREEN_DIM_AFTER_MS)
    {
        target_percent = app_control_screen_dim(s_control_state.brightness_percent);

        RETURN_IF_ERROR(app_control_screen_apply(target_percent));

        s_control_state.screen_phase = APP_SCREEN_PHASE_DIM;
    }
    else
    {
        RETURN_IF_ERROR(app_control_screen_apply(s_control_state.brightness_percent));

        s_control_state.screen_phase = APP_SCREEN_PHASE_NORMAL;
    }

    return STATUS_OK;
}

/**
 * @brief 同步风扇输出配置，不修改用户模式或曲线。
 * EN: Read fan output configuration without changing the selected user mode/profile.
 */
static void app_control_sync_fan_state(void)
{
    s_control_state.fan_output_state = drv_fan_get_state();
    s_control_state.fan_pwm_percent = drv_fan_get_speed();
}

/**
 * @brief 只按UFP支路功率选择分级补偿，输出单位0.1°C，不访问硬件或修改运行状态。
 * 快照valid须由调用方按当前时刻判过期；无可用UFP值时输出0，其余补偿仍独立计算。
 * 配置门限严格递增，最高命中级替换较低级；非法参数/表项不修改输出。
 * EN: Pure UFP-branch tier query returning deci-degrees through the output pointer. The caller
 *     supplies a freshness-checked snapshot; unavailable power contributes zero independently
 *     of other terms. Ascending tiers replace lower targets. Invalid input/config leaves output
 *     unchanged; no hardware reads, time sampling or hidden hysteresis state.
 */
static status_t app_control_fan_power_compensation(app_fan_curve_t curve,
    const app_sensor_snapshot_t *sensor,
    uint16_t *compensation_decic)
{
    static const struct
    {
        uint32_t threshold_mw;
        uint32_t quiet_decic;
        uint32_t aggressive_decic;
    } levels[] = APP_FAN_UFP_POWER_COMP_LEVELS;

    const app_sensor_port_t *ufp;
    uint32_t i;
    int32_t power_mw = 0;
    int32_t threshold_mw;
    uint16_t selected_decic = 0U;
    uint8_t power_valid = APP_DISABLED;

    /* 检查参数，失败保持调用方输出。 / Validate parameters before changing output. */
    if ((compensation_decic == NULL) ||
        ((curve != APP_FAN_CURVE_QUIET) && (curve != APP_FAN_CURVE_AGGRESSIVE)))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * UFP独立于下行usage/ports_valid，不要求其被估计为活跃；只使用完整有效的新功率。
     * 无效时保留power_valid关闭，初始化的0不会被冒充成测得0W。
     * EN: UFP power is independent of downstream usage/ports_valid. Require a complete valid
     *     sample, not an ACTIVE estimate. A disabled validity flag keeps zero initialization
     *     from being treated as a measured zero-watt sample.
     */
    if (sensor != NULL)
    {
        ufp = &sensor->ports[APP_PORT_UP_USB_C_VERTICAL];
        if ((ufp->has_value == APP_ENABLED) && (ufp->valid == APP_ENABLED) &&
            (ufp->last_status == STATUS_OK))
        {
            power_mw = ufp->power_mw;
            power_valid = APP_ENABLED;
        }
    }

    for (i = 0U; i < sizeof(levels) / sizeof(levels[0]); ++i)
    {
        /*
         * 配置先以32位保存再校验，避免错误补偿值先被截成16位；负门限转换后也会越界。
         * 门限严格递增，确保最后命中的项就是最高等级。失败不发布半份补偿。
         * EN: Store configuration in 32 bits before range checks, avoiding silent narrowing.
         *     Strictly ascending thresholds make the last match the highest tier. Reject any
         *     invalid row before publishing the result.
         */
        if ((levels[i].threshold_mw > 0x7FFFFFFFU) ||
            (levels[i].quiet_decic > 0xFFFFU) || (levels[i].aggressive_decic > 0xFFFFU) ||
            ((i != 0U) && (levels[i].threshold_mw <= levels[i - 1U].threshold_mw)))
        {
            return STATUS_INVALID_PARAM;
        }

        threshold_mw = (int32_t)levels[i].threshold_mw;
        /*
         * 正负方向使用对称的严格比较，等于门限不进入新等级。
         * 不对有符号功率求绝对值，避免INT32_MIN取反溢出。
         * EN: Use symmetric strict signed comparisons; equality does not enter a tier.
         *     Never negate the measured power, avoiding INT32_MIN overflow.
         */
        if ((power_valid == APP_ENABLED) &&
            ((power_mw > threshold_mw) || (power_mw < -threshold_mw)))
        {
            selected_decic = (uint16_t)((curve == APP_FAN_CURVE_QUIET)
                                          ? levels[i].quiet_decic
                                          : levels[i].aggressive_decic);
        }
    }

    *compensation_decic = selected_decic;
    return STATUS_OK;
}

/**
 * @brief 汇总下行端口数量、指定端口及UFP功率的温度补偿。
 * EN: Sum downstream-count, per-port and independent UFP power temperature additions.
 */
status_t app_control_get_fan_compensation(app_fan_curve_t curve,
    const app_control_fan_input_t *input,
    uint16_t *compensation_decic)
{
    static const uint32_t count_compensation[][5] = { [APP_FAN_CURVE_QUIET] =
                                                          APP_FAN_QUIET_COUNT_COMP_DECIC,

        [APP_FAN_CURVE_AGGRESSIVE] = APP_FAN_AGGRESSIVE_COUNT_COMP_DECIC };

    static const uint32_t port_extra[APP_PORT_COUNT] = { [APP_PORT_DOWN_USB_A_VERTICAL] =
                                                             APP_FAN_EXTRA_DOWN_A_VERTICAL_DECIC,

        [APP_PORT_DOWN_USB_C_HORIZONTAL] = APP_FAN_EXTRA_DOWN_C_HORIZONTAL_DECIC,

        [APP_PORT_DOWN_USB_A_HORIZONTAL] = APP_FAN_EXTRA_DOWN_A_HORIZONTAL_DECIC,

        [APP_PORT_DOWN_USB_C_VERTICAL] = APP_FAN_EXTRA_DOWN_C_VERTICAL_DECIC };

    static const app_port_id_t downstream_ports[4] = { APP_PORT_DOWN_USB_A_VERTICAL,
        APP_PORT_DOWN_USB_C_HORIZONTAL,
        APP_PORT_DOWN_USB_A_HORIZONTAL,
        APP_PORT_DOWN_USB_C_VERTICAL };

    uint8_t i;
    uint8_t count = 0U;
    uint8_t bit;
    uint32_t total = 0U;
    uint32_t extra;
    uint32_t base;
    uint16_t power_compensation;
    status_t status;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((input == NULL) || (compensation_decic == NULL))
    {
        return STATUS_INVALID_PARAM;
    }

    if ((curve != APP_FAN_CURVE_QUIET) && (curve != APP_FAN_CURVE_AGGRESSIVE))
    {
        return STATUS_INVALID_PARAM;
    }

    if ((input->ports_valid != APP_DISABLED) && (input->ports_valid != APP_ENABLED))
    {
        return STATUS_INVALID_PARAM;
    }

    if (input->ports_valid == APP_ENABLED)
    {
        /*
         * 上行或保留位不能参与四路下行补偿。
         * EN: Exclude upstream and reserved bits from the four-downstream-port compensation
         *     mask.
         */
        if ((input->active_ports_mask & (uint8_t)~APP_FAN_DOWNSTREAM_MASK) != 0U)
        {
            return STATUS_INVALID_PARAM;
        }

        /*
         * 按物理下行端口表遍历掩码，而不是假设前四个位就是四个下行口。
         * 先累加命中特定口的附加温度，再按活跃数量查询对应曲线的数量补偿。
         * EN: Walk the physical downstream table instead of assuming the lowest four bits are
         *     downstream. Add per-port temperature, then look up the profile count compensation.
         */
        for (i = 0U; i < 4U; ++i)
        {
            bit = (uint8_t)(1U << downstream_ports[i]);

            if ((input->active_ports_mask & bit) == 0U)
            {
                continue;
            }

            ++count;
            extra = port_extra[downstream_ports[i]];

            /*
             * 检查配置和累加范围，失败不写调用者输出。
             * EN: Validate configured additions and accumulation bounds before writing the
             *     caller's output.
             */
            if ((extra > 0xFFFFU) || (total > 0xFFFFU - extra))
            {
                return STATUS_INVALID_PARAM;
            }

            total += extra;
        }

        base = count_compensation[curve][count];

        if ((base > 0xFFFFU) || (total > 0xFFFFU - base))
        {
            return STATUS_INVALID_PARAM;
        }

        total += base;
    }

    /*
     * UFP功率有效性与下行数量/指定口有效性分开；一项不可用不阻止另一项。
     * 纯查询复用同一采集快照，UI补偿点与AUTO控制使用同一总量；错误不覆盖调用方输出。
     * EN: Validate UFP power independently of downstream terms. Reuse the supplied snapshot so
     *     AUTO and UI share one compensation formula, with no extra INA reads or partial output.
     */
    status = app_control_fan_power_compensation(curve, input->sensor, &power_compensation);
    if (status != STATUS_OK)
    {
        return status;
    }

    if (total > 0xFFFFU - power_compensation)
    {
        return STATUS_INVALID_PARAM;
    }

    total += power_compensation;

    *compensation_decic = (uint16_t)total;

    return STATUS_OK;
}

/**
 * @brief AUTO统一使用等效温度判断启停并计算PWM，不修改测温数据或操作硬件。
 * 等效温度＝真实NTC＋总补偿；真实NTC有效性由step先检查，OFF保护不经过本函数。
 * 使用32位中间值容纳全部0.1°C补偿，超过全速门限后限为100%，不截断成16位。
 * EN: AUTO uses effective temperature for both hysteresis and duty: actual NTC plus total
 *     compensation. step checks real NTC validity first; OFF protection bypasses this helper.
 *     A 32-bit sum avoids narrowing large additions and full-output logic caps duty at 100%.
 *     This helper neither mutates measurements nor touches hardware.
 */
static uint8_t app_control_fan_calculate_pwm(const app_fan_profile_t *profile,
    uint16_t actual_decic,
    uint16_t compensation_decic,
    drv_fan_state_t current_output)
{
    uint32_t effective_decic = (uint32_t)actual_decic + compensation_decic;

    /*
     * 停转时等效温度达到start就启动，运行后等效温度降到stop或以下才停。
     * 启停和插值使用同一温度，端口/功率补偿因此可以提前启转。
     * 补偿撤销也按同一回差判断，不能一低于start就停，以免门限附近反复开关。
     * EN: Start at effective >= start; once running, stop at effective <= stop. Reuse the same
     *     value for interpolation so load additions can start cooling early. Removing an
     *     addition still follows stop hysteresis rather than stopping below start immediately.
     */
    if (current_output == FAN_OFF)
    {
        if (effective_decic < profile->start_decic)
        {
            return 0U;
        }
    }
    else if (effective_decic <= profile->stop_decic)
    {
        return 0U;
    }

    /*
     * 已允许运行；回差区间内至少使用最低运行PWM。
     * EN: Once running is permitted, maintain at least the profile minimum PWM inside the
     *     hysteresis band.
     */
    if (effective_decic <= profile->start_decic)
    {
        return profile->min_pwm_percent;
    }

    if (effective_decic >= profile->full_decic)
    {
        return 100U;
    }

    /*
     * 启动温度到全速温度之间线性插值，分子使用 32 位等效温度计算。
     * 结果表示 PWM 百分比而非实测转速，阈值关系由配置检查保证。
     * EN: Linearly interpolate between minimum duty and full output with 32-bit
     *     effective-temperature arithmetic. Return configured PWM percentage, not measured RPM;
     *     configuration checks enforce valid thresholds.
     */
    return (uint8_t)(profile->min_pwm_percent + ((effective_decic - profile->start_decic) *
                                                    (100U - profile->min_pwm_percent)) /
                                                    (profile->full_decic - profile->start_decic));
}

/**
 * @brief 复用控制公式查询无补偿曲线，供 UI 展示而不改变输出。
 * EN: Query the uncompensated control curve for UI without changing output.
 */
status_t app_control_get_fan_base_pwm(app_fan_curve_t curve,
    uint16_t temperature_decic,
    drv_fan_state_t previous_output,
    uint8_t *pwm_percent)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((pwm_percent == 0) || (temperature_decic > 1000U) ||
        ((curve != APP_FAN_CURVE_QUIET) && (curve != APP_FAN_CURVE_AGGRESSIVE)) ||
        ((previous_output != FAN_OFF) && (previous_output != FAN_PWM) &&
            (previous_output != FAN_MAX)))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 复用真实控制算法，补偿传0。
     * 页面不另外维护阈值、回差和调速公式。
     * EN: Reuse the actual control algorithm with zero compensation, so pages do not duplicate
     *     thresholds, hysteresis or formulas.
     */
    *pwm_percent = app_control_fan_calculate_pwm(&s_fan_profiles[curve],
        temperature_decic,
        0U,
        previous_output);

    return STATUS_OK;
}

/**
 * @brief 执行输出需求，保留OFF/MAX模式下原有的CCR含义。
 * EN: Apply requested output while preserving existing OFF/MAX CCR semantics.
 */
static status_t app_control_apply_fan_pwm(uint8_t pwm_percent)
{
    status_t status = STATUS_OK;

    if (pwm_percent == 0U)
    {
        drv_fan_set_mode(FAN_OFF);
    }
    else if (pwm_percent == 100U)
    {
        drv_fan_set_mode(FAN_MAX);
    }
    else if ((s_control_state.fan_output_state != FAN_PWM) ||
             (s_control_state.fan_pwm_percent != pwm_percent))
    {
        /*
         * 现有Driver仅在PWM模式返回成功，
         * 因此先选模式，再设置占空比。
         * EN: The Driver speed setter accepts PWM mode only; select PWM before programming its
         *     duty.
         */
        drv_fan_set_mode(FAN_PWM);
        status = drv_fan_set_speed(pwm_percent);
    }

    app_control_sync_fan_state();

    return status;
}

/**
 * @brief 按调度周期推进 AUTO 调速或常关超温保护，温度无效则保持输出。
 * EN: Advance AUTO control or OFF protection on schedule, retaining output for invalid
 *     temperature.
 */
status_t app_control_step(uint32_t now_ms, const app_control_fan_input_t *input)
{
    const app_sensor_ntc_t *ntc;
    const app_fan_profile_t *profile;
    uint16_t compensation_decic;
    uint8_t pwm_percent;
    status_t status;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (input == NULL)
    {
        return STATUS_INVALID_PARAM;
    }

    if (s_control_initialized == APP_DISABLED)
    {
        return STATUS_NO_DATA;
    }

    /*
     * 常开由模式设置接口立即执行，不依赖温度。
     * EN: ALWAYS_ON is applied immediately by the mode setter and does not depend on
     *     temperature.
     */
    if (s_control_state.fan_mode == APP_FAN_MODE_ALWAYS_ON)
    {
        return STATUS_NO_DATA;
    }

    if ((s_control_state.fan_mode != APP_FAN_MODE_AUTO) &&
        (s_control_state.fan_mode != APP_FAN_MODE_ALWAYS_OFF))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 模式/曲线变更可强制及时重算，平时按检查周期限频。
     * 未到期返回 NO_DATA 是无新控制工作的正常状态，不表示硬件故障。
     * EN: Mode/profile changes request prompt reevaluation; ordinary work is rate-limited.
     *     NO_DATA while not due is normal and does not indicate hardware failure.
     */
    if ((s_fan_recheck == APP_DISABLED) &&
        ((uint32_t)(now_ms - s_fan_last_check_ms) < APP_FAN_CONTROL_PERIOD_MS))
    {
        return STATUS_NO_DATA;
    }

    s_fan_last_check_ms = now_ms;
    s_fan_recheck = APP_DISABLED;

    if (input->sensor == NULL)
    {
        return STATUS_NO_DATA;
    }

    /*
     * 温控只使用完整成功且未过期的温度；失败、无值或超量程都不生成新输出。
     * 保留当前模式、输出和保护回差记忆，避免把历史温度或 0 当成故障替代值。
     * EN: Control needs a complete successful fresh temperature. Failure, no value or
     *     out-of-range data produces no new output, retaining current output and hysteresis
     *     rather than substituting zero/history.
     */
    ntc = &input->sensor->ntc;

    /*
     * 温度不可用时保持实际输出和保护记忆。
     * 合法的0°C不作为无效值。
     * EN: Unavailable temperature retains actual output and protection memory. A valid zero
     *     Celsius value is not an error sentinel.
     */
    if ((ntc->valid != APP_ENABLED) || (ntc->has_value != APP_ENABLED) ||
        (ntc->last_status != STATUS_OK) || (ntc->temperature_decic > 1000U) ||
        ((uint32_t)(now_ms - ntc->last_success_ms) >= APP_SENSOR_NTC_STALE_MS))
    {
        return STATUS_NO_DATA;
    }

    /*
     * 使用真实温度维护回差，不加入端口补偿。
     * AUTO也更新记忆，但不使用它覆盖AUTO输出。
     * EN: Maintain hysteresis from actual temperature, without port compensation. AUTO updates
     *     the memory but does not use it to override automatic output.
     */
    if (ntc->temperature_decic >= APP_FAN_OFF_PROTECT_TRIGGER_DECIC)
    {
        s_fan_off_protect_active = APP_ENABLED;
    }
    else if (ntc->temperature_decic <= APP_FAN_OFF_PROTECT_RELEASE_DECIC)
    {
        s_fan_off_protect_active = APP_DISABLED;
    }

    /*
     * 用户模式仍为常关。
     * 保护生效时使用MAX，否则执行OFF。
     * EN: The selected user mode remains ALWAYS_OFF. Its active protection forces MAX; otherwise
     *     apply OFF.
     */
    if (s_control_state.fan_mode == APP_FAN_MODE_ALWAYS_OFF)
    {
        pwm_percent = (s_fan_off_protect_active == APP_ENABLED) ? 100U : 0U;

        status = app_control_apply_fan_pwm(pwm_percent);
#if DEBUG_ENABLE && DEBUG_LOG_ENABLE && (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_WARNING)
        {
            static uint8_t reported_protect = 0xFFU;
            if ((status == STATUS_OK) && (reported_protect != s_fan_off_protect_active))
            {
                if (s_fan_off_protect_active == APP_ENABLED)
                {
                    DEBUG_LOG_W(APP_CONTROL,
                        "fan off_protect=ON temp_dC=%u duty_pct=100",
                        (unsigned int)ntc->temperature_decic);
                }
                else
                {
                    DEBUG_LOG_I(APP_CONTROL,
                        "fan off_protect=OFF temp_dC=%u duty_pct=0",
                        (unsigned int)ntc->temperature_decic);
                }
                reported_protect = s_fan_off_protect_active;
            }
        }
#endif
        return status;
    }

    /*
     * AUTO汇总数量/指定口/UFP功率补偿后，用同一等效温度执行启停和调速。
     * 真实NTC及各补偿项有效性分开处理，绝不把负载补偿当作测温成功。
     * EN: Sum count/per-port/UFP-power additions, then use one effective temperature for AUTO
     *     hysteresis and duty. Keep NTC validity independent; compensation never validates it.
     */
    status =
        app_control_get_fan_compensation(s_control_state.fan_curve, input, &compensation_decic);

    if (status != STATUS_OK)
    {
        return status;
    }

    app_control_sync_fan_state();

    profile = &s_fan_profiles[s_control_state.fan_curve];

    pwm_percent = app_control_fan_calculate_pwm(profile,
        ntc->temperature_decic,
        compensation_decic,
        s_control_state.fan_output_state);

    return app_control_apply_fan_pwm(pwm_percent);
}

/**
 * @brief 设置正常亮度，并在预暗阶段同步换算实际输出。
 * EN: Set normal brightness and derive the actual output when already dimmed.
 */
status_t app_control_set_brightness(uint8_t brightness_percent)
{
    uint8_t target_percent;
    status_t status;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (s_control_initialized == APP_DISABLED)
    {
        return STATUS_NO_DATA;
    }

    if (brightness_percent > 100U)
    {
        return STATUS_INVALID_PARAM;
    }

    app_control_sync_lcd_state();

    if (((s_control_state.screen_phase != APP_SCREEN_PHASE_NORMAL) &&
            (s_control_state.screen_phase != APP_SCREEN_PHASE_DIM)) ||
        (s_control_state.backlight_state != LCD_BACKLIGHT_PWM) ||
        (s_control_state.lcd_panel_state != LCD_PANEL_ACTIVE))
    {
        return STATUS_BUSY;
    }

    /*
     * 用户选择与实际预暗输出分开：DIM 时先计算缩放值，正常时直接使用设定。
     * 只有实际设置成功才更新用户设定，失败则保留原正常亮度。
     * EN: Separate user choice from dimmed output: derive a fraction in DIM and use the
     *     requested value in NORMAL. Commit the normal setting only after actual application
     *     succeeds.
     */
    target_percent = (s_control_state.screen_phase == APP_SCREEN_PHASE_DIM)
                         ? app_control_screen_dim(brightness_percent)
                         : brightness_percent;

    status = app_control_screen_apply(target_percent);

    if (status == STATUS_OK)
    {
        s_control_state.brightness_percent = brightness_percent;
    }

    return status;
}

/**
 * @brief 仅切换背光通道，保持面板状态和正常亮度选择独立。
 * EN: Switch only the backlight channel, independently of panel state and normal brightness.
 */
status_t app_control_set_backlight(drv_lcd_backlight_state_t mode)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (!s_control_initialized)
    {
        return STATUS_NO_DATA;
    }

    if (mode != LCD_BACKLIGHT_OFF && mode != LCD_BACKLIGHT_PWM)
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 只切换背光通道，保留亮度配置。
     * 开背光不等于开启面板显示或退出面板休眠。
     * EN: Switch only the backlight channel and preserve CCR. Enabling backlight does not enable
     *     panel display or exit panel sleep.
     */
    drv_lcd_backlight_set_mode(mode);

    app_control_sync_lcd_state();

    return STATUS_OK;
}

/**
 * @brief 保存风扇策略，常开立即全速，其他模式请求下一次安全重算。
 * EN: Store fan policy; ALWAYS_ON applies MAX immediately, other modes request safe
 *     reevaluation.
 */
status_t app_control_set_fan_mode(app_fan_mode_t mode)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (s_control_initialized == APP_DISABLED)
    {
        return STATUS_NO_DATA;
    }

    switch (mode)
    {
    case APP_FAN_MODE_AUTO:
    case APP_FAN_MODE_ALWAYS_OFF:

        /*
             * 先保存策略，保留当前输出。
             * AUTO由下一次step重新计算；
             * OFF由下一次step先判断超温保护，
             * 避免高温时先关闭、随后再开启。
             * EN: Store AUTO/ALWAYS_OFF policy first while retaining output. The next step
             *     evaluates the curve or OFF protection before applying output, avoiding a brief
             *     stop at high temperature.
             */
        break;

    case APP_FAN_MODE_ALWAYS_ON:

        /*
             * 常开是明确的全速请求，立即执行。
             * EN: ALWAYS_ON explicitly requests full output and applies it immediately.
             */
        drv_fan_set_mode(FAN_MAX);
        break;

    default:
        return STATUS_INVALID_PARAM;
    }

    s_control_state.fan_mode = mode;
    s_fan_recheck = APP_ENABLED;

    /*
     * 模式切换不直接清除超温回差记忆。
     * EN: Changing modes does not directly clear overtemperature hysteresis memory.
     */
    app_control_sync_fan_state();

    return STATUS_OK;
}

/**
 * @brief 保存自动曲线选择并请求及时检查，不直接改变手动输出。
 * EN: Store the automatic profile and request reevaluation without changing manual output.
 */
status_t app_control_set_fan_curve(app_fan_curve_t curve)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (!s_control_initialized)
    {
        return STATUS_NO_DATA;
    }

    if (curve != APP_FAN_CURVE_QUIET && curve != APP_FAN_CURVE_AGGRESSIVE)
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 保存选择，手动输出不因曲线切换而改变。
     * EN: Store the profile choice without changing manual output just because the curve was
     *     selected.
     */
    s_control_state.fan_curve = curve;
    s_fan_recheck = APP_ENABLED;

    return STATUS_OK;
}

/**
 * @brief 复制统一控制状态，对外不暴露可修改的内部地址。
 * EN: Copy unified control state without exposing mutable internal storage.
 */
status_t app_control_get_state(app_control_state_t *state)
{
    app_control_state_t snapshot;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (state == NULL)
    {
        return STATUS_INVALID_PARAM;
    }

    if (!s_control_initialized)
    {
        return STATUS_NO_DATA;
    }

    /*
     * 主循环中按值复制控制模型；调用方修改副本不会改变内部状态。
     * 读取操作不触发 Driver 初始化、输出更新或额外硬件事务。
     * EN: Copy the control model by value in the main loop. Caller edits cannot change internal
     *     state, and reading does not initialize Drivers or update outputs.
     */
    *state = s_control_state;

    return STATUS_OK;
}