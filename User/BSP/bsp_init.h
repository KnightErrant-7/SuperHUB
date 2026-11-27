#ifndef __BSP_INIT_H
#define __BSP_INIT_H

/**
 * @file bsp_init.h
 * @brief Central BSP initialization interface. / 板级支持包统一初始化接口。
 */

#include "bsp_gpio.h"
#include "bsp_spi.h"
#include "bsp_PWM.h"
#include "bsp_iic.h"
#include "bsp_exti.h"
#include "bsp_usart.h"
#include "bsp_adc.h"
#include "bsp_systick.h"

#include "com_status.h"
#include "debug_config.h"

/**
 * @brief 由 main 建立串口/毫秒时基及外设基础设施；只报告局部错误，不汇总为硬件健康结论。
 * EN: Called by main to initialize logging, the millisecond tick and peripheral infrastructure;
 *     reported local errors are not an aggregate health result.
 */
void BSP_Init(void);

#endif /* __BSP_INIT_H */
