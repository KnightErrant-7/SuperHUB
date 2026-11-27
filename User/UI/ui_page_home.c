/**
 * @file ui_page_home.c
 * 五路端口主页。布局、状态、数值格式和整卡脏区在本页统一管理。
 * EN: Five-port HOME page. Own layout, presentation, numeric formatting and whole-card dirty
 *     regions.
 */

#include "ui_page.h"
#include "ui_draw.h"
#include "ui_config.h"

#include <stdio.h>
#include <string.h>

#define UI_HOME_VALUE_CAPACITY 16U

/*
 * 当前内部布局要求小卡至少108×64。
 * 修改字体或内部槽位后，可同步调整这项约束。
 * EN: The current internal layout requires small cards of at least 108x64 px. Revisit this
 *     constraint when changing fonts or internal slots.
 */
#if ((2U * UI_HOME_SIDE_MARGIN_PX + UI_HOME_COLUMN_GAP_PX + 216U) > DRV_LCD_WIDTH) || \
    (UI_HOME_CARD_HEIGHT_PX < 64U) ||                                                 \
    ((UI_STATUSBAR_HEIGHT_PX + UI_HOME_TOP_GAP_PX + 3U * UI_HOME_CARD_HEIGHT_PX +     \
         2U * UI_HOME_ROW_GAP_PX) > DRV_LCD_HEIGHT)
#error "Invalid HOME layout configuration"
#endif

enum
{
    UI_HOME_WIDE_WIDTH = DRV_LCD_WIDTH - 2U * UI_HOME_SIDE_MARGIN_PX,

    UI_HOME_SMALL_WIDTH = (UI_HOME_WIDE_WIDTH - UI_HOME_COLUMN_GAP_PX) / 2U,

    UI_HOME_FIRST_Y = UI_STATUSBAR_HEIGHT_PX + UI_HOME_TOP_GAP_PX,

    UI_HOME_ROW_STEP = UI_HOME_CARD_HEIGHT_PX + UI_HOME_ROW_GAP_PX
};

typedef enum
{
    UI_HOME_CARD_UNKNOWN = 0,
    UI_HOME_CARD_ACTIVE,
    UI_HOME_CARD_IDLE,
    UI_HOME_CARD_WARNING,
    UI_HOME_CARD_ALARM
} ui_home_card_state_t;

/*
 * 屏幕位置与采集数组顺序独立。
 * 所属INA用于读取设备级报警，不在UI重新计数。
 * EN: Screen placement is independent of sample-array order. The INA ID selects APP device
 *     alarms; UI does not count failures again.
 */
typedef struct
{
    app_port_id_t port;
    app_ina_device_id_t ina;

    ui_rect_t bounds;
    const tImage *icon;
    const char *title;
} ui_home_card_definition_t;

/*
 * 页面拥有字符串，不保存临时字符串指针。
 * EN: The page owns its strings rather than retaining temporary string pointers.
 */
typedef struct
{
    char power[UI_HOME_VALUE_CAPACITY];
    char voltage[UI_HOME_VALUE_CAPACITY];
    char current[UI_HOME_VALUE_CAPACITY];

    ui_home_card_state_t state;
} ui_home_card_view_t;

static const ui_home_card_definition_t s_home_definitions[APP_PORT_COUNT] = { /*
     * 竖插USB-A：右下。
     * EN: Vertical USB-A: bottom right.
     */
    { APP_PORT_DOWN_USB_A_VERTICAL,
        APP_INA_UP,
        { UI_HOME_SIDE_MARGIN_PX + UI_HOME_SMALL_WIDTH + UI_HOME_COLUMN_GAP_PX,
            UI_HOME_FIRST_Y + UI_HOME_ROW_STEP,
            UI_HOME_SMALL_WIDTH,
            UI_HOME_CARD_HEIGHT_PX },
        &USB_A_V_20x20,
        "" },

    /*
     * 横插USB-C：左上。
     * EN: Horizontal USB-C: top left.
     */
    { APP_PORT_DOWN_USB_C_HORIZONTAL,
        APP_INA_UP,
        { UI_HOME_SIDE_MARGIN_PX, UI_HOME_FIRST_Y, UI_HOME_SMALL_WIDTH, UI_HOME_CARD_HEIGHT_PX },
        &USB_C_H_20x20,
        "" },

    /*
     * 横插USB-A：左下。
     * EN: Horizontal USB-A: bottom left.
     */
    { APP_PORT_DOWN_USB_A_HORIZONTAL,
        APP_INA_DW,
        { UI_HOME_SIDE_MARGIN_PX,
            UI_HOME_FIRST_Y + UI_HOME_ROW_STEP,
            UI_HOME_SMALL_WIDTH,
            UI_HOME_CARD_HEIGHT_PX },
        &USB_A_H_20x20,
        "" },

    /*
     * 下行竖插USB-C：右上。
     * EN: Downstream vertical USB-C: top right.
     */
    { APP_PORT_DOWN_USB_C_VERTICAL,
        APP_INA_DW,
        { UI_HOME_SIDE_MARGIN_PX + UI_HOME_SMALL_WIDTH + UI_HOME_COLUMN_GAP_PX,
            UI_HOME_FIRST_Y,
            UI_HOME_SMALL_WIDTH,
            UI_HOME_CARD_HEIGHT_PX },
        &USB_C_V_20x20,
        "" },

    /*
     * UFP：底部宽卡片。
     * EN: UFP: the bottom wide card.
     */
    { APP_PORT_UP_USB_C_VERTICAL,
        APP_INA_DW,
        { UI_HOME_SIDE_MARGIN_PX,
            UI_HOME_FIRST_Y + 2U * UI_HOME_ROW_STEP,
            UI_HOME_WIDE_WIDTH,
            UI_HOME_CARD_HEIGHT_PX },
        &power_20x20,
        UI_HOME_UPSTREAM_TITLE }
};

/*
 * 除bounds以外，均为卡片内部相对坐标。
 * EN: All slots except bounds use card-relative coordinates.
 */
static const ui_draw_port_card_layout_t s_home_layout = {
    .bounds = { 0, 0, UI_HOME_SMALL_WIDTH, UI_HOME_CARD_HEIGHT_PX },

    .icon = { 8, 8, 20U, 20U },

    .indicator = { 92, 8, 8U, 8U },

    .title = { 36, 8, 20U, 15U },

    .power = { 30, 12, 56U, 21U },

    .voltage = { 8, 41, 45U, 15U },

    .current = { 55, 41, 45U, 15U }
};

/*
 * 左列图标/UFP，中列大字功率，右列小字V/I。
 * 圆点保持原位。
 * EN: Left column: icon/UFP; center: large power; right: smaller V/I. Keep the existing
 *     indicator location.
 */
static const ui_draw_port_card_layout_t s_home_upstream_layout = {
    .bounds = { 0, 0, UI_HOME_WIDE_WIDTH, UI_HOME_CARD_HEIGHT_PX },

    .icon = { 8, 8, 20U, 20U },

    .indicator = { UI_HOME_WIDE_WIDTH - 16U, 8, 8U, 8U },

    .title = { 8, 35, 36U, 21U },

    .power = { 48, (UI_HOME_CARD_HEIGHT_PX - 26U + 1U) / 2U, UI_HOME_WIDE_WIDTH - 136U, 26U },

    .voltage = { UI_HOME_WIDE_WIDTH - 86U, 9, 66U, 19U },

    .current = { UI_HOME_WIDE_WIDTH - 86U, 36, 66U, 19U }
};

static const ui_draw_port_card_alignment_t s_home_upstream_alignment = { .title =
                                                                             UI_TEXT_ALIGN_LEFT,
    .power = UI_TEXT_ALIGN_CENTER,
    .voltage = UI_TEXT_ALIGN_RIGHT,
    .current = UI_TEXT_ALIGN_RIGHT };

static const ui_draw_port_card_style_t s_home_active_style = {
    .box = { .radius = UI_PORT_CARD_RADIUS_PX,
        .border_width = UI_PORT_CARD_BORDER_PX,
        .border_color = UI_COLOR_CARD_BORDER_ACTIVE,
        .fill_color = UI_COLOR_CARD_BACKGROUND,
        .fill_mode = UI_DRAW_FILL_SOLID },

    .power_font = UI_FONT_POWER,
    .detail_font = UI_FONT_DETAIL,

    .title_color = UI_COLOR_TEXT_PRIMARY,
    .power_color = UI_COLOR_POWER_TEXT,
    .detail_color = UI_COLOR_DETAIL_TEXT,
    .icon_color = UI_COLOR_PORT_ICON_ACTIVE,
    .indicator_color = UI_COLOR_ONLINE,

    .icon_background_mode = UI_BACKGROUND_TRANSPARENT
};

/*
 * 只由prepare修改。
 * core消费完在途帧结果之前，不得再次调用prepare。
 * EN: Only prepare modifies these views. core must consume the in-flight result before invoking
 *     prepare again.
 */
static ui_home_card_view_t s_home_views[APP_PORT_COUNT];
static uint8_t s_home_prepared = APP_DISABLED;

/**
 * @brief 按端口定义选择小卡或 UFP 模板，并填入实际外框。
 * EN: Choose the small-card or UFP template and assign its configured screen bounds.
 *
 * @note 私有调用者保证index和layout有效。
 * EN: The private caller guarantees a valid index and output layout.
 */
static void ui_page_home_get_layout(uint8_t index, ui_draw_port_card_layout_t *layout)
{
    const ui_home_card_definition_t *definition = &s_home_definitions[index];

    /*
     * 上行卡使用独立模板。
     * 不再用旧逻辑覆盖其功率位置。
     * EN: Use the dedicated upstream template without overwriting its power position with the
     *     small-card rules.
     */
    if (definition->port == APP_PORT_UP_USB_C_VERTICAL)
    {
        *layout = s_home_upstream_layout;
        layout->bounds = definition->bounds;
        return;
    }

    /*
     * 四张小卡保留当前模板及计算规则。
     * EN: Keep the shared template and sizing rules for the four small cards.
     */
    *layout = s_home_layout;
    layout->bounds = definition->bounds;

    layout->indicator.x = (int16_t)(layout->bounds.width - 16U);

    layout->voltage.width = (layout->bounds.width - 18U) / 2U;

    layout->current.width = layout->voltage.width;
    layout->current.x = (int16_t)(layout->bounds.width - 8U - layout->current.width);
}

/**
 * @brief 将采样有效性、设备报警和端口使用状态转为卡片显示状态。
 * EN: Classify card appearance from sample validity, device alarms and port usage.
 */
static ui_home_card_state_t ui_page_home_classify(const ui_model_t *model,
    const ui_home_card_definition_t *definition,
    uint8_t valid)
{
    const app_sensor_port_t *port = &model->sensor.ports[definition->port];

    const uint8_t is_power =
        (definition->port == APP_PORT_UP_USB_C_VERTICAL) ? APP_ENABLED : APP_DISABLED;

    if (model->sensor_status != STATUS_OK)
    {
        /*
         * Power等待数据时也用黄色，不使用灰色。
         * EN: Waiting upstream data uses yellow rather than idle gray.
         */
        if ((is_power != APP_ENABLED) && (model->sensor_status == STATUS_NO_DATA))
        {
            return UI_HOME_CARD_UNKNOWN;
        }

        return UI_HOME_CARD_WARNING;
    }

    /*
     * 设备级报警优先。
     * EN: Device-level alarms take priority.
     */
    if (model->sensor.ina[definition->ina].alarm_active != APP_DISABLED)
    {
        return UI_HOME_CARD_ALARM;
    }

    if (valid != APP_ENABLED)
    {
        if ((is_power != APP_ENABLED) && (port->has_value != APP_ENABLED) &&
            (port->last_status == STATUS_NO_DATA))
        {
            return UI_HOME_CARD_UNKNOWN;
        }

        return UI_HOME_CARD_WARNING;
    }

    /*
     * Power有效时始终复用正常外观，0电流也不变灰。
     * 这里只选择显示样式，不改变APP中的usage。
     * EN: Valid upstream data always uses the normal active appearance, including zero current.
     *     This changes presentation only, never APP usage state.
     */
    if (is_power == APP_ENABLED)
    {
        return UI_HOME_CARD_ACTIVE;
    }

    /*
     * 仅唤醒展示窗口内暂用触发口的旧颜色；数值仍来自本帧真实采样。
     * 放在有效性/黄红报警及UFP规则之后，不能掩盖故障或改变上行卡行为。
     * prepare和脏区比较共用此函数，展示位到期也会触发整卡局部刷新。
     * EN: Hold only triggering downstream colors during wake; values remain current. Check
     *     validity, alarms and UFP first. Both prepare and dirty comparison use this function,
     *     so mask expiry repaints the card without waiting for fresh sensor data.
     */
    if ((model->control_status == STATUS_OK) &&
        ((model->control.screen_port_reveal_mask & (1U << definition->port)) != 0U))
    {
        return ((model->control.screen_port_previous_active_mask & (1U << definition->port)) != 0U)
                   ? UI_HOME_CARD_ACTIVE
                   : UI_HOME_CARD_IDLE;
    }

    /*
     * 四路下行端口继续使用原有规则。
     * EN: Keep the existing usage-based classification for downstream ports.
     */
    switch (port->usage)
    {
    case APP_PORT_USAGE_ACTIVE:
        return UI_HOME_CARD_ACTIVE;

    case APP_PORT_USAGE_IDLE:
        return UI_HOME_CARD_IDLE;

    default:
        return UI_HOME_CARD_UNKNOWN;
    }
}

/**
 * @brief 组合字体、边框、文字及图标颜色，不改变 APP 端口状态。
 * EN: Compose fonts, border and content colors without changing APP port state.
 */
static void ui_page_home_get_style(ui_home_card_state_t state,
    app_port_id_t port_id,
    ui_draw_port_card_style_t *style)
{
    uint16_t color = UI_COLOR_UNKNOWN;

    *style = s_home_active_style;

    /*
     * 分别设置功率、详情和标题字体。
     * 在颜色状态分支之前设置，
     * 保证等待/报警时也使用相同字号。
     * EN: Set power, detail and title fonts before selecting colors so waiting and alarm states
     *     retain the same sizes.
     */
    if (port_id == APP_PORT_UP_USB_C_VERTICAL)
    {
        style->power_font = UI_FONT_UPSTREAM_POWER;
        style->detail_font = UI_FONT_UPSTREAM_DETAIL;
        style->title_font = UI_FONT_UPSTREAM_TITLE;
        style->alignment = &s_home_upstream_alignment;
    }

    if (state == UI_HOME_CARD_ACTIVE)
    {
        return;
    }

    style->box.border_color = UI_COLOR_CARD_BORDER_IDLE;

    switch (state)
    {
    case UI_HOME_CARD_IDLE:
        color = UI_COLOR_TEXT_IDLE;
        break;

    case UI_HOME_CARD_WARNING:
        color = UI_COLOR_WARNING;
        style->box.border_color = UI_COLOR_WARNING;
        break;

    case UI_HOME_CARD_ALARM:
        color = UI_COLOR_ERROR;
        style->box.border_color = UI_COLOR_ERROR;
        break;

    default:
        break;
    }

    style->title_color = color;
    style->power_color = color;
    style->detail_color = color;
    style->icon_color = color;
    style->indicator_color = color;

    if (state == UI_HOME_CARD_ALARM)
    {
        style->title_color = UI_COLOR_TEXT_PRIMARY;
    }
}

/**
 * @brief milli_value单位为mV/mA/mW，输出V/A/W。
 * 按实际字模尺寸逐级减少小数位，不使用浮点格式化。
 * EN: Input units are mV/mA/mW and output units V/A/W. Reduce decimal places until the real
 *     glyph bounds fit, without floating-point formatting.
 */
static status_t ui_page_home_format_milli(int32_t milli_value,
    char unit,
    uint8_t max_decimals,
    const tFont *font,
    const ui_rect_t *area,
    char *text,
    size_t capacity)
{
    static const uint32_t divisors[] = { 1000U, 100U, 10U, 1U };

    static const uint32_t factors[] = { 1U, 10U, 100U, 1000U };

    ui_text_style_t text_style = { font,
        0U,
        0U,
        0U,
        UI_TEXT_ALIGN_LEFT,
        UI_BACKGROUND_TRANSPARENT };

    ui_text_size_t size;
    uint32_t magnitude;
    uint32_t rounded;
    uint32_t factor;
    uint8_t decimals;
    const char *sign;
    int written;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((font == 0) || (area == 0) || (text == 0) || (capacity == 0U) || (max_decimals > 3U))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 用无符号减法取得幅值，兼容INT32_MIN。
     * 不直接对有符号最小值取负。
     * EN: Obtain the magnitude with unsigned subtraction, including INT32_MIN; do not negate the
     *     minimum signed value.
     */
    magnitude = (milli_value < 0) ? (0U - (uint32_t)milli_value) : (uint32_t)milli_value;

    decimals = max_decimals;

    /*
     * 从允许的最高小数位开始尝试，先四舍五入并拼接单位，
     * 再用实际字模测量；宽或高放不下就降低精度重试。
     * EN: Try the highest allowed precision first: round, append the unit, then measure real
     *     glyphs. Reduce precision if either dimension cannot fit.
     */
    for (;;)
    {
        rounded = (magnitude + divisors[decimals] / 2U) / divisors[decimals];

        factor = factors[decimals];

        /*
         * 显示舍入后为0时，不显示负零。
         * EN: Do not display a minus sign when rounding produces zero.
         */
        sign = ((milli_value < 0) && (rounded != 0U)) ? "-" : "";

        if (decimals == 0U)
        {
            written = snprintf(text, capacity, "%s%lu%c", sign, (unsigned long)rounded, unit);
        }
        else
        {
            written = snprintf(text,
                capacity,
                "%s%lu.%0*lu%c",
                sign,
                (unsigned long)(rounded / factor),
                (int)decimals,
                (unsigned long)(rounded % factor),
                unit);
        }

        if ((written < 0) || ((size_t)written >= capacity))
        {
            return STATUS_INVALID_PARAM;
        }

        RETURN_IF_ERROR(ui_text_measure(&text_style, text, &size));

        if ((size.width <= area->width) && (size.height <= area->height))
        {
            return STATUS_OK;
        }

        if (decimals == 0U)
        {
            break;
        }

        --decimals;
    }

    /*
     * 整数仍放不下，用三条短横线表示显示容量不足。
     * 与采样无效的"--"区分，不截断高位数字。
     * EN: If even the integer cannot fit, show three dashes for display overflow. This differs
     *     from invalid-sample "--" and never truncates leading digits.
     */
    written = snprintf(text, capacity, "---%c", unit);

    if ((written < 0) || ((size_t)written >= capacity))
    {
        return STATUS_INVALID_PARAM;
    }

    RETURN_IF_ERROR(ui_text_measure(&text_style, text, &size));

    if ((size.width > area->width) || (size.height > area->height))
    {
        return STATUS_INVALID_PARAM;
    }

    return STATUS_OK;
}

/**
 * @brief 逐卡准备状态与数值字符串，所有卡片成功后才置准备完成标志。
 * EN: Prepare each card's state and numeric strings; mark ready only when all cards succeed.
 */
static status_t ui_page_home_prepare(const ui_model_t *model)
{
    ui_draw_port_card_layout_t layout;
    ui_draw_port_card_style_t style;
    uint8_t i;
    uint8_t valid;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (model == 0)
    {
        return STATUS_INVALID_PARAM;
    }

    s_home_prepared = APP_DISABLED;

    for (i = 0U; i < APP_PORT_COUNT; ++i)
    {
        const ui_home_card_definition_t *definition = &s_home_definitions[i];

        const app_sensor_port_t *port = &model->sensor.ports[definition->port];

        ui_home_card_view_t *view = &s_home_views[i];

        ui_page_home_get_layout(i, &layout);

        valid = ((model->sensor_status == STATUS_OK) && (port->has_value == APP_ENABLED) &&
                    (port->valid == APP_ENABLED) && (port->last_status == STATUS_OK))
                    ? APP_ENABLED
                    : APP_DISABLED;

        view->state = ui_page_home_classify(model, definition, valid);

        ui_page_home_get_style(view->state, definition->port, &style);

        /*
         * 无效采样保留未知占位，不能把通信失败格式化成 0 V/0 A/0 W。
         * 有效但空闲的端口仍显示真实数值，灰色仅由显示状态决定。
         * EN: Use unknown placeholders for invalid samples rather than presenting communication
         *     failures as zero measurements. Valid idle ports still display real values; their
         *     style supplies the gray color.
         */
        if (valid != APP_ENABLED)
        {
            memcpy(view->power, "--W", sizeof("--W"));
            memcpy(view->voltage, "--V", sizeof("--V"));
            memcpy(view->current, "--A", sizeof("--A"));
            continue;
        }

        RETURN_IF_ERROR(ui_page_home_format_milli(port->power_mw,
            'W',
            1U,
            style.power_font,
            &layout.power,
            view->power,
            sizeof(view->power)));

        RETURN_IF_ERROR(ui_page_home_format_milli(port->voltage_mv,
            'V',
            3U,
            style.detail_font,
            &layout.voltage,
            view->voltage,
            sizeof(view->voltage)));

        RETURN_IF_ERROR(ui_page_home_format_milli(port->current_ma,
            'A',
            3U,
            style.detail_font,
            &layout.current,
            view->current,
            sizeof(view->current)));
    }

    /*
     * 五路状态和字符串全部准备完成后才发布就绪；
     * 在本批次结束前不再次 prepare，保证各分段读取的是同一套内容。
     * EN: Publish readiness only after all five cards succeed. Do not prepare again until the
     *     batch ends, keeping every slice on the same content set.
     */
    s_home_prepared = APP_ENABLED;

    return STATUS_OK;
}

/**
 * @brief 只绘制当前分段可见的卡片，使用已准备字符串与冻结模型。
 * EN: Draw cards intersecting this slice using prepared strings and the frozen model.
 */
static status_t ui_page_home_draw(ui_canvas_t *canvas, const ui_model_t *model)
{
    ui_draw_port_card_layout_t layout;
    ui_draw_port_card_style_t style;
    ui_draw_port_card_content_t content;
    uint8_t i;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((canvas == 0) || (model == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    if (s_home_prepared != APP_ENABLED)
    {
        return STATUS_NO_DATA;
    }

    for (i = 0U; i < APP_PORT_COUNT; ++i)
    {
        const ui_home_card_definition_t *definition = &s_home_definitions[i];

        const ui_home_card_view_t *view = &s_home_views[i];

        /*
         * 保持全屏坐标，仅处理与本段画布相交的卡片。
         * EN: Retain full-screen coordinates and process only cards intersecting this slice.
         */
        if (((int32_t)definition->bounds.x + definition->bounds.width <= canvas->x) ||
            ((int32_t)definition->bounds.y + definition->bounds.height <= canvas->y) ||
            ((int32_t)canvas->x + canvas->width <= definition->bounds.x) ||
            ((int32_t)canvas->y + canvas->height <= definition->bounds.y))
        {
            continue;
        }

        ui_page_home_get_layout(i, &layout);

        ui_page_home_get_style(view->state, definition->port, &style);

        /*
         * 使用本帧冻结电流选择正常UFP卡的点色。
         * 黄/红异常样式不被覆盖。
         * EN: Choose the normal UFP indicator color from this frame's signed current; preserve
         *     yellow/red error presentation.
         */
        if ((definition->port == APP_PORT_UP_USB_C_VERTICAL) &&
            (view->state == UI_HOME_CARD_ACTIVE))
        {
            const app_sensor_port_t *port = &model->sensor.ports[definition->port];

            style.indicator_color = (port->current_ma < 0) ? UI_COLOR_POWER_CURRENT_NEGATIVE
                                                           : UI_COLOR_POWER_CURRENT_NONNEGATIVE;
        }

        content.title = definition->title;
        content.power = view->power;
        content.voltage = view->voltage;
        content.current = view->current;
        content.icon = definition->icon;

        RETURN_IF_ERROR(ui_draw_port_card(canvas, &layout, &content, &style));
    }

    return STATUS_OK;
}

/**
 * @brief 使用当前布局定义收集整张卡片，避免在core复制端口/位置映射。
 * EN: Collect whole cards from the page layout definitions instead of duplicating port-to-
 *     position mappings in core.
 */
static status_t ui_page_home_dirty_regions(const ui_model_t *previous,
    const ui_model_t *next,
    ui_rect_t *regions,
    uint8_t capacity,
    uint8_t *count)
{
    uint8_t i;
    uint8_t used = 0U;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((previous == 0) || (next == 0) || (regions == 0) || (count == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    *count = 0U;
    for (i = 0U; i < APP_PORT_COUNT; ++i)
    {
        const ui_home_card_definition_t *definition = &s_home_definitions[i];
        const app_sensor_port_t *a = &previous->sensor.ports[definition->port];
        const app_sensor_port_t *b = &next->sensor.ports[definition->port];
        uint8_t a_valid =
            ((previous->sensor_status == STATUS_OK) && (a->has_value == APP_ENABLED) &&
                (a->valid == APP_ENABLED) && (a->last_status == STATUS_OK))
                ? APP_ENABLED
                : APP_DISABLED;
        uint8_t b_valid = ((next->sensor_status == STATUS_OK) && (b->has_value == APP_ENABLED) &&
                              (b->valid == APP_ENABLED) && (b->last_status == STATUS_OK))
                              ? APP_ENABLED
                              : APP_DISABLED;

        /*
         * 状态或有效性变化会更新整卡；数值只在新数据有效时参与比较。
         * 整卡重建同时清掉旧文字和旧边框，不需要读取 LCD 背景。
         * EN: Redraw a whole card when validity or appearance changes, comparing numbers only
         *     for valid new data. Rebuilding removes old text/borders without reading LCD
         *     pixels.
         */
        if ((a_valid != b_valid) ||
            (ui_page_home_classify(previous, definition, a_valid) !=
                ui_page_home_classify(next, definition, b_valid)) ||
            ((b_valid == APP_ENABLED) &&
                ((a->voltage_mv != b->voltage_mv) || (a->current_ma != b->current_ma) ||
                    (a->power_mw != b->power_mw))))
        {
            if (used >= capacity)
            {
                return STATUS_INVALID_PARAM;
            }

            regions[used++] = definition->bounds;
        }
    }

    *count = used;
    return STATUS_OK;
}

/*
 * 正式主页描述，供ui_core注册。
 * EN: The formal HOME descriptor registered by core.
 */
const ui_page_t g_ui_page_home = { .id = UI_PAGE_HOME,
    .name = "HOME",
    .background = UI_COLOR_PAGE_BACKGROUND,

    .enter = 0,
    .leave = 0,
    .handle_touch = 0,

    .draw = ui_page_home_draw,
    .prepare = ui_page_home_prepare,
    .dirty_regions = ui_page_home_dirty_regions };