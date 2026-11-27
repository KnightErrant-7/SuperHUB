#ifndef __BSP_GPIO_H
#define __BSP_GPIO_H

/**
 * @file bsp_gpio.h
 * @brief Control GPIO initialization interface. / 控制类GPIO初始化接口。
 */

#include "stm32f10x.h"
#include "pin_config.h"

/**
 * @brief 初始化板级控制 GPIO；须先于 Driver 对应 GPIO 操作调用。
 * EN: Initialize board control GPIO before Driver accesses those pins.
 */
void bsp_GPIO_Init(void);

#endif // __BSP_GPIO_H
