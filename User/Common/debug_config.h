#ifndef __DEBUG_CONFIG_H__
#define __DEBUG_CONFIG_H__

#include "stm32f10x.h"
#include "bsp_usart.h"

/*
 * 统一串口日志配置：总开关/等级 → 模块 → 输出内容/周期 → 追踪 → 校验 → 接口。
 * 所有时间单位为ms；只控制诊断输出，不改变采集、调速或UI调度周期。
 * 保留APP_*、UI_DEBUG_*等已有宏名，定义入口统一到本文件，不在多处各设一份。
 * DEBUG_LOG_E/W/I/D是输出接口，debug_config.c实现前缀与上下文检查。
 * 注释中的数值说明保留的默认值；修改后以实际宏值为准。
 */

/* ==================== 0. 固定开关与等级编码（不修改） ==================== */

#define DEBUG_LOG_SWITCH_OFF                           0U

#define DEBUG_LOG_SWITCH_ON                            1U

#define DEBUG_LOG_LEVEL_NONE                           0U

#define DEBUG_LOG_LEVEL_ERROR                          1U

#define DEBUG_LOG_LEVEL_WARNING                        2U

#define DEBUG_LOG_LEVEL_INFO                           3U

#define DEBUG_LOG_LEVEL_DEBUG                          4U


/* ==================== 1. 总开关与输出等级（常用） ==================== */

/* 调试串口初始化及日志总前提；OFF时BSP不初始化诊断USART。 */
#define DEBUG_ENABLE                                   DEBUG_LOG_SWITCH_ON

/* 串口日志总输出；不替代串口硬件初始化开关。 */
#define DEBUG_LOG_ENABLE                               DEBUG_LOG_SWITCH_ON

/* 当前保留DEBUG级别：E/W/I/D；日常可选INFO，数值越大内容越详细。 */
#define DEBUG_LOG_LEVEL_LIMIT                          DEBUG_LOG_LEVEL_WARNING


/* ==================== 2. 模块输出（常用） ==================== */

/* 只控制该模块的I/D；W/E仍由总开关和等级控制。 */
#define DEBUG_LOG_BOOT_ENABLE                          DEBUG_LOG_SWITCH_ON

/* 只控制该模块的I/D；W/E仍由总开关和等级控制。 */
#define DEBUG_LOG_COMMON_ENABLE                        DEBUG_LOG_SWITCH_ON

/* 只控制该模块的I/D；W/E仍由总开关和等级控制。 */
#define DEBUG_LOG_BSP_I2C_ENABLE                       DEBUG_LOG_SWITCH_ON

/* 只控制该模块的I/D；W/E仍由总开关和等级控制。 */
#define DEBUG_LOG_BSP_SPI_ENABLE                       DEBUG_LOG_SWITCH_ON

/* 只控制该模块的I/D；W/E仍由总开关和等级控制。 */
#define DEBUG_LOG_BSP_ADC_ENABLE                       DEBUG_LOG_SWITCH_ON

/* 只控制该模块的I/D；W/E仍由总开关和等级控制。 */
#define DEBUG_LOG_DRV_LCD_ENABLE                       DEBUG_LOG_SWITCH_ON

/* 只控制该模块的I/D；W/E仍由总开关和等级控制。 */
#define DEBUG_LOG_DRV_INA3221_ENABLE                   DEBUG_LOG_SWITCH_ON

/* 只控制该模块的I/D；W/E仍由总开关和等级控制。 */
#define DEBUG_LOG_APP_INPUT_ENABLE                     DEBUG_LOG_SWITCH_ON

/* 只控制该模块的I/D；W/E仍由总开关和等级控制。 */
#define DEBUG_LOG_APP_SENSOR_ENABLE                    DEBUG_LOG_SWITCH_ON

/* 只控制该模块的I/D；W/E仍由总开关和等级控制。 */
#define DEBUG_LOG_APP_CONTROL_ENABLE                   DEBUG_LOG_SWITCH_ON

/* 只控制该模块的I/D；W/E仍由总开关和等级控制。 */
#define DEBUG_LOG_APP_MAIN_ENABLE                      DEBUG_LOG_SWITCH_ON

/* 只控制该模块的I/D；W/E仍由总开关和等级控制。 */
#define DEBUG_LOG_UI_CORE_ENABLE                       DEBUG_LOG_SWITCH_ON

/* 只控制该模块的I/D；W/E仍由总开关和等级控制。 */
#define DEBUG_LOG_UI_RENDER_ENABLE                     DEBUG_LOG_SWITCH_ON


/* ==================== 3. 输出内容与周期（常用） ==================== */

/* APP周期测量明细开关；还需DEBUG等级和APP_SENSOR模块开启。 */
#define APP_SENSOR_DEBUG_ENABLE                        DEBUG_LOG_SWITCH_ON

/* 每2000ms启动一组五路打印，不是行间隔，也不改变INA采集周期。 */
#define APP_SENSOR_DEBUG_PORT_PERIOD_MS                2000U

/* NTC周期明细间隔1000ms；端口整组打印中延后补报。 */
#define APP_SENSOR_DEBUG_NTC_PERIOD_MS                 1000U

/* 风扇周期状态及亮度日志合并间隔1000ms。 */
#define DEBUG_LOG_STATUS_PERIOD_MS                     1000U

/* UI帧统计开关；还需DEBUG等级、UI_RENDER模块，错误日志另行保留。 */
#define UI_DEBUG_ENABLE                                DEBUG_LOG_SWITCH_ON

/* 正常UI帧统计最小打印间隔1000ms；不决定实际刷新间隔。 */
#define DEBUG_LOG_FRAME_PERIOD_MS                      1000U

/* 持续故障摘要/相同位置报告合并间隔5000ms；首次故障立即记录。 */
#define DEBUG_LOG_REPEAT_PERIOD_MS                     5000U

/* APP运行心跳，当前关闭；不是业务调度使能。 */
#define APP_DEBUG_HEARTBEAT_ENABLE                     DEBUG_LOG_SWITCH_OFF

/* 心跳开启后的打印间隔1000ms。 */
#define APP_DEBUG_HEARTBEAT_PERIOD_MS                  1000U


/* ==================== 4. 详细追踪（高级，默认关闭） ==================== */

/* DMA/寄存器/原始触摸细节；还需DEBUG等级和对应模块。 */
#define DEBUG_LOG_IO_TRACE_ENABLE                      DEBUG_LOG_SWITCH_OFF

/* 逐层返回路径追踪，默认只传播状态；还需COMMON模块。 */
#define DEBUG_LOG_RETURN_TRACE_ENABLE                  DEBUG_LOG_SWITCH_OFF

/* 原U4端口候选诊断；还需DEBUG等级及APP_SENSOR模块。 */
#define DEBUG_LOG_APP_SENSOR_TRACE_ENABLE              DEBUG_LOG_SWITCH_OFF


/* ==================== 5. 编译期检查（通常无需修改） ==================== */

#if (DEBUG_LOG_REPEAT_PERIOD_MS == 0U) || \
    (DEBUG_LOG_REPEAT_PERIOD_MS > 0x7FFFFFFFU)
#error "Invalid debug repeat period"
#endif

#if (DEBUG_LOG_APP_SENSOR_TRACE_ENABLE != DEBUG_LOG_SWITCH_OFF) && \
    (DEBUG_LOG_APP_SENSOR_TRACE_ENABLE != DEBUG_LOG_SWITCH_ON)
#error "Invalid sensor trace switch"
#endif

#if (DEBUG_LOG_STATUS_PERIOD_MS == 0U) || \
    (DEBUG_LOG_STATUS_PERIOD_MS > 0x7FFFFFFFU) || \
    (DEBUG_LOG_FRAME_PERIOD_MS == 0U) || \
    (DEBUG_LOG_FRAME_PERIOD_MS > 0x7FFFFFFFU)
#error "Invalid debug status period"
#endif

#if ((DEBUG_LOG_IO_TRACE_ENABLE != DEBUG_LOG_SWITCH_OFF) && \
     (DEBUG_LOG_IO_TRACE_ENABLE != DEBUG_LOG_SWITCH_ON)) || \
    ((DEBUG_LOG_RETURN_TRACE_ENABLE != DEBUG_LOG_SWITCH_OFF) && \
     (DEBUG_LOG_RETURN_TRACE_ENABLE != DEBUG_LOG_SWITCH_ON))
#error "Invalid debug trace switch"
#endif

#if ((DEBUG_ENABLE != DEBUG_LOG_SWITCH_OFF) && \
     (DEBUG_ENABLE != DEBUG_LOG_SWITCH_ON)) || \
    ((DEBUG_LOG_ENABLE != DEBUG_LOG_SWITCH_OFF) && \
     (DEBUG_LOG_ENABLE != DEBUG_LOG_SWITCH_ON))
#error "Invalid debug master switch"
#endif

#if DEBUG_LOG_LEVEL_LIMIT > DEBUG_LOG_LEVEL_DEBUG
#error "Invalid debug log level"
#endif

#if APP_DEBUG_HEARTBEAT_ENABLE && \
    ((APP_DEBUG_HEARTBEAT_PERIOD_MS == 0U) || \
     (APP_DEBUG_HEARTBEAT_PERIOD_MS > 0x7FFFFFFFU))
#error "Invalid APP heartbeat period"
#endif

#if APP_SENSOR_DEBUG_ENABLE && \
    ((APP_SENSOR_DEBUG_PORT_PERIOD_MS == 0U) || \
     (APP_SENSOR_DEBUG_PORT_PERIOD_MS > 0x7FFFFFFFU))
#error "Invalid sensor debug period"
#endif

#if APP_SENSOR_DEBUG_ENABLE && \
    ((APP_SENSOR_DEBUG_NTC_PERIOD_MS == 0U) || \
     (APP_SENSOR_DEBUG_NTC_PERIOD_MS > 0x7FFFFFFFU))
#error "Invalid NTC debug period"
#endif

#if ((APP_DEBUG_HEARTBEAT_ENABLE != DEBUG_LOG_SWITCH_OFF) && (APP_DEBUG_HEARTBEAT_ENABLE != DEBUG_LOG_SWITCH_ON)) || \
    ((APP_SENSOR_DEBUG_ENABLE != DEBUG_LOG_SWITCH_OFF) && (APP_SENSOR_DEBUG_ENABLE != DEBUG_LOG_SWITCH_ON)) || \
    ((UI_DEBUG_ENABLE != DEBUG_LOG_SWITCH_OFF) && (UI_DEBUG_ENABLE != DEBUG_LOG_SWITCH_ON)) || \
    ((DEBUG_LOG_BOOT_ENABLE != DEBUG_LOG_SWITCH_OFF) && (DEBUG_LOG_BOOT_ENABLE != DEBUG_LOG_SWITCH_ON)) || \
    ((DEBUG_LOG_COMMON_ENABLE != DEBUG_LOG_SWITCH_OFF) && (DEBUG_LOG_COMMON_ENABLE != DEBUG_LOG_SWITCH_ON)) || \
    ((DEBUG_LOG_BSP_I2C_ENABLE != DEBUG_LOG_SWITCH_OFF) && (DEBUG_LOG_BSP_I2C_ENABLE != DEBUG_LOG_SWITCH_ON)) || \
    ((DEBUG_LOG_BSP_SPI_ENABLE != DEBUG_LOG_SWITCH_OFF) && (DEBUG_LOG_BSP_SPI_ENABLE != DEBUG_LOG_SWITCH_ON)) || \
    ((DEBUG_LOG_BSP_ADC_ENABLE != DEBUG_LOG_SWITCH_OFF) && (DEBUG_LOG_BSP_ADC_ENABLE != DEBUG_LOG_SWITCH_ON)) || \
    ((DEBUG_LOG_DRV_LCD_ENABLE != DEBUG_LOG_SWITCH_OFF) && (DEBUG_LOG_DRV_LCD_ENABLE != DEBUG_LOG_SWITCH_ON)) || \
    ((DEBUG_LOG_DRV_INA3221_ENABLE != DEBUG_LOG_SWITCH_OFF) && (DEBUG_LOG_DRV_INA3221_ENABLE != DEBUG_LOG_SWITCH_ON)) || \
    ((DEBUG_LOG_APP_INPUT_ENABLE != DEBUG_LOG_SWITCH_OFF) && (DEBUG_LOG_APP_INPUT_ENABLE != DEBUG_LOG_SWITCH_ON)) || \
    ((DEBUG_LOG_APP_SENSOR_ENABLE != DEBUG_LOG_SWITCH_OFF) && (DEBUG_LOG_APP_SENSOR_ENABLE != DEBUG_LOG_SWITCH_ON)) || \
    ((DEBUG_LOG_APP_CONTROL_ENABLE != DEBUG_LOG_SWITCH_OFF) && (DEBUG_LOG_APP_CONTROL_ENABLE != DEBUG_LOG_SWITCH_ON)) || \
    ((DEBUG_LOG_APP_MAIN_ENABLE != DEBUG_LOG_SWITCH_OFF) && (DEBUG_LOG_APP_MAIN_ENABLE != DEBUG_LOG_SWITCH_ON)) || \
    ((DEBUG_LOG_UI_CORE_ENABLE != DEBUG_LOG_SWITCH_OFF) && (DEBUG_LOG_UI_CORE_ENABLE != DEBUG_LOG_SWITCH_ON)) || \
    ((DEBUG_LOG_UI_RENDER_ENABLE != DEBUG_LOG_SWITCH_OFF) && (DEBUG_LOG_UI_RENDER_ENABLE != DEBUG_LOG_SWITCH_ON))
#error "Invalid debug content/module switch"
#endif

/* ==================== 6. 日志输出接口（不是配置项） ==================== */

/*
 * 检查是否允许输出，并打印时间、等级和模块前缀。
 *
 * 仅允许主循环且中断开放时调用。
 * 返回ON表示调用者可以继续输出正文及CRLF；
 * 返回OFF时不输出，正文参数也不应求值。
 *
 * 一般通过DEBUG_LOG_E/W/I/D调用，不直接调用本函数。
 * 正文格式使用字符串字面量，不使用浮点格式。
 * 串口仍为同步发送，会占用主循环时间。
 */
uint8_t debug_log_begin(
    uint8_t level,
    const char *module);

/* 内部宏：module使用BOOT、APP_SENSOR等标记。 */
#define DEBUG_LOG_MODULE_SWITCH_(module) \
    DEBUG_LOG_##module##_ENABLE

#define DEBUG_LOG_MODULE_SWITCH(module) \
    DEBUG_LOG_MODULE_SWITCH_(module)

#define DEBUG_LOG_EMIT(level, module, ...) \
    do \
    { \
        if (debug_log_begin((level), #module) \
            == DEBUG_LOG_SWITCH_ON) \
        { \
            printf(__VA_ARGS__); \
            printf("\r\n"); \
        } \
    } while (0)

/* 错误、警告不受普通模块开关屏蔽。 */
#if DEBUG_ENABLE && DEBUG_LOG_ENABLE && \
    (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_ERROR)

#define DEBUG_LOG_E(module, ...) \
    DEBUG_LOG_EMIT(DEBUG_LOG_LEVEL_ERROR, module, __VA_ARGS__)

#else
#define DEBUG_LOG_E(module, ...) do { } while (0)
#endif

#if DEBUG_ENABLE && DEBUG_LOG_ENABLE && \
    (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_WARNING)

#define DEBUG_LOG_W(module, ...) \
    DEBUG_LOG_EMIT(DEBUG_LOG_LEVEL_WARNING, module, __VA_ARGS__)

#else
#define DEBUG_LOG_W(module, ...) do { } while (0)
#endif

#if DEBUG_ENABLE && DEBUG_LOG_ENABLE && \
    (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_INFO)

#define DEBUG_LOG_I(module, ...) \
    do \
    { \
        if (DEBUG_LOG_MODULE_SWITCH(module) == DEBUG_LOG_SWITCH_ON) \
        { \
            DEBUG_LOG_EMIT(DEBUG_LOG_LEVEL_INFO, module, __VA_ARGS__); \
        } \
    } while (0)

#else
#define DEBUG_LOG_I(module, ...) do { } while (0)
#endif

#if DEBUG_ENABLE && DEBUG_LOG_ENABLE && \
    (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_DEBUG)

#define DEBUG_LOG_D(module, ...) \
    do \
    { \
        if (DEBUG_LOG_MODULE_SWITCH(module) == DEBUG_LOG_SWITCH_ON) \
        { \
            DEBUG_LOG_EMIT(DEBUG_LOG_LEVEL_DEBUG, module, __VA_ARGS__); \
        } \
    } while (0)

#else
#define DEBUG_LOG_D(module, ...) do { } while (0)
#endif

/* 工程诊断统一使用DEBUG_LOG_E/W/I/D，正文不带换行。 */

#endif /* __DEBUG_CONFIG_H__ */