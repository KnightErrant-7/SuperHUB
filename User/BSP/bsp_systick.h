#ifndef __BSP_SYSTICK_H
#define __BSP_SYSTICK_H

/**
 * @file bsp_systick.h
 * @brief Millisecond system time-base interface. / 毫秒级系统时基接口。
 */

#include "stm32f10x.h"
#include "com_status.h"

/**
 * @brief 按软件时钟配置 1ms SysTick，再设最低实现优先级；不重新配置 PLL，也不测量晶振。
 * EN: Configure a 1-ms SysTick from the software clock and assign lowest implemented priority;
 *     do not reconfigure PLL or measure the oscillator.
 */
status_t bsp_systick_Init(void);
/**
 * @brief 仅供 SysTick ISR 每节拍调用一次；长时间屏蔽中断不能靠挂起位补回所有丢失节拍。
 * EN: Called once per SysTick interrupt; a pending bit cannot recover all ticks lost during
 *     prolonged interrupt masking.
 */
void bsp_systick_incTick(void);
/**
 * @brief 返回单次对齐 32 位毫秒快照，约 49.7 天回绕；间隔使用无符号差值，不保证多变量快照一致性。
 * EN: Read one aligned 32-bit millisecond snapshot wrapping after about 49.7 days; use unsigned
 *     subtraction for intervals, not as a multi-variable consistency guarantee.
 */
uint32_t bsp_systick_getTick(void);

#endif /* __BSP_SYSTICK_H */
