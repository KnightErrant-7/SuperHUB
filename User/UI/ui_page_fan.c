/**
 * @file ui_page_fan.c
 * 风扇控制页。复用 APP 曲线计算，页面只准备和绘制可见状态。
 * EN: Fan page. Reuse APP curve calculations and prepare/draw presentation values only.
 */

#include "ui_page.h"
#include "ui_draw.h"
#include "ui_config.h"
#include "ui_render.h"
#include "app_config.h"

#include <stdio.h>

enum
{
    UI_FAN_MODE_COUNT = 3,
    UI_FAN_CURVE_COUNT = 2,

    UI_FAN_MODE_Y = 52,

    UI_FAN_SECOND_Y = UI_FAN_MODE_Y + UI_FAN_BUTTON_HEIGHT_PX + 8U,

    UI_FAN_GRAPH_Y = UI_FAN_SECOND_Y + UI_FAN_BUTTON_HEIGHT_PX + 8U,

    UI_FAN_GRAPH_BOTTOM = 232,

    UI_FAN_PLOT_LEFT = 44,
    UI_FAN_PLOT_WIDTH = 180,
    UI_FAN_PLOT_TOP = UI_FAN_GRAPH_Y + 32U,
    UI_FAN_PLOT_BOTTOM = 210
};

/*
 * 绘制和点击命中共用这些矩形。
 * EN: Share these rectangles between drawing and hit testing.
 */
static const struct
{
    ui_rect_t bounds;
    app_fan_mode_t mode;
    const char *text;
} s_fan_modes[UI_FAN_MODE_COUNT] = {
    { { 8, UI_FAN_MODE_Y, 68U, UI_FAN_BUTTON_HEIGHT_PX }, APP_FAN_MODE_ALWAYS_OFF, "OFF" },
    { { 86, UI_FAN_MODE_Y, 68U, UI_FAN_BUTTON_HEIGHT_PX }, APP_FAN_MODE_AUTO, "AUTO" },
    { { 164, UI_FAN_MODE_Y, 68U, UI_FAN_BUTTON_HEIGHT_PX }, APP_FAN_MODE_ALWAYS_ON, "MAX" }
};

static const struct
{
    ui_rect_t bounds;
    app_fan_curve_t curve;
    const char *text;
} s_fan_curves[UI_FAN_CURVE_COUNT] = {
    { { 8, UI_FAN_SECOND_Y, 108U, UI_FAN_BUTTON_HEIGHT_PX }, APP_FAN_CURVE_QUIET, "安静" },
    { { 124, UI_FAN_SECOND_Y, 108U, UI_FAN_BUTTON_HEIGHT_PX }, APP_FAN_CURVE_AGGRESSIVE, "强劲" }
};

static const ui_rect_t s_fan_manual_bounds = { 8, UI_FAN_SECOND_Y, 224U, UI_FAN_BUTTON_HEIGHT_PX };

static const ui_rect_t s_fan_graph_bounds = { 8,
    UI_FAN_GRAPH_Y,
    224U,
    UI_FAN_GRAPH_BOTTOM - UI_FAN_GRAPH_Y };

/*
 * prepare更新，整帧期间只读。
 * 这里只保存占空比，不保存RGB565像素。
 * [0]升温分支，[1]降温分支，共360字节。
 * EN: Updated by prepare and frozen during a frame. Store only two 180-column PWM tables, not
 *     RGB565 pixels: branch 0 for heating and branch 1 for cooling, 360 bytes total.
 */
static uint8_t s_fan_curve_pwm[2][UI_FAN_PLOT_WIDTH];
static uint8_t s_fan_plot_valid = APP_DISABLED;

static ui_draw_statusbar_content_t s_fan_status;

/*
 * 温度刻度只保存数字，℃单位单独显示。
 * EN: Cache temperature numbers only; draw the Celsius unit separately.
 */
static char s_fan_temperature_text[UI_FAN_GRAPH_X_DIVISIONS + 1U][4];

/*
 * 本帧运行点。
 * X为-1表示该点无效或超出温度轴范围。
 * 两点使用同一个实际输出Y坐标。
 * EN: Markers for this frame. X=-1 means invalid or outside the temperature axis; both points
 *     use the same actual-output Y coordinate.
 */
typedef struct
{
    int16_t actual_x;
    int16_t effective_x;
    int16_t y;
} ui_fan_marker_t;

static ui_fan_marker_t s_fan_marker = { -1, -1, 0 };

/*
 * 实现在plot_y之后，prepare提前调用，因此保留此声明。
 * EN: prepare calls this helper before its definition below plot_y, so a forward declaration is
 *     required.
 */
static void ui_page_fan_make_marker(const ui_model_t *model, ui_fan_marker_t *marker);

/**
 * @brief 检查触点是否位于按钮内部，边界采用左闭右开。
 * EN: Hit-test button bounds with half-open edges.
 */
static uint8_t ui_page_fan_hit(const ui_rect_t *rect, uint16_t x, uint16_t y)
{
    return (((int32_t)x >= rect->x) && ((int32_t)y >= rect->y) &&
               ((int32_t)x < (int32_t)rect->x + rect->width) &&
               ((int32_t)y < (int32_t)rect->y + rect->height))
               ? APP_ENABLED
               : APP_DISABLED;
}

/**
 * @brief 判断控件是否与当前画布相交，减少无关分段绘图。
 * EN: Test widget/view intersection to skip unrelated slice work.
 */
static uint8_t ui_page_fan_visible(const ui_canvas_t *canvas, const ui_rect_t *rect)
{
    return (((int32_t)canvas->x < (int32_t)rect->x + rect->width) &&
               ((int32_t)canvas->y < (int32_t)rect->y + rect->height) &&
               ((int32_t)canvas->x + canvas->width > rect->x) &&
               ((int32_t)canvas->y + canvas->height > rect->y))
               ? APP_ENABLED
               : APP_DISABLED;
}

/**
 * @brief 在固定槽内水平对齐、垂直居中；文字顶部仍由字模决定。
 * EN: Apply horizontal alignment and vertical centering inside the slot; retain the font
 *     bitmap's own top padding.
 */
static status_t ui_page_fan_text(ui_canvas_t *canvas,
    const ui_rect_t *rect,
    ui_text_align_t align,
    uint16_t color,
    const char *value)
{
    return ui_draw_text(canvas, rect, value, UI_FONT_DETAIL, color, align);
}

/**
 * @brief 绘制模式或曲线按钮，选中态由本帧模型决定。
 * EN: Draw mode/profile buttons with selection derived from this frame's model.
 */
static status_t ui_page_fan_button(ui_canvas_t *canvas,
    const ui_rect_t *bounds,
    const char *text,
    uint8_t selected)
{
    ui_draw_box_style_t style = { 8U,
        1U,
        UI_COLOR_CARD_BORDER_IDLE,
        UI_COLOR_CARD_BACKGROUND,
        UI_DRAW_FILL_SOLID };

    ui_rect_t text_bounds = *bounds;

    if (ui_page_fan_visible(canvas, bounds) != APP_ENABLED)
    {
        return STATUS_OK;
    }

    if (selected == APP_ENABLED)
    {
        style.border_color = UI_COLOR_FAN_ACCENT;
        style.fill_color = UI_COLOR_FAN_SELECTED_BACKGROUND;
    }

    RETURN_IF_ERROR(ui_draw_box(canvas, bounds, &style));

    text_bounds.x += 4;
    text_bounds.width -= 8U;

    return ui_page_fan_text(canvas,
        &text_bounds,
        UI_TEXT_ALIGN_CENTER,
        (selected == APP_ENABLED) ? UI_COLOR_TEXT_PRIMARY : UI_COLOR_TEXT_SECONDARY,
        text);
}

/**
 * @brief 帧开始前生成刻度、运行点和升降温曲线缓存，发送中保持不变。
 * EN: Prepare axis labels, markers and heating/cooling PWM caches before transmission.
 */
static status_t ui_page_fan_prepare(const ui_model_t *model)
{
    uint16_t column;
    uint16_t temperature_c;
    uint16_t temperature_decic;
    uint8_t i;
    int written;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (model == 0)
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 先废弃曲线有效标志，再准备当前帧；只有全部计算成功才重新置有效。
     * 失败的半份缓存不会作为可绘制曲线发布。
     * EN: Invalidate the curve before preparing this frame and publish validity only after all
     *     calculations succeed, so a partly prepared cache is never displayed.
     */
    s_fan_plot_valid = APP_DISABLED;

    RETURN_IF_ERROR(ui_model_prepare_statusbar(model, &s_fan_status));

    for (i = 0U; i <= UI_FAN_GRAPH_X_DIVISIONS; ++i)
    {
        temperature_c = (uint16_t)(UI_FAN_GRAPH_MIN_C + (UI_FAN_GRAPH_MAX_C - UI_FAN_GRAPH_MIN_C) *
                                                            i / UI_FAN_GRAPH_X_DIVISIONS);

        written = snprintf(s_fan_temperature_text[i],
            sizeof(s_fan_temperature_text[i]),
            "%u",
            (unsigned int)temperature_c);

        if ((written < 0) || ((size_t)written >= sizeof(s_fan_temperature_text[i])))
        {
            return STATUS_INVALID_PARAM;
        }
    }

    /*
     * 标记与曲线都在帧开始前准备，发送期间保持不变。
     * EN: Prepare markers and curve values before the frame starts; keep them frozen during
     *     transmission.
     */
    ui_page_fan_make_marker(model, &s_fan_marker);

    if (model->control_status != STATUS_OK)
    {
        return STATUS_OK;
    }

    if (model->control.fan_mode == APP_FAN_MODE_AUTO)
    {
        if ((model->control.fan_curve != APP_FAN_CURVE_QUIET) &&
            (model->control.fan_curve != APP_FAN_CURVE_AGGRESSIVE))
        {
            return STATUS_OK;
        }

        /*
         * 逐像素列换算温度，分别调用 APP 在停转和已运行状态下的基础 PWM 查询。
         * 两张表表达启停回差，横轴代表等效温度；基础曲线查询传0补偿，不平移曲线。
         * 数量/指定口/功率补偿统一表现为橙色运行点的X坐标变化，公式只由APP维护。
         * EN: Plot effective-temperature heating/cooling branches through the APP query with
         *     zero additions. Count/per-port/power additions move the orange marker along X,
         *     not the base curve; APP remains the only owner of control formulas.
         */
        for (column = 0U; column < UI_FAN_PLOT_WIDTH; ++column)
        {
            temperature_decic =
                (uint16_t)(UI_FAN_GRAPH_MIN_C * 10U +
                           ((uint32_t)(UI_FAN_GRAPH_MAX_C - UI_FAN_GRAPH_MIN_C) * 10U * column) /
                               (UI_FAN_PLOT_WIDTH - 1U));

            /*
             * 基础曲线不另加补偿，避免橙点的等效温度与曲线发生双重偏移。
             * EN: Keep additions out of the base query to avoid shifting both curve and marker.
             */
            RETURN_IF_ERROR(app_control_get_fan_base_pwm(model->control.fan_curve,
                temperature_decic,
                FAN_OFF,
                &s_fan_curve_pwm[0][column]));

            RETURN_IF_ERROR(app_control_get_fan_base_pwm(model->control.fan_curve,
                temperature_decic,
                FAN_PWM,
                &s_fan_curve_pwm[1][column]));
        }
    }
    else
    {
        if ((model->control.fan_mode != APP_FAN_MODE_ALWAYS_OFF) &&
            (model->control.fan_mode != APP_FAN_MODE_ALWAYS_ON))
        {
            return STATUS_OK;
        }

        /*
         * MAX始终画100%；OFF复用APP保护门限，按真实温度画启停回差。
         * 升温达到TRIGGER后为100%，降温高于RELEASE时保持100%，等于RELEASE时回到0%。
         * 两条支路表示保护记忆，实际运行点仍由模型的真实输出决定；不加入端口补偿。
         * EN: MAX stays at 100%. OFF plots APP's actual-temperature protection thresholds:
         *     heating reaches full output at TRIGGER; cooling holds full above RELEASE and
         *     stops at RELEASE. Branches show hysteresis; the marker uses actual output.
         */
        for (column = 0U; column < UI_FAN_PLOT_WIDTH; ++column)
        {
            if (model->control.fan_mode == APP_FAN_MODE_ALWAYS_OFF)
            {
                temperature_decic =
                    (uint16_t)(UI_FAN_GRAPH_MIN_C * 10U +
                               ((uint32_t)(UI_FAN_GRAPH_MAX_C - UI_FAN_GRAPH_MIN_C) * 10U * column) /
                                   (UI_FAN_PLOT_WIDTH - 1U));

                s_fan_curve_pwm[0][column] =
                    (temperature_decic >= APP_FAN_OFF_PROTECT_TRIGGER_DECIC) ? 100U : 0U;
                s_fan_curve_pwm[1][column] =
                    (temperature_decic > APP_FAN_OFF_PROTECT_RELEASE_DECIC) ? 100U : 0U;
            }
            else
            {
                s_fan_curve_pwm[0][column] = 100U;
                s_fan_curve_pwm[1][column] = 100U;
            }
        }
    }

    s_fan_plot_valid = APP_ENABLED;

    return STATUS_OK;
}

/**
 * @brief 仅接管有效单击，通过 APP 切换风扇模式或 AUTO 曲线。
 * EN: Claim supported clicks only and select fan mode or AUTO profile through APP.
 */
static status_t ui_page_fan_handle_touch(const app_touch_event_t *event,
    ui_page_input_result_t *result)
{
    app_control_state_t state;
    status_t status;
    uint8_t i;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((event == 0) || (result == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    result->claim = UI_PAGE_INPUT_IGNORED;
    result->redraw = APP_DISABLED;
    result->requested_page = UI_PAGE_COUNT;

    /*
     * 不接管方向手势，让core继续处理左右切页和顶部下拉。
     * 图表、手动状态条没有点击操作。
     * EN: Leave directional gestures to core for page navigation and pull-down. The graph and
     *     manual status strip are display-only.
     */
    if ((event->phase != APP_TOUCH_PHASE_ONCE) || (event->gesture != CST_GESTURE_CLICK))
    {
        return STATUS_OK;
    }

    for (i = 0U; i < UI_FAN_MODE_COUNT; ++i)
    {
        if (ui_page_fan_hit(&s_fan_modes[i].bounds, event->raw.x, event->raw.y) != APP_ENABLED)
        {
            continue;
        }

        result->claim = UI_PAGE_INPUT_CLAIMED;
        status = app_control_set_fan_mode(s_fan_modes[i].mode);

        /*
         * 成功时由模型变化决定区域；错误仍请求完整重绘。
         * EN: On success use model differences to select regions; on failure request a complete
         *     recovery redraw.
         */
        result->redraw = (status == STATUS_OK) ? APP_DISABLED : APP_ENABLED;
        return status;
    }

    for (i = 0U; i < UI_FAN_CURVE_COUNT; ++i)
    {
        if (ui_page_fan_hit(&s_fan_curves[i].bounds, event->raw.x, event->raw.y) != APP_ENABLED)
        {
            continue;
        }

        /*
         * 用当前APP策略判断，手动状态条不能命中隐藏按钮。
         * EN: Check the current APP mode so hidden curve buttons cannot activate under the
         *     manual status strip.
         */
        status = app_control_get_state(&state);

        if (status != STATUS_OK)
        {
            result->claim = UI_PAGE_INPUT_CLAIMED;
            result->redraw = APP_ENABLED;
            return status;
        }

        if (state.fan_mode != APP_FAN_MODE_AUTO)
        {
            return STATUS_OK;
        }

        result->claim = UI_PAGE_INPUT_CLAIMED;
        status = app_control_set_fan_curve(s_fan_curves[i].curve);
        result->redraw = (status == STATUS_OK) ? APP_DISABLED : APP_ENABLED;
        return status;
    }

    return STATUS_OK;
}

/**
 * @brief 手动模式显示实际运行状态及占空比，替代 AUTO 曲线选择按钮。
 * EN: Replace AUTO profile buttons with actual output state and percentage in manual modes.
 */
static status_t ui_page_fan_manual(ui_canvas_t *canvas, const ui_model_t *model)
{
    ui_draw_box_style_t style = { 8U,
        1U,
        UI_COLOR_CARD_BORDER_IDLE,
        UI_COLOR_CARD_BACKGROUND,
        UI_DRAW_FILL_SOLID };

    ui_rect_t dot = { 18, UI_FAN_SECOND_Y + (UI_FAN_BUTTON_HEIGHT_PX - 8U) / 2U, 8U, 8U };

    ui_rect_t label_bounds = { 36, UI_FAN_SECOND_Y, 72U, UI_FAN_BUTTON_HEIGHT_PX };

    ui_rect_t output_bounds = { 164, UI_FAN_SECOND_Y, 58U, UI_FAN_BUTTON_HEIGHT_PX };

    const char *label = "--";
    uint16_t color = UI_COLOR_WARNING;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((canvas == 0) || (model == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    if (ui_page_fan_visible(canvas, &s_fan_manual_bounds) != APP_ENABLED)
    {
        return STATUS_OK;
    }

    RETURN_IF_ERROR(ui_draw_box(canvas, &s_fan_manual_bounds, &style));

    if (s_fan_status.fan_state == UI_DRAW_SWITCH_ON)
    {
        color = UI_COLOR_ONLINE;

        label = (model->control.fan_output_state == FAN_MAX) ? "全速运行" : "运行";
    }
    else if (s_fan_status.fan_state == UI_DRAW_SWITCH_OFF)
    {
        color = UI_COLOR_SWITCH_OFF;
        label = "已停止";
    }

    style.radius = 4U;
    style.border_width = 0U;
    style.fill_color = color;

    RETURN_IF_ERROR(ui_draw_box(canvas, &dot, &style));

    RETURN_IF_ERROR(ui_page_fan_text(canvas,
        &label_bounds,
        UI_TEXT_ALIGN_LEFT,
        UI_COLOR_TEXT_SECONDARY,
        label));

    return ui_page_fan_text(canvas,
        &output_bounds,
        UI_TEXT_ALIGN_RIGHT,
        UI_COLOR_TEXT_PRIMARY,
        s_fan_status.fan_text);
}

/**
 * @brief 将 0～100% 占空比映射为屏幕 Y，向上表示输出增大。
 * EN: Map 0..100 percent PWM to screen Y, with higher output drawn upward.
 */
static int16_t ui_page_fan_plot_y(uint8_t pwm_percent)
{
    return (int16_t)(UI_FAN_PLOT_BOTTOM -
                     ((uint32_t)pwm_percent * (UI_FAN_PLOT_BOTTOM - UI_FAN_PLOT_TOP) + 50U) / 100U);
}

/**
 * @brief 温度映射到图表X坐标，单位0.1°C。
 * 超范围返回-1，不把越界温度伪装成边界温度。
 * EN: Map temperature in 0.1 C units to graph X. Return -1 outside the axis instead of
 *     presenting an out-of-range temperature as an endpoint.
 */
static int16_t ui_page_fan_plot_x(uint32_t temperature_decic)
{
    const uint32_t minimum = UI_FAN_GRAPH_MIN_C * 10U;
    const uint32_t maximum = UI_FAN_GRAPH_MAX_C * 10U;
    const uint32_t span = maximum - minimum;

    if ((temperature_decic < minimum) || (temperature_decic > maximum))
    {
        return -1;
    }

    return (int16_t)(UI_FAN_PLOT_LEFT +
                     ((temperature_decic - minimum) * (UI_FAN_PLOT_WIDTH - 1U) + span / 2U) / span);
}

/**
 * @brief 计算真实与补偿温度运行点，不修改页面全局缓存。
 * EN: Calculate actual/compensated markers without modifying page caches.
 *
 * @note 纯计算：既用于prepare，也用于比较，不触碰正在显示的标记缓存。
 * EN: Pure calculation shared by prepare and dirty comparison; never modify the marker cache
 *     used by the current frame.
 */
static void ui_page_fan_make_marker(const ui_model_t *model, ui_fan_marker_t *marker)
{
    app_control_fan_input_t input = { 0 };
    uint16_t compensation_decic;
    uint16_t actual_decic;
    uint8_t pwm_percent;
    uint8_t port;

    /*
     * 先将两点置为不可见，再逐步补全有效坐标。
     * 任何前置条件或补偿失败都不会残留上一次模型的点。
     * EN: Reset both markers to invisible before deriving valid coordinates, preventing stale
     *     points after invalid inputs or unavailable compensation.
     */
    marker->actual_x = -1;
    marker->effective_x = -1;
    marker->y = 0;

    if ((model == 0) || (model->control_status != STATUS_OK) ||
        (ui_model_ntc_valid(model) != APP_ENABLED))
    {
        return;
    }

    if ((model->control.fan_mode != APP_FAN_MODE_AUTO) &&
        (model->control.fan_mode != APP_FAN_MODE_ALWAYS_ON) &&
        (model->control.fan_mode != APP_FAN_MODE_ALWAYS_OFF))
    {
        return;
    }

    /*
     * 读取实际输出：停转也要在0%线上画温度点，OFF/MAX保留的CCR不能作为实际占空比。
     * OFF超温保护时输出为MAX，因此标记会随真实输出移到100%，不由用户模式推断。
     * EN: Keep a temperature marker at 0% when stopped; retained OFF/MAX CCR is not effective duty.
     *     OFF protection reports MAX output, so its marker moves to 100% without inferring duty
     *     from the selected user mode.
     */
    if (model->control.fan_output_state == FAN_OFF)
    {
        pwm_percent = 0U;
    }
    else if (model->control.fan_output_state == FAN_MAX)
    {
        pwm_percent = 100U;
    }
    else if (model->control.fan_output_state == FAN_PWM)
    {
        pwm_percent = model->control.fan_pwm_percent;
    }
    else
    {
        return;
    }

    if (pwm_percent > 100U)
    {
        return;
    }

    actual_decic = model->sensor.ntc.temperature_decic;

    /*
     * 两点共用实际输出Y；蓝点X为真实NTC，橙点X为含全部有效补偿的等效温度。
     * AUTO按等效温度启停/调速，橙点对应的升温或降温支路取决于当前回差状态。
     * 蓝点用于观察实测温度，不要求落在等效温度基础线上；不在UI修改实际输出。
     * EN: Share actual output Y. Blue X is measured NTC and orange X includes all valid additions.
     *     AUTO gates/interpolates on effective temperature; hysteresis selects its branch.
     *     Blue shows the physical reading and need not lie on that curve. UI never changes duty.
     */
    marker->actual_x = ui_page_fan_plot_x(actual_decic);
    marker->y = ui_page_fan_plot_y(pwm_percent);

    /*
     * OFF/MAX不使用任何温度补偿，只在真实NTC处画一个实心点。
     * AUTO停转时仍计算全部有效补偿，端口/功率变化也能移动橙点并请求曲线区刷新。
     * EN: OFF/MAX use one filled actual-NTC marker without additions. Stopped AUTO still derives
     *     all valid additions so port/power changes can move orange X and dirty the graph.
     */
    if (model->control.fan_mode != APP_FAN_MODE_AUTO)
    {
        marker->effective_x = marker->actual_x;
        return;
    }

    input.sensor = &model->sensor;
    input.ports_valid = APP_ENABLED;

    /*
     * 与main当前组装规则一致：
     * 排除上行，任一下行未知就暂停端口补偿。
     * EN: Match app_main's input assembly: exclude the upstream port and suspend port
     *     compensation if any downstream usage state is unknown.
     */
    for (port = 0U; port < APP_PORT_COUNT; ++port)
    {
        if (port == APP_PORT_UP_USB_C_VERTICAL)
        {
            continue;
        }

        if (model->sensor.ports[port].usage == APP_PORT_USAGE_ACTIVE)
        {
            input.active_ports_mask |= (uint8_t)(1U << port);
        }
        else if (model->sensor.ports[port].usage != APP_PORT_USAGE_IDLE)
        {
            input.ports_valid = APP_DISABLED;
        }
    }

    if (app_control_get_fan_compensation(model->control.fan_curve, &input, &compensation_decic) !=
        STATUS_OK)
    {
        /*
         * 补偿不可用时保留真实温度点，不阻塞整页绘制。
         * EN: Keep the actual-temperature marker when compensation is unavailable; drawing the
         *     page can still succeed.
         */
        return;
    }

    marker->effective_x = ui_page_fan_plot_x((uint32_t)actual_decic + compensation_decic);
}

/**
 * @brief 顶栏由core比较；页面按按钮区/曲线区收集变化，均使用全屏坐标。
 * EN: core compares the common bar. This page collects button and graph bands using full-screen
 *     coordinates.
 */
static status_t ui_page_fan_dirty_regions(const ui_model_t *previous,
    const ui_model_t *next,
    ui_rect_t *regions,
    uint8_t capacity,
    uint8_t *count)
{
    static const uint16_t edges[] = { UI_STATUSBAR_HEIGHT_PX, UI_FAN_GRAPH_Y, DRV_LCD_HEIGHT };

    const app_control_state_t *a;
    const app_control_state_t *b;
    ui_fan_marker_t old_marker;
    ui_fan_marker_t new_marker;
    uint8_t buttons_changed;
    uint8_t graph_changed;
    uint8_t output_changed;
    uint8_t dirty_mask;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((previous == 0) || (next == 0) || (regions == 0) || (count == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    *count = 0U;
    a = &previous->control;
    b = &next->control;
    buttons_changed =
        ((previous->control_status != next->control_status) || (a->fan_mode != b->fan_mode) ||
            ((b->fan_mode == APP_FAN_MODE_AUTO) && (a->fan_curve != b->fan_curve)))
            ? APP_ENABLED
            : APP_DISABLED;

    output_changed =
        ((a->fan_output_state != b->fan_output_state) ||
            ((b->fan_output_state == FAN_PWM) && (a->fan_pwm_percent != b->fan_pwm_percent)))
            ? APP_ENABLED
            : APP_DISABLED;

    /*
     * 图表还显示当前百分比；手动状态条也显示实际输出。
     * EN: The graph shows the current percentage, and the manual status strip also shows actual
     *     output.
     */
    graph_changed = ((buttons_changed == APP_ENABLED) || (output_changed == APP_ENABLED))
                        ? APP_ENABLED
                        : APP_DISABLED;

    if ((b->fan_mode != APP_FAN_MODE_AUTO) && (output_changed == APP_ENABLED))
    {
        buttons_changed = APP_ENABLED;
    }

    if (graph_changed != APP_ENABLED)
    {
        /*
         * 温度或端口变化，只有标记的绘制坐标移动才重画曲线区。
         * EN: For temperature or port changes, redraw the graph only if the resulting marker
         *     coordinates change.
         */
        ui_page_fan_make_marker(previous, &old_marker);
        ui_page_fan_make_marker(next, &new_marker);
        graph_changed = ((old_marker.actual_x != new_marker.actual_x) ||
                            (old_marker.effective_x != new_marker.effective_x) ||
                            (((old_marker.actual_x >= 0) || (old_marker.effective_x >= 0)) &&
                                (old_marker.y != new_marker.y)))
                            ? APP_ENABLED
                            : APP_DISABLED;
    }

    dirty_mask = (uint8_t)(((buttons_changed == APP_ENABLED) ? 1U : 0U) |
                           ((graph_changed == APP_ENABLED) ? 2U : 0U));

    return ui_render_collect_bands(edges, 2U, dirty_mask, regions, capacity, count);
}

/**
 * @brief 叠加蓝色空心点和橙色实心点，重合时优先显示橙色点。
 * EN: Overlay hollow blue and filled orange markers, with orange taking priority on overlap.
 */
static status_t ui_page_fan_draw_marker(ui_canvas_t *canvas)
{
    ui_rect_t bounds;

    ui_draw_box_style_t style = { 2U,
        1U,
        UI_COLOR_FAN_ACTUAL_POINT,
        UI_COLOR_CARD_BACKGROUND,
        UI_DRAW_FILL_NONE };

    /*
     * 实际温度：5×5蓝色空心圈。
     * EN: Actual temperature: a 5x5 blue hollow marker.
     */
    if ((s_fan_marker.actual_x >= 0) && (s_fan_marker.actual_x != s_fan_marker.effective_x))
    {
        bounds = (ui_rect_t){ s_fan_marker.actual_x - 2, s_fan_marker.y - 2, 5U, 5U };

        RETURN_IF_ERROR(ui_draw_box(canvas, &bounds, &style));
    }

    /*
     * 补偿温度：5×5橙色实心点；重合时只显示此点。
     * EN: Compensated temperature: a 5x5 orange filled marker; it takes precedence when both
     *     markers coincide.
     */
    if (s_fan_marker.effective_x >= 0)
    {
        bounds = (ui_rect_t){ s_fan_marker.effective_x - 2, s_fan_marker.y - 2, 5U, 5U };

        style.radius = 2U;
        style.border_width = 0U;
        style.fill_color = UI_COLOR_FAN_EFFECTIVE_POINT;
        style.fill_mode = UI_DRAW_FILL_SOLID;

        RETURN_IF_ERROR(ui_draw_box(canvas, &bounds, &style));
    }

    return STATUS_OK;
}

/**
 * @brief 绘制坐标轴、网格、两条回差曲线及冻结运行点。
 * EN: Draw axes, grid, both hysteresis branches and frozen operating markers.
 */
static status_t ui_page_fan_graph(ui_canvas_t *canvas, const ui_model_t *model)
{
    static const char *const y_labels[3] = { "100", "50", "0" };

    ui_draw_box_style_t style = { 10U,
        1U,
        UI_COLOR_CARD_BORDER_IDLE,
        UI_COLOR_CARD_BACKGROUND,
        UI_DRAW_FILL_SOLID };

    ui_rect_t text_bounds = { 84, UI_FAN_GRAPH_Y + 4, 72U, 20U };

    ui_text_align_t align;
    uint16_t temperature_c;
    uint16_t column;
    uint16_t color;
    uint16_t length;

    uint8_t i;
    uint8_t percent;
    uint8_t pass;
    uint8_t branch;
    uint8_t dashed_step;

    int16_t dash_bottom;
    int16_t dash_top;
    int16_t x;
    int16_t y;
    int16_t previous_y;
    int16_t top;
    int16_t zero_y = ui_page_fan_plot_y(0U);
    int16_t full_y = ui_page_fan_plot_y(100U);

    if (ui_page_fan_visible(canvas, &s_fan_graph_bounds) != APP_ENABLED)
    {
        return STATUS_OK;
    }

    RETURN_IF_ERROR(ui_draw_box(canvas, &s_fan_graph_bounds, &style));

    /*
     * 标题以屏幕中心x=120水平居中。
     * EN: Center the title at screen X=120.
     */
    RETURN_IF_ERROR(ui_page_fan_text(canvas,
        &text_bounds,
        UI_TEXT_ALIGN_CENTER,
        UI_COLOR_TEXT_SECONDARY,
        "温控曲线"));

    text_bounds = (ui_rect_t){ 164, UI_FAN_GRAPH_Y + 4, 58U, 20U };

    RETURN_IF_ERROR(ui_page_fan_text(canvas,
        &text_bounds,
        UI_TEXT_ALIGN_RIGHT,
        UI_COLOR_TEXT_PRIMARY,
        s_fan_status.fan_text));

    /*
     * 左侧按“纵轴/横轴”提示单位：
     * PWM占空比% / 温度℃，不表示曲线斜率。
     * EN: The label lists vertical/horizontal units: PWM percent / degrees Celsius. It is not a
     *     slope value.
     */
    text_bounds = (ui_rect_t){ 18, UI_FAN_GRAPH_Y + 4, 50U, 20U };

    RETURN_IF_ERROR(ui_page_fan_text(canvas,
        &text_bounds,
        UI_TEXT_ALIGN_LEFT,
        UI_COLOR_TEXT_SECONDARY,
        "%/" UI_TEXT_CELSIUS_UTF8));

    RETURN_IF_ERROR(ui_canvas_draw_hline(canvas,
        UI_FAN_PLOT_LEFT,
        ui_page_fan_plot_y(50U),
        UI_FAN_PLOT_WIDTH,
        UI_COLOR_FAN_GRID));

    for (i = 0U; i <= UI_FAN_GRAPH_X_DIVISIONS; ++i)
    {
        temperature_c = (uint16_t)(UI_FAN_GRAPH_MIN_C + (UI_FAN_GRAPH_MAX_C - UI_FAN_GRAPH_MIN_C) *
                                                            i / UI_FAN_GRAPH_X_DIVISIONS);

        x = ui_page_fan_plot_x((uint32_t)temperature_c * 10U);

        if ((i != 0U) && (i != UI_FAN_GRAPH_X_DIVISIONS))
        {
            RETURN_IF_ERROR(ui_canvas_draw_vline(canvas,
                x,
                full_y,
                (uint16_t)(zero_y - full_y + 1),
                UI_COLOR_FAN_GRID));
        }

        text_bounds = (ui_rect_t){ x - 12, 216, 24U, 15U };

        align = UI_TEXT_ALIGN_CENTER;

        if (i == 0U)
        {
            text_bounds.x = x;
            align = UI_TEXT_ALIGN_LEFT;
        }
        else if (i == UI_FAN_GRAPH_X_DIVISIONS)
        {
            text_bounds.x = x - 23;
            align = UI_TEXT_ALIGN_RIGHT;
        }

        RETURN_IF_ERROR(ui_page_fan_text(canvas,
            &text_bounds,
            align,
            UI_COLOR_TEXT_SECONDARY,
            s_fan_temperature_text[i]));
    }

    RETURN_IF_ERROR(ui_canvas_draw_vline(canvas,
        UI_FAN_PLOT_LEFT,
        full_y,
        (uint16_t)(zero_y - full_y + 1),
        UI_COLOR_TEXT_SECONDARY));

    RETURN_IF_ERROR(ui_canvas_draw_hline(canvas,
        UI_FAN_PLOT_LEFT,
        zero_y,
        UI_FAN_PLOT_WIDTH,
        UI_COLOR_TEXT_SECONDARY));

    for (i = 0U; i < 3U; ++i)
    {
        percent = (uint8_t)(100U - 50U * i);

        text_bounds = (ui_rect_t){ 10, ui_page_fan_plot_y(percent) - 7, 28U, 15U };

        RETURN_IF_ERROR(ui_page_fan_text(canvas,
            &text_bounds,
            UI_TEXT_ALIGN_RIGHT,
            UI_COLOR_TEXT_SECONDARY,
            y_labels[i]));
    }

    if (s_fan_plot_valid != APP_ENABLED)
    {
        return STATUS_OK;
    }

    /*
     * 先画灰色降温回差支路，再画强调色升温支路，重合时后者可见。
     * 降温支路水平方向每8列画4列；升温水平/斜坡段保留强调色实线。
     * OFF/AUTO的灰色回差竖线按Y分段，从X轴交点先画实线，再留空；绿色竖线保持实线。
     * EN: Draw cooling first, then accented heating. Cooling keeps four columns per eight-column
     *     horizontal dash period. Only gray OFF/AUTO steps use vertical dashes starting solid at
     *     the X-axis intersection; green heating steps/slopes/horizontals stay solid.
     */
    for (pass = 0U; pass < 2U; ++pass)
    {
        branch = (uint8_t)(1U - pass);

        color = (branch == 1U) ? UI_COLOR_TEXT_SECONDARY : UI_COLOR_FAN_ACCENT;

        previous_y = ui_page_fan_plot_y(s_fan_curve_pwm[branch][0]);

        for (column = 0U; column < UI_FAN_PLOT_WIDTH; ++column)
        {
            y = ui_page_fan_plot_y(s_fan_curve_pwm[branch][column]);

            /*
             * 用相邻列之间的纵向跨度连接曲线，并叠加配置线宽；
             * 只画独立像素会在 PWM 跳变较大时出现断线。
             * EN: Connect neighboring samples with their vertical span plus the configured
             *     stroke width, avoiding gaps where PWM changes abruptly.
             */
            top = (y < previous_y) ? y : previous_y;

            length = (uint16_t)(((y > previous_y) ? y - previous_y : previous_y - y) +
                                UI_FAN_CURVE_WIDTH_PX);

            /*
             * 仅灰色降温支路连接0%的跳变采用竖向虚线；绿色竖线及AUTO普通斜坡保持。
             * 必须在更新previous_y前判断；灰色竖线不受横向空隙过滤，改由下方按Y分段。
             * EN: Dash only zero-touching steps on the gray cooling branch, retaining green
             *     steps and ordinary AUTO slopes. Detect before updating previous_y, then bypass
             *     horizontal dash gaps and render the gray step with a Y-based pattern below.
             */
            dashed_step = ((branch == 1U) && (y != previous_y) &&
                              ((y == zero_y) || (previous_y == zero_y)))
                              ? APP_ENABLED
                              : APP_DISABLED;
            previous_y = y;

            if ((branch == 1U) && ((column % 8U) >= 4U) &&
                (dashed_step != APP_ENABLED))
            {
                continue;
            }

            /*
             * 加粗后的矩形也必须位于 0～100% 绘图区内；
             * 依次约束下界、上界和末端长度，使 0% 水平线不会落到横轴下方。
             * EN: Keep the thickened stroke inside the 0..100-percent plot. Clamp bottom, top
             *     and final length so the zero-percent line does not slip below its axis.
             */
            if ((top + (int16_t)length - 1) > zero_y)
            {
                top = zero_y - (int16_t)length + 1;
            }

            if (top < full_y)
            {
                top = full_y;
            }

            if ((top + (int16_t)length - 1) > zero_y)
            {
                length = (uint16_t)(zero_y - top + 1);
            }

            x = UI_FAN_PLOT_LEFT + (int16_t)column;

            if ((x + UI_FAN_CURVE_WIDTH_PX) > (UI_FAN_PLOT_LEFT + UI_FAN_PLOT_WIDTH))
            {
                x = UI_FAN_PLOT_LEFT + UI_FAN_PLOT_WIDTH - UI_FAN_CURVE_WIDTH_PX;
            }

            if (dashed_step == APP_ENABLED)
            {
                /*
                 * 以0%横轴为固定相位：向上画4px、空4px，交点包含在第一段中。
                 * 每次分片绘制都使用相同屏幕坐标，相位不随画布/DMA切片重新起算。
                 * 空段不覆盖背景，保留已绘制的网格；顶部不足4px时裁到实际连接范围。
                 * EN: Anchor at zero: draw four pixels upward, skip four, and repeat. The first
                 *     dash includes the axis intersection. Screen-coordinate phase survives DMA
                 *     slicing; gaps preserve the grid and the last dash clips to the step extent.
                 */
                for (dash_bottom = zero_y; dash_bottom >= top; dash_bottom -= 8)
                {
                    dash_top = dash_bottom - 3;
                    if (dash_top < top)
                    {
                        dash_top = top;
                    }

                    RETURN_IF_ERROR(ui_canvas_fill_rect(canvas,
                        x,
                        dash_top,
                        UI_FAN_CURVE_WIDTH_PX,
                        (uint16_t)(dash_bottom - dash_top + 1),
                        color));
                }
            }
            else
            {
                RETURN_IF_ERROR(
                    ui_canvas_fill_rect(canvas, x, top, UI_FAN_CURVE_WIDTH_PX, length, color));
            }
        }
    }

    return ui_page_fan_draw_marker(canvas);
}

/**
 * @brief 绘制标题与模式区，按 AUTO 或手动状态选择第二行内容。
 * EN: Draw title and modes, selecting AUTO profiles or a manual strip for the second row.
 */
static status_t ui_page_fan_draw(ui_canvas_t *canvas, const ui_model_t *model)
{
    const ui_rect_t title_bounds = { 38, 30, 72U, 20U };

    uint8_t i;
    uint8_t selected;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((canvas == 0) || (model == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    RETURN_IF_ERROR(ui_canvas_draw_mono_bitmap_ex(canvas,
        12,
        32,
        fan_18x18.width,
        fan_18x18.height,
        fan_18x18.data,
        (((uint32_t)fan_18x18.width + 7U) / 8U) * fan_18x18.height,
        UI_COLOR_TEMPERATURE_ICON,
        UI_COLOR_PAGE_BACKGROUND,
        UI_BACKGROUND_TRANSPARENT));

    RETURN_IF_ERROR(ui_page_fan_text(canvas,
        &title_bounds,
        UI_TEXT_ALIGN_LEFT,
        UI_COLOR_TEXT_PRIMARY,
        "风扇控制"));

    for (i = 0U; i < UI_FAN_MODE_COUNT; ++i)
    {
        selected = ((model->control_status == STATUS_OK) &&
                       (model->control.fan_mode == s_fan_modes[i].mode))
                       ? APP_ENABLED
                       : APP_DISABLED;

        RETURN_IF_ERROR(
            ui_page_fan_button(canvas, &s_fan_modes[i].bounds, s_fan_modes[i].text, selected));
    }

    if ((model->control_status == STATUS_OK) && (model->control.fan_mode == APP_FAN_MODE_AUTO))
    {
        for (i = 0U; i < UI_FAN_CURVE_COUNT; ++i)
        {
            selected =
                (model->control.fan_curve == s_fan_curves[i].curve) ? APP_ENABLED : APP_DISABLED;

            RETURN_IF_ERROR(ui_page_fan_button(canvas,
                &s_fan_curves[i].bounds,
                s_fan_curves[i].text,
                selected));
        }
    }
    else
    {
        RETURN_IF_ERROR(ui_page_fan_manual(canvas, model));
    }

    return ui_page_fan_graph(canvas, model);
}

/*
 * 完整页面描述，必须保留，供ui_core链接和注册。
 * EN: Keep the complete page descriptor: core links and registers this object.
 */
const ui_page_t g_ui_page_fan = { .id = UI_PAGE_FAN,
    .name = "FAN",
    .background = UI_COLOR_PAGE_BACKGROUND,

    .enter = 0,
    .leave = 0,
    .handle_touch = ui_page_fan_handle_touch,

    .draw = ui_page_fan_draw,
    .prepare = ui_page_fan_prepare,
    .dirty_regions = ui_page_fan_dirty_regions };