/**
 * @file bsp_usart.c
 * @brief USART1同步诊断输出与单字节接收通知。
 * EN: USART1 synchronous diagnostics and latest-byte receive notification.
 */

#include "bsp_usart.h"

/*
 * 接收标志
 * EN: Single-byte receive notification flag, not a receive FIFO.
 */
volatile uint8_t g_usart_rx_falg = 0;

/**
 * @brief 设全局 Group_2 并使能 USART1 向量；更改分组会影响其它外设优先级解释。
 * EN: Set global Group_2 and enable USART1; changing the grouping changes how other peripheral
 *     priorities are interpreted.
 */
static void NVIC_Configuration(void)
{
    NVIC_InitTypeDef NVIC_InitStructure;

    /*
     * 嵌套向量中断控制器组选择
     * EN: Select the global NVIC priority split shared by all peripheral IRQs.
     */
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_2);

    /*
     * NVIC_InitStructure（NVIC_InitTypeDef）配置总览。
     * EN: Configuration summary for NVIC_InitStructure (NVIC_InitTypeDef).
     * 按下方赋值顺序列出各字段；复用该结构体时的后续取值也集中说明。
     * EN: Fields follow assignment order, including later values when the structure is reused.
     *
     * NVIC_IRQChannel = DEBUG_USART_IRQ
     *   选择 USART1，接收 RXNE向量；该字段是 IRQn，不是 GPIO 引脚号或 DMA 仲裁等级。
     *   EN: Select the USART1 receive RXNE vector; this is IRQn, not a GPIO pin number or DMA
     *       arbitration level.
     *
     * NVIC_IRQChannelPreemptionPriority = 1
     *   Group_2 下抢占级为 1（范围 0～3，数字小优先）；可抢占 ADC/EXTI 的级2，ISR 应保持短。
     *   EN: Group_2 preemption priority one (0..3, lower is higher) can preempt ADC/EXTI at two;
     *       keep the ISR short.
     *
     * NVIC_IRQChannelSubPriority = 2
     *   Group_2 子优先级范围0～3，当前为2：只在相同抢占级内排序，不抵消 USART 抢占级1的较高优先权。
     *   EN: Group_2 subpriority range is 0..3; current value is two: orders only equal preemption
     *       levels and does not negate USART preemption level one.
     *
     * NVIC_IRQChannelCmd = ENABLE
     *   使能此 NVIC 向量；还须外设自身中断使能和事件标志成立才能进入 ISR，不等于启用所有 DMA/EXTI 事件。
     *   EN: Enable this NVIC vector; the peripheral must also enable its source and assert a flag
     *       before ISR entry.
     *
     * 初始化及联动说明 / Initialization and coupled settings:
     * 初始化配置NVIC
     * EN: Apply the NVIC configuration.
     */
    NVIC_InitStructure.NVIC_IRQChannel = DEBUG_USART_IRQ;
    NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 1;
    NVIC_InitStructure.NVIC_IRQChannelSubPriority = 2;
    NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&NVIC_InitStructure);
}

/**
 * @brief 配置 USART1 为 115200 8N1 并开启 RXNE；发送仍同步，接收只保留最近一字节通知。
 * EN: Configure USART1 for 115200 8N1 and RXNE IRQ; transmission remains synchronous and
 *     reception retains only the latest-byte notification.
 */
void DEBUG_USART_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;
    USART_InitTypeDef USART_InitStructure;

    /*
     * 打开串口GPIO的时钟
     * EN: Enable the GPIO port clock before register access.
     */
    DEBUG_USART_GPIO_APBxClkCmd(DEBUG_USART_GPIO_CLK, ENABLE);

    /*
     * 打开串口外设的时钟
     * EN: Enable the USART peripheral clock.
     */
    DEBUG_USART_APBxClkCmd(DEBUG_USART_CLK, ENABLE);

    /*
     * GPIO_InitStructure（GPIO_InitTypeDef）配置总览。
     * EN: Configuration summary for GPIO_InitStructure (GPIO_InitTypeDef).
     * 按下方赋值顺序列出各字段；复用该结构体时的后续取值也集中说明。
     * EN: Fields follow assignment order, including later values when the structure is reused.
     *
     * GPIO_Pin = DEBUG_USART_TX_GPIO_PIN
     *   选择 PA9，USART1_TX；多引脚可按位或，修改时同步端口/时钟及外设映射。
     *   EN: Select PA9 USART1_TX; pins may be ORed together, but port/clock/peripheral routing must
     *       change together.
     *
     * GPIO_Mode = GPIO_Mode_AF_PP
     *   AF_PP：复用推挽，由外设驱动高低电平；不要用普通 Out_PP 代替，否则定时器/SPI/USART 不再接管输出。
     *   EN: AF_PP gives the peripheral push-pull control; ordinary Out_PP would disconnect
     *       timer/SPI/USART output from the pin.
     *
     * GPIO_Speed = GPIO_Speed_50MHz
     *   GPIO 速度等级为 50MHz，可选 2/10/50MHz；这是输出驱动速度，不是 SPI/PWM 频率，也不决定 ADC/输入采样率。
     *   EN: GPIO output speed grade is 50 MHz, selectable as 2/10/50 MHz; it is not signal frequency
     *       or ADC/input sample rate and applies to outputs only.
     *
     * GPIO_Pin = DEBUG_USART_RX_GPIO_PIN
     *   选择 PA10，USART1_RX；沿用速度字段，但输入模式不使用该速度；多引脚可按位或，修改时同步端口/时钟及外设映射。
     *   EN: Select PA10 USART1_RX, retaining the speed field unused by input mode; pins may be ORed
     *       together, but port/clock/peripheral routing must change together.
     *
     * GPIO_Mode = GPIO_Mode_IN_FLOATING
     *   IN_FLOATING：USART RX 浮空输入，不开内部上下拉；接收由外设采样，不需要 AF_PP 输出模式。
     *   EN: IN_FLOATING is USART RX without internal pulls; the peripheral samples it as an input,
     *       not an AF_PP output.
     */
    GPIO_InitStructure.GPIO_Pin = DEBUG_USART_TX_GPIO_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(DEBUG_USART_TX_GPIO_PORT, &GPIO_InitStructure);

    GPIO_InitStructure.GPIO_Pin = DEBUG_USART_RX_GPIO_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(DEBUG_USART_RX_GPIO_PORT, &GPIO_InitStructure);

    /*
     * USART_InitStructure（USART_InitTypeDef）配置总览。
     * EN: Configuration summary for USART_InitStructure (USART_InitTypeDef).
     * 按下方赋值顺序列出各字段；复用该结构体时的后续取值也集中说明。
     * EN: Fields follow assignment order, including later values when the structure is reused.
     *
     * USART_BaudRate = DEBUG_USART_BAUDRATE
     *   115200 bit/s，由 USART1 的 PCLK2 计算 BRR，终端须一致；8N1 每字节占 10 位，约 86.8µs，打印会占主循环时间。
     *   EN: 115200 bits/s uses USART1 PCLK2 for BRR and must match the host; 8N1 uses ten bits/byte,
     *       about 86.8 us, so printing occupies main-loop time.
     *
     * USART_WordLength = USART_WordLength_8b
     *   8b：数据字长 8 位；配合无校验形成 8 数据位，若开启奇偶校验需重新核对有效数据位数。
     *   EN: 8b gives eight data bits with parity disabled; enabling parity requires revisiting
     *       effective payload width.
     *
     * USART_StopBits = USART_StopBits_1
     *   1 个停止位；可选其它停止位配置，但终端必须完全匹配帧格式，否则易出现帧错误。
     *   EN: One stop bit; other choices require matching the host frame format to avoid framing
     *       errors.
     *
     * USART_Parity = USART_Parity_No
     *   No：不加奇偶校验；可选 Even/Odd，但须同步终端并核对字长。
     *   EN: No parity; Even/Odd alternatives must match the host and selected word length.
     *
     * USART_HardwareFlowControl = USART_HardwareFlowControl_None
     *   None：不用 RTS/CTS，不占对应引脚；发送不会因对端忙自动暂停，日志量需由软件控制。
     *   EN: No RTS/CTS hardware flow control or associated pins; transmission does not automatically
     *       pause for a busy receiver.
     *
     * USART_Mode = USART_Mode_Rx | USART_Mode_Tx
     *   Rx与Tx均开启；RXNE只开接收中断，发送仍由同步轮询完成，没有 USART TX DMA。
     *   EN: Enable both Rx and Tx; RXNE handles receive interrupts while transmission remains
     *       synchronous polling without USART TX DMA.
     *
     * 初始化及联动说明 / Initialization and coupled settings:
     * 完成串口的初始化配置
     * EN: Apply USART parameters through the standard peripheral library.
     */
    USART_InitStructure.USART_BaudRate = DEBUG_USART_BAUDRATE;
    USART_InitStructure.USART_WordLength = USART_WordLength_8b;
    USART_InitStructure.USART_StopBits = USART_StopBits_1;
    USART_InitStructure.USART_Parity = USART_Parity_No;
    USART_InitStructure.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    USART_InitStructure.USART_Mode = USART_Mode_Rx | USART_Mode_Tx;
    USART_Init(DEBUG_USARTx, &USART_InitStructure);

    /*
     * 串口中断优先级配置
     * EN: Configure interrupt priority.
     */
    NVIC_Configuration();

    /*
     * 使能串口接收中断
     * EN: Enable receive-register-not-empty interrupt requests.
     */
    /*
     * 仅使能 RXNE 接收中断；IRQ 读DR并发布最近字节标志，不是FIFO协议接收。
     * TX 仍轮询发送，115200下大量日志会延长一次主循环，不要在ISR中做格式化输出。
     * EN: Only RXNE reception is interrupt-driven; ISR reads DR and publishes the latest-byte flag,
     *     not a protocol FIFO. TX remains polling, so heavy 115200-baud logs extend main-loop time;
     *     do not format logs in ISR.
     */
    USART_ITConfig(DEBUG_USARTx, USART_IT_RXNE, ENABLE);

    /*
     * 使能串口
     * EN: Enable the USART peripheral.
     */
    USART_Cmd(DEBUG_USARTx, ENABLE);
}

/**
 * @brief 写入一个字节后等 TXE；要求 USART 已就绪，返回不等于最后停止位已发完，无超时。
 * EN: Write one byte then wait for TXE on a ready USART; return does not guarantee the final
 *     stop bit is sent, and there is no timeout.
 */
void Usart_SendByte(USART_TypeDef *pUSARTx, uint8_t ch)
{
    /*
     * 发送一个字节数据到USART
     * EN: Write one byte to the USART data register.
     */
    USART_SendData(pUSARTx, ch);

    /*
     * 等待发送数据寄存器为空
     * EN: Wait until the data register can accept the next byte.
     */
    while (USART_GetFlagStatus(pUSARTx, USART_FLAG_TXE) == RESET)
        ;
}

/**
 * @brief 同步发送数组并等 TC；现有 uint8_t 循环索引要求 num≤255，≥256 会回绕，调用者保证指针有效。
 * EN: Send an array synchronously through TC; the existing uint8_t index requires num<=255 or it
 *     wraps, and the caller guarantees a valid pointer.
 */
void Usart_SendArray(USART_TypeDef *pUSARTx, uint8_t *array, uint16_t num)
{
    uint8_t i;

    for (i = 0; i < num; i++)
    {
        /*
         * 发送一个字节数据到USART
         * EN: Send the next byte using the common byte helper.
         */
        Usart_SendByte(pUSARTx, array[i]);
    }
    /*
     * 等待发送完成
     * EN: Wait for final wire completion (TC).
     */
    while (USART_GetFlagStatus(pUSARTx, USART_FLAG_TC) == RESET)
        ;
}

/**
 * @brief 同步发送非空、非空串的 NUL 结尾字符串并等 TC；现有 do-while 不接受空串，无超时。
 * EN: Send a valid nonempty NUL-terminated string synchronously through TC; the existing
 *     do-while does not accept an empty string and has no timeout.
 */
void Usart_SendString(USART_TypeDef *pUSARTx, char *str)
{
    unsigned int k = 0;
    do
    {
        Usart_SendByte(pUSARTx, *(str + k));
        k++;
    } while (*(str + k) != '\0');

    /*
     * 等待发送完成
     * EN: Wait for final wire completion (TC).
     */
    while (USART_GetFlagStatus(pUSARTx, USART_FLAG_TC) == RESET)
    {
    }
}

/**
 * @brief 按高字节→低字节同步发送 16 位数，各字节等 TXE；不额外等最后 TC。
 * EN: Send a 16-bit value high byte then low byte, waiting for TXE after each but not final TC.
 */
void Usart_SendHalfWord(USART_TypeDef *pUSARTx, uint16_t ch)
{
    uint8_t temp_h, temp_l;

    /*
     * 取出高八位
     * EN: Extract the high byte.
     */
    temp_h = (ch & 0XFF00) >> 8;
    /*
     * 取出低八位
     * EN: Extract the low byte.
     */
    temp_l = ch & 0XFF;

    /*
     * 发送高八位
     * EN: Send the high byte and wait for TXE.
     */
    USART_SendData(pUSARTx, temp_h);
    while (USART_GetFlagStatus(pUSARTx, USART_FLAG_TXE) == RESET)
        ;

    /*
     * 发送低八位
     * EN: Send the low byte and wait for TXE, not final TC.
     */
    USART_SendData(pUSARTx, temp_l);
    while (USART_GetFlagStatus(pUSARTx, USART_FLAG_TXE) == RESET)
        ;
}

/**
 * @brief printf 单字符重定向；等 TXE 而非 TC，无超时，仅主循环日志路径使用。
 * EN: Retarget printf output one character at a time; wait for TXE rather than TC without
 *     timeout, for main-loop logging.
 */
int fputc(int ch, FILE *f)
{
    /*
     * 发送一个字节数据到串口
     * EN: Write a byte to the USART data register.
     */
    USART_SendData(DEBUG_USARTx, (uint8_t)ch);

    /*
     * 等待发送完毕
     * EN: Wait for TXE (data register empty), not final wire completion.
     */
    while (USART_GetFlagStatus(DEBUG_USARTx, USART_FLAG_TXE) == RESET)
        ;

    return (ch);
}

/**
 * @brief 阻塞等 RXNE 后读 DR；用于 C 库输入，现有 IRQ 调用时 RXNE 已置位，不新增等待业务。
 * EN: Block for RXNE then read DR for C input; the existing IRQ caller enters with RXNE already
 *     set, without extra business work.
 */
int fgetc(FILE *f)
{
    /*
     * 等待串口输入数据
     * EN: Wait for a received byte in DR (RXNE).
     */
    while (USART_GetFlagStatus(DEBUG_USARTx, USART_FLAG_RXNE) == RESET)
        ;

    return (int)USART_ReceiveData(DEBUG_USARTx);
}
