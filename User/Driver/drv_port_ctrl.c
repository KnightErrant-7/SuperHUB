/**
 * @file drv_port_ctrl.c
 * @brief 音频与SD使能控制，仅输出意图，无负载状态反馈。
 * EN: Audio/SD enable intent without load-state feedback.
 */

#include "drv_port_ctrl.h"

/**
 * @brief 控制 SD/TF 供电使能，高开低关；非法枚举不动作，只改变 GPIO，不保证卡已枚举。
 * EN: Drive SD/TF enable high/low for on/off; invalid enums do nothing, and a GPIO change does
 *     not confirm enumeration.
 */
void drv_sd_card_set_state(drv_switch_state_t state)
{
    switch (state)
    {
    case SWITCH_OFF:
        GPIO_ResetBits(SD_CARD_CTRL_GPIO_PORT, SD_CARD_CTRL_PIN);
        break;

    case SWITCH_ON:
        GPIO_SetBits(SD_CARD_CTRL_GPIO_PORT, SD_CARD_CTRL_PIN);
        break;

    default:
        break;
    }
}

/**
 * @brief 控制音频通道使能，高开低关；非法枚举不动作，不提供负载反馈。
 * EN: Drive audio-path enable high/low for on/off; invalid enums do nothing and there is no load
 *     feedback.
 */
void drv_audio_set_state(drv_switch_state_t state)
{
    switch (state)
    {
    case SWITCH_OFF:
        GPIO_ResetBits(AUDIO_CTRL_GPIO_PORT, AUDIO_CTRL_PIN);
        break;

    case SWITCH_ON:
        GPIO_SetBits(AUDIO_CTRL_GPIO_PORT, AUDIO_CTRL_PIN);
        break;

    default:
        break;
    }
}

/**
 * @brief 按 ODR 锁存值翻转 SD 使能；正式业务经 APP control 统一调用，避免状态副本失步。
 * EN: Toggle SD enable using the ODR latch; business uses centralized APP control to keep state
 *     copies consistent.
 */
void drv_sd_card_toggle_state(void)
{
    if (GPIO_ReadOutputDataBit(SD_CARD_CTRL_GPIO_PORT, SD_CARD_CTRL_PIN) == Bit_SET)
    {
        GPIO_ResetBits(SD_CARD_CTRL_GPIO_PORT, SD_CARD_CTRL_PIN);
    }
    else
    {
        GPIO_SetBits(SD_CARD_CTRL_GPIO_PORT, SD_CARD_CTRL_PIN);
    }
}

/**
 * @brief 按 ODR 锁存值翻转音频使能；读回的是 MCU 输出设定，不是芯片工作反馈。
 * EN: Toggle audio enable using the ODR latch, which is the MCU output setting rather than
 *     device-operation feedback.
 */
void drv_audio_toggle_state(void)
{
    if (GPIO_ReadOutputDataBit(AUDIO_CTRL_GPIO_PORT, AUDIO_CTRL_PIN) == Bit_SET)
    {
        GPIO_ResetBits(AUDIO_CTRL_GPIO_PORT, AUDIO_CTRL_PIN);
    }
    else
    {
        GPIO_SetBits(AUDIO_CTRL_GPIO_PORT, AUDIO_CTRL_PIN);
    }
}
