#ifndef __BSP_PWM_H
#define __BSP_PWM_H

/**
 * @file bsp_PWM.h
 * @brief TIM3 PWM interface for fan and LCD backlight. / 风扇及LCD背光的TIM3 PWM接口。
 */

#include "stm32f10x.h"
#include "pin_config.h"

/**
 * @brief 初始化风扇与背光共用的 TIM3；后续 Driver 单独控制模式和 CCR。
 * EN: Initialize shared fan/backlight TIM3; Driver later controls each channel mode and CCR
 *     separately.
 */
void bsp_PWM_Init(void);

/**
 * @brief 设置指定通道原始 CCR，最大限到 ARR=999；不支持的通道静默忽略，不改变输出模式。
 * EN: Write raw CCR for a supported channel, saturating at ARR=999; unsupported channels are
 *     ignored and output mode is unchanged.
 */
void bsp_Set_PWM(uint16_t channel, uint16_t pulse);

#endif /* __BSP_PWM_H */
