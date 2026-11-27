/**
 * @file drv_init.h
 * @brief 器件上电初始状态与可选启动图片。
 * EN: Device startup outputs and optional boot image.
 */

#ifndef __DRV_INIT_H__
#define __DRV_INIT_H__

#include "drv_lcd.h"
#include "drv_fan.h"
#include "drv_ina3221.h"
#include "drv_ntc.h"
#include "drv_port_ctrl.h"

/*
 * 开机图开关：1显示两行单色位图，0沿用原启动纯色清屏。
 * 图片共2287B Flash；同步展开只用现有64B栈缓冲，无480B静态行缓冲。
 * EN: One draws the two mono lines; zero keeps startup solid clearing. Images use 2287 bytes
 *     of Flash; synchronous expansion reuses a 64-byte stack chunk, without a 480-byte static row.
 */
#define DRV_BOOT_LOGO_ENABLE      1U

/*
 * 开机图可见后的停留时间，单位ms；1000为1秒，0取消停留。
 * 仅main在启动阶段使用，不放入运行期主循环。
 * EN: Visible boot-image hold in milliseconds: 1000 is one second, zero skips the hold.
 *     Used only by main during startup, never inside the runtime loop.
 */
#define DRV_BOOT_LOGO_HOLD_MS     1000U

#if (DRV_BOOT_LOGO_HOLD_MS > 0x7FFFFFFFU)
#error "Boot logo hold must fit the supported tick interval"
#endif

/*
 * 启动配色：白底、黑色SuperHUB、紫色WV（MAGENTA / #FF00FF，RGB565量化）。
 * 与运行页面主题独立；改变颜色不需要重新生成1bpp数据。
 * EN: Boot colors are white, black SuperHUB and purple WV (MAGENTA / #FF00FF quantized to RGB565).
 *     Independent of runtime UI; recoloring requires no bitmap regeneration.
 */
#define DRV_BOOT_LOGO_BACKGROUND WHITE
#define DRV_BOOT_LOGO_HUB_COLOR  BLACK
#define DRV_BOOT_LOGO_WV_COLOR   MAGENTA

/*
 * 左上角坐标，单位px；两行分别水平居中，保留原开机图的大致高度。
 * SuperHUB 220x48位于(10,60)，WV 181x41位于(29,120)。
 * EN: Top-left pixel coordinates center each line horizontally at the original approximate height:
 *     SuperHUB 220x48 at (10,60), WV 181x41 at (29,120).
 */
#define DRV_BOOT_LOGO_HUB_X      10U
#define DRV_BOOT_LOGO_HUB_Y      60U
#define DRV_BOOT_LOGO_WV_X       29U
#define DRV_BOOT_LOGO_WV_Y       120U

#if (DRV_BOOT_LOGO_ENABLE != 0U) && (DRV_BOOT_LOGO_ENABLE != 1U)
#error "Invalid boot logo option"
#endif

/**
 * @brief main 在 BSP 后调用的器件初始化；SD 关、音频最终开、风扇关，APP 只接收结果而不反向初始化 Driver。
 * EN: Device initialization called by main after BSP; SD stays off, audio ends on and fan off,
 *     while APP receives results rather than initializing Driver.
 */
status_t drv_init(void);

#endif /* __DRV_INIT_H__ */