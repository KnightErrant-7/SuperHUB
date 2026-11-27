#include "stm32f10x.h"

#include "bsp_init.h"
#include "drv_init.h"

#include "app_init.h"
#include "app_main.h"
#include "app_control.h"

#include "pin_config.h"
#include "debug_config.h"
#include "com_status.h"
#include "com_error.h"
#include "Delay.h"

static status_t main_capture_control_state(app_control_state_t *state)
{
    app_control_state_t current_state = {0};

    if (state == NULL)
    {
        return STATUS_INVALID_PARAM;
    }

    current_state.sd_state =
        (GPIO_ReadOutputDataBit(
            SD_CARD_CTRL_GPIO_PORT, SD_CARD_CTRL_PIN) == Bit_SET)
        ? APP_SWITCH_ON : APP_SWITCH_OFF;

    current_state.audio_state =
        (GPIO_ReadOutputDataBit(
            AUDIO_CTRL_GPIO_PORT, AUDIO_CTRL_PIN) == Bit_SET)
        ? APP_SWITCH_ON : APP_SWITCH_OFF;

    current_state.backlight_percent =
        drv_lcd_backlight_get_backlight();

    current_state.brightness_percent =
        current_state.backlight_percent;

    current_state.backlight_state =
        drv_lcd_backlight_get_state();

    current_state.lcd_panel_state =
        drv_lcd_get_panel_state();

    /* 软件策略使用已确认的启动默认值。 */
    current_state.screen_mode = APP_SCREEN_MODE_AUTO;

    current_state.screen_phase =
        (current_state.backlight_state == LCD_BACKLIGHT_OFF)
        ? APP_SCREEN_PHASE_OFF : APP_SCREEN_PHASE_NORMAL;

    current_state.screen_alarm_hold = APP_DISABLED;

    current_state.fan_mode = APP_FAN_MODE_AUTO;
    current_state.fan_curve = APP_FAN_CURVE_QUIET;

    current_state.fan_output_state = drv_fan_get_state();
    current_state.fan_pwm_percent = drv_fan_get_speed();

    *state = current_state;

    return STATUS_OK;
}

int main(void)
{
    app_init_params_t init_params;
    status_t app_status;

    BSP_Init();
    DEBUG_LOG_I(BOOT, "bsp_init=FINISHED");

    init_params.driver_init_status = drv_init();
    REPORT_IF_ERROR(init_params.driver_init_status);

    /* 同步背光软件模式，不代替面板显示输出控制。 */
    drv_lcd_backlight_set_mode(LCD_BACKLIGHT_PWM);

#if DRV_BOOT_LOGO_ENABLE && (DRV_BOOT_LOGO_HOLD_MS > 0U)
    /*
     * 图像已写入、面板输出和背光均已开启，停留后再初始化APP/UI进入主页。
     * 这是启动专用阻塞等待，SysTick/中断照常运行，不改变运行期协作调度。
     * EN: Pixels, panel output and backlight are ready. Hold before APP/UI initialization
     *     opens HOME; this startup-only blocking wait leaves SysTick/IRQs running.
     */
    Delay_ms(DRV_BOOT_LOGO_HOLD_MS);
#endif

    app_status = main_capture_control_state(
        &init_params.control_state);

    if (app_status == STATUS_OK)
    {
        app_status = app_init(&init_params);
    }

    REPORT_IF_ERROR(app_status);

    if ((app_status == STATUS_OK) &&
        (init_params.driver_init_status == STATUS_OK))
    {
        DEBUG_LOG_I(BOOT, "app_init=%s hw_init=%s",
            status_to_string(app_status),
            status_to_string(init_params.driver_init_status));
    }
    else
    {
        DEBUG_LOG_E(BOOT, "app_init=%s hw_init=%s",
            status_to_string(app_status),
            status_to_string(init_params.driver_init_status));
    }

    while (1)
    {
        app_main_step();
    }
}