/**
 * @file ui_draw.c
 * 统一 RAM 绘图实现。画布裁剪、UTF-8 文字和组合组件按节组织。
 * EN: Unified RAM drawing: canvas clipping, UTF-8 text and composed widgets organized by
 *     section.
 */

#include "ui_draw.h"
#include "ui_config.h"
#include <string.h>

/*
 * ==================== 画布、裁剪与基础图元 ====================
 * EN: Canvas, clipping and primitive drawing.
 */

/*
 * 内部使用左闭右开范围，端点用 32 位避免坐标运算溢出。
 * EN: Use half-open ranges internally and 32-bit endpoints to prevent coordinate arithmetic
 *     overflow.
 */
typedef struct
{
    int32_t left;
    int32_t top;
    int32_t right;
    int32_t bottom;
} ui_canvas_rect_t;

/**
 * @brief 检查画布是否具有可访问的像素地址及非零尺寸。
 * EN: Check that the canvas has a pixel pointer and nonzero dimensions.
 */
static uint8_t ui_canvas_is_valid(const ui_canvas_t *canvas)
{
    return (canvas != 0) && (canvas->pixels != 0) && (canvas->width != 0U) &&
           (canvas->height != 0U);
}

/**
 * @brief 计算图形与当前 RAM 视图的交集。
 * EN: Intersect the requested shape with the current RAM view.
 */
static uint8_t ui_canvas_clip_rect(const ui_canvas_t *canvas,
    int32_t x,
    int32_t y,
    uint16_t width,
    uint16_t height,
    ui_canvas_rect_t *rect)
{
    int32_t view_right = (int32_t)canvas->x + canvas->width;
    int32_t view_bottom = (int32_t)canvas->y + canvas->height;

    /*
     * 原图形和当前视图都转成左闭右开的 32 位范围，再取交集。
     * 只改变可写区域，不改变原始坐标或位图源行跨度。
     * EN: Intersect 32-bit half-open shape/view ranges. Clipping changes writable coverage, not
     *     original coordinates or bitmap source stride.
     */
    rect->left = x;
    rect->top = y;
    rect->right = x + (int32_t)width;
    rect->bottom = y + (int32_t)height;

    if (rect->left < (int32_t)canvas->x)
    {
        rect->left = canvas->x;
    }

    if (rect->top < (int32_t)canvas->y)
    {
        rect->top = canvas->y;
    }

    if (rect->right > view_right)
    {
        rect->right = view_right;
    }

    if (rect->bottom > view_bottom)
    {
        rect->bottom = view_bottom;
    }

    return (rect->left < rect->right) && (rect->top < rect->bottom);
}

/**
 * @brief 按原画布行跨度填充裁剪后的区域；调用者保证画布有效。
 * EN: Fill a clipped rectangle using the original canvas stride; the caller validates the view.
 *
 * @note 调用前已检查画布和尺寸；支持内部计算得到的 32 位端点。
 * EN: The caller has validated the canvas and dimensions; internal coordinates may use 32-bit
 *     endpoints.
 */
static void ui_canvas_fill_rect_internal(ui_canvas_t *canvas,
    int32_t x,
    int32_t y,
    uint16_t width,
    uint16_t height,
    uint16_t color)
{
    ui_canvas_rect_t rect;
    int32_t row;
    int32_t column;
    uint32_t offset;
    uint8_t *target;
    uint8_t high_byte = (uint8_t)(color >> 8);
    uint8_t low_byte = (uint8_t)color;

    if (ui_canvas_clip_rect(canvas, x, y, width, height, &rect) == 0U)
    {
        return;
    }

    for (row = rect.top; row < rect.bottom; ++row)
    {
        /*
         * 从全屏坐标减去画布原点后，按画布实际宽度定位目标行。
         * 裁剪后的宽度只决定本行写多少像素，不用作下一行的跨度。
         * EN: Subtract the view origin and use its actual width for row addressing. The clipped
         *     width controls writes per row, never the destination row stride.
         */
        offset = ((uint32_t)(row - (int32_t)canvas->y) * canvas->width +
                     (uint32_t)(rect.left - (int32_t)canvas->x)) *
                 2U;

        target = &canvas->pixels[offset];

        for (column = rect.left; column < rect.right; ++column)
        {
            *target++ = high_byte;
            *target++ = low_byte;
        }
    }
}

/**
 * @brief 将调用方缓冲绑定为画布，校验成功后才发布描述字段。
 * EN: Bind caller-owned memory only after validating dimensions and capacity.
 */
status_t ui_canvas_bind(ui_canvas_t *canvas,
    uint8_t *pixels,
    uint32_t capacity_bytes,
    uint16_t x,
    uint16_t y,
    uint16_t width,
    uint16_t height)
{
    uint32_t row_bytes;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((canvas == 0) || (pixels == 0) || (width == 0U) || (height == 0U))
    {
        return STATUS_INVALID_PARAM;
    }

    row_bytes = (uint32_t)width * 2U;

    /*
     * 先用除法检查容量，保证后面的总长度乘法不会溢出。
     * EN: Check capacity with division before multiplying the total byte length to avoid
     *     overflow.
     */
    if ((uint32_t)height > (capacity_bytes / row_bytes))
    {
        return STATUS_INVALID_PARAM;
    }

    canvas->pixels = pixels;
    canvas->length = row_bytes * (uint32_t)height;
    canvas->x = x;
    canvas->y = y;
    canvas->width = width;
    canvas->height = height;

    return STATUS_OK;
}

/**
 * @brief 以高字节在前的 RGB565 顺序填充整个画布。
 * EN: Fill the entire view with high-byte-first RGB565 pixels.
 */
status_t ui_canvas_clear(ui_canvas_t *canvas, uint16_t color)
{
    uint32_t i;
    uint8_t high_byte = (uint8_t)(color >> 8);
    uint8_t low_byte = (uint8_t)color;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (ui_canvas_is_valid(canvas) == 0U)
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 每像素先写高字节再写低字节，使 RAM 中的顺序可直接用于 SPI DMA 发送。
     * EN: Store the high byte before the low byte so RAM order can be transmitted directly by
     *     SPI DMA.
     */
    for (i = 0U; i < canvas->length; i += 2U)
    {
        canvas->pixels[i] = high_byte;
        canvas->pixels[i + 1U] = low_byte;
    }

    return STATUS_OK;
}

/**
 * @brief 填充矩形与当前画布相交的部分，不改变原图形坐标。
 * EN: Fill the rectangle/view intersection without changing the original geometry.
 */
status_t ui_canvas_fill_rect(ui_canvas_t *canvas,
    int16_t x,
    int16_t y,
    uint16_t width,
    uint16_t height,
    uint16_t color)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((ui_canvas_is_valid(canvas) == 0U) || (width == 0U) || (height == 0U))
    {
        return STATUS_INVALID_PARAM;
    }

    ui_canvas_fill_rect_internal(canvas, x, y, width, height, color);

    return STATUS_OK;
}

/**
 * @brief 通过 1×1 矩形复用统一的裁剪及写像素路径。
 * EN: Reuse rectangle clipping and writes for one pixel.
 */
status_t ui_canvas_draw_pixel(ui_canvas_t *canvas, int16_t x, int16_t y, uint16_t color)
{
    return ui_canvas_fill_rect(canvas, x, y, 1U, 1U, color);
}

/**
 * @brief 将水平线表示为高 1 px 的矩形，长度单位为像素。
 * EN: Represent a horizontal line as a one-pixel-high rectangle; length is in pixels.
 */
status_t ui_canvas_draw_hline(ui_canvas_t *canvas,
    int16_t x,
    int16_t y,
    uint16_t length,
    uint16_t color)
{
    return ui_canvas_fill_rect(canvas, x, y, length, 1U, color);
}

/**
 * @brief 将竖直线表示为宽 1 px 的矩形，长度单位为像素。
 * EN: Represent a vertical line as a one-pixel-wide rectangle; length is in pixels.
 */
status_t ui_canvas_draw_vline(ui_canvas_t *canvas,
    int16_t x,
    int16_t y,
    uint16_t length,
    uint16_t color)
{
    return ui_canvas_fill_rect(canvas, x, y, 1U, length, color);
}

/**
 * @brief 分别生成原矩形的四条边，避免分段裁剪产生额外边框。
 * EN: Generate the four original edges separately to avoid false borders at slice boundaries.
 */
status_t ui_canvas_draw_rect(ui_canvas_t *canvas,
    int16_t x,
    int16_t y,
    uint16_t width,
    uint16_t height,
    uint16_t color)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((ui_canvas_is_valid(canvas) == 0U) || (width == 0U) || (height == 0U))
    {
        return STATUS_INVALID_PARAM;
    }

    if ((width == 1U) || (height == 1U))
    {
        ui_canvas_fill_rect_internal(canvas, x, y, width, height, color);
        return STATUS_OK;
    }

    /*
     * 先构造原矩形四条边，再分别裁剪。
     * 不能先裁剪矩形再描边，否则每个分段都会多出上下边框。
     * EN: Construct the original four edges before clipping them separately. Outlining an
     *     already clipped rectangle would add false borders at slice boundaries.
     */
    ui_canvas_fill_rect_internal(canvas, x, y, width, 1U, color);

    ui_canvas_fill_rect_internal(canvas, x, (int32_t)y + height - 1, width, 1U, color);

    if (height > 2U)
    {
        ui_canvas_fill_rect_internal(canvas, x, (int32_t)y + 1, 1U, height - 2U, color);

        ui_canvas_fill_rect_internal(canvas,
            (int32_t)x + width - 1,
            (int32_t)y + 1,
            1U,
            height - 2U,
            color);
    }

    return STATUS_OK;
}

/**
 * @brief 按背景模式将 1bpp 资源转换为当前画布中的 RGB565 像素。
 * EN: Convert a 1bpp resource into RGB565 canvas pixels with the selected background mode.
 */
status_t ui_canvas_draw_mono_bitmap_ex(ui_canvas_t *canvas,
    int16_t x,
    int16_t y,
    uint16_t width,
    uint16_t height,
    const uint8_t *bitmap,
    uint32_t bitmap_size,
    uint16_t foreground,
    uint16_t background,
    ui_background_mode_t background_mode)
{
    ui_canvas_rect_t rect;
    uint32_t source_stride;
    uint32_t source_row;
    uint32_t source_column;
    uint32_t source_index;
    uint32_t target_offset;
    int32_t row;
    int32_t column;
    uint16_t color;
    uint8_t *target;
    uint8_t mask;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((ui_canvas_is_valid(canvas) == 0U) || (bitmap == 0) || (width == 0U) || (height == 0U))
    {
        return STATUS_INVALID_PARAM;
    }

    if ((background_mode != UI_BACKGROUND_SOLID) && (background_mode != UI_BACKGROUND_TRANSPARENT))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 源行跨度始终由原始宽度决定，不随目标裁剪改变。
     * EN: The source row stride depends on the original bitmap width and never changes with
     *     destination clipping.
     */
    source_stride = ((uint32_t)width + 7U) / 8U;

    if (bitmap_size < (source_stride * (uint32_t)height))
    {
        return STATUS_INVALID_PARAM;
    }

    if (ui_canvas_clip_rect(canvas, x, y, width, height, &rect) == 0U)
    {
        return STATUS_OK;
    }

    for (row = rect.top; row < rect.bottom; ++row)
    {
        source_row = (uint32_t)(row - (int32_t)y) * source_stride;

        target_offset = ((uint32_t)(row - (int32_t)canvas->y) * canvas->width +
                            (uint32_t)(rect.left - (int32_t)canvas->x)) *
                        2U;

        target = &canvas->pixels[target_offset];

        for (column = rect.left; column < rect.right; ++column)
        {
            /*
             * 由原图坐标定位源字节及 MSB 优先的位掩码；
             * 目标从裁剪后的起点写入，源图仍按原始宽度换行。
             * EN: Use original image coordinates for byte/bit addressing with MSB-first masks.
             *     Destination writes begin at the clipped origin while source rows retain their
             *     original stride.
             */
            source_column = (uint32_t)(column - (int32_t)x);
            source_index = source_row + (source_column >> 3);
            mask = (uint8_t)(0x80U >> (source_column & 0x07U));

            if ((bitmap[source_index] & mask) != 0U)
            {
                color = foreground;
            }
            else if (background_mode == UI_BACKGROUND_SOLID)
            {
                color = background;
            }
            else
            {
                /*
                 * 不写颜色，也必须前进到下一个 RGB565 像素。
                 * EN: Transparent pixels still advance the destination pointer by one RGB565
                 *     pixel.
                 */
                target += 2U;
                continue;
            }

            *target++ = (uint8_t)(color >> 8);
            *target++ = (uint8_t)color;
        }
    }

    return STATUS_OK;
}

/**
 * @brief 保留原接口及其实底语义，已有调用无需修改。
 * EN: Keep the original API and opaque-background semantics for existing callers.
 */
status_t ui_canvas_draw_mono_bitmap(ui_canvas_t *canvas,
    int16_t x,
    int16_t y,
    uint16_t width,
    uint16_t height,
    const uint8_t *bitmap,
    uint32_t bitmap_size,
    uint16_t foreground,
    uint16_t background)
{
    return ui_canvas_draw_mono_bitmap_ex(canvas,
        x,
        y,
        width,
        height,
        bitmap,
        bitmap_size,
        foreground,
        background,
        UI_BACKGROUND_SOLID);
}

/*
 * ==================== UTF-8 文字测量与绘制 ====================
 * EN: UTF-8 measurement and text drawing.
 */

/**
 * @brief 读取一个 UTF-8 字符，返回转换器使用的字节打包键。
 * 例如：℃ -> 0xE28483，而不是 Unicode 码点 0x2103。
 * 私有调用者保证参数有效，且当前位置不是终止符。
 * 仅成功时更新 cursor 和 code。
 * EN: Decode one character to the converter's packed UTF-8-byte key, for example Celsius
 *     0xE28483 rather than Unicode 0x2103. The private caller supplies valid arguments at a non-
 *     NUL position; update cursor/code only on success.
 */
static status_t ui_text_read_code(const uint8_t **cursor, uint32_t *code)
{
    const uint8_t *p = *cursor;
    uint8_t first = p[0];
    uint8_t second;
    uint8_t third;
    uint32_t value;

    if (first < 0x80U)
    {
        value = first;
        p += 1;
    }
    else if ((first >= 0xC2U) && (first <= 0xDFU))
    {
        second = p[1];

        if ((second & 0xC0U) != 0x80U)
        {
            return STATUS_INVALID_PARAM;
        }

        value = ((uint32_t)first << 8) | (uint32_t)second;

        p += 2;
    }
    else if ((first >= 0xE0U) && (first <= 0xEFU))
    {
        second = p[1];

        /*
         * 第二字节先检查。
         * 若遇到 NUL，在此返回，不继续读取第三字节。
         * EN: Validate the second byte before accessing the third; a NUL terminator therefore
         *     stops the read safely.
         */
        if ((second & 0xC0U) != 0x80U)
        {
            return STATUS_INVALID_PARAM;
        }

        /*
         * 拒绝过长编码和 UTF-16 代理项范围。
         * EN: Reject overlong encodings and UTF-16 surrogate values.
         */
        if (((first == 0xE0U) && (second < 0xA0U)) || ((first == 0xEDU) && (second >= 0xA0U)))
        {
            return STATUS_INVALID_PARAM;
        }

        third = p[2];

        if ((third & 0xC0U) != 0x80U)
        {
            return STATUS_INVALID_PARAM;
        }

        value = ((uint32_t)first << 16) | ((uint32_t)second << 8) | (uint32_t)third;

        p += 3;
    }
    else
    {
        /*
         * 孤立续字节、非法起始字节以及
         * 当前不支持的四字节编码均在此拒绝。
         * EN: Reject isolated continuation bytes, invalid leading bytes and unsupported four-
         *     byte sequences.
         */
        return STATUS_INVALID_PARAM;
    }

    *cursor = p;
    *code = value;

    return STATUS_OK;
}

/**
 * @brief 两套资源均使用UTF-8字节打包键。
 * 默认详情字体缺字时查询中文备用字库；
 * 其它字号不自动混入16px中文。
 * 测量和绘制共用此函数，保证字符选择一致。
 * EN: Both resources use packed UTF-8-byte keys. Only the detail font falls back to the 16 px
 *     Chinese font; other sizes keep their own glyph set. Measurement and drawing share this
 *     lookup.
 */
static const tImage *ui_text_find_glyph(const tFont *font, uint32_t code)
{
    const tFont *current = font;
    uint8_t pass;
    int i;

    for (pass = 0U; pass < 2U; ++pass)
    {
        if ((current == 0) || (current->chars == 0) || (current->length <= 0))
        {
            return 0;
        }

        for (i = 0; i < current->length; ++i)
        {
            if ((uint32_t)current->chars[i].code == code)
            {
                return current->chars[i].image;
            }
        }

        if (font != UI_FONT_DETAIL)
        {
            break;
        }

        current = UI_FONT_CHINESE;
    }

    return 0;
}

/**
 * @brief 测量实际字模宽高及字距，成功后才写入输出尺寸。
 * EN: Measure actual glyph bounds and spacing; commit the output size only on success.
 */
status_t ui_text_measure(const ui_text_style_t *style, const char *text, ui_text_size_t *size)
{
    const uint8_t *p;
    const tImage *glyph;
    uint32_t code;
    uint32_t width = 0U;
    uint32_t height = 0U;
    status_t ret;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((style == 0) || (text == 0) || (size == 0) || (style->font == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    if ((style->font->length <= 0) || (style->font->chars == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    if ((style->align != UI_TEXT_ALIGN_LEFT) && (style->align != UI_TEXT_ALIGN_CENTER) &&
        (style->align != UI_TEXT_ALIGN_RIGHT))
    {
        return STATUS_INVALID_PARAM;
    }

    if ((style->background_mode != UI_BACKGROUND_SOLID) &&
        (style->background_mode != UI_BACKGROUND_TRANSPARENT))
    {
        return STATUS_INVALID_PARAM;
    }

    p = (const uint8_t *)text;

    while (*p != 0U)
    {
        ret = ui_text_read_code(&p, &code);

        if (ret != STATUS_OK)
        {
            return ret;
        }

        /*
         * 与绘制使用同一个查找函数，包含中文备用字库。
         * EN: Use the same lookup as drawing, including the Chinese fallback.
         */
        glyph = ui_text_find_glyph(style->font, code);

        if (glyph == 0)
        {
            return STATUS_NO_DATA;
        }

        if ((glyph->data == 0) || (glyph->width == 0U) || (glyph->height == 0U) ||
            (glyph->dataSize != 8U))
        {
            return STATUS_INVALID_PARAM;
        }

        /*
         * 字距按字符计算，中英文规则一致。
         * EN: Apply letter spacing between characters equally for ASCII and Chinese.
         */
        if (width != 0U)
        {
            width += style->letter_spacing;
        }

        width += glyph->width;

        /*
         * 混排行高采用最大字模高度。
         * EN: Use the tallest glyph as the mixed-text height.
         */
        if (glyph->height > height)
        {
            height = glyph->height;
        }

        if ((width > (uint32_t)INT16_MAX) || (height > (uint32_t)INT16_MAX))
        {
            return STATUS_INVALID_PARAM;
        }
    }

    /*
     * 只有整串编码、查字和尺寸检查全部成功才写输出；
     * 调用方不会取得“只测了一半”的结果。
     * EN: Commit output dimensions only after decoding, lookup and bounds checks succeed for the
     *     entire string; callers never receive a partial measurement.
     */
    size->width = (uint16_t)width;
    size->height = (uint16_t)height;

    return STATUS_OK;
}

/**
 * @brief 先完整校验字符串，再按对齐方式逐字绘入 RAM。
 * EN: Validate the whole string, then draw aligned glyphs into RAM.
 */
status_t ui_text_draw(ui_canvas_t *canvas,
    int16_t x,
    int16_t y,
    const ui_text_style_t *style,
    const char *text)
{
    ui_text_size_t size;
    const uint8_t *p;
    const tImage *glyph;
    uint32_t code;
    int32_t left;
    int32_t cursor_x;
    uint32_t bitmap_size;
    status_t ret;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((canvas == 0) || (canvas->pixels == 0) || (canvas->width == 0U) || (canvas->height == 0U))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 先验证完整字符串。
     * 坏编码或缺字不会先清掉该文字区域的背景。
     * EN: Validate the complete string before drawing, so invalid encoding or missing glyphs
     *     cannot erase its background first.
     */
    ret = ui_text_measure(style, text, &size);
    if (ret != STATUS_OK)
    {
        return ret;
    }

    if (size.width == 0U)
    {
        return STATUS_OK;
    }

    /*
     * 先将左/中/右对齐锚点统一换成字符串最左列；
     * 后续每个字按自身实际宽度推进，保持变宽字体的自然间距。
     * EN: Convert the left/center/right anchor to one starting column, then advance by each
     *     glyph width to preserve proportional spacing.
     */
    left = x;

    if (style->align == UI_TEXT_ALIGN_CENTER)
    {
        left -= (int32_t)(size.width / 2U);
    }
    else if (style->align == UI_TEXT_ALIGN_RIGHT)
    {
        left -= (int32_t)size.width - 1;
    }

    /*
     * 窄化坐标前检查，避免对齐计算产生 int16_t 回绕。
     * EN: Check coordinate bounds before narrowing to int16_t to prevent alignment arithmetic
     *     from wrapping.
     */
    if ((left < INT16_MIN) || (left > INT16_MAX) ||
        ((left + (int32_t)size.width - 1) > INT16_MAX) ||
        (((int32_t)y + (int32_t)size.height - 1) > INT16_MAX))
    {
        return STATUS_INVALID_PARAM;
    }

    if (style->background_mode == UI_BACKGROUND_SOLID)
    {
        ret = ui_canvas_fill_rect(canvas,
            (int16_t)left,
            y,
            size.width,
            size.height,
            style->background);

        if (ret != STATUS_OK)
        {
            return ret;
        }
    }

    /*
     * 当前分段看不到这段文字时，无需逐字绘制。
     * EN: Skip per-glyph drawing when this slice cannot see the text rectangle.
     */
    if (((left + (int32_t)size.width) <= (int32_t)canvas->x) ||
        (left >= ((int32_t)canvas->x + canvas->width)) ||
        (((int32_t)y + size.height) <= (int32_t)canvas->y) ||
        ((int32_t)y >= ((int32_t)canvas->y + canvas->height)))
    {
        return STATUS_OK;
    }

    cursor_x = left;
    p = (const uint8_t *)text;

    while (*p != 0U)
    {
        ret = ui_text_read_code(&p, &code);
        if (ret != STATUS_OK)
        {
            return ret;
        }

        glyph = ui_text_find_glyph(style->font, code);
        if (glyph == 0)
        {
            return STATUS_NO_DATA;
        }

        bitmap_size = (((uint32_t)glyph->width + 7U) / 8U) * (uint32_t)glyph->height;

        ret = ui_canvas_draw_mono_bitmap_ex(canvas,
            (int16_t)cursor_x,
            y,
            glyph->width,
            glyph->height,
            glyph->data,
            bitmap_size,
            style->foreground,
            style->background,
            style->background_mode);

        if (ret != STATUS_OK)
        {
            return ret;
        }

        cursor_x += (int32_t)glyph->width + (int32_t)style->letter_spacing;
    }

    return STATUS_OK;
}

/*
 * ==================== 圆角框、卡片与状态栏 ====================
 * EN: Rounded boxes, port cards and the status bar.
 */

/**
 * @brief 计算圆角框某一行的左右缩进。
 * 使用原框的局部行号，不在分段边缘重新计算圆角起点。
 * EN: Compute each row's rounded-corner inset from the original box coordinates, preserving the
 *     same shape across slice boundaries.
 */
static uint16_t ui_draw_round_inset(uint16_t height, uint16_t radius, uint16_t row)
{
    uint16_t edge;
    uint16_t low;
    uint16_t high;
    uint16_t middle;
    uint32_t radius_twice;
    uint32_t dy_twice;
    uint32_t dx_twice;
    uint32_t limit;

    edge = row;

    if (edge > height - 1U - row)
    {
        edge = (uint16_t)(height - 1U - row);
    }

    if ((radius == 0U) || (edge >= radius))
    {
        return 0U;
    }

    /*
     * 像素中心使用两倍整数坐标，避免浮点和开方。
     * 判断 dx² <= r²-dy²，避免两个平方相加溢出。
     * EN: Use doubled integer pixel-center coordinates instead of floating point or square
     *     roots. Compare dx squared against r squared minus dy squared to avoid overflowing
     *     their sum.
     */
    radius_twice = (uint32_t)radius * 2U;
    dy_twice = radius_twice - (uint32_t)edge * 2U - 1U;

    limit = radius_twice * radius_twice - dy_twice * dy_twice;

    low = 0U;
    high = radius;

    /*
     * 二分寻找本行左侧首个圆内像素。
     * EN: Binary-search the first pixel inside the circular corner on this row.
     */
    while (low < high)
    {
        middle = (uint16_t)(low + (high - low) / 2U);
        dx_twice = radius_twice - (uint32_t)middle * 2U - 1U;

        if (dx_twice * dx_twice <= limit)
        {
            high = middle;
        }
        else
        {
            low = (uint16_t)(middle + 1U);
        }
    }

    return low;
}

/**
 * @brief 绘制左闭右开的水平跨度。
 * 调用者已检查形状端点，并保证 y 位于当前画布内。
 * EN: Draw a half-open horizontal span. The caller validates the shape endpoints and ensures Y
 *     lies within the current canvas.
 */
static status_t ui_draw_span(ui_canvas_t *canvas,
    int32_t left,
    int32_t right,
    int32_t y,
    uint16_t color)
{
    int32_t view_right = (int32_t)canvas->x + canvas->width;

    if (left < (int32_t)canvas->x)
    {
        left = canvas->x;
    }

    if (right > view_right)
    {
        right = view_right;
    }

    if (left >= right)
    {
        return STATUS_OK;
    }

    return ui_canvas_draw_hline(canvas, (int16_t)left, (int16_t)y, (uint16_t)(right - left), color);
}

/**
 * @brief 逐行组合圆角框的边框与内区，支持实底或透明填充。
 * EN: Compose rounded borders and interiors row by row with solid or transparent fill.
 */
status_t ui_draw_box(ui_canvas_t *canvas, const ui_rect_t *rect, const ui_draw_box_style_t *style)
{
    uint32_t row_bytes;
    uint16_t short_side;
    uint16_t border;
    uint16_t inner_width;
    uint16_t inner_height;
    uint16_t inner_radius;
    uint16_t inset;
    int32_t top;
    int32_t bottom;
    int32_t row;
    int32_t inner_top;
    int32_t outer_left;
    int32_t outer_right;
    int32_t inner_left;
    int32_t inner_right;
    status_t status;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((canvas == 0) || (rect == 0) || (style == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    if ((canvas->pixels == 0) || (canvas->width == 0U) || (canvas->height == 0U) ||
        (rect->width == 0U) || (rect->height == 0U))
    {
        return STATUS_INVALID_PARAM;
    }

    row_bytes = (uint32_t)canvas->width * 2U;

    if ((uint32_t)canvas->height > canvas->length / row_bytes)
    {
        return STATUS_INVALID_PARAM;
    }

    if ((style->fill_mode != UI_DRAW_FILL_NONE) && (style->fill_mode != UI_DRAW_FILL_SOLID))
    {
        return STATUS_INVALID_PARAM;
    }

    short_side = (rect->width < rect->height) ? rect->width : rect->height;

    if ((style->radius > short_side / 2U) || (style->border_width > short_side / 2U))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 先检查，再向现有 int16_t 坐标接口传递。
     * EN: Check bounds before narrowing to the existing int16_t coordinate API.
     */
    if (((int32_t)rect->x + rect->width - 1 > INT16_MAX) ||
        ((int32_t)rect->y + rect->height - 1 > INT16_MAX))
    {
        return STATUS_INVALID_PARAM;
    }

    top = rect->y;
    bottom = (int32_t)rect->y + rect->height;

    if (top < (int32_t)canvas->y)
    {
        top = canvas->y;
    }

    if (bottom > (int32_t)canvas->y + canvas->height)
    {
        bottom = (int32_t)canvas->y + canvas->height;
    }

    if (((int32_t)rect->x + rect->width <= (int32_t)canvas->x) ||
        ((int32_t)rect->x >= (int32_t)canvas->x + canvas->width) || (top >= bottom))
    {
        return STATUS_OK;
    }

    border = style->border_width;

    if ((border == 0U) && (style->fill_mode == UI_DRAW_FILL_NONE))
    {
        return STATUS_OK;
    }

    /*
     * 边框向内收缩出内区，内圆角半径同步减去边框宽度且不小于零。
     * 逐行按外轮廓和内轮廓的差绘边框，透明模式保留中间已有底图。
     * EN: Inset the border to obtain the interior and reduce its corner radius with a zero
     *     floor. Draw the row-wise difference of outer/inner contours, preserving the middle in
     *     transparent mode.
     */
    inner_width = (uint16_t)(rect->width - 2U * border);
    inner_height = (uint16_t)(rect->height - 2U * border);

    inner_radius = (style->radius > border) ? (uint16_t)(style->radius - border) : 0U;

    inner_top = (int32_t)rect->y + border;

    /*
     * 只遍历当前画布实际可见的行。
     * EN: Iterate only rows visible in the current canvas view.
     */
    for (row = top; row < bottom; ++row)
    {
        inset = ui_draw_round_inset(rect->height, style->radius, (uint16_t)(row - rect->y));

        outer_left = (int32_t)rect->x + inset;
        outer_right = (int32_t)rect->x + rect->width - inset;

        if (border == 0U)
        {
            status = ui_draw_span(canvas, outer_left, outer_right, row, style->fill_color);
        }
        else if ((inner_width == 0U) || (inner_height == 0U) || (row < inner_top) ||
                 (row >= inner_top + inner_height))
        {
            /*
             * 本行没有内区，整段属于边框。
             * EN: Rows with no inner region belong entirely to the border.
             */
            status = ui_draw_span(canvas, outer_left, outer_right, row, style->border_color);
        }
        else
        {
            inset = ui_draw_round_inset(inner_height, inner_radius, (uint16_t)(row - inner_top));

            inner_left = (int32_t)rect->x + border + inset;
            inner_right = (int32_t)rect->x + border + inner_width - inset;

            /*
             * 只写左右边框，透明内区不会被提前覆盖。
             * EN: Draw the left and right border separately so a transparent interior is never
             *     overwritten first.
             */
            status = ui_draw_span(canvas, outer_left, inner_left, row, style->border_color);

            if (status == STATUS_OK)
            {
                status = ui_draw_span(canvas, inner_right, outer_right, row, style->border_color);
            }

            if ((status == STATUS_OK) && (style->fill_mode == UI_DRAW_FILL_SOLID))
            {
                status = ui_draw_span(canvas, inner_left, inner_right, row, style->fill_color);
            }
        }

        if (status != STATUS_OK)
        {
            return status;
        }
    }

    return STATUS_OK;
}

/**
 * @brief 将卡片内部的相对区域转换为全屏区域。
 * 调用者已检查外框端点及 padding 范围。
 * EN: Convert a card-relative slot to screen coordinates after the caller validates outer
 *     endpoints and padding.
 */
static status_t ui_draw_card_resolve_rect(const ui_rect_t *bounds,
    const ui_rect_t *relative,
    uint16_t padding,
    ui_rect_t *absolute)
{
    if ((relative->width == 0U) || (relative->height == 0U) ||
        ((int32_t)relative->x < (int32_t)padding) || ((int32_t)relative->y < (int32_t)padding) ||
        (((int32_t)relative->x + relative->width) > ((int32_t)bounds->width - padding)) ||
        (((int32_t)relative->y + relative->height) > ((int32_t)bounds->height - padding)))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 相对区域已包含于合法外框，
     * 因此平移后的坐标仍可由 int16_t 表示。
     * EN: The relative slot fits within the valid outer box, so translated coordinates remain
     *     representable by int16_t.
     */
    *absolute = *relative;
    absolute->x = (int16_t)((int32_t)bounds->x + relative->x);
    absolute->y = (int16_t)((int32_t)bounds->y + relative->y);

    return STATUS_OK;
}

/**
 * @brief 在固定矩形内按真实字模水平对齐、垂直居中绘字。
 * EN: Draw native-size text with horizontal alignment and vertical centering in a fixed slot.
 */
status_t ui_draw_text(ui_canvas_t *canvas,
    const ui_rect_t *rect,
    const char *text,
    const tFont *font,
    uint16_t color,
    ui_text_align_t align)
{
    ui_text_style_t style = { .font = font,
        .foreground = color,
        .background = 0U,
        .letter_spacing = 0U,
        .align = align,
        .background_mode = UI_BACKGROUND_TRANSPARENT };

    ui_text_size_t size;
    int32_t x;
    int32_t y;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((canvas == 0) || (canvas->pixels == 0) || (canvas->width == 0U) || (canvas->height == 0U) ||
        (rect == 0) || (rect->width == 0U) || (rect->height == 0U) || (text == 0) || (font == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 当前画布分段看不到该区域时直接跳过。
     * EN: Skip slots outside the current canvas slice.
     */
    if (((int32_t)rect->x + rect->width <= canvas->x) ||
        ((int32_t)rect->y + rect->height <= canvas->y) ||
        ((int32_t)rect->x >= (int32_t)canvas->x + canvas->width) ||
        ((int32_t)rect->y >= (int32_t)canvas->y + canvas->height))
    {
        return STATUS_OK;
    }

    RETURN_IF_ERROR(ui_text_measure(&style, text, &size));

    if ((size.width > rect->width) || (size.height > rect->height))
    {
        return STATUS_INVALID_PARAM;
    }

    if (size.width == 0U)
    {
        return STATUS_OK;
    }

    x = rect->x;

    if (align == UI_TEXT_ALIGN_CENTER)
    {
        x += rect->width / 2U;
    }
    else if (align == UI_TEXT_ALIGN_RIGHT)
    {
        x += (int32_t)rect->width - 1;
    }

    y = (int32_t)rect->y + (rect->height - size.height) / 2U;

    if ((x < INT16_MIN) || (x > INT16_MAX) || (y < INT16_MIN) || (y > INT16_MAX))
    {
        return STATUS_INVALID_PARAM;
    }

    return ui_text_draw(canvas, (int16_t)x, (int16_t)y, &style, text);
}

/**
 * @brief 在固定区域内绘制透明文字。
 * 不缩放、不截断；放不下时由页面调整格式或布局。
 * EN: Draw transparent text in a fixed slot without scaling or truncation. The page must adjust
 *     formatting or geometry if it does not fit.
 */
static status_t ui_draw_card_text(ui_canvas_t *canvas,
    const ui_rect_t *rect,
    const char *text,
    const tFont *font,
    uint16_t color,
    ui_text_align_t align)
{
    ui_text_style_t text_style = { font,
        color,
        0U, /* 透明模式忽略背景色。 / The background color is ignored in transparent mode. */
        0U,
        align,
        UI_BACKGROUND_TRANSPARENT };

    ui_text_size_t size;
    int32_t anchor_x;

    RETURN_IF_ERROR(ui_text_measure(&text_style, text, &size));

    if ((size.width > rect->width) || (size.height > rect->height))
    {
        return STATUS_INVALID_PARAM;
    }

    anchor_x = rect->x;

    if (align == UI_TEXT_ALIGN_CENTER)
    {
        anchor_x += rect->width / 2U;
    }
    else if (align == UI_TEXT_ALIGN_RIGHT)
    {
        anchor_x += (int32_t)rect->width - 1;
    }

    return ui_text_draw(canvas, (int16_t)anchor_x, rect->y, &text_style, text);
}

/**
 * @brief 按布局、显示内容和样式组合一张端口卡片。
 * EN: Compose one port card from its layout, prepared content and style.
 */
status_t ui_draw_port_card(ui_canvas_t *canvas,
    const ui_draw_port_card_layout_t *layout,
    const ui_draw_port_card_content_t *content,
    const ui_draw_port_card_style_t *style)
{
    static const ui_draw_port_card_alignment_t default_alignment = { .title = UI_TEXT_ALIGN_LEFT,
        .power = UI_TEXT_ALIGN_CENTER,
        .voltage = UI_TEXT_ALIGN_LEFT,
        .current = UI_TEXT_ALIGN_RIGHT };

    ui_rect_t icon_rect;
    ui_rect_t indicator_rect;
    ui_rect_t title_rect;
    ui_rect_t power_rect;
    ui_rect_t voltage_rect;
    ui_rect_t current_rect;

    ui_draw_box_style_t indicator_style;

    const ui_draw_port_card_alignment_t *alignment;
    const tFont *title_font;
    const tImage *image;

    uint32_t row_bytes;
    uint32_t bitmap_size;
    uint16_t short_side;
    uint16_t padding;
    int16_t icon_x;
    int16_t icon_y;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((canvas == 0) || (layout == 0) || (content == 0) || (style == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    if ((canvas->pixels == 0) || (canvas->width == 0U) || (canvas->height == 0U) ||
        (layout->bounds.width == 0U) || (layout->bounds.height == 0U) || (style->power_font == 0) ||
        (style->detail_font == 0) || (content->title == 0) || (content->power == 0) ||
        (content->voltage == 0) || (content->current == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    alignment = (style->alignment != 0) ? style->alignment : &default_alignment;

    /*
     * 未单独设置标题字体时，保持旧卡片行为。
     * EN: Fall back to the detail font when no separate title font is supplied.
     */
    title_font = (style->title_font != 0) ? style->title_font : style->detail_font;

    row_bytes = (uint32_t)canvas->width * 2U;

    if ((uint32_t)canvas->height > canvas->length / row_bytes)
    {
        return STATUS_INVALID_PARAM;
    }

    if (((int32_t)layout->bounds.x + layout->bounds.width - 1 > INT16_MAX) ||
        ((int32_t)layout->bounds.y + layout->bounds.height - 1 > INT16_MAX))
    {
        return STATUS_INVALID_PARAM;
    }

    short_side = (layout->bounds.width < layout->bounds.height) ? layout->bounds.width
                                                                : layout->bounds.height;

    if ((style->box.radius > short_side / 2U) || (style->box.border_width > short_side / 2U) ||
        ((style->box.fill_mode != UI_DRAW_FILL_NONE) &&
            (style->box.fill_mode != UI_DRAW_FILL_SOLID)) ||
        (layout->indicator.width != layout->indicator.height) ||
        ((style->icon_background_mode != UI_BACKGROUND_SOLID) &&
            (style->icon_background_mode != UI_BACKGROUND_TRANSPARENT)))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 使用矩形安全内区保护圆角及边框，
     * 不改变画布真实行跨度。
     * EN: Protect rounded corners and borders with a rectangular safe inset while retaining the
     *     canvas's actual pixel stride.
     */
    padding =
        (style->box.radius > style->box.border_width) ? style->box.radius : style->box.border_width;

    RETURN_IF_ERROR(ui_draw_card_resolve_rect(&layout->bounds, &layout->icon, padding, &icon_rect));

    RETURN_IF_ERROR(
        ui_draw_card_resolve_rect(&layout->bounds, &layout->indicator, padding, &indicator_rect));

    RETURN_IF_ERROR(
        ui_draw_card_resolve_rect(&layout->bounds, &layout->title, padding, &title_rect));

    RETURN_IF_ERROR(
        ui_draw_card_resolve_rect(&layout->bounds, &layout->power, padding, &power_rect));

    RETURN_IF_ERROR(
        ui_draw_card_resolve_rect(&layout->bounds, &layout->voltage, padding, &voltage_rect));

    RETURN_IF_ERROR(
        ui_draw_card_resolve_rect(&layout->bounds, &layout->current, padding, &current_rect));

    /*
     * 不在当前片段内，无需处理图片和文字。
     * EN: An invisible card needs no image or text processing for this slice.
     */
    if ((((int32_t)layout->bounds.x + layout->bounds.width) <= (int32_t)canvas->x) ||
        ((int32_t)layout->bounds.x >= ((int32_t)canvas->x + canvas->width)) ||
        (((int32_t)layout->bounds.y + layout->bounds.height) <= (int32_t)canvas->y) ||
        ((int32_t)layout->bounds.y >= ((int32_t)canvas->y + canvas->height)))
    {
        return STATUS_OK;
    }

    image = content->icon;

    if (image != 0)
    {
        if ((image->data == 0) || (image->dataSize != 8U) || (image->width == 0U) ||
            (image->height == 0U) || (image->width > icon_rect.width) ||
            (image->height > icon_rect.height))
        {
            return STATUS_INVALID_PARAM;
        }
    }

    /*
     * 布局及可见性确认后再按外框 → 图标 → 状态点 → 各文字槽的顺序合成。
     * 任一组件失败立即上报，刷新器不会发送这个生成失败的片段。
     * EN: After layout/visibility checks, compose box, icon, indicator and text slots in order.
     *     Propagate any failure so the renderer cannot submit an incomplete slice.
     */
    RETURN_IF_ERROR(ui_draw_box(canvas, &layout->bounds, &style->box));

    if (image == 0)
    {
        RETURN_IF_ERROR(ui_canvas_fill_rect(canvas,
            icon_rect.x,
            icon_rect.y,
            icon_rect.width,
            icon_rect.height,
            style->icon_color));
    }
    else
    {
        /*
         * 图片按原尺寸在图标区域内居中。
         * EN: Center the native-size image inside its icon slot.
         */
        icon_x = (int16_t)((int32_t)icon_rect.x + (int32_t)(icon_rect.width - image->width) / 2);

        icon_y = (int16_t)((int32_t)icon_rect.y + (int32_t)(icon_rect.height - image->height) / 2);

        bitmap_size = (((uint32_t)image->width + 7U) / 8U) * image->height;

        RETURN_IF_ERROR(ui_canvas_draw_mono_bitmap_ex(canvas,
            icon_x,
            icon_y,
            image->width,
            image->height,
            image->data,
            bitmap_size,
            style->icon_color,
            style->box.fill_color,
            style->icon_background_mode));
    }

    indicator_style.radius = indicator_rect.width / 2U;
    indicator_style.border_width = 0U;
    indicator_style.border_color = style->indicator_color;
    indicator_style.fill_color = style->indicator_color;
    indicator_style.fill_mode = UI_DRAW_FILL_SOLID;

    RETURN_IF_ERROR(ui_draw_box(canvas, &indicator_rect, &indicator_style));

    RETURN_IF_ERROR(ui_draw_card_text(canvas,
        &title_rect,
        content->title,
        title_font,
        style->title_color,
        alignment->title));

    RETURN_IF_ERROR(ui_draw_card_text(canvas,
        &power_rect,
        content->power,
        style->power_font,
        style->power_color,
        alignment->power));

    RETURN_IF_ERROR(ui_draw_card_text(canvas,
        &voltage_rect,
        content->voltage,
        style->detail_font,
        style->detail_color,
        alignment->voltage));

    return ui_draw_card_text(canvas,
        &current_rect,
        content->current,
        style->detail_font,
        style->detail_color,
        alignment->current);
}

/**
 * @brief 图片资源只借用，不复制、不缩放。
 * tImage 没有长度字段，调用方须保证资源实际长度正确。
 * EN: Borrow image resources without copying or scaling. tImage has no byte-length field, so the
 *     caller must provide correctly sized storage.
 */
static status_t ui_draw_statusbar_image(ui_canvas_t *canvas,
    const ui_rect_t *rect,
    const tImage *image,
    uint16_t foreground,
    uint16_t background,
    ui_background_mode_t background_mode)
{
    uint32_t bitmap_size;
    int16_t x;
    int16_t y;

    if (image == 0)
    {
        return ui_canvas_fill_rect(canvas, rect->x, rect->y, rect->width, rect->height, foreground);
    }

    if ((image->data == 0) || (image->dataSize != 8U) || (image->width == 0U) ||
        (image->height == 0U) || (image->width > rect->width) || (image->height > rect->height))
    {
        return STATUS_INVALID_PARAM;
    }

    x = (int16_t)((int32_t)rect->x + (int32_t)(rect->width - image->width) / 2);

    y = (int16_t)((int32_t)rect->y + (int32_t)(rect->height - image->height) / 2);

    bitmap_size = (((uint32_t)image->width + 7U) / 8U) * image->height;

    return ui_canvas_draw_mono_bitmap_ex(canvas,
        x,
        y,
        image->width,
        image->height,
        image->data,
        bitmap_size,
        foreground,
        background,
        background_mode);
}

/**
 * @brief 将显示开关状态映射为图像与颜色，再调用公共绘图路径。
 * EN: Map a display switch state to its image/color and reuse the image drawing path.
 */
static status_t ui_draw_statusbar_switch(ui_canvas_t *canvas,
    const ui_rect_t *rect,
    ui_draw_switch_t state,
    const ui_draw_switch_images_t *images,
    const ui_draw_statusbar_style_t *style)
{
    const tImage *image;
    uint16_t color;

    switch (state)
    {
    case UI_DRAW_SWITCH_ON:
        image = images->on;
        color = style->on_color;
        break;

    case UI_DRAW_SWITCH_OFF:
        image = images->off;
        color = style->off_color;
        break;

    case UI_DRAW_SWITCH_UNKNOWN:
        image = images->on;
        color = style->unknown_color;
        break;

    default:
        return STATUS_INVALID_PARAM;
    }

    return ui_draw_statusbar_image(canvas,
        rect,
        image,
        color,
        style->background_color,
        style->icon_background_mode);
}

/**
 * @brief 只覆盖当前9×18温度计的10个动态像素。
 * 用户坐标：第5列，从下第6～15行，1起算。
 * 程序坐标：左上0起算，x=4，y=3～12。
 * 上段写背景，下段写前景，完整覆盖10像素。
 * 不读取旧画面，不修改资源，不重画外轮廓。
 * 调用方已验证画布及图标区域。
 * EN: Update only the ten dynamic pixels of the current 9x18 thermometer. User one-based bottom-
 *     origin coordinates map to top-left zero-based x=4, y=3..12. Write background above and
 *     foreground below, covering all ten pixels without reading the LCD, changing resources or
 *     redrawing the outline. The caller validates the canvas and slot.
 */
status_t ui_draw_statusbar_temperature_fill(ui_canvas_t *canvas,
    const ui_rect_t *rect,
    const tImage *image,
    uint8_t level,
    uint16_t foreground,
    uint16_t background)
{
    uint16_t empty_rows;
    int16_t x;
    int16_t top;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((canvas == 0) || (rect == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    if (image == 0)
    {
        return STATUS_OK;
    }

    if ((image->width != 9U) || (image->height != 18U) || (rect->width < image->width) ||
        (rect->height < image->height) || (level > UI_DRAW_TEMPERATURE_LEVEL_MAX))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 当前9×18资源的动态列：
     * 左上0起算，x=4，y=3～12。
     * EN: For the 9x18 resource, the dynamic column is at zero-based x=4, y=3..12 from the top
     *     left.
     */
    x = (int16_t)((int32_t)rect->x + (int32_t)(rect->width - image->width) / 2 + 4);

    top = (int16_t)((int32_t)rect->y + (int32_t)(rect->height - image->height) / 2 + 3);

    empty_rows = (uint16_t)(UI_DRAW_TEMPERATURE_LEVEL_MAX - level);

    if (empty_rows != 0U)
    {
        RETURN_IF_ERROR(ui_canvas_draw_vline(canvas, x, top, empty_rows, background));
    }

    if (level != UI_DRAW_TEMPERATURE_LEVEL_EMPTY)
    {
        RETURN_IF_ERROR(ui_canvas_draw_vline(canvas,
            x,
            (int16_t)((int32_t)top + empty_rows),
            level,
            foreground));
    }

    return STATUS_OK;
}

/**
 * @brief 先合成背景，再绘制开关图标、温度、健康灯及文字。
 * EN: Compose background, switch icons, thermometer, health dot and text in order.
 */
status_t ui_draw_statusbar(ui_canvas_t *canvas,
    const ui_draw_statusbar_layout_t *layout,
    const ui_draw_statusbar_content_t *content,
    const ui_draw_statusbar_style_t *style)
{
    ui_rect_t audio_rect;
    ui_rect_t sd_rect;
    ui_rect_t fan_rect;
    ui_rect_t fan_text_rect;
    ui_rect_t temperature_icon_rect;
    ui_rect_t temperature_text_rect;
    ui_rect_t indicator_rect;

    ui_draw_box_style_t indicator_style;
    uint32_t row_bytes;
    uint16_t indicator_color;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((canvas == 0) || (layout == 0) || (content == 0) || (style == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    if ((canvas->pixels == 0) || (canvas->width == 0U) || (canvas->height == 0U) ||
        (layout->bounds.width == 0U) || (layout->bounds.height == 0U) || (style->font == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    row_bytes = (uint32_t)canvas->width * 2U;

    if ((uint32_t)canvas->height > canvas->length / row_bytes)
    {
        return STATUS_INVALID_PARAM;
    }

    if (((int32_t)layout->bounds.x + layout->bounds.width - 1 > INT16_MAX) ||
        ((int32_t)layout->bounds.y + layout->bounds.height - 1 > INT16_MAX) ||
        (layout->indicator.width != layout->indicator.height))
    {
        return STATUS_INVALID_PARAM;
    }

    if (((uint32_t)content->audio_state > (uint32_t)UI_DRAW_SWITCH_ON) ||
        ((uint32_t)content->sd_state > (uint32_t)UI_DRAW_SWITCH_ON) ||
        ((uint32_t)content->fan_state > (uint32_t)UI_DRAW_SWITCH_ON) ||
        ((uint32_t)content->health > (uint32_t)UI_DRAW_HEALTH_ERROR) ||
        (content->temperature_level > UI_DRAW_TEMPERATURE_LEVEL_MAX) ||
        ((style->icon_background_mode != UI_BACKGROUND_SOLID) &&
            (style->icon_background_mode != UI_BACKGROUND_TRANSPARENT)))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 固定数组也必须在容量内含 NUL，避免后续测量或绘字读到数组之外。
     * EN: Require NUL within each fixed string array before measurement/drawing can traverse
     *     beyond its capacity.
     */
    if ((memchr(content->fan_text, '\0', sizeof(content->fan_text)) == 0) ||
        (memchr(content->temperature_text, '\0', sizeof(content->temperature_text)) == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    RETURN_IF_ERROR(
        ui_draw_card_resolve_rect(&layout->bounds, &layout->audio_icon, 0U, &audio_rect));

    RETURN_IF_ERROR(ui_draw_card_resolve_rect(&layout->bounds, &layout->sd_icon, 0U, &sd_rect));

    RETURN_IF_ERROR(ui_draw_card_resolve_rect(&layout->bounds, &layout->fan_icon, 0U, &fan_rect));

    RETURN_IF_ERROR(
        ui_draw_card_resolve_rect(&layout->bounds, &layout->fan_text, 0U, &fan_text_rect));

    RETURN_IF_ERROR(ui_draw_card_resolve_rect(&layout->bounds,
        &layout->temperature_icon,
        0U,
        &temperature_icon_rect));

    RETURN_IF_ERROR(ui_draw_card_resolve_rect(&layout->bounds,
        &layout->temperature_text,
        0U,
        &temperature_text_rect));

    RETURN_IF_ERROR(
        ui_draw_card_resolve_rect(&layout->bounds, &layout->indicator, 0U, &indicator_rect));

    /*
     * 不在当前RAM片段内，无需处理。
     * EN: Skip a status bar outside the current RAM slice.
     */
    if ((((int32_t)layout->bounds.x + layout->bounds.width) <= (int32_t)canvas->x) ||
        ((int32_t)layout->bounds.x >= ((int32_t)canvas->x + canvas->width)) ||
        (((int32_t)layout->bounds.y + layout->bounds.height) <= (int32_t)canvas->y) ||
        ((int32_t)layout->bounds.y >= ((int32_t)canvas->y + canvas->height)))
    {
        return STATUS_OK;
    }

    /*
     * 沿用现有整帧合成流程，先建立本段背景。
     * EN: Establish this slice's status-bar background before composing its contents.
     */
    RETURN_IF_ERROR(ui_canvas_fill_rect(canvas,
        layout->bounds.x,
        layout->bounds.y,
        layout->bounds.width,
        layout->bounds.height,
        style->background_color));

    RETURN_IF_ERROR(ui_draw_statusbar_switch(canvas,
        &audio_rect,
        content->audio_state,
        &style->audio_images,
        style));

    RETURN_IF_ERROR(
        ui_draw_statusbar_switch(canvas, &sd_rect, content->sd_state, &style->sd_images, style));

    RETURN_IF_ERROR(
        ui_draw_statusbar_switch(canvas, &fan_rect, content->fan_state, &style->fan_images, style));

    /*
     * 静态轮廓按既有场景绘制流程合成。
     * EN: Compose the static thermometer outline using the existing scene drawing path.
     */
    RETURN_IF_ERROR(ui_draw_statusbar_image(canvas,
        &temperature_icon_rect,
        style->temperature_image,
        style->temperature_icon_color,
        style->background_color,
        style->icon_background_mode));

    /*
     * 动态列独立覆盖全部10像素。
     * 前景与背景共同完成升温、降温和无效状态更新。
     * EN: Overwrite all ten dynamic pixels. Background and foreground together handle rising,
     *     falling and invalid temperatures.
     */
    RETURN_IF_ERROR(ui_draw_statusbar_temperature_fill(canvas,
        &temperature_icon_rect,
        style->temperature_image,
        content->temperature_level,
        style->temperature_icon_color,
        style->background_color));

    indicator_color = style->warning_color;

    if (content->health == UI_DRAW_HEALTH_NORMAL)
    {
        indicator_color = style->normal_color;
    }
    else if (content->health == UI_DRAW_HEALTH_ERROR)
    {
        indicator_color = style->error_color;
    }

    indicator_style.radius = indicator_rect.width / 2U;
    indicator_style.border_width = 0U;
    indicator_style.border_color = indicator_color;
    indicator_style.fill_color = indicator_color;
    indicator_style.fill_mode = UI_DRAW_FILL_SOLID;

    RETURN_IF_ERROR(ui_draw_box(canvas, &indicator_rect, &indicator_style));

    RETURN_IF_ERROR(ui_draw_card_text(canvas,
        &fan_text_rect,
        content->fan_text,
        style->font,
        style->text_color,
        UI_TEXT_ALIGN_LEFT));

    return ui_draw_card_text(canvas,
        &temperature_text_rect,
        content->temperature_text,
        style->font,
        style->text_color,
        UI_TEXT_ALIGN_LEFT);
}