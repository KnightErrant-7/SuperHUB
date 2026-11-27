/**
 * @file drv_init.c
 * @brief 器件上电初始状态与可选启动图片。
 * EN: Device startup outputs and optional boot image.
 */

#include "drv_init.h"

#if DRV_BOOT_LOGO_ENABLE

#include "superhub_boot_logo.h"

/*
 * 拒绝会被同步绘图接口裁剪的位置，避免错误配置悄悄丢字。
 * EN: Reject out-of-screen placement rather than silently clipping boot lettering.
 */
#if (DRV_BOOT_LOGO_HUB_X >= DRV_LCD_WIDTH) || \
    (DRV_BOOT_LOGO_HUB_Y >= DRV_LCD_HEIGHT) || \
    (DRV_BOOT_LOGO_HUB_X + SUPERHUB_LOGO_HUB_WIDTH > DRV_LCD_WIDTH) || \
    (DRV_BOOT_LOGO_HUB_Y + SUPERHUB_LOGO_HUB_HEIGHT > DRV_LCD_HEIGHT) || \
    (DRV_BOOT_LOGO_WV_X >= DRV_LCD_WIDTH) || \
    (DRV_BOOT_LOGO_WV_Y >= DRV_LCD_HEIGHT) || \
    (DRV_BOOT_LOGO_WV_X + SUPERHUB_LOGO_WV_WIDTH > DRV_LCD_WIDTH) || \
    (DRV_BOOT_LOGO_WV_Y + SUPERHUB_LOGO_WV_HEIGHT > DRV_LCD_HEIGHT)
#error "Boot logo rectangles must fit the LCD"
#endif

/**
 * @brief 启动时同步填白底并绘制两行1bpp文字，返回第一处绘制失败。
 * EN: Synchronously fill the boot background and draw both 1bpp lines, returning the first error.
 * @pre BSP/LCD已初始化且无像素或面板事务占用；显示输出稍后由drv_init开启。
 * EN: Require initialized idle BSP/LCD; drv_init enables panel output after drawing.
 */
static status_t drv_boot_logo_draw(void)
{
    /*
     * 只存文字有效区域，外围和行间空白由一次纯色清屏生成。
     * 该路径仅在启动使用；不申请整屏/整行缓冲，也不启动SPI DMA。
     * EN: Store lettering only and fill margins/gap once. This startup-only synchronous path
     *     allocates no framebuffer/row buffer and starts no SPI DMA.
     */
    RETURN_IF_ERROR(drv_lcd_clear(DRV_BOOT_LOGO_BACKGROUND));

    RETURN_IF_ERROR(drv_lcd_draw_mono_bitmap(
        DRV_BOOT_LOGO_HUB_X,
        DRV_BOOT_LOGO_HUB_Y,
        SUPERHUB_LOGO_HUB_WIDTH,
        SUPERHUB_LOGO_HUB_HEIGHT,
        superhub_logo_hub_data,
        DRV_BOOT_LOGO_HUB_COLOR,
        DRV_BOOT_LOGO_BACKGROUND));

    /*
     * 两行可独立着色，复用同步单色展开的小栈缓冲；函数返回后即可复用。
     * EN: Color each line independently using the synchronous mono decoder's small stack chunk.
     */
    return drv_lcd_draw_mono_bitmap(
        DRV_BOOT_LOGO_WV_X,
        DRV_BOOT_LOGO_WV_Y,
        SUPERHUB_LOGO_WV_WIDTH,
        SUPERHUB_LOGO_WV_HEIGHT,
        superhub_logo_wv_data,
        DRV_BOOT_LOGO_WV_COLOR,
        DRV_BOOT_LOGO_BACKGROUND);
}

#endif /* DRV_BOOT_LOGO_ENABLE */

/**
 * @brief main 在 BSP 后调用的器件初始化；SD 关、音频最终开、风扇关，APP 只接收结果而不反向初始化 Driver。
 * EN: Device initialization called by main after BSP; SD stays off, audio ends on and fan off,
 *     while APP receives results rather than initializing Driver.
 */
status_t drv_init(void)
{
    status_t status;

    /*
     * 先关闭音频/SD，再初始化LCD，最终开启音频并保持风扇关闭。
     * 这只是启动输出，APP初始化从外部读取当前状态，自动温控运行后再依据有效温度设置风扇。
     * EN: Disable audio/SD before LCD setup, then enable audio while leaving the fan off. These
     *     are startup outputs; APP receives captured state externally and applies automatic fan
     *     control after valid temperature data.
     */
    drv_sd_card_set_state(SWITCH_OFF);
    drv_audio_set_state(SWITCH_OFF);

    drv_lcd_init();

    drv_fan_set_mode(FAN_OFF);

    drv_audio_set_state(SWITCH_ON);

#if DRV_BOOT_LOGO_ENABLE

    status = drv_boot_logo_draw();

    if (status != STATUS_OK)
    {
        REPORT_IF_ERROR(status);
        REPORT_IF_ERROR(drv_lcd_clear(DRV_BOOT_LOGO_BACKGROUND));
    }

#else

    /*
     * 只在启动阶段同步清屏。
     * 不引用图片，也不增加运行时刷新任务。
     * EN: Synchronous clearing belongs to startup only; it does not reference the logo or create
     *     a runtime refresh task.
     */
    REPORT_IF_ERROR(drv_lcd_clear(BLACK));

#endif

    drv_lcd_display_on();

    status = drv_ina3221_init();
    if (status != STATUS_OK)
    {
        return status;
    }
    DEBUG_LOG_I(BOOT, "init device=INA3221 status=STATUS_OK");

    status = drv_cst816_init();
    if (status != STATUS_OK)
    {
        return status;
    }
    DEBUG_LOG_I(BOOT, "init device=CST816 status=STATUS_OK");

    return STATUS_OK;
}