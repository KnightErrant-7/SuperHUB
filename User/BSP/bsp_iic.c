/**
 * @file bsp_iic.c
 * @brief 共享I2C1同步访问、事务诊断及有界总线恢复。
 * EN: Shared synchronous I2C1, transaction diagnostics and bounded bus recovery.
 */

#include "bsp_iic.h"

/**
 * Polling timeout measured in loop iterations, not milliseconds.
 * 以轮询次数计量的超时计数器，并非毫秒时间。
 */
static __IO uint32_t I2C_Timeout = BSP_I2C_TIMEOUT_LOOPS;

/*
 * 同一条I2C总线的历史，只由主循环读写，因此不需要volatile或IRQ锁。
 * last_status/连续失败数由公共读写入口维护；恢复本身不把它们清零。
 * 两个recovery字段由每次Recover覆盖，描述最近一次动作，不是累计时钟数。
 * EN: Shared-bus history is main-loop-owned; no volatile/IRQ lock is needed. Public I/O owns
 *     status/streak and recovery never clears them. Recovery fields describe the latest action.
 */
static status_t s_i2c_last_status = STATUS_NO_DATA;
static uint8_t s_i2c_consecutive_failures;
static uint8_t s_i2c_recovery_pulses;
static uint8_t s_i2c_released_sda_high;

/**
 * @brief 统一记录一次公共读写尝试的最终状态，原样向调用方返回状态码。
 * 入口BUSY超时也算一次尝试；字节数、Driver层的重复报错和诊断查询不增加次数。
 * INVALID_PARAM不更新历史；任一合法读写成功清零，跨触摸/INA的连续失败饱和到255。
 * EN: Record one public API attempt, including an entry-BUSY timeout, and return its status
 *     unchanged. Byte count, repeated upper-layer logs and diagnostic polls do not add attempts.
 *     Invalid parameters preserve history; success clears the shared streak and failures saturate.
 */
static status_t hard_i2c_record_result(status_t status)
{
    if (status != STATUS_INVALID_PARAM)
    {
        s_i2c_last_status = status;
        /* 只有真实通讯成功才清零，Recover的OK不参与此统计。 / Clear only on real I/O success. */
        if (status == STATUS_OK)
        {
            s_i2c_consecutive_failures = 0U;
        }
        else if (s_i2c_consecutive_failures < 0xFFU)
        {
            ++s_i2c_consecutive_failures;
        }
    }
    return status;
}

/**
 * @brief 在同步事务之间复制统计并读取实际电平；返回OK只代表诊断复制成功。
 * GPIO和BUSY/STOP分别按读取瞬间取值，不是锁存的示波器波形。
 * 不在活动事务中读SR2，避免干扰ADDR清除顺序；本函数不清统计或恢复硬件。
 * EN: Copy history/read pins between transactions. OK means retrieval only; separate live reads
 *     are not a latched waveform. Avoid SR2 reads during a transfer so ADDR clearing is undisturbed.
 *     This getter neither clears history nor repairs hardware.
 */
status_t bsp_HARD_I2C_GetHealth(bsp_i2c_health_t *health)
{
    if (health == NULL)
    {
        return STATUS_INVALID_PARAM;
    }
    health->last_status = s_i2c_last_status;
    health->consecutive_failures = s_i2c_consecutive_failures;
    health->scl_high = (uint8_t)GPIO_ReadInputDataBit(HARD_I2C_PORT, HARD_I2C_SCL_PIN);
    health->sda_high = (uint8_t)GPIO_ReadInputDataBit(HARD_I2C_PORT, HARD_I2C_SDA_PIN);
    health->busy = (((HARD_I2C_BUS->SR2 & I2C_SR2_BUSY) != 0U) ||
                      ((HARD_I2C_BUS->CR1 & I2C_CR1_STOP) != 0U)) ? 1U : 0U;
    health->recovery_pulses = s_i2c_recovery_pulses;
    health->released_sda_high = s_i2c_released_sda_high;
    return STATUS_OK;
}

/**
 * @brief 使能 AFIO 并将 I2C1 重映射到 PB8/PB9；复用开漏依赖外部上拉。
 * EN: Enable AFIO and remap I2C1 to PB8/PB9; alternate open-drain outputs require external
 *     pull-ups.
 */
static void I2C_GPIO_Config(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;

    HARD_I2C_GPIO_APBxCLK_FUN(HARD_I2C_GPIO_CLK, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO, ENABLE);
    /*
     * 此重映射把 I2C1 从默认 PB6/PB7 切到 PB8/PB9，避免与音频/SD 控制冲突。
     * 只改 pin_config.h 的引脚宏而不匹配 AFIO 映射，不会改变硬件的真实复用连接。
     * EN: Remap I2C1 from PB6/PB7 to PB8/PB9, avoiding audio/SD controls. Pin macros alone
     *     cannot change the physical AFIO alternate-function routing.
     */
    GPIO_PinRemapConfig(GPIO_Remap_I2C1, ENABLE);

    /*
     * GPIO_InitStructure（GPIO_InitTypeDef）配置总览。
     * EN: Configuration summary for GPIO_InitStructure (GPIO_InitTypeDef).
     * 按下方赋值顺序列出各字段；复用该结构体时的后续取值也集中说明。
     * EN: Fields follow assignment order, including later values when the structure is reused.
     *
     * GPIO_Pin = HARD_I2C_SCL_PIN | HARD_I2C_SDA_PIN
     *   选择 PB8/PB9 同时配置，须开启 I2C1 重映射；多引脚可按位或，修改时同步端口/时钟及外设映射。
     *   EN: Select PB8/PB9 together, requiring I2C1 remapping; pins may be ORed together, but
     *       port/clock/peripheral routing must change together.
     *
     * GPIO_Mode = GPIO_Mode_AF_OD
     *   AF_OD：I2C 复用开漏，只主动拉低，高电平由外部上拉形成；不能改推挽来加快上升沿。
     *   EN: AF_OD provides peripheral open-drain I2C, pulling low and relying on external pull-ups
     *       for high; do not substitute push-pull.
     *
     * GPIO_Speed = GPIO_Speed_50MHz
     *   GPIO 速度等级为 50MHz，可选 2/10/50MHz；这是输出驱动速度，不是 SPI/PWM 频率，也不决定 ADC/输入采样率。
     *   EN: GPIO output speed grade is 50 MHz, selectable as 2/10/50 MHz; it is not signal
     *       frequency or ADC/input sample rate and applies to outputs only.
     */
    GPIO_InitStructure.GPIO_Pin = HARD_I2C_SCL_PIN | HARD_I2C_SDA_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_OD;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(HARD_I2C_PORT, &GPIO_InitStructure);
}

/**
 * @brief 按本文件统一参数配置 I2C1；初始化和故障外设重建共用，避免恢复后速率/ACK 漂移。
 * EN: Apply shared I2C1 settings for both initialization and peripheral recovery so speed/ACK
 *     settings remain consistent.
 */
static void I2C_Config(void)
{
    I2C_InitTypeDef I2C_InitStructure;

    HARD_I2C_APBxCLK_FUN(HARD_I2C_CLK, ENABLE);

    /*
     * I2C_InitStructure（I2C_InitTypeDef）配置总览。
     * EN: Configuration summary for I2C_InitStructure (I2C_InitTypeDef).
     * 按下方赋值顺序列出各字段；复用该结构体时的后续取值也集中说明。
     * EN: Fields follow assignment order, including later values when the structure is reused.
     *
     * I2C_Mode = I2C_Mode_I2C
     *   I2C 普通两线模式，不选 SMBusDevice/SMBusHost；INA3221 与 CST816D 均由本机作主机访问。
     *   EN: Select ordinary I2C, not SMBusDevice/SMBusHost, for MCU-master access to
     *       INA3221/CST816D.
     *
     * I2C_DutyCycle = I2C_DutyCycle_2
     *   Fast 模式 Tlow/Thigh=2，另可选 16/9；配合 400kHz，非 50% PWM 占空比，标准速率下此项不按同样方式生效。
     *   EN: Fast-mode Tlow/Thigh is two, alternatively 16/9; this is not PWM duty, and
     *       standard-mode timing uses a different rule.
     *
     * I2C_OwnAddress1 = HARD_I2C_OWN_ADDR7
     *   本机 OAR1 编码，不是目标芯片地址。历史宏值 0x10 由 SPL 原样写地址位，在 7 位格式下对应 0x08；当前只作主机不依赖它。
     *   EN: This is MCU OAR1 encoding, not a slave target; SPL writes legacy value 0x10 directly,
     *       representing seven-bit own address 0x08, unused for current master access.
     *
     * I2C_Ack = I2C_Ack_Enable
     *   默认允许 ACK；读取最后 1/2/3 字节时流程临时调整 ACK/POS/STOP，收尾后恢复，不能删掉尾部 NACK 逻辑。
     *   EN: Enable ACK by default; length-specific receive endings temporarily adjust ACK/POS/STOP
     *       and restore them afterward.
     *
     * I2C_AcknowledgedAddress = I2C_AcknowledgedAddress_7bit
     *   本机采用 7 位地址格式，可选 10 位；这不改变 API 参数约定，目标地址仍按 7 位地址<<1 传入。
     *   EN: Select seven-bit own-address format rather than ten-bit; API target addresses still
     *       use seven-bit values shifted left once.
     *
     * I2C_ClockSpeed = BSP_I2C_CLOCK_HZ
     *   目标 SCL=400000Hz，BR/CCR 由 SPL 按 PCLK1 计算；可调范围受 400kHz 上限及器件/上拉限制，不是循环超时时间。
     *   EN: Target SCL is 400000 Hz, calculated by SPL from PCLK1; tuning is limited by the
     *       400-kHz bound, devices and pull-ups, independent of polling timeout.
     */
    I2C_InitStructure.I2C_Mode = I2C_Mode_I2C;
    I2C_InitStructure.I2C_DutyCycle = I2C_DutyCycle_2;
    I2C_InitStructure.I2C_OwnAddress1 = HARD_I2C_OWN_ADDR7;
    I2C_InitStructure.I2C_Ack = I2C_Ack_Enable;
    I2C_InitStructure.I2C_AcknowledgedAddress = I2C_AcknowledgedAddress_7bit;
    I2C_InitStructure.I2C_ClockSpeed = BSP_I2C_CLOCK_HZ;

    I2C_Init(HARD_I2C_BUS, &I2C_InitStructure);
    I2C_Cmd(HARD_I2C_BUS, ENABLE);
}



/**
 * @brief 用配置的有限NOP循环保持电平，不依赖SysTick或关闭中断。
 * 不是标定的微秒延时；CPU时钟、编译优化和IRQ执行都会影响实际保持时间。
 * EN: Hold a level with bounded configured NOP iterations, without SysTick or IRQ masking.
 *     CPU clock, optimization and IRQ execution affect this uncalibrated duration.
 */
static void hard_i2c_recovery_hold(void)
{
    uint32_t count = BSP_I2C_RECOVERY_HOLD_LOOPS;

    while (count != 0U)
    {
        __NOP();
        --count;
    }
}

/**
 * @brief 在有限轮询内等待mask选中的引脚逐位匹配expected，再保持一段稳定时间。
 * mask内：expected位为1要求高、为0要求低；mask外的引脚不参与比较。
 * 只等SCL高时允许SDA仍低；检查完整START/STOP序列时则同时比较两线。
 * EN: Bound the wait for selected pins to match expected, then hold the matched level. Selected
 *     one/zero bits require high/low; ignore unselected pins. SCL-only waits permit low SDA.
 */
static status_t hard_i2c_recovery_wait_level(uint16_t mask, uint16_t expected)
{
    uint32_t timeout = BSP_I2C_TIMEOUT_LOOPS;
    while ((GPIO_ReadInputData(HARD_I2C_PORT) & mask) != expected)
    {
        if (timeout == 0U)
        {
            return I2C_STATUS_ERR_BUS;
        }

        --timeout;
    }

    hard_i2c_recovery_hold();

    return STATUS_OK;
}

/**
 * @brief 先释放MCU，必要时清除从机持低，再复用ES096 2.8.7序列和外设重建。
 * 单主机、事务边界专用：APP负责触发策略，这里只执行一次短且有界的恢复。
 * 所有出口都恢复复用引脚及配置；OK代表总线就绪，失败的旧采样仍不可使用。
 * EN: Release MCU outputs, optionally clear a held slave, then use ES096 2.8.7 and rebuild I2C.
 *     APP owns policy; execute once at a single-master transaction boundary. Restore pins on all
 *     exits. Bus readiness never validates a previously failed sample.
 */
status_t bsp_HARD_I2C_Recover(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;
    status_t ret;
    uint32_t timeout;
    const uint16_t pins = HARD_I2C_SCL_PIN | HARD_I2C_SDA_PIN;

    /*
     * 先释放MCU输出，区分外设持低与外部仍持低；仅开漏，不能模拟导线硬接3.3V。
     * 后续仍保留原ES096内部BUSY恢复序列，覆盖线路已高但外设状态异常的情形。
     * EN: Release MCU outputs first using open drain only, never a forced 3.3-V high. Retain the
     *     existing ES096 sequence for internal BUSY after the wires have been released.
     */
    s_i2c_recovery_pulses = 0U;
    s_i2c_released_sda_high = 0U;
    I2C_Cmd(HARD_I2C_BUS, DISABLE);

    /*
     * 先预置输出寄存器，再切开漏输出，避免意外拉低。
     * 开漏输出高表示释放，由外部上拉电阻形成高电平。
     * EN: Preload output data before selecting open-drain GPIO to avoid an unintended low.
     *     Open-drain high releases the wire; external pull-ups create the high level.
     */
    GPIO_SetBits(HARD_I2C_PORT, pins);

    /*
     * GPIO_InitStructure（GPIO_InitTypeDef）配置总览。
     * EN: Configuration summary for GPIO_InitStructure (GPIO_InitTypeDef).
     * 按下方赋值顺序列出各字段；复用该结构体时的后续取值也集中说明。
     * EN: Fields follow assignment order, including later values when the structure is reused.
     *
     * GPIO_Pin = pins
     *   选择 PB8/PB9，临时改为软件恢复总线用的输出；多引脚可按位或，修改时同步端口/时钟及外设映射。
     *   EN: Select PB8/PB9 temporarily used for software bus recovery; pins may be ORed together,
     *       but port/clock/peripheral routing must change together.
     *
     * GPIO_Mode = GPIO_Mode_Out_OD
     *   Out_OD：恢复期间由软件开漏拉低/释放总线；写 1 只释放，高电平仍依赖上拉，结束后恢复 AF_OD。
     *   EN: Out_OD lets software pull low/release the bus during recovery; writing one releases
     *       it, and AF_OD is restored afterward.
     *
     * GPIO_Speed = GPIO_Speed_50MHz
     *   GPIO 速度等级为 50MHz，可选 2/10/50MHz；这是输出驱动速度，不是 SPI/PWM 频率，也不决定 ADC/输入采样率。
     *   EN: GPIO output speed grade is 50 MHz, selectable as 2/10/50 MHz; it is not signal
     *       frequency or ADC/input sample rate and applies to outputs only.
     */
    GPIO_InitStructure.GPIO_Pin = pins;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_OD;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(HARD_I2C_PORT, &GPIO_InitStructure);

    /*
     * 给开漏释放留出上升时间，再记录SDA，即使SCL仍低也保留这个诊断值。
     * released_sda=0只说明此刻仍低，不能单独认定是哪颗器件造成的。
     * EN: Settle after release and sample SDA even if SCL is low; a zero observation does not
     *     identify the responsible device.
     */

    hard_i2c_recovery_hold();
    s_i2c_released_sda_high = (uint8_t)GPIO_ReadInputDataBit(HARD_I2C_PORT, HARD_I2C_SDA_PIN);
    /* 先确认SCL真能升高，允许有限拉伸；失败则不继续发时钟。 / Bound actual SCL-high first. */
    ret = hard_i2c_recovery_wait_level(HARD_I2C_SCL_PIN, HARD_I2C_SCL_PIN);
    if (ret != STATUS_OK)
    {
        goto finish;
    }
    /*
     * SDA仍低且未达上限才继续，每次确认SCL实际高后计数；提前释放就提前停止。
     * pulses=1表示一个清除时钟已足够，不要求每次发满9个。
     * EN: Continue only while SDA is low and below the limit; count confirmed SCL-high edges.
     *     Stop early on release, so pulses=1 means one clear clock sufficed.
     */
    while ((GPIO_ReadInputDataBit(HARD_I2C_PORT, HARD_I2C_SDA_PIN) == Bit_RESET) &&
        (s_i2c_recovery_pulses < BSP_I2C_RECOVERY_MAX_PULSES))
    {
        GPIO_ResetBits(HARD_I2C_PORT, HARD_I2C_SCL_PIN);
        hard_i2c_recovery_hold();
        GPIO_SetBits(HARD_I2C_PORT, HARD_I2C_SCL_PIN);
        ret = hard_i2c_recovery_wait_level(HARD_I2C_SCL_PIN, HARD_I2C_SCL_PIN);
        if (ret != STATUS_OK)
        {
            goto finish;
        }
        ++s_i2c_recovery_pulses;
    }

    /*
     * 两线必须均释放才进入原ES096 START/STOP序列；九次后仍低则有界失败。
     * 后续序列也会切换SCL，但不计入上面的清除阶段pulses。
     * EN: Require both wires free before the ES096 START/STOP sequence. Its later SCL transitions
     *     are excluded from the clear-pulse diagnostic.
     */
    ret = hard_i2c_recovery_wait_level(pins, pins);
    if (ret != STATUS_OK)
    {
        goto finish;
    }

    /*
     * SDA拉低而SCL保持高，形成START，也是F1内部BUSY勘误恢复的一部分。
     * EN: Pull SDA low with SCL high to form START as part of the F1 BUSY workaround.
     */
    GPIO_ResetBits(HARD_I2C_PORT, HARD_I2C_SDA_PIN);

    ret = hard_i2c_recovery_wait_level(pins, HARD_I2C_SCL_PIN);
    if (ret != STATUS_OK)
    {
        goto finish;
    }

    /*
     * SCL 拉低：SCL=0，SDA=0。
     * EN: Pull SCL low, leaving both wires low.
     */
    GPIO_ResetBits(HARD_I2C_PORT, HARD_I2C_SCL_PIN);

    ret = hard_i2c_recovery_wait_level(pins, 0U);
    if (ret != STATUS_OK)
    {
        goto finish;
    }

    /*
     * 释放 SCL：SCL=1，SDA=0。
     * EN: Release SCL while SDA stays low.
     */
    GPIO_SetBits(HARD_I2C_PORT, HARD_I2C_SCL_PIN);

    ret = hard_i2c_recovery_wait_level(pins, HARD_I2C_SCL_PIN);
    if (ret != STATUS_OK)
    {
        goto finish;
    }

    /*
     * 在已确认SCL高后释放SDA形成STOP；仅释放开漏输出，高电平由上拉产生。
     * EN: Release SDA after confirmed SCL-high to form STOP; the pull-up supplies the high level.
     */
    GPIO_SetBits(HARD_I2C_PORT, HARD_I2C_SDA_PIN);

    ret = hard_i2c_recovery_wait_level(pins, pins);

finish:
    /*
     * 所有路径都释放输出、恢复复用引脚、SWRST并重建原配置。
     * 此前若有电平错误就保留它，不能因清理中偶然释放而改报OK。
     * 只复位MCU I2C，不重置CST816D、INA或APP业务状态。
     * EN: Always release outputs, restore alternate pins, reset MCU I2C and reapply its settings.
     *     Preserve earlier errors even if cleanup releases the wires; external devices and APP
     *     business state are not reset.
     */
    GPIO_SetBits(HARD_I2C_PORT, HARD_I2C_SCL_PIN);
    hard_i2c_recovery_hold();

    GPIO_SetBits(HARD_I2C_PORT, HARD_I2C_SDA_PIN);
    hard_i2c_recovery_hold();

    I2C_GPIO_Config();

    I2C_SoftwareResetCmd(HARD_I2C_BUS, ENABLE);
    hard_i2c_recovery_hold();
    I2C_SoftwareResetCmd(HARD_I2C_BUS, DISABLE);

    /*
     * 恢复原有 400 kHz、地址及 ACK 等配置，并使能外设。
     * EN: Reapply the configured bus speed, address and ACK settings and enable the peripheral.
     */
    I2C_Config();

    if (ret != STATUS_OK)
    {
        return ret;
    }

    /*
     * 重建后还要复查两线及BUSY/STOP，线路与外设必须同时就绪。
     * 不清通讯失败数，下一次真实读写成功才确认链路恢复。
     * EN: Require both released wires and clear BUSY/STOP after rebuilding. Only a later successful
     *     I/O clears failure history and confirms communication.
     */
    ret = hard_i2c_recovery_wait_level(pins, pins);
    if (ret != STATUS_OK)
    {
        return ret;
    }

    timeout = BSP_I2C_TIMEOUT_LOOPS;

    while (((HARD_I2C_BUS->SR2 & I2C_SR2_BUSY) != 0U) || ((HARD_I2C_BUS->CR1 & I2C_CR1_STOP) != 0U))
    {
        if (timeout == 0U)
        {
            return I2C_STATUS_ERR_BUSY;
        }

        --timeout;
    }

    return STATUS_OK;
}

/**
 * @brief 初始化共用硬件 I2C，并在器件初始化前执行一次启动恢复；日志报告恢复结果。
 * EN: Initialize the shared hardware I2C and perform one recovery before device initialization,
 *     logging its outcome.
 */
void bsp_HARD_I2C_Init(void)
{
    status_t ret;

    I2C_GPIO_Config();
    I2C_Config();

    ret = bsp_HARD_I2C_Recover();

    if (ret == STATUS_OK)
    {
        DEBUG_LOG_I(BSP_I2C,
            "init recover=%s scl=%u sda=%u sr2=0x%04X",
            status_to_string(ret),
            (unsigned int)GPIO_ReadInputDataBit(HARD_I2C_PORT, HARD_I2C_SCL_PIN),
            (unsigned int)GPIO_ReadInputDataBit(HARD_I2C_PORT, HARD_I2C_SDA_PIN),
            (unsigned int)HARD_I2C_BUS->SR2);
    }
    else
    {
        DEBUG_LOG_E(BSP_I2C,
            "init recover=%s scl=%u sda=%u sr2=0x%04X",
            status_to_string(ret),
            (unsigned int)GPIO_ReadInputDataBit(HARD_I2C_PORT, HARD_I2C_SCL_PIN),
            (unsigned int)GPIO_ReadInputDataBit(HARD_I2C_PORT, HARD_I2C_SDA_PIN),
            (unsigned int)HARD_I2C_BUS->SR2);
    }

    /* 调试输出关闭时，避免出现未使用变量警告。 / Suppress an unused-variable warning when logging is disabled. */
    (void)ret;
}

/**
 * @brief Initialize the hardware I2C bus. / 初始化硬件I2C总线。
 */

/**
 * @brief 只读 SR1 有界等待目标标志，避免提前读 SR2 清除 ADDR；返回对应硬件错误或超时状态。
 * EN: Poll SR1 with a bound, avoiding accidental ADDR clearing through SR2; return hardware
 *     errors or the specified timeout status.
 */
static status_t hard_i2c_wait_sr1(uint16_t mask, status_t timeout_status)
{
    uint32_t timeout = BSP_I2C_TIMEOUT_LOOPS;
    uint32_t sr1;

    for (;;)
    {
        sr1 = HARD_I2C_BUS->SR1;

        if ((sr1 & (I2C_SR1_BERR | I2C_SR1_ARLO | I2C_SR1_OVR)) != 0U)
        {
            return I2C_STATUS_ERR_BUS;
        }

        if ((sr1 & I2C_SR1_AF) != 0U)
        {
            return I2C_STATUS_ERR_NACK;
        }

        if ((sr1 & mask) != 0U)
        {
            return STATUS_OK;
        }

        if (timeout == 0U)
        {
            return timeout_status;
        }

        --timeout;
    }
}

/**
 * @brief 依次读 SR1/SR2 清 ADDR，必须由接收长度对应的 ACK/POS/STOP 流程安排调用。
 * EN: Read SR1 then SR2 to clear ADDR at the point required by the length-specific ACK/POS/STOP
 *     sequence.
 */
static void hard_i2c_clear_addr(void)
{
    (void)HARD_I2C_BUS->SR1;
    (void)HARD_I2C_BUS->SR2;
}

/**
 * @brief 收尾读取、恢复 ACK/POS；异常时重建 MCU I2C 外设，保留原错误，不复位外部器件。
 * EN: Finish a read and restore ACK/POS; on failure rebuild the MCU peripheral while retaining
 *     the original error, without resetting slaves.
 */
static status_t hard_i2c_read_finish(status_t status)
{
    uint32_t irq_state;
    uint32_t sr1;
    uint32_t sr2;
    uint32_t timeout = BSP_I2C_TIMEOUT_LOOPS;

    if (status != STATUS_OK)
    {
        irq_state = __get_PRIMASK();
        __disable_irq();

        /*
         * 已经请求STOP时，避免再次改写相关控制位。
         * EN: Do not rewrite STOP-related control bits after STOP is already requested.
         */
        if ((HARD_I2C_BUS->CR1 & I2C_CR1_STOP) == 0U)
        {
            I2C_AcknowledgeConfig(HARD_I2C_BUS, DISABLE);

            /*
             * 同时处理失败时可能仍挂起的ADDR。
             * EN: Also clear ADDR if it is still pending on failure.
             */
            sr1 = HARD_I2C_BUS->SR1;
            sr2 = HARD_I2C_BUS->SR2;

            /*
             * 丢失仲裁或已不是主机时，不主动发送STOP。
             * EN: Do not generate STOP after arbitration loss or when the MCU is no longer
             *     master.
             */
            if (((sr1 & I2C_SR1_ARLO) == 0U) && ((sr2 & I2C_SR2_MSL) != 0U))
            {
                I2C_GenerateSTOP(HARD_I2C_BUS, ENABLE);
            }
        }

        __set_PRIMASK(irq_state);
    }

    /*
     * 等待期间不主动屏蔽中断。
     * EN: Do not mask interrupts while waiting for STOP completion.
     */
    while ((HARD_I2C_BUS->CR1 & I2C_CR1_STOP) != 0U)
    {
        if (timeout == 0U)
        {
            if (status == STATUS_OK)
            {
                status = I2C_STATUS_ERR_TIMEOUT;
            }

            break;
        }

        --timeout;
    }

    /*
     * 检查最后一次读数后是否还出现硬件错误。
     * EN: Check for hardware errors appearing after the final data read.
     */
    sr1 = HARD_I2C_BUS->SR1;

    if (status == STATUS_OK)
    {
        if ((sr1 & (I2C_SR1_BERR | I2C_SR1_ARLO | I2C_SR1_OVR)) != 0U)
        {
            status = I2C_STATUS_ERR_BUS;
        }
        else if ((sr1 & I2C_SR1_AF) != 0U)
        {
            status = I2C_STATUS_ERR_NACK;
        }
    }

    if (status != STATUS_OK)
    {
        I2C_SoftwareResetCmd(HARD_I2C_BUS, ENABLE);
        I2C_SoftwareResetCmd(HARD_I2C_BUS, DISABLE);

        /*
         * 复用本文件原有配置，保持引脚、速率和地址设置。
         * EN: Reuse this file's configuration, preserving pins, rate and address settings.
         */
        I2C_Config();
    }

    I2C_NACKPositionConfig(HARD_I2C_BUS, I2C_NACKPosition_Current);
    I2C_AcknowledgeConfig(HARD_I2C_BUS, ENABLE);

    return status;
}

/**
 * @brief 同步重复 START 读取 1～255 字节；地址传 7 位值左移一位，失败时缓冲可能已有部分数据。
 * EN: Synchronously read 1..255 bytes using repeated START and a left-shifted address; failures
 *     may leave a partial buffer.
 */
static status_t hard_i2c_read_bytes(uint8_t SlaveAddress,
    uint8_t REG_Address,
    uint8_t *Data,
    uint16_t NumByteToRead)
{
    status_t status;
    uint32_t timeout = BSP_I2C_TIMEOUT_LOOPS;
    uint32_t irq_state;

    /*
     * 统一校验输出地址与1～255字节范围；接口为主循环同步访问，不可重入。
     * 它只在少量关键寄存器动作间屏蔽中断，字节等待不放进临界区。
     * EN: Validate output and 1..255 length together. This synchronous main-loop API is
     *     non-reentrant; only brief register sequences mask IRQs, never byte waits.
     */
    if ((Data == NULL) || (NumByteToRead == 0U) || (NumByteToRead > 255U))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 尚未开始本次事务。
     * 总线忙时有界返回，不擅自复位正在使用的总线。
     * EN: This transaction has not started yet. Return bounded BUSY without resetting a bus that
     *     may be owned by another operation.
     */
    while (((HARD_I2C_BUS->SR2 & I2C_SR2_BUSY) != 0U) || ((HARD_I2C_BUS->CR1 & I2C_CR1_STOP) != 0U))
    {
        if (timeout == 0U)
        {
            return I2C_STATUS_ERR_BUSY;
        }

        --timeout;
    }

    I2C_ClearFlag(HARD_I2C_BUS, I2C_FLAG_AF | I2C_FLAG_BERR | I2C_FLAG_ARLO | I2C_FLAG_OVR);

    I2C_NACKPositionConfig(HARD_I2C_BUS, I2C_NACKPosition_Current);
    I2C_AcknowledgeConfig(HARD_I2C_BUS, ENABLE);

    /*
     * START -> 从机写地址。
     * EN: Generate START, then address the slave for writing.
     */
    I2C_GenerateSTART(HARD_I2C_BUS, ENABLE);

    status = hard_i2c_wait_sr1(I2C_SR1_SB, I2C_STATUS_ERR_EV5);
    if (status != STATUS_OK)
    {
        goto finish;
    }

    I2C_Send7bitAddress(HARD_I2C_BUS, SlaveAddress, I2C_Direction_Transmitter);

    status = hard_i2c_wait_sr1(I2C_SR1_ADDR, I2C_STATUS_ERR_EV6);
    if (status != STATUS_OK)
    {
        goto finish;
    }

    hard_i2c_clear_addr();

    /*
     * 寄存器地址必须发送完成后，才能重复START。
     * EN: Finish sending the register selector before repeated START.
     */
    I2C_SendData(HARD_I2C_BUS, REG_Address);

    status = hard_i2c_wait_sr1(I2C_SR1_BTF, I2C_STATUS_ERR_EV8);
    if (status != STATUS_OK)
    {
        goto finish;
    }

    /*
     * 重复START -> 从机读地址。
     * EN: Generate repeated START, then address the slave for reading.
     */
    I2C_GenerateSTART(HARD_I2C_BUS, ENABLE);

    status = hard_i2c_wait_sr1(I2C_SR1_SB, I2C_STATUS_ERR_EV5);
    if (status != STATUS_OK)
    {
        goto finish;
    }

    I2C_Send7bitAddress(HARD_I2C_BUS, SlaveAddress, I2C_Direction_Receiver);

    status = hard_i2c_wait_sr1(I2C_SR1_ADDR, I2C_STATUS_ERR_EV6);
    if (status != STATUS_OK)
    {
        goto finish;
    }

    /*
     * 此时ADDR仍未清除。
     * 必须先根据读取长度，安排ACK/POS和STOP。
     * EN: ADDR remains uncleared here; first arrange ACK/POS/STOP according to receive length.
     */
    if (NumByteToRead == 1U)
    {
        I2C_AcknowledgeConfig(HARD_I2C_BUS, DISABLE);

        /*
         * 清ADDR到请求STOP之间不能被普通中断打断。
         * EN: Do not allow ordinary IRQ preemption between clearing ADDR and requesting STOP.
         */
        irq_state = __get_PRIMASK();
        __disable_irq();

        hard_i2c_clear_addr();
        I2C_GenerateSTOP(HARD_I2C_BUS, ENABLE);

        __set_PRIMASK(irq_state);

        status = hard_i2c_wait_sr1(I2C_SR1_RXNE, I2C_STATUS_ERR_EV7);
        if (status != STATUS_OK)
        {
            goto finish;
        }

        *Data = I2C_ReceiveData(HARD_I2C_BUS);
    }
    else if (NumByteToRead == 2U)
    {
        /*
         * POS=Next，使NACK作用于第二个字节。
         * 清ADDR和关闭ACK必须连续完成。
         * EN: POS=Next applies NACK to the second byte. Clearing ADDR and disabling ACK must be
         *     consecutive.
         */
        I2C_NACKPositionConfig(HARD_I2C_BUS, I2C_NACKPosition_Next);

        irq_state = __get_PRIMASK();
        __disable_irq();

        hard_i2c_clear_addr();
        I2C_AcknowledgeConfig(HARD_I2C_BUS, DISABLE);

        __set_PRIMASK(irq_state);

        /*
         * 两个字节均已到达后再收尾，等待期间允许中断。
         * EN: Wait for both bytes with interrupts enabled before the short finish sequence.
         */
        status = hard_i2c_wait_sr1(I2C_SR1_BTF, I2C_STATUS_ERR_EV7);
        if (status != STATUS_OK)
        {
            goto finish;
        }

        irq_state = __get_PRIMASK();
        __disable_irq();

        I2C_GenerateSTOP(HARD_I2C_BUS, ENABLE);
        *Data++ = I2C_ReceiveData(HARD_I2C_BUS);
        *Data = I2C_ReceiveData(HARD_I2C_BUS);

        __set_PRIMASK(irq_state);
    }
    else
    {
        hard_i2c_clear_addr();

        /*
         * 留下最后三个字节，使用专用结束流程。
         * EN: Leave the final three bytes for the dedicated receive-ending sequence.
         */
        while (NumByteToRead > 3U)
        {
            status = hard_i2c_wait_sr1(I2C_SR1_RXNE, I2C_STATUS_ERR_EV7);
            if (status != STATUS_OK)
            {
                goto finish;
            }

            *Data++ = I2C_ReceiveData(HARD_I2C_BUS);
            --NumByteToRead;
        }

        /*
         * BTF置位时：
         * DR中是倒数第三字节，
         * 移位寄存器中是倒数第二字节，
         * 硬件暂时拉住SCL，尚未开始最后字节。
         * EN: With BTF set, DR holds the third-last byte and the shift register the second-last.
         *     Hardware holds SCL before the last byte starts.
         */
        status = hard_i2c_wait_sr1(I2C_SR1_BTF, I2C_STATUS_ERR_EV7);
        if (status != STATUS_OK)
        {
            goto finish;
        }

        I2C_AcknowledgeConfig(HARD_I2C_BUS, DISABLE);

        /*
         * 连续完成这三个操作。
         * 临界区内没有等待最后一个字节。
         * EN: Perform these three register actions consecutively; do not wait for the last byte
         *     inside the critical section.
         */
        irq_state = __get_PRIMASK();
        __disable_irq();

        *Data++ = I2C_ReceiveData(HARD_I2C_BUS);
        I2C_GenerateSTOP(HARD_I2C_BUS, ENABLE);
        *Data++ = I2C_ReceiveData(HARD_I2C_BUS);

        __set_PRIMASK(irq_state);

        status = hard_i2c_wait_sr1(I2C_SR1_RXNE, I2C_STATUS_ERR_EV7);
        if (status != STATUS_OK)
        {
            goto finish;
        }

        *Data = I2C_ReceiveData(HARD_I2C_BUS);
    }

    status = STATUS_OK;

finish:
    return hard_i2c_read_finish(status);
}

/**
 * @brief 同步写入寄存器选择字节及 1～255 个数据字节；沿用有界事件轮询，不在 ISR 调用。
 * EN: Synchronously write a register selector and 1..255 data bytes through bounded event
 *     polling; do not call from ISR.
 */
static status_t hard_i2c_write_bytes(uint8_t SlaveAddress,
    uint8_t REG_Address,
    const uint8_t *Data,
    uint16_t NumByteToWrite)
{
    /*
     * START -> address(W) -> register -> data bytes -> STOP.
     * 事务顺序：START、写地址、寄存器地址、数据字节、STOP。
     */
    if (NumByteToWrite == 0 || Data == NULL || NumByteToWrite > 255)
    {
        return STATUS_INVALID_PARAM;
    }

    I2C_Timeout = BSP_I2C_TIMEOUT_LOOPS;
    while (I2C_GetFlagStatus(HARD_I2C_BUS, I2C_FLAG_BUSY))
    {
        if ((I2C_Timeout--) == 0)
            return I2C_STATUS_ERR_BUSY;
    }

    I2C_GenerateSTART(HARD_I2C_BUS, ENABLE);

    I2C_Timeout = BSP_I2C_TIMEOUT_LOOPS;
    while (!I2C_CheckEvent(HARD_I2C_BUS, I2C_EVENT_MASTER_MODE_SELECT))
    {
        if ((I2C_Timeout--) == 0)
        {
            I2C_GenerateSTOP(HARD_I2C_BUS, ENABLE);
            return I2C_STATUS_ERR_EV5;
        }
    }

    I2C_Send7bitAddress(HARD_I2C_BUS, SlaveAddress, I2C_Direction_Transmitter);

    I2C_Timeout = BSP_I2C_TIMEOUT_LOOPS;
    while (!I2C_CheckEvent(HARD_I2C_BUS, I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED))
    {
        if ((I2C_Timeout--) == 0)
        {
            I2C_GenerateSTOP(HARD_I2C_BUS, ENABLE);
            return I2C_STATUS_ERR_EV6;
        }
    }
    I2C_Cmd(HARD_I2C_BUS, ENABLE);

    /*
     * 先写寄存器选择字节，再写载荷；沿用旧写路径的事件检查与超时预算。
     * 它不经过新的 read_finish 接收收尾，也不自动执行启动GPIO恢复，失败交上层计数/显示。
     * EN: Write the register selector before payload using the existing event checks/time
     *     budget. This legacy write path does not use receive read_finish or automatic startup
     *     GPIO recovery; upper layers count/report failures.
     */
    I2C_SendData(HARD_I2C_BUS, REG_Address);
    while (!I2C_CheckEvent(HARD_I2C_BUS, I2C_EVENT_MASTER_BYTE_TRANSMITTING))
    {
        if ((I2C_Timeout--) == 0)
        {
            I2C_GenerateSTOP(HARD_I2C_BUS, ENABLE);
            return I2C_STATUS_ERR_EV8;
        }
    }

    while (NumByteToWrite)
    {
        I2C_Timeout = BSP_I2C_TIMEOUT_LOOPS;
        I2C_SendData(HARD_I2C_BUS, *Data);
        if (NumByteToWrite == 1)
        {
            /*
             * EV8_2 confirms both data and shift registers are empty.
             * EV8_2确认数据寄存器与移位寄存器均为空。
             */
            while (!I2C_CheckEvent(HARD_I2C_BUS, I2C_EVENT_MASTER_BYTE_TRANSMITTED))
            {
                if ((I2C_Timeout--) == 0)
                {
                    I2C_GenerateSTOP(HARD_I2C_BUS, ENABLE);
                    return I2C_STATUS_ERR_EV8_2;
                }
            }
            I2C_GenerateSTOP(HARD_I2C_BUS, ENABLE);
        }
        else
        {
            while (!I2C_CheckEvent(HARD_I2C_BUS, I2C_EVENT_MASTER_BYTE_TRANSMITTING))
            {
                if ((I2C_Timeout--) == 0)
                {
                    I2C_GenerateSTOP(HARD_I2C_BUS, ENABLE);
                    return I2C_STATUS_ERR_EV8;
                }
            }
        }
        Data++;
        NumByteToWrite--;
    }

    return STATUS_OK;
}

/**
 * @brief 原接收主体返回后仅统计一次，不在失败点递归恢复或重试。
 * 多字节读取整体只计一次；原接收时序、返回状态和失败缓冲契约均保持。
 * EN: Record once after the unchanged read implementation returns, with no recursive retry or
 *     recovery. A burst is one attempt; retain timing, status and partial-buffer semantics.
 */
status_t HARD_I2C_ReadBytes(uint8_t SlaveAddress,
    uint8_t REG_Address,
    uint8_t *Data,
    uint16_t NumByteToRead)
{
    return hard_i2c_record_result(hard_i2c_read_bytes(SlaveAddress, REG_Address, Data, NumByteToRead));
}

/**
 * @brief 一次写尝试只计一次，包含入口BUSY超时；参数错误保留原历史。
 * 仍沿用请求STOP后返回的旧契约，统计成功不额外保证线上STOP已完成。
 * EN: Count one write attempt including entry-BUSY failure; bad parameters preserve history.
 *     Keep the original return-after-STOP-request contract without claiming physical completion.
 */
status_t HARD_I2C_WriteBytes(uint8_t SlaveAddress,
    uint8_t REG_Address,
    const uint8_t *Data,
    uint16_t NumByteToWrite)
{
    return hard_i2c_record_result(hard_i2c_write_bytes(SlaveAddress, REG_Address, Data, NumByteToWrite));
}
