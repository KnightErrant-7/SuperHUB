/**
 * @file bsp_exti.c
 * @brief 触摸与三个实体键的下降沿通知和电平查询。
 * EN: Falling-edge touch/key notification and physical level reads.
 */

#include "bsp_exti.h"

/**
 * @brief 配置触摸及三个按键为低有效上拉输入，下降沿只通知按下/触摸活动。
 * EN: Configure active-low pull-up touch/key inputs; falling edges notify presses or touch
 *     activity only.
 */
static void EXTI_GPIO_Config(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;

    TOUCH_GPIO_APBxClkCmd(TOUCH_GPIO_CLK, ENABLE);

    /*
     * GPIO_InitStructure（GPIO_InitTypeDef）配置总览。
     * EN: Configuration summary for GPIO_InitStructure (GPIO_InitTypeDef).
     * 按下方赋值顺序列出各字段；复用该结构体时的后续取值也集中说明。
     * EN: Fields follow assignment order, including later values when the structure is reused.
     *
     * GPIO_Pin = TOUCH_EXTI_PIN
     *   选择 PA8，触摸 IRQ，对应 EXTI8；多引脚可按位或，修改时同步端口/时钟及外设映射。
     *   EN: Select PA8 touch IRQ, matching EXTI8; pins may be ORed together, but
     *       port/clock/peripheral routing must change together.
     *
     * GPIO_Mode = GPIO_Mode_IPU
     *   IPU：内部上拉输入，空闲高、按下/触摸 IRQ 低；另有浮空/下拉模式，但需匹配实际电路极性。
     *   EN: IPU enables input pull-up for idle-high active-low key/touch IRQ signals;
     *       floating/pull-down alternatives require matching circuitry.
     *
     * GPIO_Speed = GPIO_Speed_50MHz
     *   GPIO 速度等级为 50MHz，可选 2/10/50MHz；这是输出驱动速度，不是 SPI/PWM 频率，也不决定 ADC/输入采样率。
     *   EN: GPIO output speed grade is 50 MHz, selectable as 2/10/50 MHz; it is not signal
     *       frequency or ADC/input sample rate and applies to outputs only.
     *
     * GPIO_Pin = KET1_EXTI_PIN
     *   选择 PA7，物理键1，对应 EXTI7；多引脚可按位或，修改时同步端口/时钟及外设映射。
     *   EN: Select PA7 physical key one, matching EXTI7; pins may be ORed together, but
     *       port/clock/peripheral routing must change together.
     *
     * GPIO_Pin = KET2_EXTI_PIN
     *   选择 PA6，物理键2，对应 EXTI6；多引脚可按位或，修改时同步端口/时钟及外设映射。
     *   EN: Select PA6 physical key two, matching EXTI6; pins may be ORed together, but
     *       port/clock/peripheral routing must change together.
     *
     * GPIO_Pin = KET3_EXTI_PIN
     *   选择 PA5，物理键3，对应 EXTI5；多引脚可按位或，修改时同步端口/时钟及外设映射。
     *   EN: Select PA5 physical key three, matching EXTI5; pins may be ORed together, but
     *       port/clock/peripheral routing must change together.
     */
    GPIO_InitStructure.GPIO_Pin = TOUCH_EXTI_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(TOUCH_EXTI_PORT, &GPIO_InitStructure);

    GPIO_InitStructure.GPIO_Pin = KET1_EXTI_PIN;
    GPIO_Init(KET1_EXTI_PORT, &GPIO_InitStructure);

    GPIO_InitStructure.GPIO_Pin = KET2_EXTI_PIN;
    GPIO_Init(KET2_EXTI_PORT, &GPIO_InitStructure);

    GPIO_InitStructure.GPIO_Pin = KET3_EXTI_PIN;
    GPIO_Init(KET3_EXTI_PORT, &GPIO_InitStructure);
}

/**
 * @brief 将 PA5～PA8 映射到相应 EXTI 线，启用下降沿中断；释放由 APP 在活动按键期间读 GPIO 确认。
 * EN: Route PA5..PA8 to matching EXTI lines and enable falling-edge interrupts; APP confirms
 *     release through GPIO only for active keys.
 */
static void EXTI_Config(void)
{
    EXTI_InitTypeDef EXTI_InitStructure;

    TOUCH_EXTI_APBxClkCmd(TOUCH_EXTI_CLK, ENABLE);

    /* Connect each GPIO pin to its corresponding EXTI line. / 将GPIO连接到对应EXTI线。 */
    GPIO_EXTILineConfig(TOUCH_EXTI_PORT_SOURCE, TOUCH_EXTI_PIN_SOURCE);
    GPIO_EXTILineConfig(KET1_EXTI_PORT_SOURCE, KET1_EXTI_PIN_SOURCE);
    GPIO_EXTILineConfig(KET2_EXTI_PORT_SOURCE, KET2_EXTI_PIN_SOURCE);
    GPIO_EXTILineConfig(KET3_EXTI_PORT_SOURCE, KET3_EXTI_PIN_SOURCE);

    /*
     * EXTI_InitStructure（EXTI_InitTypeDef）配置总览。
     * EN: Configuration summary for EXTI_InitStructure (EXTI_InitTypeDef).
     * 按下方赋值顺序列出各字段；复用该结构体时的后续取值也集中说明。
     * EN: Fields follow assignment order, including later values when the structure is reused.
     *
     * EXTI_Line = TOUCH_EXTI_LINE
     *   选择 EXTI8 触摸，必须与 PortSource/PinSource 一致；后续三条线沿用相同模式/触发/使能。
     *   EN: Select EXTI8 touch matching PortSource/PinSource; the later three lines reuse
     *       mode/trigger/enable settings.
     *
     * EXTI_Mode = EXTI_Mode_Interrupt
     *   Interrupt 模式向 NVIC 请求中断，区别于 Event 事件模式；本项目需要 ISR 通知 APP，不能只选 Event。
     *   EN: Interrupt requests NVIC handling rather than Event signaling; this project needs ISR
     *       notifications to APP.
     *
     * EXTI_Trigger = EXTI_Trigger_Falling
     *   仅下降沿：高→低触发，适配低有效输入；可选上升/双边沿，但会改变 APP 的按下事件语义。
     *   EN: Falling-edge only matches active-low inputs; rising/both-edge alternatives would
     *       change APP press-event semantics.
     *
     * EXTI_LineCmd = ENABLE
     *   使能指定 EXTI 线的中断掩码；GPIO 映射、边沿及 NVIC 共享向量必须同时正确。
     *   EN: Unmask this EXTI interrupt line; GPIO routing, edge selection and the shared NVIC
     *       vector must also agree.
     *
     * EXTI_Line = KET1_EXTI_LINE
     *   选择 EXTI7 键1，必须与 PortSource/PinSource 一致；后续三条线沿用相同模式/触发/使能。
     *   EN: Select EXTI7 key one matching PortSource/PinSource; the later three lines reuse
     *       mode/trigger/enable settings.
     *
     * EXTI_Line = KET2_EXTI_LINE
     *   选择 EXTI6 键2，必须与 PortSource/PinSource 一致；后续三条线沿用相同模式/触发/使能。
     *   EN: Select EXTI6 key two matching PortSource/PinSource; the later three lines reuse
     *       mode/trigger/enable settings.
     *
     * EXTI_Line = KET3_EXTI_LINE
     *   选择 EXTI5 键3，必须与 PortSource/PinSource 一致；后续三条线沿用相同模式/触发/使能。
     *   EN: Select EXTI5 key three matching PortSource/PinSource; the later three lines reuse
     *       mode/trigger/enable settings.
     */
    EXTI_InitStructure.EXTI_Line = TOUCH_EXTI_LINE;
    EXTI_InitStructure.EXTI_Mode = EXTI_Mode_Interrupt;
    EXTI_InitStructure.EXTI_Trigger = EXTI_Trigger_Falling;
    EXTI_InitStructure.EXTI_LineCmd = ENABLE;
    EXTI_Init(&EXTI_InitStructure);

    EXTI_InitStructure.EXTI_Line = KET1_EXTI_LINE;
    EXTI_Init(&EXTI_InitStructure);

    EXTI_InitStructure.EXTI_Line = KET2_EXTI_LINE;
    EXTI_Init(&EXTI_InitStructure);

    EXTI_InitStructure.EXTI_Line = KET3_EXTI_LINE;
    EXTI_Init(&EXTI_InitStructure);
}

/**
 * @brief 配置共用 EXTI9_5 向量；Group_2 是全局分组，须与 USART/ADC 保持一致。
 * EN: Configure shared EXTI9_5; Group_2 is global and must remain consistent with USART/ADC
 *     priorities.
 */
static void EXTI_NVIC_Config(void)
{
    NVIC_InitTypeDef NVIC_InitStructure;
    /*
     * Group_2：STM32F103实现的4位优先级拆为2位抢占+2位子级，范围各0～3，小值优先。
     * 它是全局设置，USART也设相同分组；不能为单个设备随意重设。
     * EN: Group_2 splits four implemented STM32F103 priority bits into two preemption and two
     *     subpriority bits, each 0..3 with lower values first. This global setting matches USART
     *     and is not device-local.
     */
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_2);
    /*
     * NVIC_InitStructure（NVIC_InitTypeDef）配置总览。
     * EN: Configuration summary for NVIC_InitStructure (NVIC_InitTypeDef).
     * 按下方赋值顺序列出各字段；复用该结构体时的后续取值也集中说明。
     * EN: Fields follow assignment order, including later values when the structure is reused.
     *
     * NVIC_IRQChannel = TOUCH_EXTI_IRQn
     *   选择 EXTI9_5，触摸和三键共用向量；该字段是 IRQn，不是 GPIO 引脚号或 DMA 仲裁等级。
     *   EN: Select the EXTI9_5 shared touch/key vector; this is IRQn, not a GPIO pin number or DMA
     *       arbitration level.
     *
     * NVIC_IRQChannelPreemptionPriority = 2
     *   Group_2 下抢占级为 2（0～3，小值优先），与 ADC/EXTI 同级不互相抢占，USART级1可抢占它们。
     *   EN: Group_2 preemption priority two (0..3, lower is higher) is shared by ADC/EXTI, so they
     *       cannot preempt each other; USART at one can.
     *
     * NVIC_IRQChannelSubPriority = 1
     *   Group_2 子优先级范围0～3，当前为1：同级同时挂起时后于 ADC 子级0；子优先级不产生同级抢占。
     *   EN: Group_2 subpriority range is 0..3; current value is one: selected after ADC
     *       subpriority zero when both are pending; subpriority cannot cause same-level
     *       preemption.
     *
     * NVIC_IRQChannelCmd = ENABLE
     *   使能此 NVIC 向量；还须外设自身中断使能和事件标志成立才能进入 ISR，不等于启用所有 DMA/EXTI 事件。
     *   EN: Enable this NVIC vector; the peripheral must also enable its source and assert a flag
     *       before ISR entry.
     */
    NVIC_InitStructure.NVIC_IRQChannel = TOUCH_EXTI_IRQn;
    NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 2;
    NVIC_InitStructure.NVIC_IRQChannelSubPriority = 1;
    NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&NVIC_InitStructure);
}

/**
 * @brief 按 GPIO→EXTI 映射→NVIC 的顺序建立输入通路；ISR 只通知，业务留在 APP。
 * EN: Initialize GPIO, EXTI routing and NVIC in order; ISR only notifies and APP owns business
 *     actions.
 */
void bsp_EXTI_Init(void)
{
    EXTI_GPIO_Config();
    EXTI_Config();
    EXTI_NVIC_Config();
}

/**
 * @brief 读取物理键 1～3，0 为按下、1 为抬起；非法参数不改变输出，不配置中断。
 * EN: Read physical key 1..3 as zero pressed/one released; invalid input preserves output and
 *     this call does not configure IRQs.
 */
status_t bsp_EXTI_GetKeyLevel(uint8_t key_number, uint8_t *level)
{
    if (level == 0)
    {
        return STATUS_INVALID_PARAM;
    }

    switch (key_number)
    {
    case 1U:
        *level = (uint8_t)GPIO_ReadInputDataBit(KET1_EXTI_PORT, KET1_EXTI_PIN);
        break;

    case 2U:
        *level = (uint8_t)GPIO_ReadInputDataBit(KET2_EXTI_PORT, KET2_EXTI_PIN);
        break;

    case 3U:
        *level = (uint8_t)GPIO_ReadInputDataBit(KET3_EXTI_PORT, KET3_EXTI_PIN);
        break;

    default:
        return STATUS_INVALID_PARAM;
    }

    return STATUS_OK;
}
