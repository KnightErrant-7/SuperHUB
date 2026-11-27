#ifndef __BSP_IIC_H
#define __BSP_IIC_H

/**
 * @file    bsp_iic.h
 * @brief   Hardware I2C1 interface for register-based devices. / 寄存器型设备的硬件I2C1接口。
 *
 * Slave addresses use the STM32 SPL format: 7-bit address shifted left once.
 * 从机地址采用STM32标准外设库格式，即7位地址左移一位。
 */

#include "stm32f10x.h"
#include "com_status.h"
#include "pin_config.h"

/*
 * 板级总线参数（高级）：改动前核对所有共享器件及上拉条件。
 * EN: Advanced board bus settings; check all shared devices and electrical pull-up conditions
 *     before changing.
 */
#define BSP_I2C_CLOCK_HZ      400000U
/*
 * 轮询循环次数，不是毫秒；保持现有上限。
 * EN: Polling iteration limit, not milliseconds; retain the current bound.
 */
#define BSP_I2C_TIMEOUT_LOOPS 0x1000

/*
 * 清除时钟上限为1～9；SDA提前释放就停止，不含后续START/STOP序列。
 * HOLD_LOOPS为非零NOP循环量，不是微秒，受CPU时钟、优化及IRQ影响。
 * EN: Clear clocks are limited to 1..9, stopping on SDA release and excluding later START/STOP.
 *     Nonzero HOLD_LOOPS is an uncalibrated NOP count affected by CPU/optimization/IRQs.
 */
#define BSP_I2C_RECOVERY_MAX_PULSES 9U
#define BSP_I2C_RECOVERY_HOLD_LOOPS 256U
/*
 * 保留历史宏名和值：0x10为标准库直接写OAR1的寄存器编码，按bits[7:1]对应7位本机地址0x08。
 * 不能把宏名中的ADDR7误读为尚未移位的目标地址；本项目只用主机访问，不依赖本机从地址。
 * EN: Keep the legacy name/value: SPL writes 0x10 directly into OAR1, whose bits [7:1] represent
 *     seven-bit own address 0x08. The name does not mean an unshifted target address; this
 *     master-only project does not depend on own addressing.
 */
#define HARD_I2C_OWN_ADDR7    0x10

/*
 * 兼容旧宏名；只修改上面的实际配置入口。
 * EN: Compatibility aliases; modify only the actual configuration entries above.
 */
#define HARD_I2C_Speed        BSP_I2C_CLOCK_HZ
#define HARD_I2C_TIMEOUT      BSP_I2C_TIMEOUT_LOOPS

#if (BSP_I2C_CLOCK_HZ == 0U) || (BSP_I2C_CLOCK_HZ > 400000U) || (BSP_I2C_TIMEOUT_LOOPS == 0U)
#error "Invalid I2C bus configuration"
#endif

#if (BSP_I2C_RECOVERY_MAX_PULSES == 0U) || (BSP_I2C_RECOVERY_MAX_PULSES > 9U) || \
    (BSP_I2C_RECOVERY_HOLD_LOOPS == 0U)
#error "Invalid I2C recovery timing"
#endif

/*
 * 共享总线诊断副本，主循环事务边界读取；GPIO/I2C时钟须已开启。
 * 各字段集中说明，结构体成员保持连续：
 * last_status：最近合法读写尝试结果，初值NO_DATA，恢复本身不覆盖它。
 * consecutive_failures：跨触摸/INA的连续失败数；成功清零、饱和255，参数错误不计。
 * scl_high/sda_high：读取时0=低、1=高；busy=1表示BUSY或STOP至少一个仍置位。
 * recovery_pulses：最近Recover确认的清除时钟数，不含后续START/STOP；启动也会更新。
 * released_sda_high：禁用MCU、开漏释放并稳定后读到的SDA，1=高、0=仍低。
 * 恢复字段在首次Recover之前默认0；它们是时刻观察，不能单独确定持低器件或根因。
 * EN: Main-loop transaction-boundary copy; enable clocks first. last_status is the latest valid
 *     API result, initially NO_DATA, unchanged by recovery. The shared streak clears on success,
 *     saturates at 255 and excludes bad parameters. Pin values are live 0/1; busy combines
 *     BUSY/STOP. Recovery fields describe the most recent clear clocks and SDA after release,
 *     including startup actions. Initially zero, they are observations rather than root-cause proof.
 */
typedef struct
{
    status_t last_status;
    uint8_t consecutive_failures;
    uint8_t scl_high;
    uint8_t sda_high;
    uint8_t busy;
    uint8_t recovery_pulses;
    uint8_t released_sda_high;
} bsp_i2c_health_t;

/**
 * @brief 复制诊断并读取电平；OK仅代表复制成功，通讯状态应检查输出字段。
 * @pre 主循环、无在途事务，GPIO/I2C时钟已开启；不在ISR中调用。
 * @retval STATUS_INVALID_PARAM health为空；统计不变。
 * EN: Read diagnostics between transactions in the main loop with clocks enabled. OK means
 *     retrieval only, not healthy communication; NULL returns INVALID_PARAM. Never change history.
 */
status_t bsp_HARD_I2C_GetHealth(bsp_i2c_health_t *health);

/**
 * @brief 初始化共用硬件 I2C，并在器件初始化前执行一次启动恢复；日志报告恢复结果。
 * EN: Initialize the shared hardware I2C and perform one recovery before device initialization,
 *     logging its outcome.
 */
void bsp_HARD_I2C_Init(void);

/**
 * @brief 禁用MCU I2C并开漏释放总线；必要时最多补9个SCL时钟，再执行F1勘误序列和外设重建。
 * @pre GPIO/I2C时钟已开启；单主机，仅主循环调用，调用者保证没有在途事务。
 * @note 启动及APP运行恢复共用机制，门限/重试由APP决定；不推挽强拉高、不复位外部器件。
 *       每个等待有循环上限，不是精确毫秒；中断保持调用前状态，短暂同步占用主循环。
 *       成功/失败均恢复复用引脚和原配置，不清实际通讯失败计数，也不使原读缓冲有效。
 * @retval STATUS_OK 两线实际释放且BUSY/STOP清除；真实通讯仍需下一次读写确认。
 * @retval I2C_STATUS_ERR_BUS 电平未达预期；I2C_STATUS_ERR_BUSY外设重建后仍忙。
 * EN: Release open-drain lines, optionally supply up to nine clear clocks, then run the F1
 *     workaround and restore configuration. Single-master/main-loop only, clocks enabled and
 *     no active transaction. APP owns policy; never drive high push-pull or reset slaves.
 *     Bounded synchronous waits retain interrupt state. Restore pins on all paths, retain the
 *     failure streak and discard the failed sample. OK is bus readiness, not validated data.
 */
status_t bsp_HARD_I2C_Recover(void);

/**
 * @brief 同步写入寄存器选择字节及 1～255 个数据字节；沿用有界事件轮询，不在 ISR 调用。
 * EN: Synchronously write a register selector and 1..255 data bytes through bounded event
 *     polling; do not call from ISR.
 */
/*
 * 同步、主循环专用且不可重入；各等待有循环次数上限，非DMA后台传输。
 * Data指向至少指定字节数；读失败允许部分改写目标，写失败也可能已有字节送到器件。
 * 写路径最后请求STOP即返回，不额外确认STOP已在总线上完成；读路径由read_finish等待STOP收尾。
 * EN: Synchronous, main-loop-only and non-reentrant with loop-bounded waits, not background DMA.
 *     Buffers hold the requested count; failures may leave partial reads/writes. The write path
 *     returns after requesting STOP without confirming physical STOP completion, while
 *     read_finish waits for receive STOP cleanup.
 */
status_t HARD_I2C_WriteBytes(uint8_t SlaveAddress,
    uint8_t REG_Address,
    const uint8_t *Data,
    uint16_t NumByteToWrite);

/**
 * @brief 同步重复 START 读取 1～255 字节；地址传 7 位值左移一位，失败时缓冲可能已有部分数据。
 * EN: Synchronously read 1..255 bytes using repeated START and a left-shifted address; failures
 *     may leave a partial buffer.
 */
status_t HARD_I2C_ReadBytes(uint8_t SlaveAddress,
    uint8_t REG_Address,
    uint8_t *Data,
    uint16_t NumByteToRead);

#endif /* __BSP_IIC_H */
