#ifndef __COM_ERROR_H
#define __COM_ERROR_H

/* 独立的内存错误历史接口；当前正式调用链未接入，不与com_status去重缓存合并。 */

/**
 * @file    com_error.h
 * @brief   Lightweight in-memory error history. / 轻量级内存错误记录器。
 */

#include "stm32f10x.h"
#include "com_status.h"
#include "debug_config.h"
#include <stdio.h>

/** Retained records in the overwrite-on-full ring. / 环形日志保留记录数，写满后覆盖最旧记录。 */
#define ERR_LOG_SIZE 4

/** Error severity selected by the reporting module. / 上报模块指定的错误严重等级。 */
typedef enum
{
    ERR_LEVEL_INFO = 0,
    ERR_LEVEL_WARNING,
    ERR_LEVEL_ERROR,
    ERR_LEVEL_CRITICAL
} err_level_t;

/** BSP or driver module that reported an error. / 上报错误的BSP或驱动模块。 */
typedef enum
{
    MOD_NONE = 0,

    MOD_BSP_SYSTICK,
    MOD_BSP_GPIO,
    MOD_BSP_SPI,
    MOD_BSP_I2C,
    MOD_BSP_PWM,
    MOD_BSP_EXTI,
    MOD_BSP_ADC,

    MOD_DRV_FAN,
    MOD_DRV_LCD,
    MOD_DRV_INA3221,
    MOD_DRV_NTC
} mod_id_t;

/** Snapshot of one reported error. / 单条错误事件快照。 */
typedef struct
{
    uint32_t seq;        /**< Monotonic sequence. / 单调递增序号。 */

    err_level_t level;   /**< Severity. / 严重等级。 */
    mod_id_t module;     /**< Reporting module. / 上报模块。 */
    status_t status;     /**< Operation status. / 操作状态。 */

    uint32_t timestamp;  /**< Millisecond timestamp. / 毫秒时间戳。 */
    uint16_t line;       /**< Source line. / 源码行号。 */
    uint32_t detail;     /**< Module-defined detail. / 模块自定义附加信息。 */

    uint8_t valid;       /**< Nonzero when the slot is valid. / 非零表示记录有效。 */

} err_info_t;

/** @brief Reset records, indexes and counters. / 复位记录、索引及计数。 */
void error_manager_init(void);
/** @brief Append one record atomically. / 以原子方式追加一条错误记录。 */
void error_report(mod_id_t module, err_level_t level, status_t status, uint16_t line, uint32_t detail);
/** @brief Read a retained record; index 0 is newest. / 读取记录，索引0表示最新一条。 */
status_t error_get_record(uint8_t index, err_info_t *error_info);
/** @brief Clear retained records while preserving the lifetime total. / 清除记录但保留累计数量。 */
void error_clear(void);
/** @brief Return the number of currently retained records. / 返回当前保留记录数。 */
uint8_t error_get_count(void);
/** @brief Return whether an error has occurred since init/clear. / 返回初始化或清除后是否出现错误。 */
uint8_t error_get_flag(void);
/** @brief Return the lifetime number of reports. / 返回生命周期累计上报数。 */
uint32_t error_get_total_count(void);
/** @brief Copy the newest record into the caller's structure. / 复制最新错误记录。 */
status_t error_get_latest(err_info_t *error_info);


/** Capture the current source line automatically. / 自动记录当前源码行号。 */
#define ERROR_REPORT(module, level, status, detail) \
        error_report((module), (level), (status),  __LINE__, (detail))

#endif // __COM_ERROR_H
