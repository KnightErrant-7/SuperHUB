/**
 * @file ui_font.h
 * 只读资源描述和声明。尺寸单位为像素，资源生存期覆盖整个程序。
 * EN: Read-only resource types and declarations. Dimensions are pixels and resource lifetime
 *     spans the program.
 */

#ifndef UI_FONT_H
#define UI_FONT_H

#include <stdint.h>

/*
 * 与 lcd-image-converter 导出格式一致。
 * 位图逐行排列、每行补齐字节、bit7 在左；
 * 1 为前景，0 为背景，dataSize 为 8。
 * EN: Match lcd-image-converter: row-major, byte-padded 1bpp with the most significant bit at
 *     the left. One is foreground, zero background; dataSize is 8.
 */
typedef struct
{
    /*
     * 像素指针指向只读位图，width/height 为像素尺寸，dataSize 为数据块位数。
     * 长度由 ceil(width/8)×height 推导；当前资源不含压缩数据。
     * EN: The pointer references immutable bitmap bytes; dimensions are pixels and dataSize is
     *     block width in bits. Current uncompressed resources occupy ceil(width/8)*height bytes.
     */
    const uint8_t *data;
    uint16_t width;
    uint16_t height;
    uint8_t dataSize;
} tImage;

typedef struct
{
    /*
     * 索引使用 UTF-8 字节打包键；中文不是 Unicode 码点数值。
     * 例如“控”的 UTF-8 为 E6 8E A7，因此 code=0xE68EA7。
     * EN: Glyph keys pack UTF-8 bytes rather than Unicode scalar values; the bytes E6 8E A7 form
     *     key 0xE68EA7.
     */
    long int code;
    const tImage *image;
} tChar;

typedef struct
{
    /*
     * length 为实际索引项数；chars 指向只读索引表，
     * 每项通过 image 引用自己的尺寸和位图，因此允许变宽字体。
     * EN: length counts entries in the immutable index; each entry refers to its own
     *     dimensions/bitmap, supporting proportional fonts.
     */
    int length;
    const tChar *chars;
} tFont;

/*
 * 实际字高：Inter12=15、Inter15=19、Inter18=21、Inter22=26px。
 * EN: Actual bitmap heights: Inter12=15, Inter15=19, Inter18=21 and Inter22=26 px.
 */
extern const tFont Inter12;
extern const tFont Inter15;
extern const tFont Inter18;
extern const tFont Inter22;
extern const tFont SourceHan16;

/*
 * 图片资源：数据由 Resource/icon.c 提供。
 * EN: Image data is defined in Resource/icon.c.
 */
extern const tImage SD_on_18x18;
extern const tImage SD_off_18x18;

extern const tImage USB_A_H_20x20;
extern const tImage USB_A_V_20x20;
extern const tImage USB_C_H_20x20;
extern const tImage USB_C_V_20x20;
extern const tImage power_20x20;

extern const tImage sound_on_18x18;
extern const tImage sound_off_18x18;

extern const tImage fan_18x18;
extern const tImage tmp_9x18;

extern const tImage screen_on_28x28;
extern const tImage screen_auto_28x28;
extern const tImage brightness_sun_20x20;

/*
 * 字体/图标用途映射集中在ui_config.h，本文件仅保留资源格式与声明。
 * EN: Font/icon use-site mappings belong to ui_config.h; this header contains only resource
 *     formats and declarations.
 */

#endif /* UI_FONT_H */