#ifndef __COM_STATUS_H
#define __COM_STATUS_H

/* 公共状态码、返回传播及串口报告；报告去重不等于内存错误历史。 */

/** @file com_status.h
 *  @brief Common statuses and error-propagation helpers. / 通用状态及错误传播辅助宏。 */

#include "debug_config.h"

/** Unified BSP/driver return status. / BSP层及驱动层统一返回状态。 */
typedef enum
{
    /* General results. / 通用结果。 */
    STATUS_OK = 0,
    STATUS_ERROR = 1,
    STATUS_BUSY = 2,
    STATUS_TIMEOUT = 3,
    STATUS_INVALID_PARAM = 4,
    STATUS_NO_DATA = 5,
    STATUS_COMMUNICATION_ERROR = 6,

    /* I2C-specific protocol-stage errors. / I2C协议阶段专用错误。 */
    STATUS_I2C_BASE = 100,
    I2C_STATUS_ERR_BUSY = STATUS_I2C_BASE + 1,
    I2C_STATUS_ERR_TIMEOUT = STATUS_I2C_BASE + 2,
    I2C_STATUS_ERR_NACK = STATUS_I2C_BASE + 3,
    I2C_STATUS_ERR_BUS = STATUS_I2C_BASE + 4,
    I2C_STATUS_ERR_EV1 = STATUS_I2C_BASE + 5,
    I2C_STATUS_ERR_EV2 = STATUS_I2C_BASE + 6,
    I2C_STATUS_ERR_EV3 = STATUS_I2C_BASE + 7,
    I2C_STATUS_ERR_EV3_2 = STATUS_I2C_BASE + 8,
    I2C_STATUS_ERR_EV4 = STATUS_I2C_BASE + 9,
    I2C_STATUS_ERR_EV5 = STATUS_I2C_BASE + 10,
    I2C_STATUS_ERR_EV6 = STATUS_I2C_BASE + 11,
    I2C_STATUS_ERR_EV7 = STATUS_I2C_BASE + 12,
    I2C_STATUS_ERR_EV8 = STATUS_I2C_BASE + 13,
    I2C_STATUS_ERR_EV8_2 = STATUS_I2C_BASE + 14
} status_t;

/** @brief Convert a status to a constant diagnostic string. / 将状态转换为固定诊断字符串。 */
const char *status_to_string(status_t status);

/*
 * 主循环异常出口：同一调用位置、相同状态按故障摘要间隔限频。
 * 不改变状态码，不吞掉BUSY/NO_DATA；是否属于异常由调用者决定。
 * 固定4项诊断缓存，冲突时允许提前再次输出，不影响业务返回。
 */
void com_status_report(status_t status, const char *file, uint32_t line);

#if DEBUG_LOG_RETURN_TRACE_ENABLE
#define COM_STATUS_TRACE(status) \
    DEBUG_LOG_D(COMMON, "return file=%s line=%u status=%s", \
        __FILE__, (unsigned int)__LINE__, status_to_string(status))
#else
#define COM_STATUS_TRACE(status) do { } while (0)
#endif

/* 失败只传播；可选D追踪，最终由处理模块或REPORT报告。 */
#define RETURN_IF_ERROR(expr) \
    do \
    { \
        status_t _ret = (expr); \
        if (_ret != STATUS_OK) \
        { \
            COM_STATUS_TRACE(_ret); \
            return _ret; \
        } \
    } while (0)

/* 表达式仍只执行一次，失败时报告但不返回。 */
#define REPORT_IF_ERROR(expr) \
    do \
    { \
        status_t _ret = (expr); \
        if (_ret != STATUS_OK) \
        { \
            com_status_report(_ret, __FILE__, (uint32_t)__LINE__); \
        } \
    } while (0)

#endif /* __COM_STATUS_H */
