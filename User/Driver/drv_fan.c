/**
 * @file drv_fan.c
 * @brief 风扇输出模式/配置占空比，不采集RPM。
 * EN: Fan output mode/configured duty, without RPM feedback.
 */

#include "drv_fan.h"
#include "bsp_PWM.h"
#include "pin_config.h"

/* Software state corresponding to TIM3_CH3 output mode. / TIM3_CH3输出模式的软件状态。 */
static drv_fan_state_t s_fan_state = FAN_OFF;

/**
 * @brief 限幅 20～100% 并写 CCR；非 PWM 模式仍更新 CCR 但返回 ERROR，保留原契约。
 * EN: Clamp to 20..100 percent and write CCR; non-PWM modes still update CCR but return ERROR,
 *     preserving the existing contract.
 */
status_t drv_fan_set_speed(uint8_t speed)
{
    if (speed > 100)
    {
        speed = 100;
    }
    if (speed < 20)
    {
        speed = 20;
    }

    /* Convert percentage to the approximately 0~999 compare range. / 百分比换算为约0~999比较值。 */
    /*
     * 20%是当前Driver软件下限，APP曲线下限另定；它不保证实物可靠起转。
     * OFF/MAX保留CCR，后续回PWM可复用该设定，故不能因当前非PWM而跳过写入。
     * EN: Twenty percent is the current Driver floor, separate from APP curves, not a guaranteed
     *     physical starting duty. OFF/MAX retain CCR for later PWM, so writes occur even outside
     *     PWM mode.
     */
    bsp_Set_PWM(FAN_PWM_TIM_CHANNEL, speed * 10);

    if (s_fan_state == FAN_PWM)
    {
        return STATUS_OK;
    }
    else
    {
        return STATUS_ERROR;
    }
}

/**
 * @brief 按 (CCR3+5)/10 四舍五入返回配置百分比；不是 RPM，也不代表 OFF/MAX 下实际输出。
 * EN: Round configured CCR3 through (CCR3+5)/10; this is not RPM or the actual forced-mode
 *     output.
 */
uint8_t drv_fan_get_speed(void)
{
    uint16_t pulse = TIM_GetCapture3(PWM_TIM);
    return (pulse + 5) / 10;
}

/**
 * @brief 读取软件记录的输出模式，不探测风扇转动或故障。
 * EN: Read the software output mode without detecting fan motion or faults.
 */
drv_fan_state_t drv_fan_get_state(void)
{
    return s_fan_state;
}

/**
 * @brief 在强制低、PWM1、强制高之间切换；保留 CCR，非法枚举不动作。
 * EN: Switch between forced low, PWM1 and forced high while retaining CCR; invalid enums do
 *     nothing.
 */
void drv_fan_set_mode(drv_fan_state_t mode)
{
    if (s_fan_state == mode)
    {
        return;
    }

    switch (mode)
    {
    case FAN_OFF:
        /* Hold active-high fan control low. / 将高电平有效的风扇控制保持为低。 */
        TIM_ForcedOC3Config(PWM_TIM, TIM_ForcedAction_InActive);
        s_fan_state = FAN_OFF;
        break;

    case FAN_MAX:
        /* Bypass comparison and force continuous high output. / 绕过比较并强制持续高电平。 */
        TIM_ForcedOC3Config(PWM_TIM, TIM_ForcedAction_Active);
        TIM_CCxCmd(PWM_TIM, FAN_PWM_TIM_CHANNEL, TIM_CCx_Enable);
        s_fan_state = FAN_MAX;
        break;

    case FAN_PWM:
        /* Restore PWM1 and enable the channel. / 恢复PWM1并使能通道。 */
        TIM_SelectOCxM(PWM_TIM, FAN_PWM_TIM_CHANNEL, TIM_OCMode_PWM1);
        TIM_CCxCmd(PWM_TIM, FAN_PWM_TIM_CHANNEL, TIM_CCx_Enable);
        s_fan_state = FAN_PWM;
        break;

    default:
        break;
    }
}
