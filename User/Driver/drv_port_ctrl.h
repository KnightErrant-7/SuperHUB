/**
 * @file drv_port_ctrl.h
 * @brief 音频与SD使能控制，仅输出意图，无负载状态反馈。
 * EN: Audio/SD enable intent without load-state feedback.
 */

#ifndef __DRV_PORT_CTRL_H__
#define __DRV_PORT_CTRL_H__

#include "bsp_gpio.h"

/*
 * 器件层开关状态，仅表示使能GPIO输出意图；不等于负载已上电成功或SD文件系统挂载。
 * 正式业务通过APP统一control接口，避免UI和实体键各自维护不同状态。
 * EN: Device switch values describe GPIO enable intent, not successful load power or SD
 *     mounting. Business uses APP control centrally so UI and keys do not maintain divergent
 *     state.
 */
typedef enum
{
    SWITCH_OFF = 0,
    SWITCH_ON
} drv_switch_state_t;

/**
 * @brief 控制 SD/TF 供电使能，高开低关；非法枚举不动作，只改变 GPIO，不保证卡已枚举。
 * EN: Drive SD/TF enable high/low for on/off; invalid enums do nothing, and a GPIO change does
 *     not confirm enumeration.
 */
void drv_sd_card_set_state(drv_switch_state_t state);
/**
 * @brief 控制音频通道使能，高开低关；非法枚举不动作，不提供负载反馈。
 * EN: Drive audio-path enable high/low for on/off; invalid enums do nothing and there is no load
 *     feedback.
 */
void drv_audio_set_state(drv_switch_state_t state);
/**
 * @brief 按 ODR 锁存值翻转 SD 使能；正式业务经 APP control 统一调用，避免状态副本失步。
 * EN: Toggle SD enable using the ODR latch; business uses centralized APP control to keep state
 *     copies consistent.
 */
void drv_sd_card_toggle_state(void);
/**
 * @brief 按 ODR 锁存值翻转音频使能；读回的是 MCU 输出设定，不是芯片工作反馈。
 * EN: Toggle audio enable using the ODR latch, which is the MCU output setting rather than
 *     device-operation feedback.
 */
void drv_audio_toggle_state(void);

#endif /* __DRV_PORT_CTRL_H__ */