#ifndef __BSP_EXTI_H
#define __BSP_EXTI_H

/**
 * @file    bsp_exti.h
 * @brief   Touch and key external-interrupt interface. / 触摸及按键外部中断接口。
 */

#include "stm32f10x.h"
#include "pin_config.h"
#include "com_status.h"

/**
 * @brief 按 GPIO→EXTI 映射→NVIC 的顺序建立输入通路；ISR 只通知，业务留在 APP。
 * EN: Initialize GPIO, EXTI routing and NVIC in order; ISR only notifies and APP owns business
 *     actions.
 */
void bsp_EXTI_Init(void);

#define BSP_EXTI_KEY_LEVEL_PRESSED  0U
#define BSP_EXTI_KEY_LEVEL_RELEASED 1U

/**
 * @brief 读取物理键 1～3，0 为按下、1 为抬起；非法参数不改变输出，不配置中断。
 * EN: Read physical key 1..3 as zero pressed/one released; invalid input preserves output and
 *     this call does not configure IRQs.
 */
status_t bsp_EXTI_GetKeyLevel(uint8_t key_number, uint8_t *level);

#endif /* __BSP_EXTI_H */
