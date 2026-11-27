/**
 * @file bsp_gpio.c
 * @brief 音频、SD及LCD复位的板级GPIO电气配置。
 * EN: Board GPIO electrical configuration for audio, SD and LCD reset.
 */

#include "bsp_gpio.h"

/**
 * @brief 配置音频、SD 使能及 LCD 复位输出；这里只定义电气模式，业务启动电平另行设置。
 * EN: Configure audio/SD enable and LCD reset outputs; this selects electrical modes, while
 *     startup levels are applied separately.
 */
static void bsp_GPIO_Config(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;

    /* Enable port clocks before GPIO register access. / 配置GPIO前先使能端口时钟。 */
    AUDIO_CTRL_GPIO_CLK_FUNC(AUDIO_CTRL_GPIO_CLK, ENABLE);
    SD_CARD_CTRL_GPIO_CLK_FUNC(SD_CARD_CTRL_GPIO_CLK, ENABLE);
    LCD_RST_CTRL_GPIO_CLK_FUNC(LCD_RST_CTRL_GPIO_CLK, ENABLE);

    /*
     * GPIO_InitStructure（GPIO_InitTypeDef）配置总览。
     * EN: Configuration summary for GPIO_InitStructure (GPIO_InitTypeDef).
     * 按下方赋值顺序列出各字段；复用该结构体时的后续取值也集中说明。
     * EN: Fields follow assignment order, including later values when the structure is reused.
     *
     * GPIO_Pin = AUDIO_CTRL_PIN
     *   选择 PB6，音频使能，高有效；多引脚可按位或，修改时同步端口/时钟及外设映射。
     *   EN: Select PB6 active-high audio enable; pins may be ORed together, but
     *       port/clock/peripheral routing must change together.
     *
     * GPIO_Mode = GPIO_Mode_Out_PP
     *   Out_PP：普通推挽，由 GPIO 输出寄存器主动驱动高/低；适用于使能、复位、CS、D/C，不是外设数据复用。
     *   EN: Out_PP actively drives GPIO latch high/low for enable, reset, CS and D/C signals
     *       rather than peripheral data.
     *
     * GPIO_Speed = GPIO_Speed_50MHz
     *   GPIO 速度等级为 50MHz，可选 2/10/50MHz；这是输出驱动速度，不是 SPI/PWM 频率，也不决定 ADC/输入采样率。
     *   EN: GPIO output speed grade is 50 MHz, selectable as 2/10/50 MHz; it is not signal
     *       frequency or ADC/input sample rate and applies to outputs only.
     *
     * GPIO_Pin = SD_CARD_CTRL_PIN
     *   选择 PB7，SD 读卡器使能，高有效；多引脚可按位或，修改时同步端口/时钟及外设映射。
     *   EN: Select PB7 active-high SD-reader enable; pins may be ORed together, but
     *       port/clock/peripheral routing must change together.
     *
     * GPIO_Mode = GPIO_Mode_Out_PP
     *   Out_PP：普通推挽，由 GPIO 输出寄存器主动驱动高/低；适用于使能、复位、CS、D/C，不是外设数据复用。
     *   EN: Out_PP actively drives GPIO latch high/low for enable, reset, CS and D/C signals
     *       rather than peripheral data.
     *
     * GPIO_Speed = GPIO_Speed_50MHz
     *   GPIO 速度等级为 50MHz，可选 2/10/50MHz；这是输出驱动速度，不是 SPI/PWM 频率，也不决定 ADC/输入采样率。
     *   EN: GPIO output speed grade is 50 MHz, selectable as 2/10/50 MHz; it is not signal
     *       frequency or ADC/input sample rate and applies to outputs only.
     *
     * GPIO_Pin = LCD_RST_CTRL_PIN
     *   选择 PB11，LCD 复位控制；多引脚可按位或，修改时同步端口/时钟及外设映射。
     *   EN: Select PB11 LCD reset control; pins may be ORed together, but port/clock/peripheral
     *       routing must change together.
     *
     * GPIO_Mode = GPIO_Mode_Out_PP
     *   Out_PP：普通推挽，由 GPIO 输出寄存器主动驱动高/低；适用于使能、复位、CS、D/C，不是外设数据复用。
     *   EN: Out_PP actively drives GPIO latch high/low for enable, reset, CS and D/C signals
     *       rather than peripheral data.
     *
     * GPIO_Speed = GPIO_Speed_50MHz
     *   GPIO 速度等级为 50MHz，可选 2/10/50MHz；这是输出驱动速度，不是 SPI/PWM 频率，也不决定 ADC/输入采样率。
     *   EN: GPIO output speed grade is 50 MHz, selectable as 2/10/50 MHz; it is not signal
     *       frequency or ADC/input sample rate and applies to outputs only.
     */
    GPIO_InitStructure.GPIO_Pin = AUDIO_CTRL_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(AUDIO_CTRL_GPIO_PORT, &GPIO_InitStructure);

    GPIO_InitStructure.GPIO_Pin = SD_CARD_CTRL_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(SD_CARD_CTRL_GPIO_PORT, &GPIO_InitStructure);

    GPIO_InitStructure.GPIO_Pin = LCD_RST_CTRL_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(LCD_RST_CTRL_GPIO_PORT, &GPIO_InitStructure);
}

/**
 * @brief 初始化板级控制 GPIO；须先于 Driver 对应 GPIO 操作调用。
 * EN: Initialize board control GPIO before Driver accesses those pins.
 */
void bsp_GPIO_Init(void)
{
    bsp_GPIO_Config();
}
