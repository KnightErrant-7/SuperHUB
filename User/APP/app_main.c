/**
 * @file app_main.c
 * 裸机主循环协调与业务事件路由，诊断副本不参与控制。
 * EN: Bare-metal main-loop coordination and business routing; diagnostic copies never drive
 *     control.
 */

#include "app_main.h"
#include "debug_config.h"
#include "ui_config.h"
#include "bsp_iic.h"

/*
 * 这些状态只由主循环访问，不需要 volatile。
 * EN: Main-loop-only state does not require volatile.
 */
static uint8_t s_app_started = APP_DISABLED;
static status_t s_driver_init_status = STATUS_NO_DATA;
static uint32_t s_last_heartbeat_ms = 0U;
static uint16_t s_last_key_overflow_count = 0U;
static app_input_touch_status_t s_last_touch_status = { 0 };
static uint32_t s_ntc_log_ms = 0U;

#if APP_I2C_RECOVERY_ENABLE
/*
 * APP只管理调度，BSP维护实际通讯失败统计。
 * last_ms是上次恢复结束tick；attempts累计恢复尝试、饱和65535，对应日志#号。
 * wait只限制下一次恢复，不暂停输入/采集；真实通讯成功也不提前取消这个冷却。
 * EN: APP owns scheduling only. last_ms timestamps completion; attempts saturates at 65535
 *     and supplies log #. wait throttles recovery, not normal tasks, even after a successful I/O.
 */
static uint32_t s_i2c_recovery_last_ms;
static uint16_t s_i2c_recovery_attempts;
static uint8_t s_i2c_recovery_wait = APP_DISABLED;

/**
 * @brief 输入/采集同步事务返回后，根据共享失败数和总线现状最多恢复一次。
 * APP轮询此函数不增加失败数，不复用触摸或INA业务计数；同轮多次尝试可能使fail略超门限。
 * 机制动作短且有界、同步执行；冷却阶段直接返回，其他任务继续。
 * @pre 仅主循环，BSP已初始化，无正在执行的I2C调用。
 * EN: At a main-loop transaction boundary perform at most one recovery using BSP diagnostics.
 *     Polls add no failures and device counters remain independent. Multiple I/Os per loop can
 *     exceed the threshold before this boundary. The action is bounded/synchronous; cooldown returns.
 */
static void app_main_i2c_recovery_step(uint32_t now_ms)
{
    bsp_i2c_health_t before;
    bsp_i2c_health_t after;
    status_t result;

    /*
     * 从上次动作结束计时，成功/失败都限速；未到期只跳过恢复，输入/采集照常推进。
     * 无符号差支持tick回绕，合法区间由配置头校验；不Delay_ms，也不循环等待恢复成功。
     * EN: Throttle both outcomes from completion, skipping only recovery until a wrap-safe deadline.
     *     Normal tasks continue; no blocking delay or retry-until-success loop.
     */
    if (s_i2c_recovery_wait == APP_ENABLED)
    {
        if ((uint32_t)(now_ms - s_i2c_recovery_last_ms) < APP_I2C_RECOVERY_RETRY_MS)
        {
            return;
        }
        s_i2c_recovery_wait = APP_DISABLED;
    }
    /*
     * 诊断取得成功、共享失败达门限、总线仍异常，三个条件都满足才继续。
     * GetHealth的OK只是复制成功；两线高且BUSY/STOP已清时，普通NACK不触发恢复。
     * EN: Require retrieved diagnostics, enough shared failures and abnormal lines/peripheral.
     *     Getter OK is not bus health; leave an idle high/high bus with clear BUSY/STOP alone.
     */
    if ((bsp_HARD_I2C_GetHealth(&before) != STATUS_OK) ||
        (before.consecutive_failures < APP_I2C_RECOVERY_FAIL_LIMIT) ||
        ((before.busy == 0U) && (before.scl_high != 0U) && (before.sda_high != 0U)))
    {
        return;
    }

    /*
     * 每次真正调用Recover才增加#号，失败的恢复也计入；#不是通讯fail计数。
     * 动作结束后读新tick作为冷却起点，避免恢复耗时占掉重试间隔；不清原始通讯历史。
     * EN: Increment # for actual Recover calls, including failures; it is not the I/O streak. Start
     *     cooldown at a fresh completion tick without clearing the original communication history.
     */
    if (s_i2c_recovery_attempts < 0xFFFFU)
    {
        ++s_i2c_recovery_attempts;
    }
    result = bsp_HARD_I2C_Recover();
    s_i2c_recovery_last_ms = bsp_systick_getTick();
    s_i2c_recovery_wait = APP_ENABLED;
    /*
     * fail为动作前连续失败；scl/sda是前/后电平；pulses只计清除阶段。
     * released_sda为禁用MCU并开漏释放后采样，不能单凭此字段认定是哪颗器件持低。
     * EN: Log the pre-action streak, before/after pins, clear pulses and SDA after MCU release.
     *     These observations do not identify the responsible device on their own.
     */
    if (bsp_HARD_I2C_GetHealth(&after) == STATUS_OK)
    {
        DEBUG_LOG_W(APP_MAIN,
            "i2c recover #%u result=%s fail=%u scl=%u/%u sda=%u/%u pulses=%u released_sda=%u",
            (unsigned int)s_i2c_recovery_attempts, status_to_string(result),
            (unsigned int)before.consecutive_failures,
            (unsigned int)before.scl_high, (unsigned int)after.scl_high,
            (unsigned int)before.sda_high, (unsigned int)after.sda_high,
            (unsigned int)after.recovery_pulses, (unsigned int)after.released_sda_high);
    }
    if (result == STATUS_OK)
    {
        /*
         * 只请求新一轮INA采集，不在这里立即读总线，也不把历史值改为有效。
         * 进行中的轮次仍可能发布恢复前错误；后续真实成功才清除各自故障计数。
         * EN: Request a new INA round without immediate I/O or validating cached values. The current
         *     round may still publish earlier errors; real success clears each failure history.
         */
        REPORT_IF_ERROR(app_sensor_request_refresh());
    }
}
#endif

#if APP_SENSOR_DEBUG_ENABLE && DEBUG_ENABLE && DEBUG_LOG_ENABLE

static uint32_t s_sensor_log_ms = 0U;

/*
 * COUNT表示无待打印端口；0～COUNT-1表示冻结快照中的下一路。
 * EN: COUNT is the idle sentinel; 0..COUNT-1 identifies the next port in the frozen log
 *     snapshot.
 */
static uint8_t s_sensor_log_port = APP_PORT_COUNT;

/**
 * @brief 按整组周期冻结五路诊断快照，逐循环输出，再处理到期 NTC 日志。
 * EN: Freeze five-port diagnostics per group, emit one line per loop, then report due NTC data.
 */
static void app_main_log_sensor(uint32_t now_ms)
{
#if (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_DEBUG) && DEBUG_LOG_APP_SENSOR_ENABLE

    /*
     * 组内保持不变；仅空闲时允许取新快照，不参与业务控制。
     * EN: Keep the diagnostic snapshot frozen across the group and refresh it only while idle;
     *     it is never a control input.
     */
    static app_sensor_snapshot_t snapshot;
    const app_sensor_port_t *port;
    const app_sensor_ntc_t *ntc;

    /*
     * 2000ms是整组启动间隔，不是每个端口的行间隔。
     * EN: The default 2000 ms interval starts a whole five-port group, not each individual line.
     */
    /*
     * 只有上一组已经打印完且达到整组周期，才冻结一份新的采集快照。
     * 组内五行使用同一序号与参考时刻；每路测量本身仍是各自的采样时刻。
     * EN: Capture a new diagnostic snapshot only after the previous group and period finish.
     *     Five rows share publication/reference time, while their actual measurement timestamps
     *     remain distinct.
     */
    if ((s_sensor_log_port >= APP_PORT_COUNT) &&
        ((uint32_t)(now_ms - s_sensor_log_ms) >= APP_SENSOR_DEBUG_PORT_PERIOD_MS))
    {
        if (app_sensor_get_snapshot(now_ms, &snapshot) != STATUS_OK)
        {
            return;
        }

        s_sensor_log_ms = now_ms;
        s_sensor_log_port = 0U;
    }

    /*
     * 每轮最多一行，行间交回主循环，五路完成前不覆盖快照。
     * EN: Print at most one port line per call and return to the main loop between lines. Do not
     *     replace the snapshot before the group ends.
     */
    if (s_sensor_log_port < APP_PORT_COUNT)
    {
        port = &snapshot.ports[s_sensor_log_port];

        if (port->has_value != APP_ENABLED)
        {
            DEBUG_LOG_D(APP_SENSOR,
                "port=%u seq=%lu snapshot_ms=%lu value=EMPTY valid=%u has=%u "
                "status=%s usage=%u age_ms=NA",
                (unsigned int)s_sensor_log_port,
                (unsigned long)snapshot.sequence,
                (unsigned long)s_sensor_log_ms,
                (unsigned int)port->valid,
                (unsigned int)port->has_value,
                status_to_string(port->last_status),
                (unsigned int)port->usage);
        }
        else
        {
            DEBUG_LOG_D(APP_SENSOR,
                "port=%u seq=%lu snapshot_ms=%lu value=%s mv=%d ma=%d mw=%ld "
                "valid=%u has=%u status=%s usage=%u act=%lu "
                "sample_ms=%lu age_ms=%lu",
                (unsigned int)s_sensor_log_port,
                (unsigned long)snapshot.sequence,
                (unsigned long)s_sensor_log_ms,
                (port->valid == APP_ENABLED) ? "CURRENT" : "CACHED",
                (int)port->voltage_mv,
                (int)port->current_ma,
                (long)port->power_mw,
                (unsigned int)port->valid,
                (unsigned int)port->has_value,
                status_to_string(port->last_status),
                (unsigned int)port->usage,
                (unsigned long)port->activation_sequence,
                (unsigned long)port->last_success_ms,
                (unsigned long)((uint32_t)(s_sensor_log_ms - port->last_success_ms)));
        }

        ++s_sensor_log_port;
        return;
    }

    /*
     * NTC仍按原周期打印；整组端口完成后再补报到期温度。
     * EN: Retain the NTC logging period; print due temperature data after the five-port group
     *     finishes.
     */
    if ((uint32_t)(now_ms - s_ntc_log_ms) < APP_SENSOR_DEBUG_NTC_PERIOD_MS)
    {
        return;
    }

    if (app_sensor_get_snapshot(now_ms, &snapshot) != STATUS_OK)
    {
        return;
    }

    s_ntc_log_ms = now_ms;
    ntc = &snapshot.ntc;

    if (ntc->has_value != APP_ENABLED)
    {
        DEBUG_LOG_D(APP_SENSOR,
            "ntc seq=%lu value=EMPTY valid=%u has=%u "
            "status=%s age_ms=NA",
            (unsigned long)ntc->sequence,
            (unsigned int)ntc->valid,
            (unsigned int)ntc->has_value,
            status_to_string(ntc->last_status));
    }
    else
    {
        DEBUG_LOG_D(APP_SENSOR,
            "ntc seq=%lu value=%s adc=%u ohm=%u "
            "temp_dC=%u valid=%u has=%u status=%s "
            "sample_ms=%lu age_ms=%lu",
            (unsigned long)ntc->sequence,
            (ntc->valid == APP_ENABLED) ? "CURRENT" : "CACHED",
            (unsigned int)ntc->adc_average,
            (unsigned int)ntc->resistance_ohm,
            (unsigned int)ntc->temperature_decic,
            (unsigned int)ntc->valid,
            (unsigned int)ntc->has_value,
            status_to_string(ntc->last_status),
            (unsigned long)ntc->last_success_ms,
            (unsigned long)((uint32_t)(now_ms - ntc->last_success_ms)));
    }

#else

    (void)now_ms;

#endif
}

#endif

/**
 * @brief 从控制副本发现状态变化，按日志策略合并亮度及输出细节。
 * EN: Observe control-state changes and coalesce brightness/output details under logging policy.
 *
 * @note 日志副本只用于发现变化，不作为任何控制决策的输入。
 * EN: This diagnostic copy detects changes only; no control decision reads it.
 */
static void app_main_log_control(uint32_t now_ms, const app_control_state_t *state)
{
#if DEBUG_ENABLE && DEBUG_LOG_ENABLE && (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_INFO) && \
    DEBUG_LOG_APP_CONTROL_ENABLE
    static app_control_state_t previous;
    static uint8_t ready = APP_DISABLED;
    static uint8_t logged_brightness;
    static uint32_t brightness_log_ms;
    static uint32_t detail_log_ms;
    static const char *const phases[] = { "NORMAL",
        "DIM",
        "OFF",
        "WAKING",
        "ENTER_SLEEP",
        "SLEEP" };
    static const char *const panels[] = { "DISPLAY_OFF", "ACTIVE", "SLEEP", "UNKNOWN" };
    uint8_t duty = (state->fan_output_state == FAN_OFF)   ? 0U
                   : (state->fan_output_state == FAN_MAX) ? 100U
                                                          : state->fan_pwm_percent;
    const char *mode = (state->fan_mode == APP_FAN_MODE_AUTO)        ? "AUTO"
                       : (state->fan_mode == APP_FAN_MODE_ALWAYS_ON) ? "MAX"
                                                                     : "OFF";
    const char *curve = (state->fan_curve == APP_FAN_CURVE_QUIET) ? "QUIET" : "BOOST";
    const char *output = (state->fan_output_state == FAN_OFF)   ? "OFF"
                         : (state->fan_output_state == FAN_MAX) ? "MAX"
                                                                : "PWM";

    if ((ready == APP_DISABLED) || (state->sd_state != previous.sd_state) ||
        (state->audio_state != previous.audio_state))
    {
        DEBUG_LOG_I(APP_CONTROL,
            "switch sd=%s audio=%s",
            (state->sd_state == APP_SWITCH_ON) ? "ON" : "OFF",
            (state->audio_state == APP_SWITCH_ON) ? "ON" : "OFF");
    }

    if ((ready == APP_DISABLED) || (state->fan_mode != previous.fan_mode) ||
        (state->fan_curve != previous.fan_curve) ||
        (state->fan_output_state != previous.fan_output_state))
    {
        DEBUG_LOG_I(APP_CONTROL,
            "fan mode=%s curve=%s output=%s duty_pct=%u",
            mode,
            curve,
            output,
            (unsigned int)duty);
    }

    if ((ready == APP_DISABLED) || (state->screen_mode != previous.screen_mode) ||
        (state->screen_phase != previous.screen_phase) ||
        (state->screen_alarm_hold != previous.screen_alarm_hold) ||
        (state->backlight_state != previous.backlight_state) ||
        (state->lcd_panel_state != previous.lcd_panel_state))
    {
        DEBUG_LOG_I(APP_CONTROL,
            "screen mode=%s phase=%s set_pct=%u light_pct=%u panel=%s alarm_hold=%u",
            (state->screen_mode == APP_SCREEN_MODE_AUTO) ? "AUTO" : "ALWAYS_ON",
            ((uint32_t)state->screen_phase < sizeof(phases) / sizeof(phases[0]))
                ? phases[state->screen_phase]
                : "UNKNOWN",
            (unsigned int)state->brightness_percent,
            (state->backlight_state == LCD_BACKLIGHT_OFF) ? 0U
                                                          : (unsigned int)state->backlight_percent,
            ((uint32_t)state->lcd_panel_state < sizeof(panels) / sizeof(panels[0]))
                ? panels[state->lcd_panel_state]
                : "UNKNOWN",
            (unsigned int)state->screen_alarm_hold);
    }

    if (ready == APP_DISABLED)
    {
        logged_brightness = state->brightness_percent;
        brightness_log_ms = now_ms;
        detail_log_ms = now_ms;
    }
    else if ((state->brightness_percent != logged_brightness) &&
             ((uint32_t)(now_ms - brightness_log_ms) >= DEBUG_LOG_STATUS_PERIOD_MS))
    {
        /*
         * 合并滑条连续变化；停下后最终设定也会补报。
         * EN: Coalesce continuous slider changes and report the final setting once the logging
         *     interval permits.
         */
        DEBUG_LOG_I(APP_CONTROL, "brightness set_pct=%u", (unsigned int)state->brightness_percent);
        logged_brightness = state->brightness_percent;
        brightness_log_ms = now_ms;
    }

    if ((uint32_t)(now_ms - detail_log_ms) >= DEBUG_LOG_STATUS_PERIOD_MS)
    {
        detail_log_ms = now_ms;
        DEBUG_LOG_D(APP_CONTROL,
            "fan mode=%s curve=%s output=%s duty_pct=%u",
            mode,
            curve,
            output,
            (unsigned int)duty);
    }

    previous = *state;
    ready = APP_ENABLED;
#else
    (void)now_ms;
    (void)state;
#endif
}

/**
 * @brief 记录触摸采集故障、恢复和队列诊断，不参与输入控制。
 * EN: Log touch acquisition faults, recovery and queue diagnostics without controlling input.
 */
static void app_main_log_touch_status(const app_input_touch_status_t *current)
{
#if DEBUG_ENABLE && DEBUG_LOG_ENABLE && (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_WARNING)
    static uint32_t last_fault_ms;
    uint32_t now_ms = bsp_systick_getTick();

    /*
     * 首次故障和恢复立即记录，持续故障按日志周期限频。
     * 诊断变化只影响串口输出，不改变触摸重试、事件排队或屏幕报警策略。
     * EN: Report first failure/recovery immediately and throttle persistent faults. Diagnostics
     *     do not change touch retries, queues or screen alarm policy.
     */
    if (current->consecutive_failures != 0U)
    {
        if ((s_last_touch_status.consecutive_failures == 0U) ||
            ((uint32_t)(now_ms - last_fault_ms) >= DEBUG_LOG_REPEAT_PERIOD_MS))
        {
            last_fault_ms = now_ms;
            DEBUG_LOG_W(APP_INPUT,
                "touch state=FAULT status=%s fail=%u",
                status_to_string(current->last_status),
                (unsigned int)current->consecutive_failures);
        }
    }
    else if ((current->last_status == STATUS_OK) && (s_last_touch_status.last_status != STATUS_OK))
    {
        DEBUG_LOG_I(APP_INPUT,
            "touch state=%s",
            (s_last_touch_status.consecutive_failures != 0U) ? "RECOVERED" : "READY");
    }

    if ((current->merged_irq_count != s_last_touch_status.merged_irq_count) ||
        (current->interrupted_read_count != s_last_touch_status.interrupted_read_count) ||
        (current->unread_irq_count != s_last_touch_status.unread_irq_count) ||
        (current->queue_wait_count != s_last_touch_status.queue_wait_count))
    {
        DEBUG_LOG_D(APP_INPUT,
            "touch merge=%u read_drop=%u unread=%u queue_wait=%u",
            (unsigned int)current->merged_irq_count,
            (unsigned int)current->interrupted_read_count,
            (unsigned int)current->unread_irq_count,
            (unsigned int)current->queue_wait_count);
    }
#else
    (void)current;
#endif
    s_last_touch_status = *current;
}

/**
 * @brief 记录外部硬件初始化结果并启动 APP 主循环软件状态。
 * EN: Retain external hardware startup status and enable APP main-loop software state.
 */
status_t app_main_init(status_t init_status)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (s_app_started != APP_DISABLED)
    {
        return STATUS_BUSY;
    }

    s_driver_init_status = init_status;

#if APP_I2C_RECOVERY_ENABLE
    /* 只初始化APP策略，保留BSP启动通讯历史。 / Initialize policy, not BSP I/O history. */
    s_i2c_recovery_wait = APP_DISABLED;
    s_i2c_recovery_attempts = 0U;
    s_i2c_recovery_last_ms = 0U;
#endif

    /*
     * 初始化等待结束后，再开始心跳计时。
     * EN: Start heartbeat timing after initialization waits have ended.
     */
    s_last_heartbeat_ms = bsp_systick_getTick();

#if APP_SENSOR_DEBUG_ENABLE && DEBUG_ENABLE && DEBUG_LOG_ENABLE
    s_sensor_log_ms = s_last_heartbeat_ms;
    s_ntc_log_ms = s_last_heartbeat_ms;
    s_sensor_log_port = APP_PORT_COUNT;
#endif

    /*
     * 表示初始化尝试结束、框架可以推进，
     * 不代表全部器件初始化成功。
     * EN: This flag means initialization attempts ended and the framework may advance; it does
     *     not prove every device initialized successfully.
     */
    s_app_started = APP_ENABLED;

    return STATUS_OK;
}

/**
 * @brief 返回启动时保存的驱动初始化结果；不重新初始化，也不查询实时健康状态。
 * EN: Return the stored initial hardware result without reinitialization or a live hardware
 *     health query.
 */
status_t app_main_get_init_status(void)
{
    return s_driver_init_status;
}

/**
 * @brief 处理触摸活动与仅唤醒消费规则，再把可用事件交给 UI。
 * EN: Apply touch activity/wake-only suppression before routing eligible events to UI.
 */
static status_t app_main_handle_touch(const app_input_event_t *event)
{
    static uint8_t drop_active = APP_DISABLED;
    static uint32_t drop_sequence = 0U;

    const app_touch_event_t *touch;
    app_control_state_t state;
    uint32_t now_ms;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((event == NULL) || (event->type != APP_INPUT_EVENT_TOUCH_SAMPLE))
    {
        return STATUS_INVALID_PARAM;
    }

    touch = &event->data.touch;

    if ((uint32_t)touch->phase > (uint32_t)APP_TOUCH_PHASE_END)
    {
        return STATUS_INVALID_PARAM;
    }

    if (touch->phase == APP_TOUCH_PHASE_UPDATE)
    {
        DEBUG_LOG_D(APP_INPUT,
            "touch seq=%lu phase=UPDATE x=%u y=%u fingers=%u sample_ms=%lu",
            (unsigned long)touch->sequence,
            (unsigned int)touch->raw.x,
            (unsigned int)touch->raw.y,
            (unsigned int)touch->raw.finger_count,
            (unsigned long)touch->sample_tick_ms);
    }
    else
    {
        DEBUG_LOG_I(APP_INPUT,
            "touch seq=%lu phase=%s gesture=%u x=%u y=%u fingers=%u end=%s event_ms=%lu",
            (unsigned long)touch->sequence,
            (touch->phase == APP_TOUCH_PHASE_ONCE)    ? "ONCE"
            : (touch->phase == APP_TOUCH_PHASE_BEGIN) ? "BEGIN"
                                                      : "END",
            (unsigned int)touch->gesture,
            (unsigned int)touch->raw.x,
            (unsigned int)touch->raw.y,
            (unsigned int)touch->raw.finger_count,
            (touch->end_reason == APP_TOUCH_END_NONE)       ? "NONE"
            : (touch->end_reason == APP_TOUCH_END_RELEASE)  ? "RELEASE"
            : (touch->end_reason == APP_TOUCH_END_LIMIT)    ? "LIMIT"
            : (touch->end_reason == APP_TOUCH_END_IO_ERROR) ? "IO_ERROR"
            : (touch->end_reason == APP_TOUCH_END_REPLACED) ? "REPLACED"
                                                            : "UNKNOWN",
            (unsigned long)event->tick_ms);
    }

    now_ms = bsp_systick_getTick();

    /*
     * 按原始成功样本时间过滤过期事件，避免排队很久的触摸重新激活屏幕或控件。
     * 事件生成时间仅用于诊断，不用来伪装较旧坐标为新样本。
     * EN: Reject stale original samples so delayed events cannot reactivate controls. Event
     *     creation time is diagnostic and must not make old coordinates look fresh.
     */
    if ((uint32_t)(now_ms - touch->sample_tick_ms) > UI_TOUCH_EVENT_MAX_AGE_MS)
    {
        DEBUG_LOG_D(APP_INPUT,
            "touch seq=%lu ignored=STALE age_ms=%lu",
            (unsigned long)touch->sequence,
            (unsigned long)(uint32_t)(now_ms - touch->sample_tick_ms));
        return STATUS_OK;
    }

    RETURN_IF_ERROR(app_control_get_state(&state));

    /*
     * 只有NORMAL/DIM接受页面操作。
     * 其余阶段的新触摸只请求唤醒，并消费整组。
     * EN: Only NORMAL/DIM accept page actions. New touches in other phases request wake and
     *     consume the whole sequence.
     */
    if ((state.screen_phase != APP_SCREEN_PHASE_NORMAL) &&
        (state.screen_phase != APP_SCREEN_PHASE_DIM))
    {
        if ((touch->phase == APP_TOUCH_PHASE_ONCE) || (touch->phase == APP_TOUCH_PHASE_BEGIN))
        {
            drop_active = APP_ENABLED;
            drop_sequence = touch->sequence;

            DEBUG_LOG_I(APP_INPUT,
                "touch seq=%lu action=WAKE_ONLY",
                (unsigned long)touch->sequence);

            RETURN_IF_ERROR(app_control_screen_activity(now_ms));
        }

        return STATUS_OK;
    }

    /*
     * 唤醒操作整组消费，即使后续 UPDATE/END 到来时屏幕已经点亮也不交给 UI。
     * 新的 BEGIN/ONCE 会建立下一次独立操作，避免醒屏手势顺带切页或改亮度。
     * EN: Consume the entire wake-only sequence, including UPDATE/END after the screen lights. A
     *     new BEGIN/ONCE starts the next action, preventing wake gestures from also navigating
     *     or changing brightness.
     */
    if ((drop_active == APP_ENABLED) && (touch->sequence == drop_sequence))
    {
        if (touch->phase == APP_TOUCH_PHASE_END)
        {
            drop_active = APP_DISABLED;
        }

        return STATUS_OK;
    }

    if ((touch->phase == APP_TOUCH_PHASE_ONCE) || (touch->phase == APP_TOUCH_PHASE_BEGIN))
    {
        drop_active = APP_DISABLED;
    }

    if ((touch->phase == APP_TOUCH_PHASE_ONCE) || (touch->phase == APP_TOUCH_PHASE_BEGIN) ||
        (touch->phase == APP_TOUCH_PHASE_UPDATE) ||
        ((touch->phase == APP_TOUCH_PHASE_END) && (touch->end_reason == APP_TOUCH_END_RELEASE)))
    {
        RETURN_IF_ERROR(app_control_screen_activity(now_ms));
    }

    /*
     * 有效活动先通知屏幕计时，再交 UI 决定页面归属和导航。
     * 异常 END 仍可交 UI 释放捕获，但不会当作新的有效操作重启计时。
     * EN: Notify screen activity before UI ownership/navigation. Abnormal END may still release
     *     UI capture but does not restart the activity timer.
     */
    return ui_core_handle_touch(touch);
}

/**
 * @brief 长按业务预留接口。
 * 当前保持为空，不唤醒、不切换，也不补发短按。
 * EN: Reserved long-press business hook. It currently performs no action, wake, toggle or
 *     fallback short press.
 */
static void app_main_handle_key_long(const app_key_event_t *key)
{
    (void)key;
}

/**
 * @brief 短按键 1 切屏幕，键 2 切 SD，键 3 切音频，并按既定规则唤醒。
 * EN: Short key 1 toggles screen, key 2 SD and key 3 audio with the existing wake policy.
 */
static status_t app_main_handle_key_short(const app_key_event_t *key)
{
    status_t wake_status;
    status_t action_status = STATUS_OK;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((key == NULL) || ((uint32_t)key->id >= (uint32_t)APP_KEY_COUNT))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 键1先交由屏幕控制判断操作前的阶段。
     * 正常亮屏和预暗均深睡，其它阶段恢复或继续唤醒。
     * EN: Let key 1 inspect the original screen phase first. NORMAL/DIM request deep sleep;
     *     other phases request or continue waking.
     */
    if (key->id == APP_KEY_1)
    {
        return app_control_screen_toggle(bsp_systick_getTick());
    }

    /*
     * 键 2/3 将唤醒和业务动作分别执行；唤醒失败也继续尝试 SD/音频切换。
     * 业务错误优先返回并补报唤醒错误，业务成功时返回唤醒状态。
     * EN: Run wake and key 2/3 business independently so a wake error does not skip SD/audio
     *     control. Return business errors first and report wake errors; otherwise return wake
     *     status.
     */
    wake_status = app_control_screen_activity(bsp_systick_getTick());

    switch (key->id)
    {
    case APP_KEY_2:
        action_status = app_control_toggle_sd();
        break;

    case APP_KEY_3:
        action_status = app_control_toggle_audio();
        break;

    default:
        return STATUS_INVALID_PARAM;
    }

    if (action_status != STATUS_OK)
    {
        REPORT_IF_ERROR(wake_status);
        return action_status;
    }

    return wake_status;
}

/**
 * @brief 校验并记录按键事件，再分派长按或短按业务。
 * EN: Validate/log key events, then dispatch long-press or short-press business handling.
 */
static status_t app_main_handle_key(const app_input_event_t *event)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((event == NULL) ||
        ((event->type != APP_INPUT_EVENT_KEY_SHORT_PRESS) &&
            (event->type != APP_INPUT_EVENT_KEY_LONG_PRESS)) ||
        ((uint32_t)event->data.key.id >= (uint32_t)APP_KEY_COUNT))
    {
        return STATUS_INVALID_PARAM;
    }

    DEBUG_LOG_I(APP_INPUT,
        "key=%u kind=%s held_ms=%lu event_ms=%lu",
        (unsigned int)event->data.key.id + 1U,
        (event->type == APP_INPUT_EVENT_KEY_LONG_PRESS) ? "LONG" : "SHORT",
        (unsigned long)event->data.key.duration_ms,
        (unsigned long)event->tick_ms);

    if (event->type == APP_INPUT_EVENT_KEY_LONG_PRESS)
    {
        app_main_handle_key_long(&event->data.key);
        return STATUS_OK;
    }

    return app_main_handle_key_short(&event->data.key);
}

/**
 * @brief 推进协作调度：输入、采集、事件、控制、屏幕、UI 和采集档位。
 * EN: Advance cooperative input, acquisition, events, fan/screen control, UI and rate selection.
 */
void app_main_step(void)
{
    uint32_t now;
    app_input_event_t event;
    status_t status;
    status_t fan_status;
    uint16_t overflow_count;
    uint8_t port_id;
    app_input_touch_status_t touch_status;
    app_sensor_snapshot_t sensor_snapshot;
    app_control_fan_input_t fan_input = { 0 };
    app_control_state_t control_state;
    app_sensor_rate_t rate;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (s_app_started == APP_DISABLED)
    {
        return;
    }

    /*
     * 这是裸机协作调度而非任务抢占：每个模块做有限工作后返回。
     * 先推进输入和采集，再消费至多一个应用事件，避免事件处理无限占用本轮。
     * EN: This is cooperative bare-metal scheduling, not task preemption. Each stage does
     *     bounded work; advance input/acquisition before consuming at most one application
     *     event.
     */
    now = bsp_systick_getTick();

    app_input_step(now);
    app_sensor_step(now);

#if APP_I2C_RECOVERY_ENABLE
    /*
     * 输入和INA的同步访问已返回，IRQ只发通知，此处才可改GPIO和重建外设。
     * ADC/SPI DMA仍可独立工作；重新取tick用于判断，避免使用采集前的旧时间。
     * EN: Input/INA bus calls have returned and IRQs only notify, making recovery safe here.
     *     ADC/SPI DMA remains independent; use a fresh tick after acquisition work.
     */
    app_main_i2c_recovery_step(bsp_systick_getTick());
#endif

    status = app_input_get_event(&event);

    if (status == STATUS_OK)
    {
        if ((event.type == APP_INPUT_EVENT_KEY_SHORT_PRESS) ||
            (event.type == APP_INPUT_EVENT_KEY_LONG_PRESS))
        {
            REPORT_IF_ERROR(app_main_handle_key(&event));
        }
        else if (event.type == APP_INPUT_EVENT_TOUCH_SAMPLE)
        {
            REPORT_IF_ERROR(app_main_handle_touch(&event));
        }
    }
    else if (status != STATUS_NO_DATA)
    {
        REPORT_IF_ERROR(status);
    }

#if APP_SENSOR_DEBUG_ENABLE && DEBUG_ENABLE && DEBUG_LOG_ENABLE

    /*
     * 输入出口无待处理事件时才安排周期测量日志，降低连续操作期间的串口占用。
     * 日志周期不改变采样周期，打印副本也不作为风扇或显示的实时数据源。
     * EN: Schedule periodic measurement logs only when no input event is delivered, reducing
     *     serial work during interaction. Logging cadence does not change acquisition or supply
     *     control data.
     */
    if (status == STATUS_NO_DATA)
    {
        app_main_log_sensor(bsp_systick_getTick());
    }
#endif

    overflow_count = app_input_get_key_overflow_count();

    if (overflow_count != s_last_key_overflow_count)
    {
        static uint32_t last_key_loss_ms;
        uint32_t log_now = bsp_systick_getTick();
        if ((s_last_key_overflow_count == 0U) ||
            ((uint32_t)(log_now - last_key_loss_ms) >= DEBUG_LOG_REPEAT_PERIOD_MS))
        {
            DEBUG_LOG_W(APP_INPUT, "key lost_total=%u", (unsigned int)overflow_count);
            s_last_key_overflow_count = overflow_count;
            last_key_loss_ms = log_now;
        }
    }

    status = app_input_get_touch_status(&touch_status);

    if (status == STATUS_OK)
    {
        app_main_log_touch_status(&touch_status);
    }
    else if (status != STATUS_NO_DATA)
    {
        REPORT_IF_ERROR(status);
    }

    now = bsp_systick_getTick();

    /*
     * 采集推进之后重新取得当前 tick，再计算快照年龄。
     * ADC 可能在本轮刚完成，不能用更早的 now 造成无符号年龄下溢。
     * EN: Refresh the tick after acquisition before evaluating snapshot age. A just-completed
     *     ADC batch must not be aged using an earlier time that underflows unsigned subtraction.
     */
    fan_status = app_sensor_get_snapshot(now, &sensor_snapshot);

    if (fan_status == STATUS_OK)
    {
        /*
         * 本轮栈快照仅在同步调用期间借用，接收模块不保存地址。
         * 下行口全是稳定已知状态才允许端口补偿；UFP 不参与数量或掩码。
         * EN: Borrow this stack snapshot only during synchronous control calls. Enable port
         *     compensation only when every downstream usage is stable/known, excluding UFP from
         *     count and mask.
         */
        fan_input.sensor = &sensor_snapshot;
        fan_input.ports_valid = APP_ENABLED;

        for (port_id = 0U; port_id < APP_PORT_COUNT; ++port_id)
        {
            if (port_id == APP_PORT_UP_USB_C_VERTICAL)
            {
                continue;
            }

            if (sensor_snapshot.ports[port_id].usage == APP_PORT_USAGE_ACTIVE)
            {
                fan_input.active_ports_mask |= (uint8_t)(1U << port_id);
            }
            else if (sensor_snapshot.ports[port_id].usage != APP_PORT_USAGE_IDLE)
            {
                fan_input.ports_valid = APP_DISABLED;
            }
        }
    }
    else if (fan_status != STATUS_NO_DATA)
    {
        REPORT_IF_ERROR(fan_status);
    }

    fan_status = app_control_step(now, &fan_input);

    if ((fan_status != STATUS_OK) && (fan_status != STATUS_NO_DATA))
    {
        REPORT_IF_ERROR(fan_status);
    }

    now = bsp_systick_getTick();

    /*
     * 先执行风扇策略，再推进屏幕业务和面板事务，最后由 UI 消费旧帧或准备新帧。
     * 面板与像素事务通过 quiet 握手串行，二者各自消费自己的结果。
     * EN: Run fan policy before screen/panel progression, then let UI consume old pixels or
     *     prepare new frames. Quiet serializes panel and pixel work, with separate result
     *     owners.
     */
    REPORT_IF_ERROR(app_control_screen_step(now, fan_input.sensor));

#if APP_DEBUG_HEARTBEAT_ENABLE && DEBUG_ENABLE && DEBUG_LOG_ENABLE
    if ((uint32_t)(now - s_last_heartbeat_ms) >= APP_DEBUG_HEARTBEAT_PERIOD_MS)
    {
        s_last_heartbeat_ms = now;

        DEBUG_LOG_D(APP_MAIN,
            "heartbeat tick_ms=%lu hw_init=%s",
            (unsigned long)now,
            status_to_string(s_driver_init_status));
    }
#endif

    ui_core_step();

    status = app_control_get_state(&control_state);

    if (status == STATUS_OK)
    {
        app_main_log_control(bsp_systick_getTick(), &control_state);

        /*
         * 正常亮屏或预暗的 HOME 使用快档；其他页面、息屏、睡醒过渡使用慢档。
         * 这里只提交档位选择，sensor 保证不打断当前 INA 整轮。
         * EN: Use FAST for HOME in NORMAL/DIM and SLOW for other pages or screen transitions.
         *     Submit a rate preference without interrupting the active INA round.
         */
        rate = (((control_state.screen_phase == APP_SCREEN_PHASE_NORMAL) ||
                    (control_state.screen_phase == APP_SCREEN_PHASE_DIM)) &&
                   (ui_core_get_page() == UI_PAGE_HOME))
                   ? APP_SENSOR_RATE_FAST
                   : APP_SENSOR_RATE_SLOW;

        REPORT_IF_ERROR(app_sensor_set_rate(rate));
    }
    else
    {
        REPORT_IF_ERROR(status);
    }
}
