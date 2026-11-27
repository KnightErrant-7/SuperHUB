/**
 * @file bsp_systick.c
 * @brief 裸机协作调度使用的1ms时基。
 * EN: One-millisecond tick for bare-metal cooperative scheduling.
 */

#include "bsp_systick.h"

/**
 * Milliseconds elapsed since initialization; written in an ISR.
 * 初始化后累计的毫秒数，由中断写入；约49.7天自然回绕。
 */
static volatile uint32_t s_sys_ms = 0;

/**
 * @brief 按软件时钟配置 1ms SysTick，再设最低实现优先级；不重新配置 PLL，也不测量晶振。
 * EN: Configure a 1-ms SysTick from the software clock and assign lowest implemented priority;
 *     do not reconfigure PLL or measure the oscillator.
 */
status_t bsp_systick_Init(void)
{
    /*
     * SystemCoreClockUpdate 根据RCC寄存器和软件HSE_VALUE计算，不测量实物晶振。
     * SysTick_Config 使用HCLK并写入重装值 HCLK/1000−1；24位重装超限返回错误。
     * 当前72MHz成功配置下为71999；时钟改变后须重新配置本时基。
     * EN: SystemCoreClockUpdate calculates from RCC and software HSE_VALUE rather than measuring
     *     the oscillator. SysTick_Config uses HCLK and reload HCLK/1000-1, rejecting a 24-bit
     *     overflow; at 72 MHz reload is 71999. Reconfigure after clock changes.
     */
    SystemCoreClockUpdate();

    if (SysTick_Config(SystemCoreClock / 1000))
    {
        return STATUS_ERROR; /* Reload value is invalid. / 重装值无效。 */
    }

    /* Keep SysTick below peripheral interrupts in priority. / 使SysTick优先级低于外设中断。 */
    NVIC_SetPriority(SysTick_IRQn, 0x0F);

    return STATUS_OK;
}

/**
 * @brief 仅供 SysTick ISR 每节拍调用一次；长时间屏蔽中断不能靠挂起位补回所有丢失节拍。
 * EN: Called once per SysTick interrupt; a pending bit cannot recover all ticks lost during
 *     prolonged interrupt masking.
 */
void bsp_systick_incTick(void)
{
    s_sys_ms++;
}

/**
 * @brief 返回单次对齐 32 位毫秒快照，约 49.7 天回绕；间隔使用无符号差值，不保证多变量快照一致性。
 * EN: Read one aligned 32-bit millisecond snapshot wrapping after about 49.7 days; use unsigned
 *     subtraction for intervals, not as a multi-variable consistency guarantee.
 */
uint32_t bsp_systick_getTick(void)
{
    return s_sys_ms;
}
