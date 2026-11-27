/**
 * @file ui_core.c
 * 页面调度与触摸归属。先消费旧帧，再准备新帧；所有状态只在主循环访问。
 * EN: Page scheduling and touch ownership. Consume the old frame before preparing another; state
 *     is main-loop owned.
 */

#include "ui_core.h"
#include "ui_render.h"
#include "app_config.h"
#include "bsp_systick.h"
#include "drv_lcd.h"
#include "debug_config.h"
#include <string.h>
#include "ui_config.h"
#include "app_control.h"

typedef enum
{
    /*
     * 整组触摸的唯一归属：无操作、丢弃、页面控件或全局导航。
     * 一旦 BEGIN 确定归属，直到 END 前不在控件与导航之间切换。
     * EN: One owner per sequence: none, dropped, page control or navigation. BEGIN fixes
     *     ownership until END.
     */
    UI_TOUCH_OWNER_NONE = 0,
    UI_TOUCH_OWNER_DROP,
    UI_TOUCH_OWNER_PAGE,
    UI_TOUCH_OWNER_NAV
} ui_touch_owner_t;

typedef struct
{
    ui_touch_owner_t owner;
    uint32_t sequence;

    uint16_t origin_x;
    uint16_t origin_y;
    uint8_t gesture;

    /*
     * 为主动取消保留最后一次完整事件。
     * EN: Keep the last complete touch event so an active capture can be cancelled explicitly.
     */
    app_touch_event_t last;
} ui_touch_tracker_t;

typedef struct
{
    const ui_page_t *page;
    ui_model_t model;

    /*
     * 字符数组随本帧保存，DMA发送期间不修改。
     * EN: Own the character arrays for this frame; keep them unchanged during DMA transmission.
     */
    ui_draw_statusbar_content_t statusbar;

    /*
     * 只有本次唤醒后新启动的HOME帧才置位。
     * EN: Set only for a new HOME frame started during the current wake sequence.
     */
    uint8_t screen_wake_frame;

    /*
     * 0为全刷，其余为本批矩形数，仅用于完成校验和诊断。
     * EN: Zero means a full frame; otherwise this is the rectangle count used for validation and
     *     diagnostics.
     */
    uint8_t region_count;
} ui_frame_context_t;

typedef struct
{
    /*
     * 主循环状态标志。frame_active 表示刷新批次尚未消费完成；
     * page_ready 表示首帧成功，普通局部刷新不取消这个交互就绪状态。
     * EN: Main-loop flags: frame_active includes pending result consumption; page_ready records
     *     first-frame success and survives ordinary partial updates.
     */
    uint8_t started;
    uint8_t frame_active;
    uint8_t page_ready;
    uint8_t navigation_enabled;
    uint8_t redraw;
    uint8_t retry_wait;

    /*
     * 只在完整成功后建立；发送中、取消、失败、切页或睡醒时失效。
     * EN: The comparison baseline is valid only after a complete successful batch; invalidate it
     *     during transmission, cancellation, errors, page changes and sleep/wake transitions.
     */
    uint8_t base_valid;

    ui_page_id_t current;
    ui_page_id_t target;

    /*
     * 控制中心收起后返回的业务页。
     * EN: Remember the business page to restore when the control center closes.
     */
    ui_page_id_t return_page;

    /*
     * 所有时刻均为 SysTick 毫秒值，只通过无符号时间差判断间隔；
     * 就绪时刻另用于丢弃进入页面之前的旧触摸事件。
     * EN: All timestamps use SysTick milliseconds and unsigned elapsed comparisons; readiness
     *     timestamps reject touch samples predating page activation.
     */
    uint32_t last_check_ms;
    uint32_t retry_since_ms;
    uint32_t page_ready_ms;
    uint32_t navigation_ready_ms;

    uint32_t next_frame_id;
    uint32_t active_frame_id;

    ui_frame_context_t frame;
    ui_touch_tracker_t touch;
} ui_core_state_t;

/*
 * 页面注册表，与ui_page_id_t顺序一致。
 * EN: The registry order must match ui_page_id_t.
 */
static const ui_page_t *const s_pages[UI_PAGE_COUNT] = { &g_ui_page_home,
    &g_ui_page_control,
    &g_ui_page_fan };

/*
 * 左右导航只经过业务页，不包含下拉控制中心。
 * EN: Horizontal navigation contains business pages only; the control center is excluded.
 */
static const ui_page_id_t s_navigation_pages[] = { UI_PAGE_HOME, UI_PAGE_FAN };

/*
 * 所有状态只在主循环访问。
 * EN: All UI state is accessed from the main loop only.
 */
static ui_core_state_t s_ui;

#if DEBUG_ENABLE && DEBUG_LOG_ENABLE && (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_ERROR)
static status_t s_ui_log_fault = STATUS_OK;
static uint32_t s_ui_fault_log_ms;
#endif

/**
 * @brief 仅在准备新帧时调用一次，不访问硬件。
 * 输出拥有完整字符数组，不保留局部字符串指针。
 * EN: Prepare once before a new frame without accessing hardware. The output owns its strings
 *     and never retains stack pointers.
 */
static status_t ui_core_prepare_statusbar(const ui_model_t *model,
    ui_draw_statusbar_content_t *content)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((model == 0) || (content == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 控制中心已在自己的prepare中准备公共信息，
     * 此页不显示顶栏，因此不重复准备不可见的顶栏内容。
     * EN: The control center prepares these values itself and hides the common bar; skip
     *     preparation of that invisible bar.
     */
    if (s_ui.current == UI_PAGE_CONTROL)
    {
        return STATUS_OK;
    }

    RETURN_IF_ERROR(ui_model_prepare_statusbar(model, content));

    /*
     * 顶栏与控制中心按同一模式规则点亮图标，百分比仍保留公共转换的实际输出。
     * 仅覆盖本帧顶栏副本，不改变公共内容中用于运行标签的真实输出状态。
     * EN: Share mode-based icon state with the control center while keeping the actual duty
     *     text. Override only this frame's top-bar copy, preserving actual running-state data.
     */
    content->fan_state = ui_model_fan_icon_state(model);

    return STATUS_OK;
}

#if (UI_STATUSBAR_HEIGHT_PX < 18U) || (UI_STATUSBAR_HEIGHT_PX > DRV_LCD_HEIGHT)
#error "Invalid statusbar height"
#endif

/*
 * 公共状态栏布局。
 * X位置集中在这里，Y根据状态栏高度居中。
 * EN: Common status-bar geometry: X positions are centralized here and Y positions are centered
 *     within the configured height.
 */
static const ui_draw_statusbar_layout_t s_ui_statusbar_layout = {
    .bounds = { 0, 0, DRV_LCD_WIDTH, UI_STATUSBAR_HEIGHT_PX },

    .audio_icon = { 7, (UI_STATUSBAR_HEIGHT_PX - 18U) / 2U, 18U, 18U },

    .sd_icon = { 35, (UI_STATUSBAR_HEIGHT_PX - 18U) / 2U, 18U, 18U },

    .fan_icon = { 73, (UI_STATUSBAR_HEIGHT_PX - 18U) / 2U, 18U, 18U },

    .fan_text = { 96, (UI_STATUSBAR_HEIGHT_PX - 15U + 1U) / 2U, 40U, 15U },

    /*
     * 槽宽14px，当前9×18资源按原尺寸居中。
     * EN: The slot is 14 px wide; center the current 9x18 bitmap without scaling.
     */
    .temperature_icon = { 147, (UI_STATUSBAR_HEIGHT_PX - 18U) / 2U, 14U, 18U },

    .temperature_text = { 165, (UI_STATUSBAR_HEIGHT_PX - 15U + 1U) / 2U, 47U, 15U },

    .indicator = { 219, (UI_STATUSBAR_HEIGHT_PX - 8U) / 2U, 8U, 8U }
};

static const ui_draw_statusbar_style_t s_ui_statusbar_style = { .font = UI_FONT_DETAIL,

    .background_color = UI_COLOR_STATUSBAR_BACKGROUND,
    .text_color = UI_COLOR_STATUSBAR_TEXT,

    .on_color = UI_COLOR_STATUSBAR_ICON_ON,
    .off_color = UI_COLOR_SWITCH_OFF,
    .unknown_color = UI_COLOR_UNKNOWN,

    .temperature_icon_color = UI_COLOR_TEMPERATURE_ICON,

    .normal_color = UI_COLOR_ONLINE,
    .warning_color = UI_COLOR_WARNING,
    .error_color = UI_COLOR_ERROR,

    .icon_background_mode = UI_BACKGROUND_TRANSPARENT,

    .audio_images = { .on = &sound_on_18x18, .off = &sound_off_18x18 },

    .sd_images = { .on = &SD_on_18x18, .off = &SD_off_18x18 },

    .fan_images = { .on = &fan_18x18, .off = &fan_18x18 },

    .temperature_image = UI_ICON_TEMPERATURE };

/**
 * @brief 根据冻结的页面描述合成页面与公共状态栏。
 * EN: Compose the page and common bar from the frozen frame descriptor.
 */
static status_t ui_core_draw(ui_canvas_t *canvas, const void *context)
{
    const ui_frame_context_t *frame = (const ui_frame_context_t *)context;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((canvas == 0) || (frame == 0) || (frame->page == 0) || (frame->page->draw == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 状态栏区域不调用页面绘制；跨边界的段仍分别裁剪叠加。
     * EN: Skip page drawing for a status-bar-only slice; normal clipping handles slices crossing
     *     the boundary.
     */
    if ((frame->page->id == UI_PAGE_CONTROL) ||
        ((uint32_t)canvas->y + canvas->height > UI_STATUSBAR_HEIGHT_PX))
    {
        RETURN_IF_ERROR(frame->page->draw(canvas, &frame->model));
    }

    /*
     * 使用本帧冻结的页面判断。
     * 控制中心覆盖全屏，不叠加公共状态栏。
     * EN: Use the page frozen in this frame. The full-screen control center does not receive the
     *     common bar.
     */
    if ((frame->page->id == UI_PAGE_CONTROL) || (canvas->y >= UI_STATUSBAR_HEIGHT_PX))
    {
        return STATUS_OK;
    }

    return ui_draw_statusbar(canvas,
        &s_ui_statusbar_layout,
        &frame->statusbar,
        &s_ui_statusbar_style);
}

/**
 * @brief 比较实际绘制内容，忽略结构填充和字符串末尾的未使用字节。
 * EN: Compare displayed fields rather than padding bytes or unused string tails.
 */
static uint8_t ui_core_statusbar_same(const ui_draw_statusbar_content_t *a,
    const ui_draw_statusbar_content_t *b)
{
    return ((a->audio_state == b->audio_state) && (a->sd_state == b->sd_state) &&
               (a->fan_state == b->fan_state) && (a->health == b->health) &&
               (a->temperature_level == b->temperature_level) &&
               (strcmp(a->fan_text, b->fan_text) == 0) &&
               (strcmp(a->temperature_text, b->temperature_text) == 0))
               ? APP_ENABLED
               : APP_DISABLED;
}

/**
 * @brief 比较当前界面需要显示的字段。
 * 不比较填充字节、采样序号或时间戳。
 * 后续新增显示字段时，在这里同步扩展。
 * EN: Compare the fields relevant to display, excluding padding, sample sequence numbers and
 *     timestamps. Extend this comparison when new display fields are added.
 */
static uint8_t ui_core_model_same(const ui_model_t *a, const ui_model_t *b)
{
    const app_control_state_t *x = &a->control;
    const app_control_state_t *y = &b->control;
    uint8_t i;

    if ((a->sensor_status != b->sensor_status) || (a->control_status != b->control_status) ||
        (x->sd_state != y->sd_state) || (x->audio_state != y->audio_state) ||
        (x->brightness_percent != y->brightness_percent) ||
        (x->backlight_percent != y->backlight_percent) ||
        (x->backlight_state != y->backlight_state) || (x->lcd_panel_state != y->lcd_panel_state) ||
        (x->screen_mode != y->screen_mode) || (x->screen_phase != y->screen_phase) ||
        (x->screen_alarm_hold != y->screen_alarm_hold) ||
        (x->screen_port_reveal_mask != y->screen_port_reveal_mask) ||
        (x->screen_port_previous_active_mask != y->screen_port_previous_active_mask) ||
        (x->fan_mode != y->fan_mode) ||
        (x->fan_curve != y->fan_curve) || (x->fan_output_state != y->fan_output_state) ||
        (x->fan_pwm_percent != y->fan_pwm_percent))
    {
        return APP_DISABLED;
    }

    if ((a->sensor.ntc.temperature_decic != b->sensor.ntc.temperature_decic) ||
        (a->sensor.ntc.has_value != b->sensor.ntc.has_value) ||
        (a->sensor.ntc.valid != b->sensor.ntc.valid) ||
        (a->sensor.ntc.last_status != b->sensor.ntc.last_status))
    {
        return APP_DISABLED;
    }

    for (i = 0U; i < APP_PORT_COUNT; ++i)
    {
        const app_sensor_port_t *p = &a->sensor.ports[i];
        const app_sensor_port_t *q = &b->sensor.ports[i];

        if ((p->voltage_mv != q->voltage_mv) || (p->current_ma != q->current_ma) ||
            (p->power_mw != q->power_mw) || (p->has_value != q->has_value) ||
            (p->valid != q->valid) || (p->usage != q->usage) || (p->last_status != q->last_status))
        {
            return APP_DISABLED;
        }
    }

    for (i = 0U; i < APP_INA_COUNT; ++i)
    {
        const app_sensor_ina_t *p = &a->sensor.ina[i];
        const app_sensor_ina_t *q = &b->sensor.ina[i];

        if ((p->last_status != q->last_status) ||
            (p->consecutive_failures != q->consecutive_failures) ||
            (p->alarm_active != q->alarm_active))
        {
            return APP_DISABLED;
        }
    }

    return APP_ENABLED;
}

/**
 * @brief 先限制事件年龄，再比较就绪边界。
 * 使用无符号时间差，允许 tick 自然回绕。
 * 与就绪同毫秒的样本保守忽略。
 * EN: Reject old samples before comparing them with the readiness boundary. Unsigned elapsed
 *     times tolerate tick wraparound; samples from the boundary millisecond are ignored
 *     conservatively.
 */
static uint8_t ui_core_sample_after(uint32_t sample_ms, uint32_t boundary_ms)
{
    uint32_t now_ms = bsp_systick_getTick();
    uint32_t age_ms = (uint32_t)(now_ms - sample_ms);
    uint32_t since_ready_ms = (uint32_t)(now_ms - boundary_ms);

    if (age_ms > UI_TOUCH_EVENT_MAX_AGE_MS)
    {
        return APP_DISABLED;
    }

    if ((since_ready_ms > UI_TOUCH_EVENT_MAX_AGE_MS) || (age_ms < since_ready_ms))
    {
        return APP_ENABLED;
    }

    return APP_DISABLED;
}

/**
 * @brief 调用页面输入回调，回调返回后再统一处理重绘与切页请求。
 * EN: Call the page input handler, then process redraw and navigation requests after it returns.
 */
static status_t ui_core_call_page(const app_touch_event_t *event, uint8_t *claimed)
{
    const ui_page_t *page = s_pages[s_ui.current];

    ui_page_input_result_t result = { .claim = UI_PAGE_INPUT_IGNORED,
        .redraw = APP_DISABLED,
        .requested_page = UI_PAGE_COUNT };

    status_t status;

    *claimed = APP_DISABLED;

    if (page->handle_touch == 0)
    {
        return STATUS_OK;
    }

    status = page->handle_touch(event, &result);

    /*
     * 保留页面对事件的接管结果，即使业务命令失败也不改交全局导航；
     * 重绘请求只合并标志，当前帧模型保持冻结。
     * EN: Preserve the page claim even on business failure so the gesture cannot fall through to
     *     navigation. Coalesce redraw requests without changing the active model.
     */
    if (result.claim == UI_PAGE_INPUT_CLAIMED)
    {
        *claimed = APP_ENABLED;
    }

    if (result.redraw == APP_ENABLED)
    {
        s_ui.redraw = APP_ENABLED;
    }

    /*
     * 页面回调已经结束，再由core受理导航。
     * 取消捕获产生的END不能再次触发切页。
     * EN: Process page navigation only after its callback returns. A synthetic END used to
     *     cancel capture must never initiate another page change.
     */
    if (result.requested_page != UI_PAGE_COUNT)
    {
        if (status != STATUS_OK)
        {
            return status;
        }

        if ((result.claim != UI_PAGE_INPUT_CLAIMED) || (event->phase != APP_TOUCH_PHASE_ONCE) ||
            (event->gesture != CST_GESTURE_CLICK))
        {
            return STATUS_INVALID_PARAM;
        }

        return ui_core_request_page(result.requested_page);
    }

    return status;
}

/**
 * @brief 主动结束原页捕获，避免切页请求后来返回原页时，
 * 留下一个永远等不到 END 的控件交互。
 * EN: Finish the old page capture explicitly so returning to that page cannot leave a control
 *     waiting forever for END.
 */
static void ui_core_cancel_capture(void)
{
    app_touch_event_t end;
    uint8_t claimed;
    status_t status;

    if (s_ui.touch.owner != UI_TOUCH_OWNER_PAGE)
    {
        return;
    }

    end = s_ui.touch.last;
    end.phase = APP_TOUCH_PHASE_END;
    end.end_reason = APP_TOUCH_END_REPLACED;

    s_ui.touch.owner = UI_TOUCH_OWNER_DROP;

    status = ui_core_call_page(&end, &claimed);
    REPORT_IF_ERROR(status);
}

/**
 * @brief 记录限频错误并安排完整重绘重试，废弃局部刷新基准。
 * EN: Rate-limit fault logging and schedule full redraw recovery with an invalidated partial
 *     baseline.
 */
static void ui_core_retry(status_t status, uint32_t now_ms)
{
#if DEBUG_ENABLE && DEBUG_LOG_ENABLE && (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_ERROR)
    if ((s_ui_log_fault == STATUS_OK) ||
        ((uint32_t)(now_ms - s_ui_fault_log_ms) >= DEBUG_LOG_REPEAT_PERIOD_MS))
    {
        DEBUG_LOG_E(UI_CORE,
            "page=%s state=RETRY frame=%lu status=%s",
            s_pages[s_ui.current]->name,
            (unsigned long)s_ui.active_frame_id,
            status_to_string(status));
        s_ui_fault_log_ms = now_ms;
    }
    s_ui_log_fault = status;
#endif

    /*
     * 错误后旧屏幕可能只更新了一部分，废弃成功基准并延时重试整屏。
     * 不立即反复发送，以免持续故障占满主循环或串口。
     * EN: An error may leave a partly updated LCD. Invalidate the baseline and retry a full
     *     frame after a delay instead of repeatedly consuming loop time and logs.
     */
    s_ui.redraw = APP_ENABLED;
    s_ui.retry_wait = APP_ENABLED;
    s_ui.retry_since_ms = now_ms;
    s_ui.base_valid = APP_DISABLED;
}

/**
 * @brief 校验页面表并初始化 UI 软件，从 HOME 首帧开始运行。
 * EN: Validate the page table and initialize UI software for the first HOME frame.
 */
status_t ui_core_init(void)
{
    uint8_t i;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (s_ui.started != APP_DISABLED)
    {
        return STATUS_BUSY;
    }

    /*
     * 页面表的索引直接使用页面 ID，因此初始化时确认对象、ID、名字和绘图回调完整。
     * EN: Page IDs index this table directly; verify descriptor, ID, name and draw callback
     *     before use.
     */
    for (i = 0U; i < (uint8_t)UI_PAGE_COUNT; ++i)
    {
        if ((s_pages[i] == 0) || (s_pages[i]->id != (ui_page_id_t)i) || (s_pages[i]->name == 0) ||
            (s_pages[i]->draw == 0))
        {
            return STATUS_INVALID_PARAM;
        }
    }

    RETURN_IF_ERROR(ui_render_init());

    s_ui.current = UI_PAGE_HOME;
    s_ui.target = UI_PAGE_HOME;
    s_ui.return_page = UI_PAGE_HOME;
    s_ui.next_frame_id = 1U;
    s_ui.redraw = APP_ENABLED;

    /*
     * 首帧无需等待普通刷新间隔。
     * EN: Allow the first frame immediately instead of waiting for the normal refresh interval.
     */
    s_ui.last_check_ms = bsp_systick_getTick() - UI_REFRESH_MIN_INTERVAL_MS;

    s_ui.started = APP_ENABLED;

    if (s_pages[s_ui.current]->enter != 0)
    {
        s_pages[s_ui.current]->enter();
    }

    DEBUG_LOG_I(UI_CORE, "page=%s state=INIT", s_pages[s_ui.current]->name);

    return STATUS_OK;
}

/**
 * @brief 返回已提交的当前页面，未启动时返回无效页面标识。
 * EN: Return the committed page or the invalid page sentinel before startup.
 */
ui_page_id_t ui_core_get_page(void)
{
    return (s_ui.started == APP_ENABLED) ? s_ui.current : UI_PAGE_COUNT;
}

/**
 * @brief 判断当前页首帧是否完成且没有待切页面。
 * EN: Report whether the first frame completed and no different page is pending.
 */
uint8_t ui_core_is_ready(void)
{
    return ((s_ui.started == APP_ENABLED) && (s_ui.page_ready == APP_ENABLED) &&
               (s_ui.current == s_ui.target))
               ? APP_ENABLED
               : APP_DISABLED;
}

/**
 * @brief 合并切页请求并保存控制中心返回位置，实际切换在安全边界执行。
 * EN: Coalesce navigation and preserve the control-center return page; commit at a safe
 *     boundary.
 */
status_t ui_core_request_page(ui_page_id_t page)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((uint32_t)page >= (uint32_t)UI_PAGE_COUNT)
    {
        return STATUS_INVALID_PARAM;
    }

    if (s_ui.started != APP_ENABLED)
    {
        return STATUS_NO_DATA;
    }

    if (page != s_ui.current)
    {
        ui_core_cancel_capture();
    }

    /*
     * 首次请求打开时保存返回位置。
     * 重复请求CONTROL不能把返回位置覆盖为CONTROL。
     * EN: Save the return page only when opening the control center; repeated requests must not
     *     overwrite it with CONTROL.
     */
    if ((page == UI_PAGE_CONTROL) && (s_ui.target != UI_PAGE_CONTROL))
    {
        s_ui.return_page = s_ui.target;
    }

    s_ui.target = page;
    s_ui.redraw = APP_ENABLED;

    return STATUS_OK;
}

/**
 * @brief 合并强制重绘请求，不修改正在发送的快照。
 * EN: Coalesce a forced redraw request without modifying an in-flight snapshot.
 */
void ui_core_request_refresh(void)
{
    if (s_ui.started == APP_ENABLED)
    {
        s_ui.redraw = APP_ENABLED;
    }
}

/**
 * @brief 判断首个可见样本是否位于指定区域。
 * X为全屏，Y范围为[top, top + height)。
 * 无符号差值使top以上的坐标自然落在范围外。
 * EN: Test the first visible sample against a full-width, half-open Y range [top, top + height).
 *     Unsigned subtraction rejects coordinates above top.
 */
static uint8_t ui_core_control_area_hit(uint16_t x, uint16_t y, uint16_t top, uint16_t height)
{
    uint32_t relative_y = (uint32_t)y - (uint32_t)top;

    return (((uint32_t)x < (uint32_t)DRV_LCD_WIDTH) && (relative_y < (uint32_t)height))
               ? APP_ENABLED
               : APP_DISABLED;
}

/**
 * @brief 左滑前进，右滑返回。
 * 导航顺序由s_navigation_pages决定，不直接按页面枚举加减。
 * EN: Swipe left advances and swipe right returns. Use the navigation table rather than
 *     arithmetic on page IDs.
 */
static ui_page_id_t ui_core_navigation_target(ui_page_id_t page, uint8_t gesture)
{
    uint32_t i;
    uint32_t count = (uint32_t)(sizeof(s_navigation_pages) / sizeof(s_navigation_pages[0]));

    for (i = 0U; i < count; ++i)
    {
        if (s_navigation_pages[i] != page)
        {
            continue;
        }

        if (gesture == CST_GESTURE_LEFT)
        {
            if ((i + 1U) < count)
            {
                return s_navigation_pages[i + 1U];
            }

#if UI_NAV_LOOP_ENABLE
            return s_navigation_pages[0];
#else
            return page;
#endif
        }

        if (gesture == CST_GESTURE_RIGHT)
        {
            if (i > 0U)
            {
                return s_navigation_pages[i - 1U];
            }

#if UI_NAV_LOOP_ENABLE
            return s_navigation_pages[count - 1U];
#else
            return page;
#endif
        }

        return page;
    }

    return page;
}

/**
 * @brief 为整组触摸确定唯一归属，正常抬手且位移足够时才提交导航。
 * EN: Assign one owner per touch sequence and commit navigation only on normal release with
 *     sufficient displacement.
 */
status_t ui_core_handle_touch(const app_touch_event_t *event)
{
    uint8_t claimed = APP_DISABLED;
    status_t status = STATUS_OK;
    int32_t dx;
    int32_t dy;
    ui_page_id_t target;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((event == 0) || ((uint32_t)event->phase > (uint32_t)APP_TOUCH_PHASE_END))
    {
        return STATUS_INVALID_PARAM;
    }

    if (s_ui.started != APP_ENABLED)
    {
        return STATUS_NO_DATA;
    }

    if ((event->phase == APP_TOUCH_PHASE_BEGIN) || (event->phase == APP_TOUCH_PHASE_ONCE))
    {
        /*
         * 新的 BEGIN/ONCE 到来时，先结束旧页面捕获，再记录新序号及首个坐标。
         * 同一次手势的后续事件只能沿这份归属继续处理。
         * EN: On a new BEGIN/ONCE, end the old capture before storing the new sequence and
         *     origin. Later events must follow that sequence ownership.
         */
        ui_core_cancel_capture();

        s_ui.touch.owner = UI_TOUCH_OWNER_DROP;
        s_ui.touch.sequence = event->sequence;
        s_ui.touch.origin_x = event->raw.x;
        s_ui.touch.origin_y = event->raw.y;
        s_ui.touch.gesture = event->gesture;
        s_ui.touch.last = *event;

        /*
         * BEGIN是芯片识别手势后的首可见样本，
         * 不是物理按下点。
         * EN: BEGIN is the first sample visible after the controller recognizes a gesture, not
         *     the physical contact-down position.
         */
        if ((s_ui.navigation_enabled != APP_ENABLED) ||
            (ui_core_sample_after(event->sample_tick_ms, s_ui.navigation_ready_ms) != APP_ENABLED))
        {
            return STATUS_OK;
        }

        if (event->phase == APP_TOUCH_PHASE_ONCE)
        {
            /*
             * 单击交给已就绪页面。
             * 无轨迹方向ONCE仍不提交导航或展开/收起。
             * EN: Deliver clicks only to a ready page. A one-shot directional event without a
             *     trajectory does not commit navigation or opening/closing.
             */
            if ((event->gesture == CST_GESTURE_CLICK) && (ui_core_is_ready() == APP_ENABLED) &&
                (ui_core_sample_after(event->sample_tick_ms, s_ui.page_ready_ms) == APP_ENABLED))
            {
                status = ui_core_call_page(event, &claimed);
            }

            s_ui.touch.owner = UI_TOUCH_OWNER_NONE;
            return status;
        }

        /*
         * 页面控件优先接管整组。
         * 按钮处理单击，亮度滑条可在 BEGIN 接管。
         * EN: Page controls may claim the entire sequence before global navigation. Buttons use
         *     clicks; the brightness slider can claim BEGIN.
         */
        if ((ui_core_is_ready() == APP_ENABLED) &&
            (ui_core_sample_after(event->sample_tick_ms, s_ui.page_ready_ms) == APP_ENABLED))
        {
            status = ui_core_call_page(event, &claimed);

            if (claimed == APP_ENABLED)
            {
                s_ui.touch.owner = UI_TOUCH_OWNER_PAGE;
            }

            if ((status != STATUS_OK) || (claimed == APP_ENABLED))
            {
                return status;
            }
        }

        if (s_ui.target == UI_PAGE_CONTROL)
        {
            /*
             * 控制中心只接受底部识别区开始的上滑。
             * 首次未命中，之后经过该区域也不补触发。
             * EN: Closing requires an upward gesture whose first sample starts in the bottom
             *     recognition zone. Entering that zone later does not qualify.
             */
            if ((event->gesture == CST_GESTURE_UP) &&
                (ui_core_control_area_hit(event->raw.x,
                     event->raw.y,
                     UI_CONTROL_PULLUP_TOP_PX,
                     UI_CONTROL_PULLUP_HEIGHT_PX) == APP_ENABLED))
            {
                s_ui.touch.owner = UI_TOUCH_OWNER_NAV;
            }
        }
        else
        {
            if ((event->gesture == CST_GESTURE_LEFT) || (event->gesture == CST_GESTURE_RIGHT))
            {
                s_ui.touch.owner = UI_TOUCH_OWNER_NAV;
            }
            else if ((event->gesture == CST_GESTURE_DOWN) &&
                     (ui_core_control_area_hit(event->raw.x,
                          event->raw.y,
                          UI_CONTROL_PULLDOWN_TOP_PX,
                          UI_CONTROL_PULLDOWN_HEIGHT_PX) == APP_ENABLED))
            {
                s_ui.touch.owner = UI_TOUCH_OWNER_NAV;
            }
        }

        return STATUS_OK;
    }

    /*
     * 没有对应BEGIN的尾部事件不能进入当前页。
     * EN: Do not deliver trailing events without the matching BEGIN sequence to the current
     *     page.
     */
    if ((s_ui.touch.owner == UI_TOUCH_OWNER_NONE) || (event->sequence != s_ui.touch.sequence))
    {
        return STATUS_OK;
    }

    s_ui.touch.last = *event;

    if (s_ui.touch.owner == UI_TOUCH_OWNER_PAGE)
    {
        status = ui_core_call_page(event, &claimed);

        if (event->phase == APP_TOUCH_PHASE_END)
        {
            s_ui.touch.owner = UI_TOUCH_OWNER_NONE;
        }

        return status;
    }

    /*
     * 导航只在正常抬手的 END 提交。UPDATE 只积累轨迹，
     * 超时或通信错误结束不会导致页面意外跳转。
     * EN: Commit navigation only on a normal-release END. UPDATE accumulates motion, while
     *     timeout or I/O cancellation cannot cause an unintended page switch.
     */
    if ((s_ui.touch.owner == UI_TOUCH_OWNER_NAV) && (event->phase == APP_TOUCH_PHASE_END) &&
        (event->end_reason == APP_TOUCH_END_RELEASE))
    {
        dx = (int32_t)event->raw.x - (int32_t)s_ui.touch.origin_x;

        dy = (int32_t)event->raw.y - (int32_t)s_ui.touch.origin_y;

        target = s_ui.target;

        /*
         * 方向使用芯片结果。
         * 上下、左右分别检查各自的最小净位移。
         * EN: Keep the controller-provided direction and check only the corresponding minimum
         *     horizontal or vertical net displacement.
         */
        if (target == UI_PAGE_CONTROL)
        {
            if ((s_ui.touch.gesture == CST_GESTURE_UP) &&
                (dy <= -(int32_t)UI_CONTROL_PULLUP_MIN_DISTANCE_PX))
            {
                target = s_ui.return_page;
            }
        }
        else if ((s_ui.touch.gesture == CST_GESTURE_DOWN) &&
                 (dy >= (int32_t)UI_CONTROL_PULLDOWN_MIN_DISTANCE_PX))
        {
            target = UI_PAGE_CONTROL;
        }
        else if (((s_ui.touch.gesture == CST_GESTURE_RIGHT) &&
                     (dx >= (int32_t)UI_NAV_MIN_DISTANCE_PX)) ||
                 ((s_ui.touch.gesture == CST_GESTURE_LEFT) &&
                     (dx <= -(int32_t)UI_NAV_MIN_DISTANCE_PX)))
        {
            target = ui_core_navigation_target(target, s_ui.touch.gesture);
        }

        if (target != s_ui.target)
        {
            status = ui_core_request_page(target);
        }
    }

    /*
     * 正常释放或异常取消均结束归属。
     * LIMIT/IO_ERROR/REPLACED不提交切换。
     * EN: Every END releases ownership. LIMIT, IO_ERROR and REPLACED end reasons do not commit
     *     navigation.
     */
    if (event->phase == APP_TOUCH_PHASE_END)
    {
        s_ui.touch.owner = UI_TOUCH_OWNER_NONE;
    }

    return status;
}

/**
 * @brief 先消费旧帧，再协调切页、快照、脏区及新帧，维持睡醒顺序。
 * EN: Consume the old frame before coordinating navigation, snapshots, dirty regions and wake-
 *     safe new frames.
 */
void ui_core_step(void)
{
    uint32_t now_ms;
    ui_render_result_t result;
    ui_render_frame_t frame;
    ui_model_t next;
    ui_draw_statusbar_content_t next_statusbar = { 0 };
    app_control_state_t control;
    app_screen_phase_t phase;
    uint8_t can_render;
    uint8_t full_frame;
    status_t status;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (s_ui.started != APP_ENABLED)
    {
        return;
    }

    /*
     * 本轮尚未确认旧帧已释放，先撤销静默。
     * EN: Revoke the quiet indication until this iteration confirms the old frame has released
     *     its resources.
     */
    app_control_screen_set_ui_quiet(APP_DISABLED);

    status = app_control_get_state(&control);

    if (status != STATUS_OK)
    {
        REPORT_IF_ERROR(status);
        return;
    }

    phase = control.screen_phase;
    can_render = app_control_screen_can_render();
    now_ms = bsp_systick_getTick();

    /*
     * 非正常/预暗阶段关闭页面输入和局部刷新基准。
     * 唤醒阶段固定目标 HOME，并要求生成一张属于本次唤醒的新整屏。
     * EN: Outside normal/dim phases, disable page input and the partial baseline. WAKING targets
     *     HOME and requires a new full frame belonging to this wake sequence.
     */
    if ((phase != APP_SCREEN_PHASE_NORMAL) && (phase != APP_SCREEN_PHASE_DIM))
    {
        ui_core_cancel_capture();
        s_ui.touch.owner = UI_TOUCH_OWNER_NONE;

        s_ui.page_ready = APP_DISABLED;
        s_ui.navigation_enabled = APP_DISABLED;
        s_ui.base_valid = APP_DISABLED;

        if (phase == APP_SCREEN_PHASE_WAKING)
        {
            s_ui.target = UI_PAGE_HOME;
            s_ui.return_page = UI_PAGE_HOME;
            s_ui.redraw = APP_ENABLED;
        }
    }

    /*
     * 优先推进并取走旧批次；在它结束前不覆盖 frame 或页面 prepare 缓存。
     * BUSY 时直接退出本轮，让采集、输入和控制继续调度。
     * EN: Finish and consume the old batch before overwriting frame or prepared page caches. On
     *     BUSY, return this iteration so acquisition, input and control keep running.
     */
    if (s_ui.frame_active == APP_ENABLED)
    {
        /*
         * 禁止绘图时只安全收尾旧帧。
         * 唤醒前已有的HOME帧不能当作本次新帧。
         * EN: When drawing becomes forbidden, safely finish or cancel the old batch. A HOME
         *     frame started before waking is not the new wake frame.
         */
        if ((s_ui.target != s_ui.current) || (can_render != APP_ENABLED) ||
            ((phase == APP_SCREEN_PHASE_WAKING) && (s_ui.frame.screen_wake_frame != APP_ENABLED)))
        {
            status = ui_render_cancel();

            if ((status != STATUS_OK) && (status != STATUS_NO_DATA))
            {
                REPORT_IF_ERROR(status);
            }
        }

        ui_render_step();
        status = ui_render_get_result(&result);

        if (status == STATUS_BUSY)
        {
            return;
        }

        s_ui.frame_active = APP_DISABLED;
        now_ms = bsp_systick_getTick();

        if (status != STATUS_OK)
        {
            ui_core_retry(status, now_ms);
            return;
        }

#if UI_DEBUG_ENABLE && DEBUG_ENABLE && DEBUG_LOG_ENABLE && \
    (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_DEBUG) && DEBUG_LOG_UI_RENDER_ENABLE
        {
            static uint32_t last_frame_log_ms;
            if ((result.frame_id == 1U) || (result.outcome != UI_RENDER_COMPLETE) ||
                ((uint32_t)(now_ms - last_frame_log_ms) >= DEBUG_LOG_FRAME_PERIOD_MS))
            {
                last_frame_log_ms = now_ms;
                DEBUG_LOG_D(UI_RENDER,
                    "page=%s frame=%lu mode=%s regions=%u outcome=%u status=%s "
                    "rows=%u pixels=%lu elapsed_ms=%lu",
                    s_ui.frame.page->name,
                    (unsigned long)result.frame_id,
                    (s_ui.frame.region_count == 0U) ? "FULL" : "PARTIAL",
                    (unsigned int)((s_ui.frame.region_count == 0U) ? 1U : s_ui.frame.region_count),
                    (unsigned int)result.outcome,
                    status_to_string(result.status),
                    (unsigned int)result.rows_sent,
                    (unsigned long)result.pixels_sent,
                    (unsigned long)result.elapsed_ms);
            }
        }
#endif

        /*
         * 核对结果确实属于当前批次，再区分成功、取消与故障；
         * 完整帧还要校验像素总数，防止不完整画面获得成功基准。
         * EN: Match the active batch ID before accepting completion/cancellation. Full frames
         *     also require the expected pixel count before establishing a successful baseline.
         */
        if ((result.frame_id != s_ui.active_frame_id) || (result.status != STATUS_OK) ||
            ((result.outcome != UI_RENDER_COMPLETE) && (result.outcome != UI_RENDER_CANCELLED)))
        {
            status = (result.status == STATUS_OK) ? STATUS_ERROR : result.status;

            ui_core_retry(status, now_ms);
            return;
        }

        if (result.outcome == UI_RENDER_COMPLETE)
        {
            if ((s_ui.frame.region_count == 0U) &&
                (result.pixels_sent != (uint32_t)DRV_LCD_WIDTH * DRV_LCD_HEIGHT))
            {
                ui_core_retry(STATUS_ERROR, now_ms);
                return;
            }

#if DEBUG_ENABLE && DEBUG_LOG_ENABLE && (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_ERROR)
            if (s_ui_log_fault != STATUS_OK)
            {
                DEBUG_LOG_I(UI_CORE,
                    "page=%s state=RECOVERED frame=%lu",
                    s_ui.frame.page->name,
                    (unsigned long)result.frame_id);
                s_ui_log_fault = STATUS_OK;
            }
#endif
            if ((s_ui.current == s_ui.target) && (s_ui.frame.page == s_pages[s_ui.current]) &&
                (can_render == APP_ENABLED))
            {
                s_ui.base_valid = APP_ENABLED;

                /*
                 * 只有本次唤醒启动的 HOME 整屏完整发送后，才通知 APP 恢复背光。
                 * 随后记录输入就绪边界，过滤唤醒之前或同毫秒产生的旧样本。
                 * EN: Restore backlight through APP only after this wake sequence sends a
                 *     complete new HOME frame. Then set input readiness boundaries to reject
                 *     earlier or same-millisecond samples.
                 */
                if (phase == APP_SCREEN_PHASE_WAKING)
                {
                    if ((s_ui.current == UI_PAGE_HOME) && (s_ui.frame.region_count == 0U) &&
                        (s_ui.frame.screen_wake_frame == APP_ENABLED))
                    {
                        status = app_control_screen_finish_wake(now_ms);

                        if (status != STATUS_OK)
                        {
                            ui_core_retry(status, now_ms);
                            return;
                        }

                        now_ms = bsp_systick_getTick();

                        s_ui.page_ready = APP_ENABLED;
                        s_ui.page_ready_ms = now_ms;
                        s_ui.navigation_enabled = APP_ENABLED;
                        s_ui.navigation_ready_ms = now_ms;
                        s_ui.redraw = APP_DISABLED;

                        return;
                    }
                }
                else
                {
                    if (s_ui.page_ready != APP_ENABLED)
                    {
                        DEBUG_LOG_I(UI_CORE, "page=%s state=READY", s_pages[s_ui.current]->name);
                        s_ui.page_ready = APP_ENABLED;
                        s_ui.page_ready_ms = now_ms;
                    }

                    if (s_ui.navigation_enabled != APP_ENABLED)
                    {
                        s_ui.navigation_enabled = APP_ENABLED;
                        s_ui.navigation_ready_ms = now_ms;
                    }
                }
            }
        }
        else
        {
            s_ui.redraw = APP_ENABLED;
            s_ui.base_valid = APP_DISABLED;
        }
    }

    /*
     * renderer是唯一像素发送者。
     * 不使用包含面板事务/UNKNOWN的Driver总busy判断静默。
     * EN: The renderer is the sole runtime pixel sender. Do not infer UI quiet from the broader
     *     Driver busy state, which also covers panel transactions or UNKNOWN.
     */
    app_control_screen_set_ui_quiet((ui_render_is_busy() == RESET) ? APP_ENABLED : APP_DISABLED);

    if (can_render != APP_ENABLED)
    {
        return;
    }

    /*
     * 此时旧帧已释放，按 leave → 切换对象 → enter 执行页面生命周期。
     * 清除就绪/比较基准并请求首帧全刷，页面缓存可在后续安全重建。
     * EN: The old frame is released: run leave, commit the page, then enter. Clear
     *     readiness/baseline and request a full first frame before rebuilding page caches.
     */
    if (s_ui.current != s_ui.target)
    {
        ui_core_cancel_capture();

        if (s_pages[s_ui.current]->leave != 0)
        {
            s_pages[s_ui.current]->leave();
        }

        DEBUG_LOG_I(UI_CORE,
            "page from=%s to=%s",
            s_pages[s_ui.current]->name,
            s_pages[s_ui.target]->name);
        s_ui.current = s_ui.target;
        s_ui.page_ready = APP_DISABLED;
        s_ui.redraw = APP_ENABLED;
        s_ui.base_valid = APP_DISABLED;

        if (s_pages[s_ui.current]->enter != 0)
        {
            s_pages[s_ui.current]->enter();
        }

        now_ms = bsp_systick_getTick();

        s_ui.last_check_ms = now_ms - UI_REFRESH_MIN_INTERVAL_MS;
    }

    now_ms = bsp_systick_getTick();

    /*
     * 重试等待和普通刷新间隔都使用无符号毫秒差，允许 SysTick 回绕。
     * 等待期间只返回，不插入阻塞延时；唤醒帧绕过普通刷新限频。
     * EN: Retry and ordinary refresh timing use unsigned millisecond differences to tolerate
     *     SysTick wraparound. Return instead of delaying; wake frames bypass ordinary
     *     throttling.
     */
    if (s_ui.retry_wait == APP_ENABLED)
    {
        if ((uint32_t)(now_ms - s_ui.retry_since_ms) < UI_RENDER_RETRY_INTERVAL_MS)
        {
            return;
        }

        s_ui.retry_wait = APP_DISABLED;
    }

    if (ui_render_is_busy() != RESET)
    {
        return;
    }

    if ((phase != APP_SCREEN_PHASE_WAKING) &&
        ((uint32_t)(now_ms - s_ui.last_check_ms) < UI_REFRESH_MIN_INTERVAL_MS))
    {
        return;
    }

    s_ui.last_check_ms = now_ms;

    /*
     * 在主循环中取得候选传感与控制副本，获取状态单独保存。
     * 数据无变化时直接返回；不会以固定周期重复发送相同画面。
     * EN: Capture candidate sensor/control copies with their getter statuses. Unchanged display
     *     data returns without periodically resending identical pixels.
     */
    memset(&next, 0, sizeof(next));

    next.sensor_status = app_sensor_get_snapshot(now_ms, &next.sensor);

    next.control_status = app_control_get_state(&next.control);

    /*
     * 仅在已有完整成功基准、页面已就绪且未显式要求重绘时比较快照。
     * 发送中或故障后的部分画面不能作为局部比较基准。
     * EN: Compare against a complete successful baseline only when ready and no forced redraw is
     *     pending. In-flight or failed partial images are not valid baselines.
     */
    if ((s_ui.base_valid == APP_ENABLED) && (s_ui.page_ready == APP_ENABLED) &&
        (s_ui.redraw != APP_ENABLED) &&
        (ui_core_model_same(&next, &s_ui.frame.model) == APP_ENABLED))
    {
        return;
    }

    memset(&frame, 0, sizeof(frame));
    full_frame = APP_ENABLED;

#if UI_PARTIAL_REFRESH_ENABLE
    if ((s_ui.base_valid == APP_ENABLED) && (s_ui.page_ready == APP_ENABLED) &&
        (s_ui.redraw != APP_ENABLED) && (phase != APP_SCREEN_PHASE_WAKING) &&
        (s_pages[s_ui.current]->dirty_regions != 0))
    {
        /*
         * 在 prepare 前做无副作用比较，保留旧帧缓存供比较使用。
         * 为公共顶栏预留一个矩形；页面比较失败或容量不足时回退全刷。
         * EN: Compare without side effects before prepare overwrites old caches. Reserve one
         *     rectangle for the common bar and fall back to full refresh on comparison/capacity
         *     errors.
         */
        status = s_pages[s_ui.current]->dirty_regions(&s_ui.frame.model,
            &next,
            frame.regions,
            UI_RENDER_MAX_REGIONS - 1U,
            &frame.region_count);

        if ((status == STATUS_OK) && (frame.region_count < UI_RENDER_MAX_REGIONS))
        {
            full_frame = APP_DISABLED;
        }
        else
        {
            DEBUG_LOG_D(UI_CORE,
                "partial fallback status=%s regions=%u",
                status_to_string(status),
                (unsigned int)frame.region_count);
            frame.region_count = 0U;
        }
    }
#endif

    status = ui_core_prepare_statusbar(&next, &next_statusbar);

    if (status != STATUS_OK)
    {
        ui_core_retry(status, now_ms);
        return;
    }

    if (full_frame != APP_ENABLED)
    {
        if ((s_ui.current != UI_PAGE_CONTROL) &&
            (ui_core_statusbar_same(&next_statusbar, &s_ui.frame.statusbar) != APP_ENABLED))
        {
            /*
             * 完整内容区与顶栏都变化时合并全刷，避免两次重复设置边界。
             * EN: When both the complete body and common bar change, describe one full frame
             *     instead of setting two windows.
             */
            if ((frame.region_count == 1U) && (frame.regions[0].x == 0) &&
                (frame.regions[0].y == UI_STATUSBAR_HEIGHT_PX) &&
                (frame.regions[0].width == DRV_LCD_WIDTH) &&
                (frame.regions[0].height == DRV_LCD_HEIGHT - UI_STATUSBAR_HEIGHT_PX))
            {
                frame.region_count = 0U;
                full_frame = APP_ENABLED;
            }
            else
            {
                frame.regions[frame.region_count++] = s_ui_statusbar_layout.bounds;
            }
        }

        /*
         * 页面脏区已合并覆盖整屏时，统一使用FULL描述。
         * EN: Normalize a single rectangle covering the entire display to the FULL descriptor.
         */
        if ((frame.region_count == 1U) && (frame.regions[0].x == 0) && (frame.regions[0].y == 0) &&
            (frame.regions[0].width == DRV_LCD_WIDTH) &&
            (frame.regions[0].height == DRV_LCD_HEIGHT))
        {
            frame.region_count = 0U;
            full_frame = APP_ENABLED;
        }

        if ((full_frame != APP_ENABLED) && (frame.region_count == 0U))
        {
            /*
             * 已确认所有可见内容相同，只接纳内部元数据变化。
             * EN: When all visible content is unchanged, accept metadata updates without sending
             *     pixels.
             */
            s_ui.frame.model = next;
            return;
        }
    }

    /*
     * 确认实际需要发像素后才 prepare，一次生成本批次的页面内容。
     * 随后复制到持久 frame；所有分段都读取同一模型及同一份状态栏。
     * EN: Call prepare once only after deciding to send pixels, then freeze persistent frame
     *     data. Every slice reads the same model and status-bar content.
     */
    if (s_pages[s_ui.current]->prepare != 0)
    {
        status = s_pages[s_ui.current]->prepare(&next);

        if (status != STATUS_OK)
        {
            ui_core_retry(status, now_ms);
            return;
        }
    }

    s_ui.frame.page = s_pages[s_ui.current];
    s_ui.frame.model = next;
    s_ui.frame.statusbar = next_statusbar;
    s_ui.frame.region_count = frame.region_count;

    s_ui.frame.screen_wake_frame = ((phase == APP_SCREEN_PHASE_WAKING) &&
                                       (s_ui.current == UI_PAGE_HOME) && (frame.region_count == 0U))
                                       ? APP_ENABLED
                                       : APP_DISABLED;

    frame.draw = ui_core_draw;
    frame.context = &s_ui.frame;
    frame.frame_id = s_ui.next_frame_id;
    frame.background = s_ui.frame.page->background;

    /*
     * 启动任何新帧前撤销静默。
     * EN: Revoke the quiet indication before starting any new frame.
     */
    app_control_screen_set_ui_quiet(APP_DISABLED);

    status = ui_render_start(&frame);

    if (status != STATUS_OK)
    {
        s_ui.redraw = APP_ENABLED;
        s_ui.base_valid = APP_DISABLED;

        if (status != STATUS_BUSY)
        {
            ui_core_retry(status, now_ms);
        }

        return;
    }

    s_ui.active_frame_id = frame.frame_id;
    ++s_ui.next_frame_id;

    s_ui.frame_active = APP_ENABLED;
    s_ui.base_valid = APP_DISABLED;
    s_ui.redraw = APP_DISABLED;
}
