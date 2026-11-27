/**
 * @file bsp_PWM.c
 * @brief 风扇与背光共用TIM3的PWM时基及比较值。
 * EN: Shared TIM3 PWM time base and compare values for fan/backlight.
 */

#include "bsp_PWM.h"

/*
 * PWM frequency = TIM3CLK / (PSC + 1) / (ARR + 1).
 * TIM3CLK为72 MHz时，PWM频率为72 MHz / 3 / 1000 = 24 kHz。
 * 高级内部基准：1000个计数周期，与风扇/背光每1%对应10计数联动。
 * 不能只改ARR而不核对Driver的设置与读回换算。
 * EN: PWM frequency is TIM3CLK/(PSC+1)/(ARR+1): 24 kHz for 72 MHz, PSC=2 and ARR=999. The
 *     1000-count period is coupled to Driver percent-to-CCR conversion by ten; changing ARR
 *     requires updating both setters and getters.
 */
#define PWM_TIM_PERIOD (1000 - 1)
#define PWM_TIM_PSC    (3 - 1)

/**
 * @brief 将 PB1/PB0 配为 TIM3_CH4/CH3 输出；两个通道共用同一计数时基。
 * EN: Configure PB1/PB0 as TIM3_CH4/CH3 outputs sharing one timer time base.
 */
static void PWM_GPIO_Config(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;

    LCD_PWM_GPIO_CLK_FUNC(LCD_PWM_GPIO_CLK, ENABLE);
    FAN_PWM_GPIO_CLK_FUNC(FAN_PWM_GPIO_CLK, ENABLE);

    /*
     * GPIO_InitStructure（GPIO_InitTypeDef）配置总览。
     * EN: Configuration summary for GPIO_InitStructure (GPIO_InitTypeDef).
     * 按下方赋值顺序列出各字段；复用该结构体时的后续取值也集中说明。
     * EN: Fields follow assignment order, including later values when the structure is reused.
     *
     * GPIO_Pin = LCD_PWM_GPIO_PIN
     *   选择 PB1，TIM3_CH4 背光输出；多引脚可按位或，修改时同步端口/时钟及外设映射。
     *   EN: Select PB1 TIM3_CH4 backlight output; pins may be ORed together, but
     *       port/clock/peripheral routing must change together.
     *
     * GPIO_Mode = GPIO_Mode_AF_PP
     *   AF_PP：复用推挽，由外设驱动高低电平；不要用普通 Out_PP 代替，否则定时器/SPI/USART 不再接管输出。
     *   EN: AF_PP gives the peripheral push-pull control; ordinary Out_PP would disconnect
     *       timer/SPI/USART output from the pin.
     *
     * GPIO_Speed = GPIO_Speed_50MHz
     *   GPIO 速度等级为 50MHz，可选 2/10/50MHz；这是输出驱动速度，不是 SPI/PWM 频率，也不决定 ADC/输入采样率。
     *   EN: GPIO output speed grade is 50 MHz, selectable as 2/10/50 MHz; it is not signal
     *       frequency or ADC/input sample rate and applies to outputs only.
     *
     * GPIO_Pin = FAN_PWM_GPIO_PIN
     *   选择 PB0，TIM3_CH3 风扇输出；沿用上方模式/速度，仅更换 Pin；多引脚可按位或，修改时同步端口/时钟及外设映射。
     *   EN: Select PB0 TIM3_CH3 fan output, retaining the preceding mode/speed; pins may be ORed
     *       together, but port/clock/peripheral routing must change together.
     */
    GPIO_InitStructure.GPIO_Pin = LCD_PWM_GPIO_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(LCD_PWM_GPIO_PORT, &GPIO_InitStructure);

    GPIO_InitStructure.GPIO_Pin = FAN_PWM_GPIO_PIN;
    GPIO_Init(FAN_PWM_GPIO_PORT, &GPIO_InitStructure);
}

/**
 * @brief 设置 1000 计数周期、高有效 PWM1；按当前 72MHz 时钟推导为 24kHz，非实测频率。
 * EN: Configure a 1000-count active-high PWM1 period, yielding 24 kHz under the current 72-MHz
 *     clock assumption, not a measured rate.
 */
static void PWM_TIM_Config(void)
{
    TIM_TimeBaseInitTypeDef TIM_TimeBaseStructure;
    TIM_OCInitTypeDef TIM_OCInitStructure;

    PWM_TIM_CLK_FUNC(PWM_TIM_CLK, ENABLE);

    /*
     * TIM_TimeBaseStructure（TIM_TimeBaseInitTypeDef）配置总览。
     * EN: Configuration summary for TIM_TimeBaseStructure (TIM_TimeBaseInitTypeDef).
     * 按下方赋值顺序列出各字段；复用该结构体时的后续取值也集中说明。
     * EN: Fields follow assignment order, including later values when the structure is reused.
     *
     * TIM_Period = PWM_TIM_PERIOD
     *   ARR=1000−1=999，向上计数 0～999 共 1000 拍；改周期须联动风扇/背光的百分比×10及读回÷10。
     *   EN: ARR=999 counts 0..999 for 1000 ticks; changing it requires updating fan/backlight
     *       percent-times-ten and readback conversion.
     *
     * TIM_Prescaler = PWM_TIM_PSC
     *   PSC=3−1=2，实际分频 PSC+1=3；当前 TIM3CLK=72MHz 时计数频率 24MHz，可调 16 位分频值。
     *   EN: PSC=2 divides by three, giving 24 MHz counting if TIM3CLK is 72 MHz; the divider uses
     *       a 16-bit PSC value.
     *
     * TIM_ClockDivision = TIM_CKD_DIV1
     *   CKD_DIV1 不分频 tDTS，可选 DIV1/2/4；它控制数字滤波/死区时钟基准，不是 PSC，不再除 PWM 频率。
     *   EN: CKD_DIV1 sets tDTS without division (DIV1/2/4 options); it is a filter/dead-time clock
     *       setting, not another PWM counter prescaler.
     *
     * TIM_CounterMode = TIM_CounterMode_Up
     *   Up 向上计数配合 PWM1；可选 Down/中心对齐，但中心对齐会改变周期公式及比较行为，不能直接沿用现有计算。
     *   EN: Up counting matches PWM1; Down/center-aligned modes change timing/comparison behavior
     *       and require revisiting formulas.
     *
     * 初始化及联动说明 / Initialization and coupled settings:
     * 此处使用通用 TIM3：标准库不读取高级定时器的 RCR 字段。
     * 若移植到 TIM1/TIM8，须完整初始化适用字段，不能照搬当前局部赋值。
     * EN: TIM3 does not use the advanced-timer RCR field in SPL. A TIM1/TIM8 port must
     *     initialize applicable advanced fields instead of copying this partial setup.
     *
     * ARR 也使用预装载；CH3/CH4 共用 PSC/ARR，调频会同时影响风扇与背光。
     * 按当前 RCC：APB1 为36MHz且分频非1，TIM3CLK×2为72MHz，PWM=72MHz/3/1000=24kHz。
     * EN: ARR is preloaded too; CH3/CH4 share PSC/ARR, so frequency changes affect both fan and
     *     backlight. With current APB1=36 MHz and nonunity division, TIM3CLK doubles to 72 MHz
     *     and PWM is 24 kHz.
     */
    TIM_TimeBaseStructure.TIM_Period = PWM_TIM_PERIOD;
    TIM_TimeBaseStructure.TIM_Prescaler = PWM_TIM_PSC;
    TIM_TimeBaseStructure.TIM_ClockDivision = TIM_CKD_DIV1;
    TIM_TimeBaseStructure.TIM_CounterMode = TIM_CounterMode_Up;
    TIM_TimeBaseInit(PWM_TIM, &TIM_TimeBaseStructure);

    /*
     * TIM_OCInitStructure（TIM_OCInitTypeDef）配置总览。
     * EN: Configuration summary for TIM_OCInitStructure (TIM_OCInitTypeDef).
     * 按下方赋值顺序列出各字段；复用该结构体时的后续取值也集中说明。
     * EN: Fields follow assignment order, including later values when the structure is reused.
     *
     * TIM_OCMode = TIM_OCMode_PWM1
     *   PWM1：向上计数时 CNT<CCR 为有效，否则无效；PWM2 极性逻辑相反，Driver 恢复模式时也写 PWM1。
     *   EN: PWM1 is active while CNT<CCR in up-counting mode; PWM2 reverses this, and Driver
     *       restores PWM1 explicitly.
     *
     * TIM_OutputState = TIM_OutputState_Enable
     *   Enable 打开通道输出门控；只写 CCR 而不使能通道不会输出，Driver 的强制/PWM 模式还会独立调整通道。
     *   EN: Enable the channel output gate; CCR alone cannot produce output with the channel
     *       disabled, and Driver also controls channel modes.
     *
     * TIM_Pulse = 1000
     *   CH4 背光初值 CCR=1000=ARR+1，PWM1 全周期有效；运行 setter 上限999，因此两者名义100%的实现略有差别。
     *   EN: CH4 backlight starts with CCR=1000=ARR+1 for fully active PWM1; runtime setter
     *       saturates at 999, a slightly different nominal 100 percent.
     *
     * TIM_OCPolarity = TIM_OCPolarity_High
     *   High 表示有效电平为高，符合风扇/背光电路；若改 Low，0/100%及强制开关语义也会反转，须联动 Driver。
     *   EN: High selects active-high polarity for fan/backlight; Low would invert
     *       duty/forced-output semantics and require Driver changes.
     *
     * TIM_Pulse = 0
     *   复用 OC 配置时将 CH3 风扇初值改为 CCR=0，PWM1 全周期无效；其余模式/极性沿用 CH4。
     *   EN: Reuse OC settings with CH3 fan CCR=0 for inactive PWM1, retaining CH4 mode/polarity
     *       settings.
     *
     * 初始化及联动说明 / Initialization and coupled settings:
     * CH4 drives LCD backlight and starts at continuously active output.
     * CH4驱动LCD背光，初始为持续有效输出。
     *
     * TIM3 不使用互补输出/高级空闲电平字段；标准库在本定时器路径不读取它们。
     * CCR 预装载使后续写入在更新事件生效，避免在周期中间直接切换比较阈值。
     * EN: SPL does not read advanced complementary/idle fields for TIM3. CCR preload applies
     *     later changes on update events rather than changing the compare threshold mid-period.
     */
    TIM_OCInitStructure.TIM_OCMode = TIM_OCMode_PWM1;
    TIM_OCInitStructure.TIM_OutputState = TIM_OutputState_Enable;
    TIM_OCInitStructure.TIM_Pulse = 1000;
    TIM_OCInitStructure.TIM_OCPolarity = TIM_OCPolarity_High;

    TIM_OC4Init(PWM_TIM, &TIM_OCInitStructure);
    TIM_OC4PreloadConfig(PWM_TIM, TIM_OCPreload_Enable);

    TIM_OCInitStructure.TIM_Pulse = 0;
    TIM_OC3Init(PWM_TIM, &TIM_OCInitStructure);
    TIM_OC3PreloadConfig(PWM_TIM, TIM_OCPreload_Enable);

    TIM_ARRPreloadConfig(PWM_TIM, ENABLE);
    TIM_Cmd(PWM_TIM, ENABLE);
}

/**
 * @brief 初始化风扇与背光共用的 TIM3；后续 Driver 单独控制模式和 CCR。
 * EN: Initialize shared fan/backlight TIM3; Driver later controls each channel mode and CCR
 *     separately.
 */
void bsp_PWM_Init(void)
{
    PWM_GPIO_Config();
    PWM_TIM_Config();
}

/**
 * @brief 设置指定通道原始 CCR，最大限到 ARR=999；不支持的通道静默忽略，不改变输出模式。
 * EN: Write raw CCR for a supported channel, saturating at ARR=999; unsupported channels are
 *     ignored and output mode is unchanged.
 */
void bsp_Set_PWM(uint16_t channel, uint16_t pulse)
{
    /*
     * 保留运行期 ARR 限幅：100%×10=1000 会限为999，即PWM约99.9%；
     * 读回仍四舍五入为100%。FAN_MAX 的强制高电平与该比较值无关。
     * EN: Retain ARR saturation: a nominal 100-percent request of 1000 becomes 999, about
     *     99.9-percent PWM, rounded back to 100. FAN_MAX forces high independently of CCR.
     */
    if (pulse > PWM_TIM_PERIOD)
    {
        pulse = PWM_TIM_PERIOD;
    }
    if (channel == LCD_PWM_TIM_CHANNEL)
    {
        TIM_SetCompare4(PWM_TIM, pulse);
    }
    else if (channel == FAN_PWM_TIM_CHANNEL)
    {
        TIM_SetCompare3(PWM_TIM, pulse);
    }
}
