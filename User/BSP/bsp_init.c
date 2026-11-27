/**
 * @file bsp_init.c
 * @brief main调用的板级外设初始化入口。
 * EN: Board-peripheral initialization called by main.
 */

#include "bsp_init.h"

/**
 * @brief 由 main 建立串口/毫秒时基及外设基础设施；只报告局部错误，不汇总为硬件健康结论。
 * EN: Called by main to initialize logging, the millisecond tick and peripheral infrastructure;
 *     reported local errors are not an aggregate health result.
 */
void BSP_Init(void)
{
/*
 * Make logging available before any operation can report an error.
 * 在可能报告错误的操作之前启用日志通道。
 */
#if DEBUG_ENABLE
    DEBUG_USART_Init();
#endif

    /*
     * A SysTick failure is reported without stopping later initialization.
     * SysTick失败只报告错误，不中止后续初始化。
     */
    REPORT_IF_ERROR(bsp_systick_Init());

    /* Initialize board peripherals in dependency order. / 按依赖顺序初始化板级外设。 */
    bsp_GPIO_Init();
    bsp_HARD_SPI_Init();
    bsp_PWM_Init();
    bsp_HARD_I2C_Init();
    bsp_EXTI_Init();
    REPORT_IF_ERROR(bsp_ADC_Init());
}
