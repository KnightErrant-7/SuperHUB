/**
 * @file bsp_spi.c
 * @brief SPI2同步兼容发送与非阻塞DMA发送/排空。
 * EN: SPI2 synchronous compatibility sends and nonblocking DMA/drain.
 */

#include "bsp_spi.h"
#include "Delay.h"

#define SPI_DMA_MAX_LENGTH        65535U

/*
 * 软件保护时间，单位 ms；后续可根据实测调整。
 * EN: Software protection timeouts in milliseconds, adjustable after measurement; these are not
 *     display datasheet delays.
 */
#define SPI_DMA_TX_TIMEOUT_MS     100U
#define SPI_DMA_DRAIN_TIMEOUT_MS  10U

#define SPI_BYTE_WAIT_TIMEOUT_MS  2U
#define SPI_BYTE_WAIT_GUARD_LOOPS 10000U

/*
 * 发送状态分成DMA搬运、SPI排空、结果待取；三阶段均占用源缓冲。
 * 无动态分配、无整屏缓存，本层不拥有或复制调用方像素。
 * EN: DMA sending, SPI draining and pending result all retain the source buffer. This layer
 *     neither allocates a framebuffer nor owns/copies caller pixels.
 */
typedef enum
{
    SPI_DMA_UNINITIALIZED = 0,
    SPI_DMA_IDLE,
    SPI_DMA_SENDING,
    SPI_DMA_DRAINING,
    SPI_DMA_READY
} bsp_spi_dma_state_t;

/*
 * 仅主循环访问；本版不启用 DMA 中断。
 * EN: Main-loop state only; this implementation does not enable DMA IRQ.
 */
static bsp_spi_dma_state_t s_spi_dma_state = SPI_DMA_UNINITIALIZED;
static status_t s_spi_dma_result = STATUS_NO_DATA;
static uint32_t s_spi_dma_start_ms = 0U;
static uint32_t s_spi_dma_drain_ms = 0U;

/**
 * @brief 准备 SPI2_TX 固定映射 DMA1_CH5；地址/数量是禁用状态占位，start 会覆盖。
 * EN: Prepare fixed-mapped DMA1_CH5 for SPI2_TX; address/count placeholders are overwritten by
 *     start before enabling.
 */
static void SPI_DMA_Config(void)
{
    DMA_InitTypeDef DMA_InitStructure;

    SPI2_DMA_CLK_APBxCLK_FUN(SPI2_DMA_CLK, ENABLE);

    DMA_DeInit(SPI2_DMA_CHANNEL);
    /*
     * DMA_InitStructure（DMA_InitTypeDef）配置总览。
     * EN: Configuration summary for DMA_InitStructure (DMA_InitTypeDef).
     * 按下方赋值顺序列出各字段；复用该结构体时的后续取值也集中说明。
     * EN: Fields follow assignment order, including later values when the structure is reused.
     *
     * DMA_PeripheralBaseAddr = (uint32_t)&SPI2->DR
     *   固定 SPI2->DR 数据寄存器地址；SPI2_TX 请求固定映射 DMA1_CH5，不是任意通道可互换。
     *   EN: Fixed SPI2 DR address; SPI2_TX maps to DMA1_CH5 and channels are not interchangeable.
     *
     * DMA_MemoryBaseAddr = (uint32_t)0
     *   0 为通道禁用时的占位；start 写入真实 CMAR 后才启用，不能以此地址执行 DMA。
     *   EN: Zero is a disabled-channel placeholder; start writes actual CMAR before enabling, so
     *       DMA must not run at this address.
     *
     * DMA_DIR = DMA_DIR_PeripheralDST
     *   PeripheralDST：外设为目标，内存→SPI DR；方向及内存/外设数据宽度须一致。
     *   EN: PeripheralDST selects memory to SPI DR; direction and both item widths must match the
     *       byte stream.
     *
     * DMA_BufferSize = 0
     *   0 为禁用状态占位；start 以实际字节数1～65535重装 CNDTR，本通路一项一字节。
     *   EN: Zero is an idle placeholder; start reloads CNDTR with 1..65535 bytes, one byte per
     *       transfer item.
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
     * DMA_PeripheralDataSize = DMA_PeripheralDataSize_Byte
     *   Byte：每项8位，与SPI 8b和uint8_t像素流一致；改HalfWord会改变计数含义和字节顺序。
     *   EN: Byte uses 8-bit items matching SPI 8b and uint8_t pixels; HalfWord would change count
     *       semantics and byte order.
     *
     * DMA_MemoryDataSize = DMA_MemoryDataSize_Byte
     *   Byte：每项8位，与SPI 8b和uint8_t像素流一致；改HalfWord会改变计数含义和字节顺序。
     *   EN: Byte uses 8-bit items matching SPI 8b and uint8_t pixels; HalfWord would change count
     *       semantics and byte order.
     *
     * DMA_Mode = DMA_Mode_Normal
     *   Normal 一次性搬运，不使用 Circular 重发；通道完成后仍须等待SPI末字节排空。
     *   EN: Normal sends once rather than Circular retransmission; DMA completion still requires
     *       draining the last SPI byte.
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
    DMA_InitStructure.DMA_PeripheralBaseAddr = (uint32_t)&SPI2->DR;
    DMA_InitStructure.DMA_MemoryBaseAddr = (uint32_t)0;
    DMA_InitStructure.DMA_DIR = DMA_DIR_PeripheralDST;
    DMA_InitStructure.DMA_BufferSize = 0;
    DMA_InitStructure.DMA_PeripheralInc = DMA_PeripheralInc_Disable;
    DMA_InitStructure.DMA_MemoryInc = DMA_MemoryInc_Enable;
    DMA_InitStructure.DMA_PeripheralDataSize = DMA_PeripheralDataSize_Byte;
    DMA_InitStructure.DMA_MemoryDataSize = DMA_MemoryDataSize_Byte;
    DMA_InitStructure.DMA_Mode = DMA_Mode_Normal;
    DMA_InitStructure.DMA_Priority = DMA_Priority_High;
    DMA_InitStructure.DMA_M2M = DMA_M2M_Disable;
    DMA_Init(SPI2_DMA_CHANNEL, &DMA_InitStructure);

    /*
     * 配置完成仍保持通道和SPI DMA请求关闭；本实现不启用 DMA1_CH5 中断，
     * 由主循环 step 轮询TC/TE，再分别处理发送结束和SPI线上排空。
     * EN: Leave the channel and SPI DMA requests disabled after setup. No DMA1_CH5 IRQ is
     *     enabled; main-loop step polls TC/TE, then handles transfer completion and wire drain
     *     separately.
     */
    DMA_Cmd(SPI2_DMA_CHANNEL, DISABLE);

    SPI_I2S_DMACmd(SPI2, SPI_I2S_DMAReq_Tx, DISABLE);
    DMA_ClearFlag(DMA1_FLAG_GL5);
}

/**
 * @brief 配置 PB12/PB14 普通片选/D/C，PB13/PB15 复用 SCK/MOSI；PB14 不作 MISO。
 * EN: Configure PB12/PB14 as GPIO CS/D-C and PB13/PB15 as alternate SCK/MOSI; PB14 is not MISO
 *     here.
 */
static void SPI_GPIO_Config(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;

    SPI2_GPIO_CLK_APBxCLK_FUN(SPI2_GPIO_CLK, ENABLE);

    /*
     * GPIO_InitStructure（GPIO_InitTypeDef）配置总览。
     * EN: Configuration summary for GPIO_InitStructure (GPIO_InitTypeDef).
     * 按下方赋值顺序列出各字段；复用该结构体时的后续取值也集中说明。
     * EN: Fields follow assignment order, including later values when the structure is reused.
     *
     * GPIO_Pin = SPI2_DC_PIN | SPI2_CS_PIN
     *   选择 PB14 D/C 与 PB12 CS，普通 GPIO 控制；多引脚可按位或，修改时同步端口/时钟及外设映射。
     *   EN: Select PB14 D/C and PB12 CS under GPIO control; pins may be ORed together, but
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
     * GPIO_Pin = SPI2_SCK_PIN | SPI2_MOSI_PIN
     *   选择 PB13 SCK 与 PB15 MOSI，仅更换 Pin 后改复用模式；速度沿用；多引脚可按位或，修改时同步端口/时钟及外设映射。
     *   EN: Select PB13 SCK and PB15 MOSI, then selecting alternate mode with the preceding speed;
     *       pins may be ORed together, but port/clock/peripheral routing must change together.
     *
     * GPIO_Mode = GPIO_Mode_AF_PP
     *   AF_PP：复用推挽，由外设驱动高低电平；不要用普通 Out_PP 代替，否则定时器/SPI/USART 不再接管输出。
     *   EN: AF_PP gives the peripheral push-pull control; ordinary Out_PP would disconnect
     *       timer/SPI/USART output from the pin.
     */
    GPIO_InitStructure.GPIO_Pin = SPI2_DC_PIN | SPI2_CS_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(SPI2_GPIO_PORT, &GPIO_InitStructure);

    GPIO_InitStructure.GPIO_Pin = SPI2_SCK_PIN | SPI2_MOSI_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(SPI2_GPIO_PORT, &GPIO_InitStructure);
}

/**
 * @brief 配置 8 位模式 0 单向发送主机；SPI2 时钟来自 PCLK1，不使用定时器的倍频规则。
 * EN: Configure an 8-bit mode-0 transmit-only master; SPI2 uses PCLK1 directly, without the
 *     timer clock-doubling rule.
 */
static void SPI_Config(void)
{
    SPI_InitTypeDef SPI_InitStructure;

    SPI2_CLK_APBxCLK_FUN(SPI2_CLK, ENABLE);

    /*
     * SPI_InitStructure（SPI_InitTypeDef）配置总览。
     * EN: Configuration summary for SPI_InitStructure (SPI_InitTypeDef).
     * 按下方赋值顺序列出各字段；复用该结构体时的后续取值也集中说明。
     * EN: Fields follow assignment order, including later values when the structure is reused.
     *
     * SPI_Direction = SPI_Direction_1Line_Tx
     *   1Line_Tx 单线只发送，MOSI 出数据，不用 MISO；改双线会涉及 PB14 当前作为 D/C 的引脚冲突。
     *   EN: 1Line_Tx transmits only through MOSI without MISO; full-duplex changes conflict with
     *       PB14 currently used for D/C.
     *
     * SPI_Mode = SPI_Mode_Master
     *   Master：本机产生 SCK；Slave 模式需要外部时钟与不同片选逻辑，不适用于当前 LCD 通路。
     *   EN: Master makes the MCU generate SCK; Slave would require external clocking and different
     *       selection logic.
     *
     * SPI_DataSize = SPI_DataSize_8b
     *   8b：每次 DR/DMA 项为一字节；RGB565 高低字节由上层展开，不能只改为 16b 而不改 DMA 宽度/数量。
     *   EN: 8b makes each DR/DMA item one byte; RGB565 is expanded upstream, so 16b requires
     *       matching DMA width/count changes.
     *
     * SPI_CPOL = I2S_CPOL_Low
     *   空闲 SCK 低；现符号 I2S_CPOL_Low 与 SPI_CPOL_Low 的值均为 0，保留原写法，配首边沿构成 SPI 模式 0。
     *   EN: SCK idles low; existing I2S_CPOL_Low equals SPI_CPOL_Low (zero), retained with
     *       first-edge sampling as mode zero.
     *
     * SPI_CPHA = SPI_CPHA_1Edge
     *   1Edge 首个边沿采样，与 CPOL 低配成模式 0；可选第二边沿，但必须匹配 LCD 时序。
     *   EN: Sample on the first edge with low CPOL for mode zero; the second-edge alternative must
     *       match LCD timing.
     *
     * SPI_NSS = SPI_NSS_Soft
     *   Soft 用软件管理内部 NSS；不会自动拉动 PB12 物理 CS，LCD_CS_LOW/HIGH 由 Driver 管理。
     *   EN: Soft manages internal NSS in software, not physical PB12 CS, which Driver controls
     *       through LCD_CS_LOW/HIGH.
     *
     * SPI_BaudRatePrescaler = SPI_BaudRatePrescaler_2
     *   除 2，可选 2～256 的 2 次幂；当前 PCLK1=36MHz 时 SCK=18MHz，SPI2 不享有 APB 定时器×2 规则。
     *   EN: Divide by two, selectable powers of two up to 256; PCLK1=36 MHz gives 18-MHz SCK,
     *       without APB timer doubling.
     *
     * SPI_FirstBit = SPI_FirstBit_MSB
     *   MSB 优先，单字节先发 bit7；RGB565 像素先发高字节是另一个层次，二者都需正确。
     *   EN: MSB first sends bit seven first within a byte; high-byte-first RGB565 pixel order is a
     *       separate requirement.
     *
     * SPI_CRCPolynomial = 7
     *   CRC 多项式参数为 7；当前未启用硬件 CRC，因此不会计算/附加 CRC 字节，不用于图片校验。
     *   EN: CRC polynomial is seven, but hardware CRC is disabled, so no CRC bytes are
     *       computed/appended for images.
     */
    SPI_InitStructure.SPI_Direction = SPI_Direction_1Line_Tx;
    SPI_InitStructure.SPI_Mode = SPI_Mode_Master;
    SPI_InitStructure.SPI_DataSize = SPI_DataSize_8b;
    SPI_InitStructure.SPI_CPOL = I2S_CPOL_Low;
    SPI_InitStructure.SPI_CPHA = SPI_CPHA_1Edge;

    SPI_InitStructure.SPI_NSS = SPI_NSS_Soft;
    SPI_InitStructure.SPI_BaudRatePrescaler = SPI_BaudRatePrescaler_2;
    SPI_InitStructure.SPI_FirstBit = SPI_FirstBit_MSB;
    SPI_InitStructure.SPI_CRCPolynomial = 7;

    SPI_Init(SPI2, &SPI_InitStructure);
    SPI_Cmd(SPI2, ENABLE);
}

/**
 * @brief 初始化 SPI2 和禁用的 DMA 通道，再发布软件空闲状态；须在首次显示操作之前调用。
 * EN: Initialize SPI2 and a disabled DMA channel, then publish idle software state before first
 *     display access.
 */
void bsp_HARD_SPI_Init(void)
{
    SPI_GPIO_Config();
    SPI_Config();
    SPI_DMA_Config();

    s_spi_dma_result = STATUS_NO_DATA;
    s_spi_dma_state = SPI_DMA_IDLE;
    DEBUG_LOG_I(BSP_SPI, "init configured=SPI2_DMA");
}

/**
 * @brief 旧同步单字节接口：等 TXE 写 DR，再等 BSY 清零；无超时，调用者保证无异步占用。
 * EN: Legacy synchronous byte send waits for TXE then BSY clear without timeout; caller must
 *     ensure no asynchronous ownership.
 */
void bsp_spi_write_byte(uint8_t data)
{
    while (SPI_I2S_GetFlagStatus(SPI2, SPI_I2S_FLAG_TXE) == RESET)
        ;
    SPI_I2S_SendData(SPI2, data);
    while (SPI_I2S_GetFlagStatus(SPI2, SPI_I2S_FLAG_BSY) == SET)
        ;
}

/**
 * @brief 旧同步字节数组接口；空指针/零长度直接返回，其余无界等待发完，不自行仲裁 DMA。
 * EN: Legacy synchronous byte-array send; NULL/zero is ignored, otherwise waits without a
 *     timeout and does not arbitrate DMA ownership.
 */
void bsp_spi_write_buffer(const uint8_t *data, uint32_t length)
{
    uint32_t i;

    if ((data == 0) || (length == 0U))
    {
        return;
    }

    for (i = 0U; i < length; i++)
    {
        while (SPI_I2S_GetFlagStatus(SPI2, SPI_I2S_FLAG_TXE) == RESET)
            ;
        SPI_I2S_SendData(SPI2, data[i]);
    }
    while (SPI_I2S_GetFlagStatus(SPI2, SPI_I2S_FLAG_BSY) == SET)
        ;
}

/**
 * @brief 同步重复发送 RGB565 高/低字节，统一等待线上结束；适合启动纯色填充。
 * EN: Synchronously repeat high/low RGB565 bytes and wait for wire completion, suitable for
 *     startup solid fills.
 */
void bsp_spi_write_repeated_u16(uint16_t value, uint32_t repeat_count)
{
    const uint8_t high_byte = (uint8_t)(value >> 8);
    const uint8_t low_byte = (uint8_t)(value & 0xFFU);

    while (repeat_count > 0U)
    {
        while (SPI_I2S_GetFlagStatus(SPI2, SPI_I2S_FLAG_TXE) == RESET)
            ;
        SPI_I2S_SendData(SPI2, high_byte);

        while (SPI_I2S_GetFlagStatus(SPI2, SPI_I2S_FLAG_TXE) == RESET)
            ;
        SPI_I2S_SendData(SPI2, low_byte);

        repeat_count--;
    }

    while (SPI_I2S_GetFlagStatus(SPI2, SPI_I2S_FLAG_BSY) == SET)
        ;
}

/**
 * @brief 同步发送 uint16_t 像素数组，每像素高字节先发；内存顺序与线上字节顺序分开处理。
 * EN: Synchronously send uint16_t pixels high byte first, explicitly separating memory
 *     representation from wire byte order.
 */
void bsp_spi_write_u16_buffer(const uint16_t *data, uint32_t length)
{
    uint16_t value;

    if ((data == 0) || (length == 0U))
    {
        return;
    }

    while (length > 0U)
    {
        value = *data;

        while (SPI_I2S_GetFlagStatus(SPI2, SPI_I2S_FLAG_TXE) == RESET)
            ;
        SPI_I2S_SendData(SPI2, (uint8_t)(value >> 8));

        while (SPI_I2S_GetFlagStatus(SPI2, SPI_I2S_FLAG_TXE) == RESET)
            ;
        SPI_I2S_SendData(SPI2, (uint8_t)(value & 0xFFU));

        data++;
        length--;
    }

    while (SPI_I2S_GetFlagStatus(SPI2, SPI_I2S_FLAG_BSY) == SET)
        ;
}

/**
 * @brief 关 SPI TX DMA 请求和 DMA 通道，不等待末位，也不修改 LCD 控制引脚。
 * EN: Disable SPI TX DMA requests and the DMA channel without waiting for the last wire bit or
 *     changing LCD control pins.
 */
static void SPI_DMA_Stop(void)
{
    SPI_I2S_DMACmd(SPI2, SPI_I2S_DMAReq_Tx, DISABLE);
    DMA_Cmd(SPI2_DMA_CHANNEL, DISABLE);
}

/**
 * @brief 异常时只复位并重配 SPI2，先停 DMA；LCD 事务与 CS/D/C 恢复交 Driver 负责。
 * EN: On fault stop DMA, reset and reconfigure SPI2 only; Driver owns LCD transaction and CS/D-C
 *     recovery.
 */
static void SPI_DMA_ResetBus(void)
{
    SPI_DMA_Stop();
    DMA_ClearFlag(DMA1_FLAG_GL5);

    SPI_Cmd(SPI2, DISABLE);
    RCC_APB1PeriphResetCmd(SPI2_CLK, ENABLE);
    RCC_APB1PeriphResetCmd(SPI2_CLK, DISABLE);

    SPI_Config();
}

/**
 * @brief 校验后借用不可变源缓冲，受理即返回；成功只表示启动，最终结果取走前仍占用。
 * EN: Validate and borrow an immutable source buffer, returning on acceptance; ownership lasts
 *     until final result consumption.
 */
status_t bsp_spi_dma_start(const uint8_t *data, uint32_t length)
{
    if ((data == 0) || (length == 0U) || (length > SPI_DMA_MAX_LENGTH))
    {
        return STATUS_INVALID_PARAM;
    }

    if (s_spi_dma_state == SPI_DMA_UNINITIALIZED)
    {
        return STATUS_NO_DATA;
    }

    if (s_spi_dma_state != SPI_DMA_IDLE)
    {
        return STATUS_BUSY;
    }

    if ((SPI2->CR1 & SPI_CR1_SPE) == 0U)
    {
        return STATUS_ERROR;
    }

    if ((SPI_I2S_GetFlagStatus(SPI2, SPI_I2S_FLAG_BSY) == SET) ||
        (SPI_I2S_GetFlagStatus(SPI2, SPI_I2S_FLAG_TXE) == RESET))
    {
        return STATUS_BUSY;
    }

    SPI_DMA_Stop();
    DMA_ClearFlag(DMA1_FLAG_GL5);

    /*
     * 通道关闭后才能修改源地址和传输数量。
     * EN: Disable the DMA channel before changing its memory address/count.
     */
    SPI2_DMA_CHANNEL->CMAR = (uint32_t)data;
    DMA_SetCurrDataCounter(SPI2_DMA_CHANNEL, (uint16_t)length);

    s_spi_dma_result = STATUS_NO_DATA;
    s_spi_dma_start_ms = bsp_systick_getTick();
    s_spi_dma_state = SPI_DMA_SENDING;

    /*
     * 确保源缓冲准备完成后再启动 DMA。
     * EN: Publish source-buffer writes before enabling DMA.
     */
    __DMB();

    DMA_Cmd(SPI2_DMA_CHANNEL, ENABLE);
    SPI_I2S_DMACmd(SPI2, SPI_I2S_DMAReq_Tx, ENABLE);

#if DEBUG_LOG_IO_TRACE_ENABLE
    DEBUG_LOG_D(BSP_SPI, "dma start bytes=%lu", (unsigned long)length);
#endif

    return STATUS_OK;
}

/**
 * @brief 轮询 DMA 终态及 SPI 排空；发送/排空分别限时，不等待下一次硬件事件。
 * EN: Poll terminal DMA flags and SPI drain with separate timeouts, yielding instead of waiting
 *     for the next hardware event.
 */
void bsp_spi_dma_step(void)
{
    uint32_t now_ms;

    if ((s_spi_dma_state != SPI_DMA_SENDING) && (s_spi_dma_state != SPI_DMA_DRAINING))
    {
        return;
    }

    now_ms = bsp_systick_getTick();

    if (s_spi_dma_state == SPI_DMA_SENDING)
    {
        if ((DMA_GetFlagStatus(DMA1_FLAG_TC5) == RESET) &&
            (DMA_GetFlagStatus(DMA1_FLAG_TE5) == RESET) &&
            (SPI_I2S_GetFlagStatus(SPI2, SPI_FLAG_MODF) == RESET) &&
            ((uint32_t)(now_ms - s_spi_dma_start_ms) < SPI_DMA_TX_TIMEOUT_MS))
        {
            return;
        }

        SPI_DMA_Stop();

        /*
         * 停止后重新检查，兼顾完成与超时接近的边界。
         * 错误优先，不能把同时存在错误的结果当成功。
         * EN: Recheck after stopping to handle a completion/timeout boundary. Errors win over
         *     completion when both are present.
         */
        if ((DMA_GetFlagStatus(DMA1_FLAG_TE5) == SET) ||
            (SPI_I2S_GetFlagStatus(SPI2, SPI_FLAG_MODF) == SET))
        {
            s_spi_dma_result = STATUS_ERROR;
        }
        else if (DMA_GetFlagStatus(DMA1_FLAG_TC5) == SET)
        {
            s_spi_dma_result = STATUS_OK;
        }
        else
        {
            s_spi_dma_result = STATUS_TIMEOUT;
        }

        DMA_ClearFlag(DMA1_FLAG_GL5);

        s_spi_dma_drain_ms = now_ms;
        s_spi_dma_state = SPI_DMA_DRAINING;
    }

    if (SPI_I2S_GetFlagStatus(SPI2, SPI_FLAG_MODF) == SET)
    {
        s_spi_dma_result = STATUS_ERROR;
    }

    /*
     * DMA 完成后，SPI 仍可能正在发送最后的数据。
     * EN: DMA completion does not mean the last SPI byte has left the shift register.
     */
    if ((SPI_I2S_GetFlagStatus(SPI2, SPI_I2S_FLAG_TXE) == SET) &&
        (SPI_I2S_GetFlagStatus(SPI2, SPI_I2S_FLAG_BSY) == RESET))
    {
        if (s_spi_dma_result != STATUS_OK)
        {
            SPI_DMA_ResetBus();
        }

        s_spi_dma_state = SPI_DMA_READY;
    }
    else if ((uint32_t)(now_ms - s_spi_dma_drain_ms) >= SPI_DMA_DRAIN_TIMEOUT_MS)
    {
        SPI_DMA_ResetBus();

        if (s_spi_dma_result == STATUS_OK)
        {
            s_spi_dma_result = STATUS_TIMEOUT;
        }

        s_spi_dma_state = SPI_DMA_READY;
    }
}

/**
 * @brief 消费一次终态并释放为 IDLE；BUSY/NO_DATA 不释放正在使用的源缓冲。
 * EN: Consume one terminal result and release to IDLE; BUSY/NO_DATA do not release an active
 *     source buffer.
 */
status_t bsp_spi_dma_get_result(void)
{
    status_t result;

    if ((s_spi_dma_state == SPI_DMA_UNINITIALIZED) || (s_spi_dma_state == SPI_DMA_IDLE))
    {
        return STATUS_NO_DATA;
    }

    if (s_spi_dma_state != SPI_DMA_READY)
    {
        return STATUS_BUSY;
    }

    result = s_spi_dma_result;

#if DEBUG_LOG_IO_TRACE_ENABLE
    DEBUG_LOG_D(BSP_SPI,
        "dma done status=%s elapsed_ms=%lu",
        status_to_string(result),
        (unsigned long)(uint32_t)(bsp_systick_getTick() - s_spi_dma_start_ms));
#endif

    /*
     * 取走终态后才释放 IDLE；即使DMA与SPI已停止，未取结果前也不能重用源缓冲。
     * 错误/超时同样消费一次，避免旧结果被下一笔误领。
     * EN: Release IDLE only after consuming the terminal result. Even stopped hardware retains
     *     the source loan until this point; faults/timeouts are consumed once as well.
     */
    s_spi_dma_result = STATUS_NO_DATA;
    s_spi_dma_state = SPI_DMA_IDLE;

    return result;
}

/**
 * @brief 查询发送、排空或结果待取是否占用；不消费结果，未初始化与空闲均返回零。
 * EN: Query ownership during sending, draining or pending result without consuming it;
 *     uninitialized and idle both return zero.
 */
uint8_t bsp_spi_dma_is_busy(void)
{
    return (s_spi_dma_state != SPI_DMA_UNINITIALIZED) && (s_spi_dma_state != SPI_DMA_IDLE);
}

/**
 * @brief 短命令的有界标志等待；兼顾 SPI 禁用、MODF、毫秒超时和时基停滞的循环兜底。
 * EN: Bound short-command flag waits by SPI enable/MODF checks, elapsed timeout and a loop
 *     fallback for a stalled tick.
 */
static status_t SPI_WaitFlag(uint16_t flag, FlagStatus expected)
{
    uint32_t start_ms = bsp_systick_getTick();
    uint32_t wait_count = 0U;

    while (1)
    {
        if (((SPI2->CR1 & SPI_CR1_SPE) == 0U) ||
            (SPI_I2S_GetFlagStatus(SPI2, SPI_FLAG_MODF) == SET))
        {
            return STATUS_ERROR;
        }

        if (SPI_I2S_GetFlagStatus(SPI2, flag) == expected)
        {
            return STATUS_OK;
        }

        ++wait_count;

        if (((uint32_t)(bsp_systick_getTick() - start_ms) >= SPI_BYTE_WAIT_TIMEOUT_MS) ||
            (wait_count >= SPI_BYTE_WAIT_GUARD_LOOPS))
        {
            return STATUS_TIMEOUT;
        }
    }
}

/**
 * @brief 有界同步字节发送并确认线上完成；拒绝 DMA 占用，错误时重建 SPI2，不操作 CS/D/C。
 * EN: Boundedly send one byte and confirm wire completion; reject DMA ownership and rebuild SPI2
 *     on fault without changing CS/D-C.
 */
status_t bsp_spi_write_byte_checked(uint8_t data)
{
    status_t status;

    if (s_spi_dma_state == SPI_DMA_UNINITIALIZED)
    {
        return STATUS_NO_DATA;
    }

    if (s_spi_dma_state != SPI_DMA_IDLE)
    {
        return STATUS_BUSY;
    }

    status = SPI_WaitFlag(SPI_I2S_FLAG_TXE, SET);

    if (status == STATUS_OK)
    {
        SPI_I2S_SendData(SPI2, data);

        /*
         * DR 已交给移位器后，再等待最后一位发送结束。
         * EN: Wait for the final wire bit after DR transfers its data to the shifter.
         */
        status = SPI_WaitFlag(SPI_I2S_FLAG_TXE, SET);
    }

    if (status == STATUS_OK)
    {
        status = SPI_WaitFlag(SPI_I2S_FLAG_BSY, RESET);
    }

    if (status != STATUS_OK)
    {
        SPI_DMA_ResetBus();
    }

    return status;
}
