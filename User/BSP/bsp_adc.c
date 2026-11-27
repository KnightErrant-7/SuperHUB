/**
 * @file bsp_adc.c
 * @brief ADC1普通DMA单批采样及短中断收尾。
 * EN: ADC1 normal-DMA batches and short interrupt finalization.
 */

#include "bsp_adc.h"

/*
 * 用两个毫秒tick留出保守的ADC稳定窗口。
 * 运行时通过状态推进等待，不调用Delay_ms。
 * EN: Reserve two millisecond ticks for conservative ADC stabilization; runtime waits advance
 *     through states without Delay_ms.
 */
#define BSP_ADC_POWER_WAIT_MS    2U

/*
 * 从实际触发转换开始计算；软件建议初值。
 * EN: Software timeout measured from actual conversion trigger, not the earlier power-on
 *     request.
 */
#define BSP_ADC_BATCH_TIMEOUT_MS 10U

/*
 * 仅用于启动初始化的校准等待及失去时基时的次数兜底。
 * EN: Used only for startup calibration waits and an iteration fallback if the tick stops.
 */
#define BSP_ADC_INIT_TIMEOUT_MS  10U
#define BSP_ADC_INIT_GUARD_LOOPS 1000000U

/*
 * 单批状态：未初始化→空闲→稳定等待→采集中→结果待取→空闲。
 * READY包含成功和失败，结果未消费时禁止新批次；volatile只保证可见性，一致性另由临界区和屏障保证。
 * EN: Batch lifecycle is uninitialized, idle, warmup, sampling, ready, idle. READY includes
 *     success/failure and blocks new work until consumption; volatile visibility is complemented
 *     by critical sections/barriers.
 */
typedef enum
{
    BSP_ADC_STATE_UNINITIALIZED = 0,
    BSP_ADC_STATE_IDLE,
    BSP_ADC_STATE_WARMUP,
    BSP_ADC_STATE_SAMPLING,
    BSP_ADC_STATE_READY
} bsp_adc_state_t;

/*
 * DMA写入，只有成功完成并停止后才允许复制。
 * EN: DMA owns writes; copy only after confirmed completion and hardware stop.
 */
static volatile uint16_t s_adc_samples[NTC_ADC_BUFFER_SIZE];

/*
 * IRQ与主循环共享的结果发布状态。
 * EN: Result publication shared between IRQ and main-loop contexts.
 */
static volatile bsp_adc_state_t s_state = BSP_ADC_STATE_UNINITIALIZED;

static volatile status_t s_result_status = STATUS_NO_DATA;
static volatile uint32_t s_complete_tick_ms = 0U;

/*
 * 只由主循环写入；访问结果时使用短临界区。
 * EN: Main-loop timestamps; use short critical sections when consuming results.
 */
static uint32_t s_power_tick_ms = 0U;
static uint32_t s_trigger_tick_ms = 0U;

/**
 * @brief 配置 PA4/ADC1_IN4 模拟输入；GPIO 引脚与 ADC 通道必须匹配。
 * EN: Configure PA4/ADC1_IN4 analog input; the GPIO pin and ADC channel must agree.
 */
static void ADC_GPIO_Config(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;

    NTC_GPIO_CLK_FUNC(NTC_GPIO_CLK, ENABLE);

    /*
     * GPIO_InitStructure（GPIO_InitTypeDef）配置总览。
     * EN: Configuration summary for GPIO_InitStructure (GPIO_InitTypeDef).
     * 按下方赋值顺序列出各字段；复用该结构体时的后续取值也集中说明。
     * EN: Fields follow assignment order, including later values when the structure is reused.
     *
     * GPIO_Pin = NTC_GPIO_PIN
     *   选择 PA4，须与 ADC_Channel_4 对应；多引脚可按位或，修改时同步端口/时钟及外设映射。
     *   EN: Select PA4, which must match ADC_Channel_4; pins may be ORed together, but
     *       port/clock/peripheral routing must change together.
     *
     * GPIO_Mode = GPIO_Mode_AIN
     *   AIN：模拟输入，关闭数字输入路径，适合 NTC 分压；不能改成普通输入来代替 ADC 通道配置。
     *   EN: AIN selects analog input and disables the digital input path for the NTC divider;
     *       ordinary GPIO input is not a substitute.
     *
     * GPIO_Speed = GPIO_Speed_50MHz
     *   GPIO 速度等级为 50MHz，可选 2/10/50MHz；这是输出驱动速度，不是 SPI/PWM 频率，也不决定 ADC/输入采样率。
     *   EN: GPIO output speed grade is 50 MHz, selectable as 2/10/50 MHz; it is not signal
     *       frequency or ADC/input sample rate and applies to outputs only.
     */
    GPIO_InitStructure.GPIO_Pin = NTC_GPIO_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AIN;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(NTC_GPIO_PORT, &GPIO_InitStructure);
}

/**
 * @brief 清除 DMA1_CH1 标志及 NVIC 挂起位；仅在当前批次已停止或尚未开始时调用。
 * EN: Clear DMA1 channel 1 flags and NVIC pending state only after stopping or before starting a
 *     batch.
 */
static void ADC_ClearPending(void)
{
    DMA_ClearFlag(DMA1_FLAG_GL1);
    NVIC_ClearPendingIRQ(DMA1_Channel1_IRQn);
}

/**
 * @brief 准备 16 个半字的普通 DMA 批次和完成/错误中断，配置后不启动搬运。
 * EN: Prepare a normal 16-halfword DMA batch and complete/error IRQs without starting transfers.
 */
static void ADC_DMA_Config(void)
{
    DMA_InitTypeDef DMA_InitStructure;
    NVIC_InitTypeDef NVIC_InitStructure;

    NTC_ADC_DMA_CLK_FUNC(NTC_ADC_DMA_CLK, ENABLE);

    NVIC_DisableIRQ(DMA1_Channel1_IRQn);
    DMA_DeInit(NTC_ADC_DMA_CHANNEL);

    DMA_StructInit(&DMA_InitStructure);

    /*
     * DMA_InitStructure（DMA_InitTypeDef）配置总览。
     * EN: Configuration summary for DMA_InitStructure (DMA_InitTypeDef).
     * 按下方赋值顺序列出各字段；复用该结构体时的后续取值也集中说明。
     * EN: Fields follow assignment order, including later values when the structure is reused.
     *
     * DMA_PeripheralBaseAddr = (uint32_t)&NTC_ADC_PORT->DR
     *   固定 ADC1->DR 数据寄存器地址，存放12位采样；ADC1 DMA 请求固定映射 CH1。
     *   EN: Fixed ADC1 DR holds 12-bit samples; ADC1 DMA requests map to channel one.
     *
     * DMA_MemoryBaseAddr = (uint32_t)s_adc_samples
     *   目标为静态16点数组，DMA完成前主循环不读取/修改；通过 get_batch 复制，不暴露所有权。
     *   EN: Destination is a static 16-point array untouched by main until completion, exported
     *       only as a get_batch copy.
     *
     * DMA_DIR = DMA_DIR_PeripheralSRC
     *   PeripheralSRC：外设为源，ADC DR→内存；方向相反会把缓冲内容写回外设。
     *   EN: PeripheralSRC selects ADC DR to memory; reversing direction would write buffer
     *       contents to the peripheral.
     *
     * DMA_BufferSize = NTC_ADC_BUFFER_SIZE
     *   16 个传输项，每项半字，共32字节；不是16字节，不是ADC规则通道数，start 每批重装计数。
     *   EN: Sixteen halfword transfer items total 32 bytes, not 16 bytes or 16 ADC ranks; start
     *       reloads the count each batch.
     *
     * DMA_PeripheralInc = DMA_PeripheralInc_Disable
     *   外设地址不递增：所有传输都访问同一个 DR。若递增会读写到其它外设寄存器，不能用于本通路。
     *   EN: Keep the peripheral address fixed at DR; incrementing would access other registers and
     *       is invalid for this path.
     *
     * DMA_MemoryInc = DMA_MemoryInc_Enable
     *   内存地址逐项递增，步长由内存数据宽度决定；关闭递增会反复覆盖/发送同一位置。
     *   EN: Increment memory by its configured item width; disabling would repeatedly
     *       overwrite/send one location.
     *
     * DMA_PeripheralDataSize = DMA_PeripheralDataSize_HalfWord
     *   HalfWord：每项16位，容纳右对齐12位ADC；两端均选半字，改字节会截断高位。
     *   EN: HalfWord transfers 16-bit items holding right-aligned 12-bit ADC data; both sides use
     *       halfwords to avoid truncation.
     *
     * DMA_MemoryDataSize = DMA_MemoryDataSize_HalfWord
     *   HalfWord：每项16位，容纳右对齐12位ADC；两端均选半字，改字节会截断高位。
     *   EN: HalfWord transfers 16-bit items holding right-aligned 12-bit ADC data; both sides use
     *       halfwords to avoid truncation.
     *
     * DMA_Mode = DMA_Mode_Normal
     *   Normal 普通模式，计数归零停止搬运；不用 Circular 自动重装，批次终态由软件收取后再启动。
     *   EN: Normal mode stops transfers at zero count rather than Circular auto-reload; software
     *       consumes the result before restarting.
     *
     * DMA_Priority = DMA_Priority_High
     *   DMA 硬件仲裁 High，可选 Low/Medium/High/VeryHigh；只影响 DMA 请求竞争，不是 NVIC 中断抢占优先级。
     *   EN: High is DMA hardware arbitration priority, among Low/Medium/High/VeryHigh; it does not
     *       set NVIC interrupt priority.
     *
     * DMA_M2M = DMA_M2M_Disable
     *   关闭内存到内存模式，传输由 ADC/SPI 外设请求节拍驱动；不能为加速而打开 M2M。
     *   EN: Disable memory-to-memory mode because ADC/SPI requests pace transfers; enabling M2M is
     *       not a speed optimization here.
     */
    DMA_InitStructure.DMA_PeripheralBaseAddr = (uint32_t)&NTC_ADC_PORT->DR;
    DMA_InitStructure.DMA_MemoryBaseAddr = (uint32_t)s_adc_samples;
    DMA_InitStructure.DMA_DIR = DMA_DIR_PeripheralSRC;
    DMA_InitStructure.DMA_BufferSize = NTC_ADC_BUFFER_SIZE;
    DMA_InitStructure.DMA_PeripheralInc = DMA_PeripheralInc_Disable;
    DMA_InitStructure.DMA_MemoryInc = DMA_MemoryInc_Enable;
    DMA_InitStructure.DMA_PeripheralDataSize = DMA_PeripheralDataSize_HalfWord;
    DMA_InitStructure.DMA_MemoryDataSize = DMA_MemoryDataSize_HalfWord;
    DMA_InitStructure.DMA_Mode = DMA_Mode_Normal;
    DMA_InitStructure.DMA_Priority = DMA_Priority_High;
    DMA_InitStructure.DMA_M2M = DMA_M2M_Disable;
    DMA_Init(NTC_ADC_DMA_CHANNEL, &DMA_InitStructure);

    /*
     * 只开传输完成TC和传输错误TE，不开半传输HT。ISR仅收尾；
     * 关CPU中断不停止DMA搬运，完成标志/挂起会保留，恢复后再进ISR，挂起位不是无限事件队列。
     * EN: Enable TC and TE only, not HT. ISR only finalizes. CPU interrupt masking does not stop
     *     DMA; flags/pending remain for later handling, but pending bits are not unbounded event
     *     queues.
     */
    DMA_ITConfig(NTC_ADC_DMA_CHANNEL, DMA_IT_TC | DMA_IT_TE, ENABLE);

    ADC_ClearPending();

    /*
     * NVIC_InitStructure（NVIC_InitTypeDef）配置总览。
     * EN: Configuration summary for NVIC_InitStructure (NVIC_InitTypeDef).
     * 按下方赋值顺序列出各字段；复用该结构体时的后续取值也集中说明。
     * EN: Fields follow assignment order, including later values when the structure is reused.
     *
     * NVIC_IRQChannel = DMA1_Channel1_IRQn
     *   选择 DMA1_CH1，ADC1 采样完成/错误向量；该字段是 IRQn，不是 GPIO 引脚号或 DMA 仲裁等级。
     *   EN: Select the DMA1_CH1 ADC1 complete/error vector; this is IRQn, not a GPIO pin number or
     *       DMA arbitration level.
     *
     * NVIC_IRQChannelPreemptionPriority = 2U
     *   Group_2 下抢占级为 2（0～3，小值优先），与 ADC/EXTI 同级不互相抢占，USART级1可抢占它们。
     *   EN: Group_2 preemption priority two (0..3, lower is higher) is shared by ADC/EXTI, so they
     *       cannot preempt each other; USART at one can.
     *
     * NVIC_IRQChannelSubPriority = 0U
     *   Group_2 子优先级范围0～3，当前为0：同为抢占级2且同时挂起时，ADC 先于 EXTI 子级1。
     *   EN: Group_2 subpriority range is 0..3; current value is zero: ADC is selected before EXTI
     *       subpriority one when both are pending at preemption level two.
     *
     * NVIC_IRQChannelCmd = ENABLE
     *   使能此 NVIC 向量；还须外设自身中断使能和事件标志成立才能进入 ISR，不等于启用所有 DMA/EXTI 事件。
     *   EN: Enable this NVIC vector; the peripheral must also enable its source and assert a flag
     *       before ISR entry.
     */
    NVIC_InitStructure.NVIC_IRQChannel = DMA1_Channel1_IRQn;
    NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 2U;
    NVIC_InitStructure.NVIC_IRQChannelSubPriority = 0U;
    NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&NVIC_InitStructure);

    /* 此处不使能DMA通道，等待单批请求。 / Leave DMA disabled until a batch request. */
}

/**
 * @brief 配置单通道、软件触发、批内连续转换；批次结束由收尾函数真正关闭 ADC。
 * EN: Configure one software-triggered channel with continuous conversion within a batch;
 *     finalization powers ADC down.
 */
static void ADC_Config(void)
{
    ADC_InitTypeDef ADC_InitStructure;

    NTC_ADC_CLK_FUNC(NTC_ADC_CLK, ENABLE);

    /*
     * ADC_InitStructure（ADC_InitTypeDef）配置总览。
     * EN: Configuration summary for ADC_InitStructure (ADC_InitTypeDef).
     * 按下方赋值顺序列出各字段；复用该结构体时的后续取值也集中说明。
     * EN: Fields follow assignment order, including later values when the structure is reused.
     *
     * ADC_Mode = ADC_Mode_Independent
     *   Independent：独立 ADC1，不与 ADC2 同步；双 ADC 模式会改变数据格式和 DMA 使用方式，不能只改此字段。
     *   EN: Independent ADC1 does not synchronize with ADC2; dual modes change data format/DMA
     *       usage and require coordinated changes.
     *
     * ADC_ScanConvMode = DISABLE
     *   关闭多通道扫描；规则序列只有 NTC 一个通道，开启扫描须同步 rank、通道数和缓冲布局。
     *   EN: Disable multi-channel scan for the single NTC channel; enabling scan requires matching
     *       ranks, count and buffer layout.
     *
     * ADC_ContinuousConvMode = ENABLE
     *   连续转换开启仅用于一批 16 点：首次软件触发后连续采样，完成/错误/超时均关闭 ADON，不是常驻循环采集。
     *   EN: Continuous conversion runs only within a 16-point batch; completion/error/timeout
     *       clears ADON rather than running permanently.
     *
     * ADC_ExternalTrigConv = ADC_ExternalTrigConv_None
     *   None 表示不选外部定时器/EXTI触发，当前由 SoftwareStart 启动；改硬件触发须重审批次开始时间和状态机。
     *   EN: None selects no external timer/EXTI trigger; SoftwareStart begins conversion, so
     *       hardware triggering would require revisiting timing/state logic.
     *
     * ADC_DataAlign = ADC_DataAlign_Right
     *   Right：12 位结果右对齐于 uint16_t 的低 12 位，范围 0～4095；改左对齐会破坏平均和 NTC 换算。
     *   EN: Right alignment stores the 12-bit result as 0..4095 in uint16_t; left alignment would
     *       invalidate averaging/NTC conversion.
     *
     * ADC_NbrOfChannel = 1
     *   规则序列长度为 1（可选 1～16）；不是每批样本数，16 点由 DMA_BufferSize 单独决定。
     *   EN: One regular-sequence rank, selectable 1..16; this is not batch sample count, which
     *       DMA_BufferSize controls separately.
     */
    ADC_InitStructure.ADC_Mode = ADC_Mode_Independent;
    ADC_InitStructure.ADC_ScanConvMode = DISABLE;
    ADC_InitStructure.ADC_ContinuousConvMode = ENABLE;
    ADC_InitStructure.ADC_ExternalTrigConv = ADC_ExternalTrigConv_None;
    ADC_InitStructure.ADC_DataAlign = ADC_DataAlign_Right;
    ADC_InitStructure.ADC_NbrOfChannel = 1;
    ADC_Init(NTC_ADC_PORT, &ADC_InitStructure);

    /* PCLK2/8 gives 9 MHz when the system clock is 72 MHz. / 72 MHz系统下ADC时钟为9 MHz。 */
    /*
     * 当前72MHz配置成功时 PCLK2=72MHz，/8得到9MHz（不是实测）。
     * 55.5采样周期+12.5转换周期=68周期，约7.56µs/点，16点约121µs；
     * 不含2tick上电稳定、主循环与中断延迟。改分频/采样时间须核对ADC规格及分压源阻抗。
     * EN: With successful current 72-MHz setup, PCLK2/8 is 9 MHz, not a measurement. 55.5 sample
     *     plus 12.5 conversion cycles gives about 7.56 us/point or 121 us/16, excluding
     *     warmup/scheduling/IRQ latency. Recheck ADC limits and source impedance when tuning.
     */
    RCC_ADCCLKConfig(RCC_PCLK2_Div8);

    /* Sample NTC channel 4 at rank 1 with 55.5 ADC cycles. / 规则序列1采样通道4，采样时间55.5周期。 */
    ADC_RegularChannelConfig(NTC_ADC_PORT, NTC_ADC_CHANNEL, 1, ADC_SampleTime_55Cycles5);
}

/**
 * @brief 关闭 ADC 转换、DMA 请求及通道，保留 DMA 终态标志供随后复查。
 * EN: Stop ADC conversion, DMA requests and channel while retaining terminal DMA flags for
 *     rechecking.
 */
static void ADC_StopHardware(void)
{
    /*
     * 清ADON才是这里实际停止连续ADC转换的操作。
     * EN: Clearing ADON is the operation that actually stops continuous ADC conversion here.
     */
    ADC_Cmd(NTC_ADC_PORT, DISABLE);

    ADC_DMACmd(NTC_ADC_PORT, DISABLE);
    ADC_SoftwareStartConvCmd(NTC_ADC_PORT, DISABLE);
    DMA_Cmd(NTC_ADC_DMA_CHANNEL, DISABLE);

    ADC_ClearFlag(NTC_ADC_PORT, ADC_FLAG_EOC | ADC_FLAG_STRT);

    __DMB();
}

/**
 * @brief 仅启动阶段阻塞等待稳定；循环上限可在时基停止时兜底，不用于运行期调度。
 * EN: Startup-only blocking stabilization wait with a loop bound if the tick stalls; never use
 *     for runtime scheduling.
 */
static status_t ADC_WaitPower(void)
{
    uint32_t start_ms = bsp_systick_getTick();
    uint32_t guard = BSP_ADC_INIT_GUARD_LOOPS;

    while ((uint32_t)(bsp_systick_getTick() - start_ms) < BSP_ADC_POWER_WAIT_MS)
    {
        if (guard == 0U)
        {
            return STATUS_TIMEOUT;
        }

        --guard;
    }

    return STATUS_OK;
}

/**
 * @brief 等待指定 CR2 校准位清零；毫秒超时及循环上限任一到期均返回 TIMEOUT。
 * EN: Wait for the selected CR2 calibration bit to clear, bounded by both elapsed milliseconds
 *     and loop count.
 */
static status_t ADC_WaitCalibration(uint32_t mask)
{
    uint32_t start_ms = bsp_systick_getTick();
    uint32_t guard = BSP_ADC_INIT_GUARD_LOOPS;

    while ((NTC_ADC_PORT->CR2 & mask) != 0U)
    {
        if ((guard == 0U) ||
            ((uint32_t)(bsp_systick_getTick() - start_ms) >= BSP_ADC_INIT_TIMEOUT_MS))
        {
            return STATUS_TIMEOUT;
        }

        --guard;
    }

    return STATUS_OK;
}

/**
 * @brief 读取硬件终态，不清标志；TE 错误优先于 TC 完成，否则返回 NO_DATA。
 * EN: Read terminal hardware flags without clearing them; TE wins over TC, otherwise return
 *     NO_DATA.
 */
static status_t ADC_ReadDMAResult(void)
{
    if (DMA_GetFlagStatus(DMA1_FLAG_TE1) != RESET)
    {
        return STATUS_ERROR;
    }

    if (DMA_GetFlagStatus(DMA1_FLAG_TC1) != RESET)
    {
        return STATUS_OK;
    }

    return STATUS_NO_DATA;
}

/**
 * @brief 在 ISR 或主循环短临界区内停止硬件并发布唯一结果；真实完成优先于软件超时。
 * EN: Stop hardware and publish one result from ISR or a short main-loop critical section;
 *     actual completion wins over software timeout.
 */
static void ADC_Finish(status_t fallback_status)
{
    status_t dma_status;

    ADC_StopHardware();

    dma_status = ADC_ReadDMAResult();

    if (dma_status != STATUS_NO_DATA)
    {
        fallback_status = dma_status;
    }

    ADC_ClearPending();

    s_complete_tick_ms = bsp_systick_getTick();
    s_result_status = fallback_status;

    /*
     * 先完成数据/状态写入，最后发布READY。
     * EN: Finish data/status writes before publishing READY.
     */
    __DMB();
    s_state = BSP_ADC_STATE_READY;
}

/**
 * @brief 仅对采集中批次收取 DMA 完成/错误；ISR 与主循环均可调用，但主循环须持有短临界区。
 * EN: Collect completion/error only while sampling; main-loop callers must hold a short critical
 *     section, as the ISR shares this path.
 */
static void ADC_CheckCompletion(void)
{
    status_t status;

    if (s_state != BSP_ADC_STATE_SAMPLING)
    {
        return;
    }

    status = ADC_ReadDMAResult();

    if (status != STATUS_NO_DATA)
    {
        ADC_Finish(status);
    }
}

/**
 * @brief 一次性配置并校准 ADC；返回实际状态，成功后保持空闲，重复成功初始化返回 BUSY。
 * EN: Configure and calibrate once, return actual status and leave ADC idle; a repeat after
 *     successful initialization returns BUSY.
 */
status_t bsp_ADC_Init(void)
{
    status_t status;

    if (s_state != BSP_ADC_STATE_UNINITIALIZED)
    {
        return STATUS_BUSY;
    }

    ADC_GPIO_Config();
    ADC_DMA_Config();
    ADC_Config();

    ADC_Cmd(NTC_ADC_PORT, ENABLE);

    status = ADC_WaitPower();

    if (status == STATUS_OK)
    {
        ADC_ResetCalibration(NTC_ADC_PORT);
        status = ADC_WaitCalibration(ADC_CR2_RSTCAL);
    }

    if (status == STATUS_OK)
    {
        ADC_StartCalibration(NTC_ADC_PORT);
        status = ADC_WaitCalibration(ADC_CR2_CAL);
    }

    /*
     * 无论初始化成功与否，都退出到停止转换的状态。
     * EN: Leave conversion stopped after either successful or failed initialization.
     */
    ADC_StopHardware();
    ADC_ClearPending();

    if (status == STATUS_OK)
    {
        s_result_status = STATUS_NO_DATA;
        s_state = BSP_ADC_STATE_IDLE;
        DEBUG_LOG_I(BSP_ADC,
            "init status=STATUS_OK batch_samples=%u",
            (unsigned int)NTC_ADC_BUFFER_SIZE);
    }

    return status;
}

/**
 * @brief 仅空闲时受理单批请求，立即进入 WARMUP；未取走的结果也占用采集器。
 * EN: Accept a batch only while idle and immediately enter WARMUP; an unconsumed result also
 *     owns the sampler.
 */
status_t bsp_adc_start(void)
{
    uint32_t irq_state;
    status_t status;

    /*
     * 保存原 PRIMASK 后进入短临界区，退出恢复原值，不无条件开中断。
     * 这里只保护状态/寄存器/结果复制，不等待采样完成，也不格式化日志。
     * EN: Save PRIMASK for a short critical section and restore its original value, never
     *     unconditionally enabling IRQs. Protect state/register/copy operations only, without
     *     waiting for samples or formatting logs.
     */
    irq_state = __get_PRIMASK();
    __disable_irq();

    if (s_state == BSP_ADC_STATE_UNINITIALIZED)
    {
        status = STATUS_NO_DATA;
    }
    else if (s_state != BSP_ADC_STATE_IDLE)
    {
        status = STATUS_BUSY;
    }
    else
    {
        ADC_ClearPending();

        ADC_Cmd(NTC_ADC_PORT, ENABLE);

        /*
         * 使能之后再记录实际时间。
         * 不沿用APP在本轮较早取得的时间快照。
         * EN: Timestamp after enabling hardware, not from an earlier APP loop snapshot.
         */
        s_power_tick_ms = bsp_systick_getTick();
        s_state = BSP_ADC_STATE_WARMUP;

        status = STATUS_OK;
    }

    __set_PRIMASK(irq_state);

    return status;
}

/**
 * @brief 每轮推进稳定等待、启动转换和超时；不等待整批完成，真实完成先于超时判定。
 * EN: Advance warmup, trigger and timeout each loop without waiting for a batch; collect actual
 *     completion before considering timeout.
 */
void bsp_adc_step(void)
{
    uint32_t irq_state;
    uint32_t now_ms;

    /*
     * 保存原 PRIMASK 后进入短临界区，退出恢复原值，不无条件开中断。
     * 这里只保护状态/寄存器/结果复制，不等待采样完成，也不格式化日志。
     * EN: Save PRIMASK for a short critical section and restore its original value, never
     *     unconditionally enabling IRQs. Protect state/register/copy operations only, without
     *     waiting for samples or formatting logs.
     */
    irq_state = __get_PRIMASK();
    __disable_irq();

    /*
     * 先收完成，再检查超时。
     * EN: Collect completion before considering timeout.
     */
    ADC_CheckCompletion();

    now_ms = bsp_systick_getTick();

    if (s_state == BSP_ADC_STATE_WARMUP)
    {
        if ((uint32_t)(now_ms - s_power_tick_ms) >= BSP_ADC_POWER_WAIT_MS)
        {
            /*
             * 稳定窗口到期后才重装16项、开DMA和ADC请求，最后软件触发。
             * 先发布SAMPLING并执行内存屏障，保证很快完成的DMA中断能看到完整批次状态。
             * EN: After stabilization reload 16 items, enable DMA and ADC requests, then
             *     trigger. Publish SAMPLING and issue a memory barrier before trigger so an
             *     immediate IRQ sees complete state.
             */
            DMA_SetCurrDataCounter(NTC_ADC_DMA_CHANNEL, NTC_ADC_BUFFER_SIZE);

            DMA_Cmd(NTC_ADC_DMA_CHANNEL, ENABLE);
            ADC_DMACmd(NTC_ADC_PORT, ENABLE);

            s_trigger_tick_ms = bsp_systick_getTick();
            s_state = BSP_ADC_STATE_SAMPLING;

            __DMB();
            ADC_SoftwareStartConvCmd(NTC_ADC_PORT, ENABLE);
        }
    }
    else if (s_state == BSP_ADC_STATE_SAMPLING)
    {
        if ((uint32_t)(now_ms - s_trigger_tick_ms) >= BSP_ADC_BATCH_TIMEOUT_MS)
        {
            ADC_Finish(STATUS_TIMEOUT);
        }
    }

    __set_PRIMASK(irq_state);
}

/**
 * @brief 成功时复制样本及时间戳并消费结果；终态失败也消费，但不改调用者输出。
 * EN: Copy samples/timestamps and consume on success; terminal failures are consumed without
 *     changing caller output.
 */
status_t bsp_adc_get_batch(bsp_adc_batch_t *batch)
{
    uint32_t irq_state;
    uint16_t i;
    status_t status;

    if (batch == NULL)
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 保存原 PRIMASK 后进入短临界区，退出恢复原值，不无条件开中断。
     * 这里只保护状态/寄存器/结果复制，不等待采样完成，也不格式化日志。
     * EN: Save PRIMASK for a short critical section and restore its original value, never
     *     unconditionally enabling IRQs. Protect state/register/copy operations only, without
     *     waiting for samples or formatting logs.
     */
    irq_state = __get_PRIMASK();
    __disable_irq();

    /*
     * 也可以受理已经挂起、尚未进入ISR的完成标志。
     * EN: Also accept hardware completion already pending before its ISR ran.
     */
    ADC_CheckCompletion();

    /*
     * READY 期间硬件已停，缓冲保持不变；输出只在 OK 时复制。
     * 同一临界区内复制数据、时间戳并消费终态，避免新批次覆盖尚未取走的结果。
     * EN: In READY hardware is stopped and the buffer is stable. Copy only on OK, then consume
     *     data/timestamps/state in one critical section to prevent an early new batch from
     *     overwriting results.
     */
    if (s_state == BSP_ADC_STATE_READY)
    {
        status = s_result_status;

        if (status == STATUS_OK)
        {
            __DMB();

            for (i = 0U; i < NTC_ADC_BUFFER_SIZE; ++i)
            {
                batch->samples[i] = s_adc_samples[i];
            }

            batch->trigger_tick_ms = s_trigger_tick_ms;
            batch->complete_tick_ms = s_complete_tick_ms;
        }

        /*
         * 成功和终态错误都只消费一次。
         * 失败时输出保持原样，不复制无效样本。
         * EN: Consume both success and terminal failure once. Failure leaves caller output
         *     unchanged instead of copying invalid samples.
         */
        s_result_status = STATUS_NO_DATA;
        s_state = BSP_ADC_STATE_IDLE;
    }
    else if ((s_state == BSP_ADC_STATE_WARMUP) || (s_state == BSP_ADC_STATE_SAMPLING))
    {
        status = STATUS_BUSY;
    }
    else
    {
        status = STATUS_NO_DATA;
    }

    __set_PRIMASK(irq_state);

#if DEBUG_LOG_IO_TRACE_ENABLE
    /*
     * 已恢复原中断状态，不能在上方临界区中格式化。
     * EN: Format/log only after restoring the original interrupt mask.
     */
    if (status == STATUS_OK)
    {
        DEBUG_LOG_D(BSP_ADC,
            "batch samples=%u elapsed_ms=%lu complete_ms=%lu",
            (unsigned int)NTC_ADC_BUFFER_SIZE,
            (unsigned long)(uint32_t)(batch->complete_tick_ms - batch->trigger_tick_ms),
            (unsigned long)batch->complete_tick_ms);
    }
    else if ((status != STATUS_BUSY) && (status != STATUS_NO_DATA))
    {
        DEBUG_LOG_D(BSP_ADC, "batch status=%s", status_to_string(status));
    }
#endif

    return status;
}

/**
 * @brief 取消未完成批次；若停止时发现已完成或错误，保留结果并返回 BUSY，要求先取结果。
 * EN: Cancel unfinished sampling; if stopping reveals completion/error, preserve the result and
 *     return BUSY until consumed.
 */
status_t bsp_adc_cancel(void)
{
    uint32_t irq_state;
    status_t status = STATUS_OK;

    /*
     * 保存原 PRIMASK 后进入短临界区，退出恢复原值，不无条件开中断。
     * 这里只保护状态/寄存器/结果复制，不等待采样完成，也不格式化日志。
     * EN: Save PRIMASK for a short critical section and restore its original value, never
     *     unconditionally enabling IRQs. Protect state/register/copy operations only, without
     *     waiting for samples or formatting logs.
     */
    irq_state = __get_PRIMASK();
    __disable_irq();

    if (s_state == BSP_ADC_STATE_UNINITIALIZED)
    {
        status = STATUS_NO_DATA;
    }
    else if (s_state == BSP_ADC_STATE_READY)
    {
        /*
         * 不静默丢弃尚未取走的结果。
         * EN: Never silently discard an unconsumed result.
         */
        status = STATUS_BUSY;
    }
    else
    {
        ADC_StopHardware();

        if ((s_state == BSP_ADC_STATE_SAMPLING) && (ADC_ReadDMAResult() != STATUS_NO_DATA))
        {
            /*
             * 取消与完成恰好相遇：保留完成/错误结果，
             * 调用方先get_batch后再决定下一步。
             * EN: If cancellation races with completion/error, retain the terminal result and
             *     return BUSY so the caller consumes it first.
             */
            ADC_Finish(STATUS_ERROR);
            status = STATUS_BUSY;
        }
        else
        {
            ADC_ClearPending();
            s_result_status = STATUS_NO_DATA;
            s_state = BSP_ADC_STATE_IDLE;
        }
    }

    __set_PRIMASK(irq_state);

    return status;
}

/**
 * @brief DMA1_CH1 中断薄入口：仅短收尾或清遗留标志，不计算温度、不打印。
 * EN: Thin DMA1_CH1 IRQ hook: finalize briefly or clear stale flags, without temperature
 *     calculations or logging.
 */
void bsp_adc_on_dma_irq(void)
{
    if (s_state == BSP_ADC_STATE_SAMPLING)
    {
        ADC_CheckCompletion();
    }
    else
    {
        /*
         * 清理不属于当前采集的遗留通知。
         * EN: Clear stale notifications that do not belong to the current sampling state.
         */
        ADC_ClearPending();
    }
}
