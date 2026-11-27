#ifndef __DRV_FAN_H
#define __DRV_FAN_H

/**
 * @file    drv_fan.h
 * @brief   PWM fan mode and duty-cycle interface. / PWM风扇模式及占空比接口。
 * @note The driver does not measure actual rotational speed. / 本驱动不采集实际转速。
 */

#include "stm32f10x.h"
#include "com_status.h"

/** Available fan output modes. / 风扇输出模式。 */
typedef enum
{
    FAN_OFF = 0, /**< Force inactive. / 强制无效电平。 */
    FAN_PWM,     /**< Configured PWM duty. / 按设定占空比输出。 */
    FAN_MAX      /**< Force continuously active. / 强制持续有效。 */
} drv_fan_state_t;

/**
 * @brief 限幅 20～100% 并写 CCR；非 PWM 模式仍更新 CCR 但返回 ERROR，保留原契约。
 * EN: Clamp to 20..100 percent and write CCR; non-PWM modes still update CCR but return ERROR,
 *     preserving the existing contract.
 */
status_t drv_fan_set_speed(uint8_t speed);
/**
 * @brief 按 (CCR3+5)/10 四舍五入返回配置百分比；不是 RPM，也不代表 OFF/MAX 下实际输出。
 * EN: Round configured CCR3 through (CCR3+5)/10; this is not RPM or the actual forced-mode
 *     output.
 */
uint8_t drv_fan_get_speed(void);
/**
 * @brief 读取软件记录的输出模式，不探测风扇转动或故障。
 * EN: Read the software output mode without detecting fan motion or faults.
 */
drv_fan_state_t drv_fan_get_state(void);
/**
 * @brief 在强制低、PWM1、强制高之间切换；保留 CCR，非法枚举不动作。
 * EN: Switch between forced low, PWM1 and forced high while retaining CCR; invalid enums do
 *     nothing.
 */
void drv_fan_set_mode(drv_fan_state_t mode);

#endif /* __DRV_FAN_H */
