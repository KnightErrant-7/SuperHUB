#ifndef SUPERHUB_BOOT_LOGO_H
#define SUPERHUB_BOOT_LOGO_H

/**
 * @file superhub_boot_logo.h
 * @brief 开机两行文字的只读1bpp资源；不依赖UI层类型。
 * EN: Read-only 1bpp boot lettering, independent of UI-layer types.
 */

#include <stdint.h>

/*
 * 每行按字节补齐，bit7在左，1为前景、0为背景；无RLE/调色板。
 * 颜色和屏幕位置由drv_init.h配置，数组只占Flash。
 * EN: Rows are byte-padded, MSB-left, one foreground/zero background, without RLE/palette.
 *     drv_init.h selects colors/positions; const arrays reside in Flash only.
 */
#define SUPERHUB_LOGO_HUB_WIDTH     220U
#define SUPERHUB_LOGO_HUB_HEIGHT    48U
#define SUPERHUB_LOGO_HUB_DATA_SIZE \
    (((SUPERHUB_LOGO_HUB_WIDTH + 7U) / 8U) * SUPERHUB_LOGO_HUB_HEIGHT)

#define SUPERHUB_LOGO_WV_WIDTH      181U
#define SUPERHUB_LOGO_WV_HEIGHT     41U
#define SUPERHUB_LOGO_WV_DATA_SIZE \
    (((SUPERHUB_LOGO_WV_WIDTH + 7U) / 8U) * SUPERHUB_LOGO_WV_HEIGHT)

extern const uint8_t superhub_logo_hub_data[SUPERHUB_LOGO_HUB_DATA_SIZE];
extern const uint8_t superhub_logo_wv_data[SUPERHUB_LOGO_WV_DATA_SIZE];

#endif /* SUPERHUB_BOOT_LOGO_H */
