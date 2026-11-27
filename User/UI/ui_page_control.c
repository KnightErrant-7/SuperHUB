/**
 * @file ui_page_control.c
 * 控制中心。触摸调用 APP，绘图读取冻结数据，布局同时用于命中与显示。
 * EN: Control center. Touch actions call APP, drawing reads frozen data, and geometry is shared
 *     with hit testing.
 */

#include "ui_page.h"
#include "ui_draw.h"
#include "ui_config.h"
#include "ui_render.h"
#include "app_control.h"
#include <stdio.h>
#include <string.h>
#include "bsp_systick.h"

static status_t ui_page_control_draw_image(ui_canvas_t *canvas,
    const ui_rect_t *slot,
    const tImage *image,
    uint16_t color);

enum
{
    UI_CONTROL_BUTTON_AUDIO = 0,
    UI_CONTROL_BUTTON_SD,
    UI_CONTROL_BUTTON_SCREEN_MODE,
    UI_CONTROL_BUTTON_COUNT
};

enum
{
    UI_CONTROL_BRIGHTNESS_Y = 28,
    UI_CONTROL_BUTTON_Y = 94,
    UI_CONTROL_INFO_Y = 174
};

/*
 * 绘制和点击命中共用。
 * EN: Drawing and hit testing share these bounds.
 */
static const ui_rect_t s_control_button_bounds[UI_CONTROL_BUTTON_COUNT] = {
    { 8, UI_CONTROL_BUTTON_Y, 68U, 66U },
    { 86, UI_CONTROL_BUTTON_Y, 68U, 66U },
    { 164, UI_CONTROL_BUTTON_Y, 68U, 66U }
};

static const ui_rect_t s_control_fan_bounds = { 8, UI_CONTROL_INFO_Y, 108U, 45U };

/*
 * prepare更新，整帧绘制期间保持不变。
 * EN: Updated by prepare and frozen throughout frame drawing.
 */
static const char *s_control_screen_text = "--";

static uint16_t s_control_screen_indicator = UI_COLOR_WARNING;

static uint16_t s_control_screen_icon_color = UI_COLOR_WARNING;

static uint16_t s_control_screen_border_color = UI_COLOR_WARNING;

static const tImage *s_control_screen_image = 0;

/*
 * 页面布局表：绘制和触摸命中共用。
 * 触摸余量从ui_config.h读取；默认范围X=32～187、Y=31～90。
 * EN: Drawing and hit testing share this layout. Configured margins expand the default touch
 *     range to X=32..187 and Y=31..90.
 */
static const struct
{
    ui_rect_t track;
    uint16_t touch_margin_x;
    uint16_t touch_margin_y;
    uint16_t knob_size;
} s_control_brightness_layout = { .track = { 44, 51, 132U, 20U },
    .touch_margin_x = UI_CONTROL_BRIGHTNESS_TOUCH_MARGIN_X_PX,
    .touch_margin_y = UI_CONTROL_BRIGHTNESS_TOUCH_MARGIN_Y_PX,
    .knob_size = 22U };

/*
 * 仅主循环访问；core负责触摸序号与整组归属。
 * EN: Main-loop access only; core owns sequence matching and capture routing.
 */
static uint8_t s_control_brightness_dragging = APP_DISABLED;

/*
 * prepare更新，整帧发送期间保持不变，可容纳"100%"。
 * EN: Prepared once per frame; the persistent buffer includes room for "100%" and its
 *     terminator.
 */
static char s_control_brightness_text[5];

/*
 * prepare更新；整帧期间只读。
 * EN: Updated by prepare and read-only throughout the frame.
 */
static ui_draw_statusbar_content_t s_control_status;

static const ui_rect_t s_control_health_bounds = { 220, 13, 8U, 8U };

static const struct
{
    ui_rect_t rect;
    ui_draw_box_style_t style;
} s_control_shapes[] = { /*
     * 温度卡背景。
     * EN: Temperature-card background.
     */
    { { 124, UI_CONTROL_INFO_Y, 108U, 45U },
        { 9U, 1U, UI_COLOR_CARD_BORDER_IDLE, UI_COLOR_CARD_BACKGROUND, UI_DRAW_FILL_SOLID } },

    /*
     * 上滑提示条。
     * EN: Upward-swipe hint bar.
     */
    { { 93, 231, 54U, 4U },
        { 2U, 0U, UI_COLOR_CONTROL_BACKGROUND, UI_COLOR_TEXT_SECONDARY, UI_DRAW_FILL_SOLID } }
};

/*
 * 页面固定标签，两个页面共用同一中文字库。
 * EN: Fixed page labels share the same Chinese fallback font as the fan page.
 */
static const struct
{
    ui_rect_t bounds;
    const char *text;
    uint16_t color;
} s_control_labels[] = { { { 12, 5, 72U, 20U }, "控制中心", UI_COLOR_TEXT_PRIMARY },
    { { 13, 29, 72U, 20U }, "屏幕亮度", UI_COLOR_TEXT_SECONDARY },
    { { 39, 179, 36U, 18U }, "风扇", UI_COLOR_TEXT_SECONDARY },
    { { 160, 179, 36U, 18U }, "温度", UI_COLOR_TEXT_SECONDARY } };

/**
 * @brief 按左闭右开边界判断触点是否落在矩形内。
 * EN: Hit-test a rectangle with inclusive left/top and exclusive right/bottom bounds.
 */
static uint8_t ui_page_control_hit(const ui_rect_t *bounds, uint16_t x, uint16_t y)
{
    uint32_t local_x = (uint32_t)x - (uint32_t)bounds->x;

    uint32_t local_y = (uint32_t)y - (uint32_t)bounds->y;

    return ((local_x < (uint32_t)bounds->width) && (local_y < (uint32_t)bounds->height))
               ? APP_ENABLED
               : APP_DISABLED;
}

/**
 * @brief 未命中返回UI_CONTROL_BUTTON_COUNT。
 * EN: Return UI_CONTROL_BUTTON_COUNT when no button is hit.
 */
static uint8_t ui_page_control_button_at(uint16_t x, uint16_t y)
{
    uint8_t i;

    for (i = 0U; i < UI_CONTROL_BUTTON_COUNT; ++i)
    {
        if (ui_page_control_hit(&s_control_button_bounds[i], x, y) == APP_ENABLED)
        {
            return i;
        }
    }

    return UI_CONTROL_BUTTON_COUNT;
}

/**
 * @brief 扩展轨道的触摸范围，保持绘制尺寸不变。
 * EN: Expand the track hit area without changing its visual dimensions.
 */
static uint8_t ui_page_control_brightness_hit(uint16_t x, uint16_t y)
{
    ui_rect_t bounds = s_control_brightness_layout.track;

    bounds.x -= (int16_t)s_control_brightness_layout.touch_margin_x;

    bounds.y -= (int16_t)s_control_brightness_layout.touch_margin_y;

    bounds.width += 2U * s_control_brightness_layout.touch_margin_x;

    bounds.height += 2U * s_control_brightness_layout.touch_margin_y;

    return ui_page_control_hit(&bounds, x, y);
}

/**
 * @brief 根据触点X设置亮度。
 * 调用者先检查完整XY是否在扩大后的触摸区内。
 * APP设置失败时请求完整重绘，成功时由模型差异决定局部刷新。
 * 不清除已有重绘请求。
 * EN: Map touch X to brightness after the caller validates both X and Y against the expanded
 *     touch bounds. Preserve existing redraw requests; request a full redraw on setter errors
 *     and let model differences handle success.
 */
static status_t ui_page_control_apply_brightness(uint16_t x, uint8_t force, uint8_t *redraw)
{
    app_control_state_t state;
    status_t status;

    int32_t position = (int32_t)x;
    int32_t left = s_control_brightness_layout.track.x;
    int32_t right;

    uint32_t span;
    uint32_t offset;
    uint32_t range = UI_CONTROL_BRIGHTNESS_MAX_PERCENT - UI_CONTROL_BRIGHTNESS_MIN_PERCENT;

    uint8_t target;
    uint16_t change;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((redraw == 0) || (s_control_brightness_layout.track.width < 2U))
    {
        return STATUS_INVALID_PARAM;
    }

    status = app_control_get_state(&state);

    if (status != STATUS_OK)
    {
        return status;
    }

    /*
     * 不自动开启背光或面板。
     * EN: Brightness adjustment must not implicitly enable the backlight or panel output.
     */
    if ((state.backlight_state != LCD_BACKLIGHT_PWM) || (state.lcd_panel_state != LCD_PANEL_ACTIVE))
    {
        return STATUS_BUSY;
    }

    if (state.brightness_percent > 100U)
    {
        return STATUS_INVALID_PARAM;
    }

    span = (uint32_t)s_control_brightness_layout.track.width - 1U;

    right = left + (int32_t)span;

    /*
     * 触摸余量内超出轨道的部分映射到端点。
     * EN: Clamp touches inside the extra hit margin to the nearest track endpoint.
     */
    if (position < left)
    {
        position = left;
    }
    else if (position > right)
    {
        position = right;
    }

    offset = (uint32_t)(position - left);

    /*
     * 将轨道首末像素线性映射到可选亮度区间，并用半分母实现整数四舍五入。
     * EN: Map the first/last track pixels to the configured brightness limits, adding half the
     *     denominator for integer rounding.
     */
    target = (uint8_t)(UI_CONTROL_BRIGHTNESS_MIN_PERCENT + (offset * range + span / 2U) / span);

    change = (target > state.brightness_percent) ? (uint16_t)(target - state.brightness_percent)
                                                 : (uint16_t)(state.brightness_percent - target);

    /*
     * 数值相同不重复写硬件；连续 UPDATE 需达到变化门限。
     * 点击、BEGIN 和正常 END 由 force 补上准确终值，避免小幅拖动无法落到端点。
     * EN: Avoid duplicate hardware writes and threshold continuous UPDATE changes. Forced taps,
     *     BEGIN and normal END apply the exact value, including small moves to an endpoint.
     */
    if (change == 0U)
    {
        return STATUS_OK;
    }

    if ((force != APP_ENABLED) && (change < UI_CONTROL_BRIGHTNESS_DRAG_MIN_CHANGE_PERCENT))
    {
        return STATUS_OK;
    }

    status = app_control_set_brightness(target);

    /*
     * APP设置后会读回配置。
     * 成功后由模型变化触发局部刷新，错误时仍请求完整重绘。
     * EN: APP reads back the configured state after setting brightness. Successful changes drive
     *     region comparison; errors still request full recovery drawing.
     */
    if (status != STATUS_OK)
    {
        *redraw = APP_ENABLED;
    }

    return status;
}

/**
 * @brief 进入页面时清除旧拖动状态，保留真实控制设置。
 * EN: Clear stale dragging on page entry without resetting actual control settings.
 */
static void ui_page_control_enter(void)
{
    /*
     * 只复位交互，不重设实际亮度。
     * EN: Reset interaction state only; keep the actual configured brightness.
     */
    s_control_brightness_dragging = APP_DISABLED;
}

/**
 * @brief 从本帧模型准备亮度文字、屏幕模式样式及公共信息。
 * EN: Prepare brightness text, screen-mode appearance and common values from this frame's model.
 */
static status_t ui_page_control_prepare(const ui_model_t *model)
{
    int written;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (model == 0)
    {
        return STATUS_INVALID_PARAM;
    }

    if ((model->control_status != STATUS_OK) || (model->control.brightness_percent > 100U))
    {
        memcpy(s_control_brightness_text, "--%", 4U);
    }
    else
    {
        written = snprintf(s_control_brightness_text,
            sizeof(s_control_brightness_text),
            "%u%%",
            (unsigned int)model->control.brightness_percent);

        if ((written < 0) || ((size_t)written >= sizeof(s_control_brightness_text)))
        {
            return STATUS_INVALID_PARAM;
        }
    }

    /*
     * 每次先恢复未知外观，再用有效模式同时选择文字、图像、边框和圆点。
     * 这样无效模型不会沿用上一帧的常亮或自动图标。
     * EN: Reset to unknown before selecting the valid mode label, image, border and dot
     *     together, preventing stale mode appearance when a model becomes invalid.
     */
    s_control_screen_text = "--";
    s_control_screen_indicator = UI_COLOR_WARNING;
    s_control_screen_icon_color = UI_COLOR_WARNING;
    s_control_screen_border_color = UI_COLOR_WARNING;
    s_control_screen_image = 0;

    if (model->control_status == STATUS_OK)
    {
        if (model->control.screen_mode == APP_SCREEN_MODE_AUTO)
        {
            s_control_screen_text = "自动";

            s_control_screen_indicator = UI_COLOR_CONTROL_SCREEN_AUTO_INDICATOR;

            s_control_screen_icon_color = UI_COLOR_CONTROL_SCREEN_AUTO_ICON;

            s_control_screen_border_color = UI_COLOR_CONTROL_SCREEN_AUTO_BORDER;

            s_control_screen_image = UI_ICON_CONTROL_SCREEN_AUTO;
        }
        else if (model->control.screen_mode == APP_SCREEN_MODE_ALWAYS_ON)
        {
            s_control_screen_text = "常亮";

            s_control_screen_indicator = UI_COLOR_CONTROL_SCREEN_ALWAYS_ON_INDICATOR;

            s_control_screen_icon_color = UI_COLOR_CONTROL_SCREEN_ALWAYS_ON_ICON;

            s_control_screen_border_color = UI_COLOR_CONTROL_SCREEN_ALWAYS_ON_BORDER;

            s_control_screen_image = UI_ICON_CONTROL_SCREEN_ALWAYS_ON;
        }
    }

    return ui_model_prepare_statusbar(model, &s_control_status);
}

/**
 * @brief 独立比较总灯、亮度、按钮和下方信息四个区域。
 * EN: Compare health, brightness, buttons and lower information as four independent bands.
 *
 * @note 复用公共显示转换，不改prepare拥有的字符串或图标缓存。
 * EN: Reuse the common display conversion without modifying strings or image caches owned by
 *     prepare.
 */
static status_t ui_page_control_dirty_regions(const ui_model_t *previous,
    const ui_model_t *next,
    ui_rect_t *regions,
    uint8_t capacity,
    uint8_t *count)
{
    static const uint16_t edges[] = { 0U,
        UI_CONTROL_BRIGHTNESS_Y,
        UI_CONTROL_BUTTON_Y,
        UI_CONTROL_INFO_Y,
        DRV_LCD_HEIGHT };

    ui_draw_statusbar_content_t a;
    ui_draw_statusbar_content_t b;
    uint8_t dirty_mask = 0U;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((previous == 0) || (next == 0) || (regions == 0) || (count == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    *count = 0U;
    RETURN_IF_ERROR(ui_model_prepare_statusbar(previous, &a));
    RETURN_IF_ERROR(ui_model_prepare_statusbar(next, &b));

    /*
     * 顶部文字不变，但右侧总状态灯可能改变。
     * EN: The title is static, but its adjacent overall health indicator can change.
     */
    if (a.health != b.health)
    {
        dirty_mask |= 1U << 0;
    }

    if ((previous->control_status != next->control_status) ||
        (previous->control.brightness_percent != next->control.brightness_percent))
    {
        dirty_mask |= 1U << 1;
    }

    if ((previous->control_status != next->control_status) || (a.audio_state != b.audio_state) ||
        (a.sd_state != b.sd_state) || (previous->control.screen_mode != next->control.screen_mode))
    {
        dirty_mask |= 1U << 2;
    }

    /*
     * 图标按模式比较，确保OFF与AUTO同为0%时也刷新下方信息区。
     * EN: Compare icon mode as well, so OFF/AUTO transitions repaint even at an unchanged 0%.
     */
    if ((ui_model_fan_icon_state(previous) != ui_model_fan_icon_state(next)) ||
        (a.temperature_level != b.temperature_level) ||
        (strcmp(a.fan_text, b.fan_text) != 0) ||
        (strcmp(a.temperature_text, b.temperature_text) != 0))
    {
        dirty_mask |= 1U << 3;
    }

    return ui_render_collect_bands(edges, 4U, dirty_mask, regions, capacity, count);
}

/**
 * @brief 处理亮度点击及拖动、三个控制按钮和风扇页跳转请求。
 * EN: Handle brightness taps/drags, three control buttons and fan-page navigation requests.
 */
static status_t ui_page_control_handle_touch(const app_touch_event_t *event,
    ui_page_input_result_t *result)
{
    app_control_state_t state;
    app_screen_mode_t mode;
    uint8_t button;
    status_t status;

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
     * 只允许在扩大后的亮度区起始的左右手势接管滑条。
     * 一旦 CLAIMED，后续事件归本页，不能同时触发左右切页。
     * EN: Claim horizontal gestures only when BEGIN starts in the expanded slider bounds. A
     *     claimed sequence belongs to this page and cannot also navigate.
     */
    if (event->phase == APP_TOUCH_PHASE_BEGIN)
    {
        s_control_brightness_dragging = APP_DISABLED;

        if (((event->gesture == CST_GESTURE_LEFT) || (event->gesture == CST_GESTURE_RIGHT)) &&
            (ui_page_control_brightness_hit(event->raw.x, event->raw.y) == APP_ENABLED))
        {
            result->claim = UI_PAGE_INPUT_CLAIMED;
            s_control_brightness_dragging = APP_ENABLED;

            status = ui_page_control_apply_brightness(event->raw.x, APP_ENABLED, &result->redraw);

            if (status != STATUS_OK)
            {
                s_control_brightness_dragging = APP_DISABLED;
            }

            return status;
        }

        return STATUS_OK;
    }

    if ((event->phase == APP_TOUCH_PHASE_UPDATE) || (event->phase == APP_TOUCH_PHASE_END))
    {
        if (s_control_brightness_dragging != APP_ENABLED)
        {
            return STATUS_OK;
        }

        result->claim = UI_PAGE_INPUT_CLAIMED;

        /*
         * END 无论正常还是异常都先结束拖动态；只有正常抬手补最终亮度。
         * 超时、替换或 I/O 错误不应用异常结束坐标。
         * EN: Every END clears dragging, but only normal release applies the final position. Do
         *     not apply coordinates from timeout, replacement or I/O cancellation.
         */
        if (event->phase == APP_TOUCH_PHASE_END)
        {
            s_control_brightness_dragging = APP_DISABLED;

            if (event->end_reason != APP_TOUCH_END_RELEASE)
            {
                return STATUS_OK;
            }
        }

        /*
         * 跟踪过程中仍核对完整 X/Y，离开扩展触摸区时跳过亮度更新。
         * 保持本组归属，避免中途离开滑条就改交其他页面操作。
         * EN: Check both coordinates during tracking and skip updates outside the expanded area,
         *     while retaining sequence ownership rather than handing the gesture elsewhere.
         */
        if (ui_page_control_brightness_hit(event->raw.x, event->raw.y) != APP_ENABLED)
        {
            return STATUS_OK;
        }

        status = ui_page_control_apply_brightness(event->raw.x,
            (event->phase == APP_TOUCH_PHASE_END) ? APP_ENABLED : APP_DISABLED,
            &result->redraw);

        if (status != STATUS_OK)
        {
            s_control_brightness_dragging = APP_DISABLED;
        }

        return status;
    }

    if ((event->phase != APP_TOUCH_PHASE_ONCE) || (event->gesture != CST_GESTURE_CLICK))
    {
        return STATUS_OK;
    }

    if (ui_page_control_brightness_hit(event->raw.x, event->raw.y) == APP_ENABLED)
    {
        result->claim = UI_PAGE_INPUT_CLAIMED;

        return ui_page_control_apply_brightness(event->raw.x, APP_ENABLED, &result->redraw);
    }

    /*
     * 按钮通过 APP 切换真实状态；成功后由下一份模型刷新外观，
     * 失败则保留接管并请求全刷，不在 UI 自行翻转状态副本。
     * EN: Buttons change actual state through APP. Success redraws from the next model; failure
     *     retains the claim and requests a full redraw, without locally toggling a UI state
     *     copy.
     */
    button = ui_page_control_button_at(event->raw.x, event->raw.y);

    if (button < UI_CONTROL_BUTTON_COUNT)
    {
        result->claim = UI_PAGE_INPUT_CLAIMED;
        result->redraw = APP_ENABLED;

        if (button == UI_CONTROL_BUTTON_AUDIO)
        {
            status = app_control_toggle_audio();
        }
        else if (button == UI_CONTROL_BUTTON_SD)
        {
            status = app_control_toggle_sd();
        }
        else
        {
            RETURN_IF_ERROR(app_control_get_state(&state));

            mode = (state.screen_mode == APP_SCREEN_MODE_AUTO) ? APP_SCREEN_MODE_ALWAYS_ON
                                                               : APP_SCREEN_MODE_AUTO;

            status = app_control_set_screen_mode(mode, bsp_systick_getTick());
        }

        result->redraw = (status == STATUS_OK) ? APP_DISABLED : APP_ENABLED;
        return status;
    }

    if (ui_page_control_hit(&s_control_fan_bounds, event->raw.x, event->raw.y) == APP_ENABLED)
    {
        result->claim = UI_PAGE_INPUT_CLAIMED;

        /*
         * 页面仅填写目标请求，等回调返回后由 core 处理，避免回调中重入切页。
         * EN: Return a navigation request for core to process after the callback, rather than
         *     reentering page switching here.
         */
        result->requested_page = UI_PAGE_FAN;
    }

    return STATUS_OK;
}

/**
 * @brief 单色图片按原尺寸在槽内居中，不缩放。
 * EN: Center a native-size monochrome image within its slot without scaling.
 */
static status_t ui_page_control_draw_image(ui_canvas_t *canvas,
    const ui_rect_t *slot,
    const tImage *image,
    uint16_t color)
{
    int16_t x;
    int16_t y;
    uint32_t bitmap_size;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((canvas == 0) || (slot == 0) || (image == 0) || (image->data == 0) ||
        (image->dataSize != 8U) || (image->width == 0U) || (image->height == 0U) ||
        (image->width > slot->width) || (image->height > slot->height))
    {
        return STATUS_INVALID_PARAM;
    }

    x = (int16_t)((int32_t)slot->x + (int32_t)(slot->width - image->width) / 2);

    y = (int16_t)((int32_t)slot->y + (int32_t)(slot->height - image->height) / 2);

    bitmap_size = (((uint32_t)image->width + 7U) / 8U) * image->height;

    return ui_canvas_draw_mono_bitmap_ex(canvas,
        x,
        y,
        image->width,
        image->height,
        image->data,
        bitmap_size,
        color,
        UI_COLOR_CARD_BACKGROUND,
        UI_BACKGROUND_TRANSPARENT);
}

/**
 * @brief 按当前显示状态绘制边框、圆点、图标和文字。
 * EN: Draw border, dot, icon and label from the current display state.
 */
static status_t ui_page_control_draw_button(ui_canvas_t *canvas,
    uint8_t button,
    ui_draw_switch_t state)
{
    static const char *const labels[UI_CONTROL_BUTTON_COUNT] = { "声音", "SD/TF卡", "--" };

    const ui_rect_t *bounds;
    const tImage *image = 0;
    const char *label;

    uint16_t indicator_color = UI_COLOR_UNKNOWN;
    uint16_t icon_color = UI_COLOR_TEMPERATURE_ICON;
    uint16_t label_color = UI_COLOR_TEXT_SECONDARY;

    ui_draw_box_style_t style = { 11U,
        1U,
        UI_COLOR_CARD_BORDER_IDLE,
        UI_COLOR_CARD_BACKGROUND,
        UI_DRAW_FILL_SOLID };

    ui_rect_t rect;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((canvas == 0) || (button >= UI_CONTROL_BUTTON_COUNT))
    {
        return STATUS_INVALID_PARAM;
    }

    bounds = &s_control_button_bounds[button];
    label = labels[button];

    if (button == UI_CONTROL_BUTTON_SCREEN_MODE)
    {
        /*
         * 使用prepare固定的颜色，与本帧模式图标一致。
         * EN: Use the colors frozen by prepare so the border, dot and mode image agree within
         *     this frame.
         */
        style.border_color = s_control_screen_border_color;
        icon_color = s_control_screen_icon_color;
        indicator_color = s_control_screen_indicator;

        label_color = UI_COLOR_TEXT_PRIMARY;
        label = s_control_screen_text;
        image = s_control_screen_image;
    }
    else
    {
        if (state == UI_DRAW_SWITCH_ON)
        {
            style.border_color = UI_COLOR_ONLINE;
            indicator_color = UI_COLOR_ONLINE;
            icon_color = UI_COLOR_STATUSBAR_ICON_ON;
            label_color = UI_COLOR_TEXT_PRIMARY;
        }
        else if (state == UI_DRAW_SWITCH_OFF)
        {
            indicator_color = UI_COLOR_SWITCH_OFF;
            icon_color = UI_COLOR_SWITCH_OFF;
        }
        else
        {
            style.border_color = UI_COLOR_WARNING;
            indicator_color = UI_COLOR_WARNING;
            icon_color = UI_COLOR_WARNING;
        }

        if (button == UI_CONTROL_BUTTON_AUDIO)
        {
            image = (state == UI_DRAW_SWITCH_OFF) ? UI_ICON_CONTROL_AUDIO_OFF
                                                  : UI_ICON_CONTROL_AUDIO_ON;
        }
        else
        {
            image = (state == UI_DRAW_SWITCH_OFF) ? UI_ICON_CONTROL_SD_OFF : UI_ICON_CONTROL_SD_ON;
        }
    }

    RETURN_IF_ERROR(ui_draw_box(canvas, bounds, &style));

    rect.x = bounds->x + (int16_t)bounds->width - 14;
    rect.y = bounds->y + 7;
    rect.width = 8U;
    rect.height = 8U;

    style.radius = 4U;
    style.border_width = 0U;
    style.fill_color = indicator_color;

    RETURN_IF_ERROR(ui_draw_box(canvas, &rect, &style));

    rect.x = bounds->x + (int16_t)((bounds->width - 28U) / 2U);
    rect.y = bounds->y + 14;
    rect.width = 28U;
    rect.height = 28U;

    if (image != 0)
    {
        RETURN_IF_ERROR(ui_page_control_draw_image(canvas, &rect, image, icon_color));
    }

    rect.x = bounds->x + 4;
    rect.y = bounds->y + 44;
    rect.width = bounds->width - 8U;
    rect.height = 20U;

    return ui_draw_text(canvas, &rect, label, UI_FONT_DETAIL, label_color, UI_TEXT_ALIGN_CENTER);
}

/**
 * @brief 从本帧亮度绘制轨道、进度、滑块及已准备的百分比。
 * EN: Draw track, progress, knob and prepared percentage from this frame's brightness.
 */
static status_t ui_page_control_draw_brightness(ui_canvas_t *canvas, const ui_model_t *model)
{
    static const ui_rect_t sun_slot = { 8, 51, 20U, 20U };

    ui_rect_t rect = s_control_brightness_layout.track;

    ui_draw_box_style_t style = { 0U,
        0U,
        UI_COLOR_SWITCH_OFF,
        UI_COLOR_SWITCH_OFF,
        UI_DRAW_FILL_SOLID };

    ui_text_style_t text = { .font = UI_FONT_DETAIL,
        .foreground = UI_COLOR_TEXT_PRIMARY,
        .background = UI_COLOR_CONTROL_BACKGROUND,
        .letter_spacing = 0U,
        .align = UI_TEXT_ALIGN_RIGHT,
        .background_mode = UI_BACKGROUND_TRANSPARENT };

    uint16_t short_side;
    uint16_t percent;
    uint32_t span;
    uint32_t offset;

    uint32_t range = UI_CONTROL_BRIGHTNESS_MAX_PERCENT - UI_CONTROL_BRIGHTNESS_MIN_PERCENT;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((canvas == 0) || (model == 0) || (rect.width < 2U) || (rect.height == 0U) ||
        (s_control_brightness_layout.knob_size < 2U))
    {
        return STATUS_INVALID_PARAM;
    }

    RETURN_IF_ERROR(ui_page_control_draw_image(canvas,
        &sun_slot,
        UI_ICON_CONTROL_BRIGHTNESS,
        UI_COLOR_TEMPERATURE_ICON));

    short_side = (rect.width < rect.height) ? rect.width : rect.height;

    style.radius = short_side / 2U;

    RETURN_IF_ERROR(ui_draw_box(canvas, &rect, &style));

    /*
     * 先画完整的关闭色轨道，再按有效亮度叠加进度与滑块。
     * 旧进度回退时由本次背景重建清除，无效亮度不显示旧滑块。
     * EN: Draw the complete inactive track before overlaying valid progress and knob. Rebuilding
     *     the background removes old progress, and invalid brightness does not retain a stale
     *     knob.
     */
    if ((model->control_status == STATUS_OK) && (model->control.brightness_percent <= 100U))
    {
        percent = model->control.brightness_percent;
        span = (uint32_t)rect.width - 1U;

        /*
         * 仅限制滑块位置，文字仍显示实际亮度。
         * EN: Clamp only the knob position; the label continues to show the actual configured
         *     brightness.
         */
        if (percent <= UI_CONTROL_BRIGHTNESS_MIN_PERCENT)
        {
            offset = 0U;
        }
        else if (percent >= UI_CONTROL_BRIGHTNESS_MAX_PERCENT)
        {
            offset = span;
        }
        else
        {
            offset = (((uint32_t)percent - UI_CONTROL_BRIGHTNESS_MIN_PERCENT) * span + range / 2U) /
                     range;
        }

        rect.width = (uint16_t)(offset + 1U);

        short_side = (rect.width < rect.height) ? rect.width : rect.height;

        style.radius = short_side / 2U;
        style.fill_color = UI_COLOR_STATUSBAR_ICON_ON;

        RETURN_IF_ERROR(ui_draw_box(canvas, &rect, &style));

        /*
         * 滑块中心与进度位置一致。
         * EN: Align the knob center with the progress position.
         */
        rect.x = s_control_brightness_layout.track.x + (int16_t)offset -
                 (int16_t)(s_control_brightness_layout.knob_size / 2U);

        rect.y = s_control_brightness_layout.track.y +
                 (int16_t)(s_control_brightness_layout.track.height / 2U) -
                 (int16_t)(s_control_brightness_layout.knob_size / 2U);

        rect.width = s_control_brightness_layout.knob_size;
        rect.height = s_control_brightness_layout.knob_size;

        style.radius = rect.width / 2U;
        style.border_width = 1U;
        style.border_color = UI_COLOR_STATUSBAR_ICON_ON;
        style.fill_color = UI_COLOR_TEXT_PRIMARY;

        RETURN_IF_ERROR(ui_draw_box(canvas, &rect, &style));
    }

    return ui_text_draw(canvas, 232, 54, &text, s_control_brightness_text);
}

/**
 * @brief 绘制控制中心各区域，读取冻结缓存而不查询实时外设。
 * EN: Draw control-center regions from frozen caches without live peripheral reads.
 */
static status_t ui_page_control_draw(ui_canvas_t *canvas, const ui_model_t *model)
{
    static const ui_rect_t fan_icon_slot = { 16, 182, 18U, 18U };

    static const ui_rect_t temperature_icon_slot = { 139, 182, 9U, 18U };

    ui_draw_box_style_t card_style = { 9U,
        1U,
        UI_COLOR_CARD_BORDER_IDLE,
        UI_COLOR_CARD_BACKGROUND,
        UI_DRAW_FILL_SOLID };

    ui_draw_box_style_t indicator_style = { 4U,
        0U,
        UI_COLOR_WARNING,
        UI_COLOR_WARNING,
        UI_DRAW_FILL_SOLID };

    ui_text_style_t text = { .font = UI_FONT_DETAIL,
        .foreground = UI_COLOR_TEXT_PRIMARY,
        .background = UI_COLOR_CONTROL_BACKGROUND,
        .letter_spacing = 0U,
        .align = UI_TEXT_ALIGN_CENTER,
        .background_mode = UI_BACKGROUND_TRANSPARENT };

    uint16_t fan_color = UI_COLOR_UNKNOWN;
    ui_draw_switch_t fan_icon_state;
    uint32_t i;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((canvas == 0) || (model == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    RETURN_IF_ERROR(ui_draw_box(canvas, &s_control_fan_bounds, &card_style));

    for (i = 0U; i < sizeof(s_control_shapes) / sizeof(s_control_shapes[0]); ++i)
    {
        RETURN_IF_ERROR(ui_draw_box(canvas, &s_control_shapes[i].rect, &s_control_shapes[i].style));
    }

    RETURN_IF_ERROR(ui_page_control_draw_brightness(canvas, model));

    for (i = 0U; i < UI_CONTROL_BUTTON_COUNT; ++i)
    {
        ui_draw_switch_t state = UI_DRAW_SWITCH_UNKNOWN;

        if (i == UI_CONTROL_BUTTON_AUDIO)
        {
            state = s_control_status.audio_state;
        }
        else if (i == UI_CONTROL_BUTTON_SD)
        {
            state = s_control_status.sd_state;
        }

        RETURN_IF_ERROR(ui_page_control_draw_button(canvas, (uint8_t)i, state));
    }

    for (i = 0U; i < sizeof(s_control_labels) / sizeof(s_control_labels[0]); ++i)
    {
        RETURN_IF_ERROR(ui_draw_text(canvas,
            &s_control_labels[i].bounds,
            s_control_labels[i].text,
            UI_FONT_DETAIL,
            s_control_labels[i].color,
            UI_TEXT_ALIGN_LEFT));
    }

    if (s_control_status.health == UI_DRAW_HEALTH_NORMAL)
    {
        indicator_style.fill_color = UI_COLOR_ONLINE;
    }
    else if (s_control_status.health == UI_DRAW_HEALTH_ERROR)
    {
        indicator_style.fill_color = UI_COLOR_ERROR;
    }

    RETURN_IF_ERROR(ui_draw_box(canvas, &s_control_health_bounds, &indicator_style));

    /*
     * 使用本帧冻结模式，与顶栏共用图标规则；下方百分比仍来自实际输出。
     * EN: Use this frame's mode and the same icon rule as the top bar; duty remains actual.
     */
    fan_icon_state = ui_model_fan_icon_state(model);

    if (fan_icon_state == UI_DRAW_SWITCH_ON)
    {
        fan_color = UI_COLOR_STATUSBAR_ICON_ON;
    }
    else if (fan_icon_state == UI_DRAW_SWITCH_OFF)
    {
        fan_color = UI_COLOR_SWITCH_OFF;
    }

    RETURN_IF_ERROR(ui_page_control_draw_image(canvas, &fan_icon_slot, &fan_18x18, fan_color));

    RETURN_IF_ERROR(ui_page_control_draw_image(canvas,
        &temperature_icon_slot,
        UI_ICON_TEMPERATURE,
        UI_COLOR_TEMPERATURE_ICON));

    RETURN_IF_ERROR(ui_draw_statusbar_temperature_fill(canvas,
        &temperature_icon_slot,
        UI_ICON_TEMPERATURE,
        s_control_status.temperature_level,
        UI_COLOR_TEMPERATURE_ICON,
        UI_COLOR_CARD_BACKGROUND));

    /*
     * 两行数值保持原位置。
     * EN: Keep the two value labels at their existing positions.
     */
    RETURN_IF_ERROR(ui_text_draw(canvas, 62, 199, &text, s_control_status.fan_text));

    return ui_text_draw(canvas, 178, 199, &text, s_control_status.temperature_text);
}

const ui_page_t g_ui_page_control = { .id = UI_PAGE_CONTROL,
    .name = "CONTROL",
    .background = UI_COLOR_CONTROL_BACKGROUND,

    .enter = ui_page_control_enter,
    .leave = 0,
    .handle_touch = ui_page_control_handle_touch,

    .draw = ui_page_control_draw,
    .prepare = ui_page_control_prepare,
    .dirty_regions = ui_page_control_dirty_regions };