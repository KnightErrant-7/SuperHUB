#ifndef UI_DRAW_H
#define UI_DRAW_H

/*
 * UI 统一绘图入口：画布、基础图元、文字及组合组件。
 * 所有绘制同步写 RAM，不分配缓冲、不访问 APP 或 LCD、不推进 DMA。
 * 缓冲的所有权和发送时序由 ui_render 管理。
 * EN: Unified drawing API for canvases, primitives, text and composed widgets. All functions
 *     synchronously write RAM without allocating buffers, accessing APP/LCD or advancing DMA.
 *     ui_render owns the buffer and transmission timing.
 */

#include <stdint.h>
#include "com_status.h"
#include "ui_font.h"

/*
 * ==================== 画布、裁剪与基础图元 ====================
 * EN: Canvas, clipping and primitive drawing.
 */

/*
 * RAM像素画布：裁剪、线段与位图基础操作，不发送到LCD。
 * EN: RAM-only canvas primitives; these operations do not send pixels to the LCD.
 */

typedef struct
{
    /*
     * 通用矩形：起点支持负值以便裁剪，宽高为像素数；
     * 解释为全屏坐标还是组件相对坐标，由使用该矩形的接口约定。
     * EN: General rectangle: signed origins support clipping, dimensions count pixels; each API
     *     specifies screen-relative versus component-local coordinates.
     */
    int16_t x;
    int16_t y;
    uint16_t width;
    uint16_t height;
} ui_rect_t;

typedef enum
{
    /*
     * 使用背景色覆盖 0 位。
     * EN: Write background color for zero bits.
     */
    UI_BACKGROUND_SOLID = 0,

    /*
     * 跳过 0 位，保留当前 RAM 底图。
     * EN: Skip zero bits and preserve the current RAM image.
     */
    UI_BACKGROUND_TRANSPARENT
} ui_background_mode_t;

/*
 * RAM 画布视图。
 * pixels 按行连续保存 RGB565，每个像素高字节在前。
 * x/y 为视图在屏幕上的左上角，length 为实际使用字节数。
 * 通过 bind 建立，成功后不要直接修改描述字段。
 * 画布不分配内存，也不管理 DMA。
 * EN: A borrowed RAM view containing row-major RGB565 pixels, high byte first. x/y are screen-
 *     space view origins; length is the active byte count. Bind the view before use and do not
 *     edit its fields afterward. No allocation or DMA management is performed.
 */
typedef struct
{
    uint8_t *pixels;
    uint32_t length;
    uint16_t x;
    uint16_t y;
    uint16_t width;
    uint16_t height;
} ui_canvas_t;

/**
 * @brief 将外部缓冲绑定为画布，不清空像素。
 * capacity_bytes 为缓冲实际容量。
 * 空指针、空尺寸或容量不足返回 INVALID_PARAM；
 * 失败不修改原绑定，调用者必须检查返回值。
 * 不检查物理屏幕边界，由提交显示事务时检查。
 * EN: Bind caller-owned storage without clearing it. capacity_bytes is the actual capacity. Null
 *     arguments, zero dimensions or insufficient capacity return INVALID_PARAM without changing
 *     the previous binding. Physical screen bounds are checked when submitting the display
 *     transaction.
 */
status_t ui_canvas_bind(ui_canvas_t *canvas,
    uint8_t *pixels,
    uint32_t capacity_bytes,
    uint16_t x,
    uint16_t y,
    uint16_t width,
    uint16_t height);

/**
 * @brief 以高字节在前的 RGB565 顺序填充整个画布。
 * EN: Fill the entire view with high-byte-first RGB565 pixels.
 *
 * @note 以下函数只同步写 RAM，不操作屏幕或等待 DMA。
 * x/y 使用全屏有符号坐标，支持负坐标裁剪。
 * 合法但完全位于视图外的图形返回 OK，不修改像素。
 * 空尺寸或无效参数返回 INVALID_PARAM。
 * DMA 借用该像素缓冲期间，不得调用这些绘图函数。
 * EN: These operations synchronously modify RAM only. Coordinates are signed screen pixels, with
 *     clipping for negative positions. Invisible valid shapes return OK; zero dimensions or
 *     invalid arguments return INVALID_PARAM. Never draw into a buffer while DMA borrows it.
 */
status_t ui_canvas_clear(ui_canvas_t *canvas, uint16_t color);

/**
 * @brief 通过 1×1 矩形复用统一的裁剪及写像素路径。
 * EN: Reuse rectangle clipping and writes for one pixel.
 */
status_t ui_canvas_draw_pixel(ui_canvas_t *canvas, int16_t x, int16_t y, uint16_t color);

/**
 * @brief 填充矩形与当前画布相交的部分，不改变原图形坐标。
 * EN: Fill the rectangle/view intersection without changing the original geometry.
 */
status_t ui_canvas_fill_rect(ui_canvas_t *canvas,
    int16_t x,
    int16_t y,
    uint16_t width,
    uint16_t height,
    uint16_t color);

/**
 * @brief 将水平线表示为高 1 px 的矩形，长度单位为像素。
 * EN: Represent a horizontal line as a one-pixel-high rectangle; length is in pixels.
 */
status_t ui_canvas_draw_hline(ui_canvas_t *canvas,
    int16_t x,
    int16_t y,
    uint16_t length,
    uint16_t color);

/**
 * @brief 将竖直线表示为宽 1 px 的矩形，长度单位为像素。
 * EN: Represent a vertical line as a one-pixel-wide rectangle; length is in pixels.
 */
status_t ui_canvas_draw_vline(ui_canvas_t *canvas,
    int16_t x,
    int16_t y,
    uint16_t length,
    uint16_t color);

/**
 * @brief 分别生成原矩形的四条边，避免分段裁剪产生额外边框。
 * EN: Generate the four original edges separately to avoid false borders at slice boundaries.
 */
status_t ui_canvas_draw_rect(ui_canvas_t *canvas,
    int16_t x,
    int16_t y,
    uint16_t width,
    uint16_t height,
    uint16_t color);

/**
 * @brief 绘制不透明单色位图。
 * 每行占 ceil(width / 8) 字节，bit7 对应最左侧像素；
 * 1 使用 foreground，0 使用 background。
 * bitmap_size 为源缓冲可读字节数，允许包含额外尾部数据。
 * 裁剪保持原图行跨度；源缓冲不得与画布缓冲重叠。
 * EN: Opaque, row-aligned 1bpp bitmap: ceil(width/8) bytes per row, bit7 at the left. One
 *     selects foreground and zero selects background. bitmap_size is readable source capacity
 *     and may include trailing bytes. Clipping preserves source stride; source and destination
 *     must not overlap.
 */
status_t ui_canvas_draw_mono_bitmap(ui_canvas_t *canvas,
    int16_t x,
    int16_t y,
    uint16_t width,
    uint16_t height,
    const uint8_t *bitmap,
    uint32_t bitmap_size,
    uint16_t foreground,
    uint16_t background);

/**
 * @brief 单色位图扩展绘制。
 * 源格式、裁剪和缓冲所有权与原单色接口相同。
 * SOLID：1 使用 foreground，0 使用 background。
 * TRANSPARENT：只绘制 1，忽略 background，不读取 LCD 背景。
 * 非法背景模式返回 INVALID_PARAM。
 * EN: The extended bitmap API keeps the same format and ownership rules. SOLID writes both
 *     colors; TRANSPARENT writes only one bits, ignores background and never reads LCD pixels.
 *     An invalid mode returns INVALID_PARAM.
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
    ui_background_mode_t background_mode);

/*
 * ==================== UTF-8 文字测量与绘制 ====================
 * EN: UTF-8 measurement and text drawing.
 */

/*
 * ℃ 的 UTF-8 字节串，避免源码保存编码影响测试。
 * 可以相邻拼接，例如："72.6" UI_TEXT_CELSIUS_UTF8。
 * EN: Packed UTF-8 bytes for Celsius, independent of source-file character encoding. Adjacent
 *     string literals can concatenate this macro with a numeric label.
 */
#define UI_TEXT_CELSIUS_UTF8 "\xE2\x84\x83"

typedef enum
{
    UI_TEXT_ALIGN_LEFT = 0,
    UI_TEXT_ALIGN_CENTER,
    UI_TEXT_ALIGN_RIGHT
} ui_text_align_t;

typedef struct
{
    /*
     * 字体只借用；前景/背景为 RGB565，透明模式仅绘前景。
     * 字距单位为 px，对齐方式解释传入 X 的锚点，Y 始终对应字模顶部。
     * EN: Borrow the font; colors use RGB565 and transparent mode writes foreground only.
     *     Spacing uses pixels, alignment defines the X anchor, and Y remains the glyph top.
     */
    const tFont *font;
    uint16_t foreground;

    /*
     * 透明模式下忽略。
     * EN: Ignored in transparent mode.
     */
    uint16_t background;

    /*
     * 相邻字符的额外间距，单位 px。
     * EN: Extra spacing between adjacent characters, in pixels.
     */
    uint8_t letter_spacing;
    ui_text_align_t align;
    ui_background_mode_t background_mode;
} ui_text_style_t;

typedef struct
{
    uint16_t width;
    uint16_t height;
} ui_text_size_t;

/**
 * @brief 测量整段字符串，不绘图。
 * 支持 ASCII 和合法的 2/3 字节 UTF-8；
 * 字符是否可显示仍由所选字库决定。
 * 字库索引沿用转换器的 UTF-8 字节打包格式。
 * text 必须以 NUL 结束，调用期间保持不变。
 * 缺字返回 NO_DATA；非法或不支持的编码、无效参数、
 * 尺寸超过 32767 px 返回 INVALID_PARAM。
 * 当前不支持 4 字节 UTF-8。
 * 失败不修改 size，空字符串返回宽高均为 0。
 * EN: Measure without drawing. Accept ASCII and valid two/three-byte UTF-8, indexed by packed
 *     bytes; glyph availability depends on the selected font. text must be NUL-terminated and
 *     stable for the call. Missing glyphs return NO_DATA; invalid arguments, unsupported
 *     encoding or sizes above 32767 px return INVALID_PARAM. Four-byte UTF-8 is unsupported.
 *     Failure leaves size unchanged; empty text measures 0x0.
 */
status_t ui_text_measure(const ui_text_style_t *style, const char *text, ui_text_size_t *size);

/**
 * @brief 文字绘制，只同步写 RAM，不发送 SPI。
 * canvas 必须已成功绑定，DMA 借用期间不得绘制。
 * x/y 使用全屏坐标：
 * LEFT：x 为左侧首列；
 * CENTER：x 为整段文字的水平中心；
 * RIGHT：x 为右侧末列；
 * y 始终为字模顶部，保留字体本身的顶部空白。
 * 字库为有效只读资源；text/style 在调用期间保持不变。
 * 先检查完整字符串，再开始绘制。
 * 对齐后的文字矩形必须位于 int16_t 可表示的坐标范围。
 * SOLID 填充整段文字矩形，包括字符间距。
 * TRANSPARENT 保留字模 0 位和字符间距处的当前 RAM 底图。
 * 透明绘制不负责清除屏幕上的旧文字。
 * EN: Draw synchronously into a bound RAM canvas, never during a DMA loan. x is the first column
 *     for LEFT, the horizontal center for CENTER, and the last column for RIGHT; y always aligns
 *     glyph tops including their own padding. Resources/text/style must remain valid during the
 *     call. Validate the entire string first and keep aligned endpoints within int16_t. SOLID
 *     fills the full text rectangle including spacing; TRANSPARENT preserves zero bits and
 *     spacing, and does not itself erase old LCD text.
 */
status_t ui_text_draw(ui_canvas_t *canvas,
    int16_t x,
    int16_t y,
    const ui_text_style_t *style,
    const char *text);

/*
 * ==================== 圆角框、卡片与状态栏 ====================
 * EN: Rounded boxes, port cards and the status bar.
 */

#define UI_DRAW_TEMPERATURE_LEVEL_EMPTY 0U
#define UI_DRAW_TEMPERATURE_LEVEL_MAX   10U

typedef enum
{
    /*
     * 不填充，保留已有背景。
     * EN: Leave the existing interior unchanged.
     */
    UI_DRAW_FILL_NONE = 0,

    /*
     * 使用 fill_color 填充。
     * EN: Fill the interior with fill_color.
     */
    UI_DRAW_FILL_SOLID
} ui_draw_fill_mode_t;

typedef struct
{
    /*
     * 外圆角半径，0 为直角。
     * EN: Outer radius in pixels; zero selects square corners.
     */
    uint16_t radius;

    /*
     * 向内线宽，0 为无边框。
     * EN: Inward border thickness; zero disables the border.
     */
    uint16_t border_width;
    uint16_t border_color; /* RGB565。 */
    /*
     * RGB565，仅 SOLID 使用。
     * EN: RGB565 color used only for SOLID fill.
     */
    uint16_t fill_color;
    ui_draw_fill_mode_t fill_mode;
} ui_draw_box_style_t;

/**
 * @brief 同步向已绑定的 RAM 画布绘制基础框。
 * 坐标使用全屏逻辑坐标，支持负位置裁剪。
 * DMA 借用像素缓冲期间禁止调用。
 * radius、border_width 均不能超过短边的一半。
 * width/height 必须非零，右/下最后像素坐标须在 int16_t 内。
 * 无效参数返回 INVALID_PARAM；有效但不可见返回 OK。
 * NONE 不覆盖内部；NONE + 无边框合法且不写像素。
 * 圆角按整数像素绘制，不包含抗锯齿。
 * EN: Draw a box into a bound RAM view with signed screen coordinates and clipping. Do not call
 *     during a DMA loan. Radius and border thickness must be at most half the shorter side;
 *     dimensions must be nonzero and last-pixel coordinates must fit int16_t. INVALID_PARAM
 *     reports invalid geometry; invisible valid boxes return OK. NONE preserves the interior,
 *     and NONE with no border writes nothing. Integer-pixel corners have no antialiasing.
 */
status_t ui_draw_box(ui_canvas_t *canvas, const ui_rect_t *rect, const ui_draw_box_style_t *style);

/*
 * bounds 使用全屏坐标。
 * 其余区域均相对 bounds 左上角，单位为 px。
 * 所有内部区域必须非空，且位于矩形安全内区：
 * 距四边至少 max(radius, border_width)。
 * indicator 必须是正方形，用于绘制状态圆点。
 * EN: bounds is screen-relative; other slots are local to its top-left, in pixels. Every slot
 *     must be nonempty and remain at least max(radius,border_width) from the edges. The status
 *     indicator is a square rendered as a dot.
 */
typedef struct
{
    ui_rect_t bounds;
    ui_rect_t icon;
    ui_rect_t indicator;
    ui_rect_t title;
    ui_rect_t power;
    ui_rect_t voltage;
    ui_rect_t current;
} ui_draw_port_card_layout_t;

/*
 * 字符串均不可为 NULL，允许空字符串。
 * icon 可为 NULL，此时使用纯色块占位。
 * 字符串和图片只在同步绘制期间借用，不保存指针。
 * 图片资源实际长度须与描述尺寸一致。
 * EN: Strings must be non-NULL but may be empty. A NULL icon uses a solid placeholder. Strings
 *     and images are borrowed only for the synchronous call and no pointers are retained. Actual
 *     bitmap storage must match its dimensions.
 */
typedef struct
{
    const char *title;
    const char *power;
    const char *voltage;
    const char *current;

    const tImage *icon;
} ui_draw_port_card_content_t;

/*
 * 卡片各文字槽内的水平对齐方式。
 * EN: Horizontal alignment of each text slot in a port card.
 */
typedef struct
{
    ui_text_align_t title;
    ui_text_align_t power;
    ui_text_align_t voltage;
    ui_text_align_t current;
} ui_draw_port_card_alignment_t;

typedef struct
{
    ui_draw_box_style_t box;

    const tFont *power_font;
    const tFont *detail_font;

    uint16_t title_color;
    uint16_t power_color;
    uint16_t detail_color;
    uint16_t icon_color;
    uint16_t indicator_color;

    /*
     * SOLID：图标背景使用box.fill_color。
     * TRANSPARENT：保留本次RAM画布底图。
     * EN: SOLID uses box.fill_color behind the icon; TRANSPARENT preserves this RAM view's
     *     existing pixels.
     */
    ui_background_mode_t icon_background_mode;

    /*
     * 可为空，空时保持原有规则：
     * 默认标题左对齐、功率居中、电压左对齐、电流右对齐；可由 alignment 覆盖。
     * 非空时，同步绘制期间必须有效。
     * 页面建议使用static const配置。
     * EN: Optional alignment override. NULL keeps title-left, power-center, voltage-left and
     *     current-right. A non-NULL descriptor must remain valid during drawing; static const
     *     page configuration is recommended.
     */
    const ui_draw_port_card_alignment_t *alignment;

    /*
     * 独立标题字体。
     * NULL时沿用detail_font，兼容已有卡片。
     * 字体资源在同步绘制期间必须有效。
     * EN: Optional separate title font. NULL falls back to detail_font for compatibility; the
     *     font resource must remain valid during drawing.
     */
    const tFont *title_font;

} ui_draw_port_card_style_t;

/**
 * @brief 同步组合绘制一张端口卡片，不访问 APP 或硬件。
 * 图标按原尺寸居中，不缩放；没有图片时使用色块。
 * 图标已有的边框直接来自图片，不额外叠加图标边框。
 * 文字透明叠加于当前 RAM 底图。
 * 默认标题左对齐、功率居中、电压左对齐、电流右对齐；可由 alignment 覆盖。
 * Y 使用文字区域顶部，保持原字形比例。
 * 文字或图片放不下返回 INVALID_PARAM，缺字返回 NO_DATA。
 * 不相交卡片不处理文字或像素。
 * 失败可能已部分修改 RAM，必须向上传递错误，
 * 不得发送失败的画布片段。
 * DMA 借用像素缓冲期间禁止调用。
 * EN: Synchronously compose a card without APP or hardware access. Icons keep their native size
 *     and built-in border; missing icons use placeholders. Text is transparent, top-aligned, and
 *     unscaled; default horizontal alignment is title-left, power-center, voltage-left/current-
 *     right. Invalid fit returns INVALID_PARAM and missing glyphs NO_DATA. Invisible cards skip
 *     content processing. Failure may partially modify RAM, so propagate it and do not transmit
 *     that slice. Do not draw during a DMA loan.
 */
status_t ui_draw_port_card(ui_canvas_t *canvas,
    const ui_draw_port_card_layout_t *layout,
    const ui_draw_port_card_content_t *content,
    const ui_draw_port_card_style_t *style);

/*
 * 显示状态独立于业务开关，额外保留未知状态。
 * EN: Display switch state is independent of business enums and includes UNKNOWN.
 */
typedef enum
{
    UI_DRAW_SWITCH_UNKNOWN = 0,
    UI_DRAW_SWITCH_OFF,
    UI_DRAW_SWITCH_ON
} ui_draw_switch_t;

typedef enum
{
    UI_DRAW_HEALTH_WARNING = 0,
    UI_DRAW_HEALTH_NORMAL,
    UI_DRAW_HEALTH_ERROR
} ui_draw_health_t;

/*
 * 开/关图片可以分别为空，空指针时使用色块占位。
 * 两态图片建议采用相同尺寸和图案原点。
 * EN: Either state image may be NULL, selecting a colored placeholder. Use matching sizes and
 *     origins for ON/OFF resources where possible.
 */
typedef struct
{
    const tImage *on;
    const tImage *off;
} ui_draw_switch_images_t;

/*
 * bounds 使用全屏坐标，其余区域相对 bounds 左上角。
 * 所有内部区域必须非空且完全位于 bounds 内。
 * indicator 必须为正方形。
 * EN: bounds is screen-relative and all other slots are local to its top-left. Every slot must
 *     be nonempty and inside bounds; the indicator must be square.
 */
typedef struct
{
    ui_rect_t bounds;

    ui_rect_t audio_icon;
    ui_rect_t sd_icon;
    ui_rect_t fan_icon;
    ui_rect_t fan_text;

    ui_rect_t temperature_icon;
    ui_rect_t temperature_text;

    ui_rect_t indicator;
} ui_draw_statusbar_layout_t;

/*
 * 内容拥有自己的字符串，不保存临时字符串指针。
 * 字符串必须在数组容量内以 NUL 结束。
 * temperature_level用于当前9×18空温度计：
 * EMPTY：管内不填充，例如温度无效；
 * 1～10：从下向上填充的像素数。
 * 有效0°C对应1格，不是EMPTY。
 * 内容在新帧开始前准备，整个帧期间保持不变。
 * EN: Own the character arrays and terminate strings within capacity. temperature_level
 *     describes the current 9x18 thermometer: EMPTY means no fill, while 1..10 fill from the
 *     bottom. A valid zero Celsius value uses one segment, not EMPTY. Prepare before starting
 *     the frame and keep unchanged through completion.
 */
typedef struct
{
    ui_draw_switch_t audio_state;
    ui_draw_switch_t sd_state;
    ui_draw_switch_t fan_state;

    ui_draw_health_t health;

    char fan_text[8];
    char temperature_text[16];

    uint8_t temperature_level;
} ui_draw_statusbar_content_t;

typedef struct
{
    const tFont *font;

    uint16_t background_color;
    uint16_t text_color;

    uint16_t on_color;
    uint16_t off_color;
    uint16_t unknown_color;
    uint16_t temperature_icon_color;

    uint16_t normal_color;
    uint16_t warning_color;
    uint16_t error_color;

    ui_background_mode_t icon_background_mode;

    ui_draw_switch_images_t audio_images;
    ui_draw_switch_images_t sd_images;
    ui_draw_switch_images_t fan_images;

    const tImage *temperature_image;
} ui_draw_statusbar_style_t;

/**
 * @brief 同步向 RAM 画布组合绘制状态栏，不访问 APP 或硬件。
 * 先填状态栏背景，再绘制图标、圆点和透明文字。
 * 图片不缩放，按原尺寸居中于对应区域；
 * 要求 dataSize=8，实际资源长度与描述尺寸一致。
 * 未知开关使用开启图片配 unknown_color。
 * 图片指针为空时，整个图标区域绘制为对应颜色块。
 * 不相交时返回 OK；文字超出区域、图片尺寸不符等
 * 返回 INVALID_PARAM，缺字返回 NO_DATA。
 * 失败可能已部分修改 RAM，必须向上传递错误，
 * 不得发送失败的画布片段。
 * DMA 借用像素缓冲期间禁止调用。
 * EN: Compose the bar in RAM without APP or hardware access: fill its background, then icons,
 *     indicator and transparent text. Center native-size images with dataSize=8 and matching
 *     storage; UNKNOWN uses the ON image with unknown_color, while NULL images use colored
 *     slots. Invisible bars return OK. Invalid fit returns INVALID_PARAM and missing glyphs
 *     NO_DATA. Propagate any partial-RAM failure and never submit that slice. Do not draw during
 *     a DMA loan.
 */
status_t ui_draw_statusbar(ui_canvas_t *canvas,
    const ui_draw_statusbar_layout_t *layout,
    const ui_draw_statusbar_content_t *content,
    const ui_draw_statusbar_style_t *style);

/**
 * @brief 填充现有9×18温度计的10个动态像素。
 * rect为图片槽，图片按原尺寸居中。
 * level允许0～10；0表示空管。
 * foreground/background完整覆盖动态列，支持升温和降温。
 * 只写RAM，不访问LCD；image为空时跳过。
 * 当前仅适配9×18资源。
 * EN: Fill the ten dynamic pixels of the native 9x18 thermometer centered in rect. level is
 *     0..10 with zero meaning empty. Foreground/background overwrite the whole column for both
 *     rising and falling temperatures. RAM-only; a NULL image is skipped. This geometry supports
 *     only the current 9x18 resource.
 */
status_t ui_draw_statusbar_temperature_fill(ui_canvas_t *canvas,
    const ui_rect_t *rect,
    const tImage *image,
    uint8_t level,
    uint16_t foreground,
    uint16_t background);

/**
 * @brief 在固定矩形内绘制透明文字。
 * 水平按align左/中/右对齐，垂直居中。
 * 使用真实字模尺寸，不缩放、不截断。
 * 放不下返回INVALID_PARAM，缺字返回NO_DATA。
 * 同步写RAM，不发送SPI，不保存传入指针。
 * EN: Draw transparent, unscaled text inside a fixed rectangle. Apply left/center/right
 *     horizontal alignment and vertical centering using real glyph dimensions. Return
 *     INVALID_PARAM if it cannot fit and NO_DATA for missing glyphs. No SPI output or retained
 *     pointers.
 */
status_t ui_draw_text(ui_canvas_t *canvas,
    const ui_rect_t *rect,
    const char *text,
    const tFont *font,
    uint16_t color,
    ui_text_align_t align);

#endif /* UI_DRAW_H */