#include "Delay.h"
#include "bsp_systick.h"

// /**
//   * @brief  ΢�뼶��ʱ
//   * @param  xus ��ʱʱ������Χ��0~233015
//   * @retval ��
//   */
// void Delay_us(uint32_t xus)
// {
// 	SysTick->LOAD = 72 * xus;				//���ö�ʱ����װֵ
// 	SysTick->VAL = 0x00;					//��յ�ǰ����ֵ
// 	SysTick->CTRL = 0x00000005;				//����ʱ��ԴΪHCLK,ʹ�ܶ�ʱ��
// 	while(!(SysTick->CTRL & 0x00010000));	//�ȴ�������0
// 	SysTick->CTRL = 0x00000004;				//�رն�ʱ��
// }

// /**
//   * @brief  ���뼶��ʱ
//   * @param  xms ��ʱʱ������Χ��0~4294967295
//   * @retval ��
//   */
// void Delay_ms(uint32_t xms)
// {
// 	while(xms--)
// 	{
// 		Delay_us(1000);
// 	}
// }
 
// /**
//   * @brief  �뼶��ʱ
//   * @param  xs ��ʱʱ������Χ��0~4294967295
//   * @retval ��
//   */
// void Delay_s(uint32_t xs)
// {
// 	while(xs--)
// 	{
// 		Delay_ms(1000);
// 	}
// } 

void Delay_ms(uint32_t xms)
{
	uint32_t startTick = bsp_systick_getTick();
	uint32_t delayTicks = xms; // Already in milliseconds

	while ((bsp_systick_getTick() - startTick) < delayTicks)
	{
		// Wait until the specified time has passed
	}
}

void Delay_s(uint32_t xs)
{
	while(xs--)
	{
		Delay_ms(1000);
	}
}
