#ifndef __PIN_CONFIG_H
#define __PIN_CONFIG_H

/**
 * @file    pin_config.h
 * @brief   Central hardware pin and peripheral-resource mapping.
 *          集中的硬件引脚及外设资源映射。
 */

/*
 * 本表是板级资源绑定，不是可独立修改的业务开关。改端口/引脚须同时核对RCC时钟、
 * AFIO重映射、EXTI源及共享IRQ、定时器通道、DMA固定请求映射和实际接线。
 * 现有KET拼写属于公共宏，注释整理保留名称；业务时间/门限另见APP/UI配置。
 * EN: These are coupled board resource bindings, not independent business options. Pin changes
 *     require matching RCC, AFIO, EXTI/shared IRQs, timer channels, fixed DMA requests and
 *     wiring. Keep legacy KET macro names; APP/UI hold business timing and thresholds.
 */
#include "stm32f10x.h"

/*
 * --------------------------------------------------------------------------
 * USART1诊断通道：PA9=TX、PA10=RX。
 * 这里只配置硬件资源；波特率见bsp_usart.h，日志策略见debug_config.h。
 * --------------------------------------------------------------------------
 * EN: USART1 diagnostics use PA9 TX and PA10 RX. This header selects resources; baud is in
 *     bsp_usart.h and logging policy in debug_config.h.
 */
#define DEBUG_USARTx                USART1
#define DEBUG_USART_CLK             RCC_APB2Periph_USART1
#define DEBUG_USART_APBxClkCmd      RCC_APB2PeriphClockCmd
#define DEBUG_USART_GPIO_CLK        (RCC_APB2Periph_GPIOA)
#define DEBUG_USART_GPIO_APBxClkCmd RCC_APB2PeriphClockCmd
#define DEBUG_USART_TX_GPIO_PORT    GPIOA
#define DEBUG_USART_TX_GPIO_PIN     GPIO_Pin_9
#define DEBUG_USART_RX_GPIO_PORT    GPIOA
#define DEBUG_USART_RX_GPIO_PIN     GPIO_Pin_10
#define DEBUG_USART_IRQ             USART1_IRQn
#define DEBUG_USART_IRQHandler      USART1_IRQHandler

/*
 * --------------------------------------------------------------------------
 * I2C1: INA3221 power monitors and CST816D touch controller
 * I2C1：INA3221功率监测芯片及CST816D触摸控制器
 *
 * I2C1重映射到PB8/PB9。总线速率/轮询保护见bsp_iic.h；
 * INA/CST器件地址分别见drv_ina3221.h、drv_lcd.h。
 * --------------------------------------------------------------------------
 */
#define HARD_I2C_BUS                I2C1
#define HARD_I2C_APBxCLK_FUN        RCC_APB1PeriphClockCmd
#define HARD_I2C_CLK                RCC_APB1Periph_I2C1
#define HARD_I2C_GPIO_APBxCLK_FUN   RCC_APB2PeriphClockCmd
#define HARD_I2C_GPIO_CLK           RCC_APB2Periph_GPIOB
#define HARD_I2C_PORT               GPIOB
#define HARD_I2C_SCL_PIN            GPIO_Pin_8
#define HARD_I2C_SDA_PIN            GPIO_Pin_9

/*
 * --------------------------------------------------------------------------
 * SPI2 display bus: PB13=SCK, PB15=MOSI, PB12=CS, PB14=D/C
 * SPI2显示总线；DMA1通道5用于异步发送。
 * --------------------------------------------------------------------------
 */
#define SPI2_GPIO_PORT              GPIOB
#define SPI2_MOSI_PIN               GPIO_Pin_15
#define SPI2_DC_PIN                 GPIO_Pin_14
#define SPI2_SCK_PIN                GPIO_Pin_13
#define SPI2_CS_PIN                 GPIO_Pin_12
#define SPI2_GPIO_CLK_APBxCLK_FUN   RCC_APB2PeriphClockCmd
#define SPI2_GPIO_CLK               RCC_APB2Periph_GPIOB

#define SPI2_CLK_APBxCLK_FUN        RCC_APB1PeriphClockCmd
#define SPI2_CLK                    RCC_APB1Periph_SPI2

#define SPI2_DMA_CLK_APBxCLK_FUN    RCC_AHBPeriphClockCmd
#define SPI2_DMA_CHANNEL            DMA1_Channel5
#define SPI2_DMA_CLK                RCC_AHBPeriph_DMA1

/*
 * --------------------------------------------------------------------------
 * TIM3 PWM: PB0/CH3 drives fan; PB1/CH4 drives LCD backlight, active high.
 * TIM3 PWM：PB0/CH3控制风扇，PB1/CH4控制背光，均为高电平有效。
 * --------------------------------------------------------------------------
 */
/*
 * TIM3当前使用默认映射：CH3=PB0、CH4=PB1；时基配置在bsp_PWM.c，
 * 两个Driver中百分比×10和读回÷10绑定1000计数周期，只换宏不能任意调换CH3/CH4硬件调用。
 * EN: TIM3 default mapping uses PB0/CH3 and PB1/CH4. bsp_PWM.c defines the shared time base;
 *     Driver times-ten/readback-divide-ten conversions assume 1000 counts, and macros alone
 *     cannot swap hard-coded channel operations.
 */
#define LCD_PWM_GPIO_PIN            GPIO_Pin_1
#define LCD_PWM_GPIO_PORT           GPIOB
#define LCD_PWM_GPIO_CLK            RCC_APB2Periph_GPIOB
#define LCD_PWM_GPIO_CLK_FUNC       RCC_APB2PeriphClockCmd

#define FAN_PWM_GPIO_PIN            GPIO_Pin_0
#define FAN_PWM_GPIO_PORT           GPIOB
#define FAN_PWM_GPIO_CLK            RCC_APB2Periph_GPIOB
#define FAN_PWM_GPIO_CLK_FUNC       RCC_APB2PeriphClockCmd

#define PWM_TIM                     TIM3
#define PWM_TIM_CLK                 RCC_APB1Periph_TIM3
#define PWM_TIM_CLK_FUNC            RCC_APB1PeriphClockCmd

#define LCD_PWM_TIM_CHANNEL         TIM_Channel_4
#define FAN_PWM_TIM_CHANNEL         TIM_Channel_3

/*
 * --------------------------------------------------------------------------
 * EXTI: PA8=CST816D interrupt; PA7/PA6/PA5=hardware-debounced keys.
 * All are active-low falling-edge inputs sharing EXTI9_5_IRQn.
 * EXTI：PA8为触摸中断，PA7/PA6/PA5为硬件消抖按键，共用EXTI9_5_IRQn。
 * --------------------------------------------------------------------------
 */
#define TOUCH_EXTI_CLK              RCC_APB2Periph_AFIO
#define TOUCH_EXTI_APBxClkCmd       RCC_APB2PeriphClockCmd
#define TOUCH_GPIO_CLK              RCC_APB2Periph_GPIOA
#define TOUCH_GPIO_APBxClkCmd       RCC_APB2PeriphClockCmd

#define TOUCH_EXTI_PORT             GPIOA
#define TOUCH_EXTI_PIN              GPIO_Pin_8
#define TOUCH_EXTI_PORT_SOURCE      GPIO_PortSourceGPIOA
#define TOUCH_EXTI_PIN_SOURCE       GPIO_PinSource8
#define TOUCH_EXTI_LINE             EXTI_Line8
#define TOUCH_EXTI_IRQn             EXTI9_5_IRQn

#define KET1_EXTI_PORT              GPIOA
#define KET1_EXTI_PIN               GPIO_Pin_7
#define KET1_EXTI_PORT_SOURCE       GPIO_PortSourceGPIOA
#define KET1_EXTI_PIN_SOURCE        GPIO_PinSource7
#define KET1_EXTI_LINE              EXTI_Line7
#define KET1_EXTI_IRQn              EXTI9_5_IRQn

#define KET2_EXTI_PORT              GPIOA
#define KET2_EXTI_PIN               GPIO_Pin_6
#define KET2_EXTI_PORT_SOURCE       GPIO_PortSourceGPIOA
#define KET2_EXTI_PIN_SOURCE        GPIO_PinSource6
#define KET2_EXTI_LINE              EXTI_Line6
#define KET2_EXTI_IRQn              EXTI9_5_IRQn

#define KET3_EXTI_PORT              GPIOA
#define KET3_EXTI_PIN               GPIO_Pin_5
#define KET3_EXTI_PORT_SOURCE       GPIO_PortSourceGPIOA
#define KET3_EXTI_PIN_SOURCE        GPIO_PinSource5
#define KET3_EXTI_LINE              EXTI_Line5
#define KET3_EXTI_IRQn              EXTI9_5_IRQn

/*
 * --------------------------------------------------------------------------
 * Control GPIO: PB6 audio SY6288 enable, PB7 SD-reader enable (active high),
 * and PB11 ST7789 reset. / 控制GPIO：音频、读卡器高电平使能及LCD复位。
 * --------------------------------------------------------------------------
 */
#define AUDIO_CTRL_GPIO_PORT        GPIOB
#define AUDIO_CTRL_PIN              GPIO_Pin_6
#define AUDIO_CTRL_GPIO_CLK         RCC_APB2Periph_GPIOB
#define AUDIO_CTRL_GPIO_CLK_FUNC    RCC_APB2PeriphClockCmd

#define SD_CARD_CTRL_GPIO_PORT      GPIOB
#define SD_CARD_CTRL_PIN            GPIO_Pin_7
#define SD_CARD_CTRL_GPIO_CLK       RCC_APB2Periph_GPIOB
#define SD_CARD_CTRL_GPIO_CLK_FUNC  RCC_APB2PeriphClockCmd

#define LCD_RST_CTRL_GPIO_PORT      GPIOB
#define LCD_RST_CTRL_PIN            GPIO_Pin_11
#define LCD_RST_CTRL_GPIO_CLK       RCC_APB2Periph_GPIOB
#define LCD_RST_CTRL_GPIO_CLK_FUNC  RCC_APB2PeriphClockCmd

/*
 * --------------------------------------------------------------------------
 * NTC acquisition: PA4=ADC1 channel 4, DMA1 channel 1 stores samples.
 * NTC采集：PA4对应ADC1通道4，DMA1通道1搬运采样结果。
 * --------------------------------------------------------------------------
 */
/*
 * ADC1请求固定走DMA1_CH1；SPI2_TX固定走DMA1_CH5，不能任意换DMA通道来避让。
 * 二者硬件仲裁均为High，不表示CPU必须等待整批DMA；AHB访问竞争与NVIC中断抢占是不同机制。
 * EN: ADC1 maps to DMA1_CH1 and SPI2_TX to DMA1_CH5; channels cannot be arbitrarily reassigned.
 *     Both use High arbitration, which does not make the CPU wait for an entire DMA batch; bus
 *     contention differs from NVIC preemption.
 */
#define NTC_GPIO_PORT               GPIOA
#define NTC_GPIO_PIN                GPIO_Pin_4
#define NTC_GPIO_CLK                RCC_APB2Periph_GPIOA
#define NTC_GPIO_CLK_FUNC           RCC_APB2PeriphClockCmd

#define NTC_ADC_PORT                ADC1
#define NTC_ADC_CHANNEL             ADC_Channel_4
#define NTC_ADC_CLK                 RCC_APB2Periph_ADC1
#define NTC_ADC_CLK_FUNC            RCC_APB2PeriphClockCmd

#define NTC_ADC_DMA_CHANNEL         DMA1_Channel1
#define NTC_ADC_DMA_CLK             RCC_AHBPeriph_DMA1
#define NTC_ADC_DMA_CLK_FUNC        RCC_AHBPeriphClockCmd

#endif // __PIN_CONFIG_H__
