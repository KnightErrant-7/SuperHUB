/**
  ******************************************************************************
  * @file    Project/STM32F10x_StdPeriph_Template/stm32f10x_it.c 
  * @author  MCD Application Team
  * @version V3.5.0
  * @date    08-April-2011
  * @brief   Main Interrupt Service Routines.
  *          This file provides template for all exceptions handler and 
  *          peripherals interrupt service routine.
  ******************************************************************************
  * @attention
  *
  * THE PRESENT FIRMWARE WHICH IS FOR GUIDANCE ONLY AIMS AT PROVIDING CUSTOMERS
  * WITH CODING INFORMATION REGARDING THEIR PRODUCTS IN ORDER FOR THEM TO SAVE
  * TIME. AS A RESULT, STMICROELECTRONICS SHALL NOT BE HELD LIABLE FOR ANY
  * DIRECT, INDIRECT OR CONSEQUENTIAL DAMAGES WITH RESPECT TO ANY CLAIMS ARISING
  * FROM THE CONTENT OF SUCH FIRMWARE AND/OR THE USE MADE BY CUSTOMERS OF THE
  * CODING INFORMATION CONTAINED HEREIN IN CONNECTION WITH THEIR PRODUCTS.
  *
  * <h2><center>&copy; COPYRIGHT 2011 STMicroelectronics</center></h2>
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "stm32f10x_it.h"
#include "bsp_usart.h"
#include "pin_config.h"
#include "bsp_iic.h"
#include "bsp_exti.h"
#include "bsp_systick.h"
#include "bsp_init.h"
#include "app_init.h"

/* Project-specific handlers update the millisecond tick or publish event flags;
 * time-consuming work is deferred outside interrupt context.
 * 工程自定义中断只更新时间或发布事件标志，耗时处理留在中断外执行。 */

/** @addtogroup STM32F10x_StdPeriph_Template
  * @{
  */

/* Private typedef -----------------------------------------------------------*/
/* Private define ------------------------------------------------------------*/
/* Private macro -------------------------------------------------------------*/
/* Private variables ---------------------------------------------------------*/
/* Private function prototypes -----------------------------------------------*/
/* Private functions ---------------------------------------------------------*/

/******************************************************************************/
/*            Cortex-M3 Processor Exceptions Handlers                         */
/******************************************************************************/

/**
  * @brief  This function handles NMI exception.
  * @param  None
  * @retval None
  */
void NMI_Handler(void)
{
}

/**
  * @brief  This function handles Hard Fault exception.
  * @param  None
  * @retval None
  */
void HardFault_Handler(void)
{
  /* Go to infinite loop when Hard Fault exception occurs */
  while (1)
  {
  }
}

/**
  * @brief  This function handles Memory Manage exception.
  * @param  None
  * @retval None
  */
void MemManage_Handler(void)
{
  /* Go to infinite loop when Memory Manage exception occurs */
  while (1)
  {
  }
}

/**
  * @brief  This function handles Bus Fault exception.
  * @param  None
  * @retval None
  */
void BusFault_Handler(void)
{
  /* Go to infinite loop when Bus Fault exception occurs */
  while (1)
  {
  }
}

/**
  * @brief  This function handles Usage Fault exception.
  * @param  None
  * @retval None
  */
void UsageFault_Handler(void)
{
  /* Go to infinite loop when Usage Fault exception occurs */
  while (1)
  {
  }
}

/**
  * @brief  This function handles SVCall exception.
  * @param  None
  * @retval None
  */
void SVC_Handler(void)
{
}

/**
  * @brief  This function handles Debug Monitor exception.
  * @param  None
  * @retval None
  */
void DebugMon_Handler(void)
{
}

/**
  * @brief  This function handles PendSVC exception.
  * @param  None
  * @retval None
  */
void PendSV_Handler(void)
{
}

/**
 * @brief Handle the 1 ms SysTick interrupt. / 处理1 ms SysTick中断。
 * @details Only the software tick is incremented to keep the ISR deterministic.
 *          中断中只递增软件时基，使执行时间简短且确定。
  */
void SysTick_Handler(void)
{
  bsp_systick_incTick();
}

/******************************************************************************/
/*                 STM32F10x Peripherals Interrupt Handlers                   */
/*  Add here the Interrupt Handler for the used peripheral(s) (PPP), for the  */
/*  available peripheral interrupt handler's name please refer to the startup */
/*  file (startup_stm32f10x_xx.s).                                            */
/******************************************************************************/

/**
  * @brief  This function handles PPP interrupt request.
  * @param  None
  * @retval None
  */
/*void PPP_IRQHandler(void)
{
}*/

/**
  * @}
  */ 
/** Most recently received debug-USART byte. / 调试串口最近一次收到的字节。 */
char usaart_ch;

/**
 * @brief Handle USART1 receive-register-not-empty interrupts.
 *        处理USART1接收数据寄存器非空中断。
 *
 * One byte is stored and a flag is set for deferred processing.
 * 保存一个字节并置位标志，供中断外代码稍后处理。
 */
void USART1_IRQHandler(void)
{
    if (USART_GetITStatus(USART1, USART_IT_RXNE) != RESET)
    {
        usaart_ch = getchar();
        g_usart_rx_falg = 1; // 设置接收标志
    }
}

/**
 * @brief Handle shared EXTI lines 5 through 9.
 *        处理EXTI5~EXTI9共享中断。
 *
 * CST816D and three keys share this vector. Each pending bit is checked and
 * cleared independently, then the APP input module is notified.
 * CST816D与三个按键共用此向量；各挂起位独立检查、清除后通知APP输入模块。
 */
void EXTI9_5_IRQHandler(void)
{
    if (EXTI_GetITStatus(TOUCH_EXTI_LINE) != RESET)
    {
        EXTI_ClearITPendingBit(TOUCH_EXTI_LINE);
        app_input_on_touch_irq(bsp_systick_getTick());
    }

    if (EXTI_GetITStatus(KET1_EXTI_LINE) != RESET)
    {
        EXTI_ClearITPendingBit(KET1_EXTI_LINE);
        app_input_on_key_irq(APP_KEY_1, bsp_systick_getTick());
    }

    if (EXTI_GetITStatus(KET2_EXTI_LINE) != RESET)
    {
        EXTI_ClearITPendingBit(KET2_EXTI_LINE);
        app_input_on_key_irq(APP_KEY_2, bsp_systick_getTick());
    }

    if (EXTI_GetITStatus(KET3_EXTI_LINE) != RESET)
    {
        EXTI_ClearITPendingBit(KET3_EXTI_LINE);
        app_input_on_key_irq(APP_KEY_3, bsp_systick_getTick());
    }
}

void DMA1_Channel1_IRQHandler(void)
{
    bsp_adc_on_dma_irq();
}

/******************* (C) COPYRIGHT 2011 STMicroelectronics *****END OF FILE****/
