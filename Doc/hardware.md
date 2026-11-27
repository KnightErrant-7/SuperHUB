# SuperHUB 固件硬件接口

目标器件为 STM32F103C8。移植前请按实际板卡核对接线，尤其是 I²C 地址、分流电阻、屏幕方向和 NTC 分压。板级 GPIO 定义集中在 [pin_config.h](../User/Common/pin_config.h)。

| 功能 | 原板固件配置 |
| --- | --- |
| INA3221 与触摸 I²C | I²C1 重映射，PB8 为 SCL，PB9 为 SDA，400 kHz |
| LCD | SPI2，PB13 为 SCK，PB15 为 MOSI，PB12 为 CS，PB14 为 D/C，PB11 为 RST |
| LCD 背光与风扇 PWM | TIM3_CH4/PB1 和 TIM3_CH3/PB0，共用 TIM3 时基 |
| NTC | PA4，ADC1_CH4 |
| 触摸中断 | PA8，EXTI8 |
| 按键 1／2／3 | PA7／PA6／PA5，低电平按下 |
| 音频、SD 卡使能 | PB6、PB7，高电平使能 |
| 调试串口 | USART1，PA9 为 TX，PA10 为 RX，115200 8N1 |

| 端口 | INA3221 7 位地址 | 通道 |
| --- | --- | --- |
| 下行竖直 USB-A | `0x40` | CH1 |
| 下行横插 USB-C | `0x40` | CH2 |
| 上行 UFP USB-C | `0x41` | CH1 |
| 下行横插 USB-A | `0x41` | CH2 |
| 下行竖直 USB-C | `0x41` | CH3 |

代码里的 INA 地址宏已左移一位，分流电阻宏以 10 mΩ 为单位。上行 UFP 的负功率表示该支路的功率方向与正值相反。移植到不同板卡时，从原理图核对分流电阻和方向，再更新换算和通道映射。[INA 配置](../User/Driver/drv_ina3221.h) · [端口映射](../User/APP/app_sensor.c)
