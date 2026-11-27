#include "debug_config.h"

/* 串口日志入口实现；配置与宏在debug_config.h，主循环中输出前缀。 */
#include "bsp_systick.h"

#include <stdio.h>

uint8_t debug_log_begin(
    uint8_t level,
    const char *module)
{
#if DEBUG_ENABLE && DEBUG_LOG_ENABLE

    static const char level_code[] =
    {
        '?', 'E', 'W', 'I', 'D'
    };

    uint32_t tick_ms;

    if ((level == DEBUG_LOG_LEVEL_NONE) ||
        (level > DEBUG_LOG_LEVEL_DEBUG) ||
        (level > DEBUG_LOG_LEVEL_LIMIT))
    {
        return DEBUG_LOG_SWITCH_OFF;
    }

    /*
     * 中断及关中断区不进行格式化或等待串口。
     * 调用者应在主循环中记录事件。
     */
    if ((__get_IPSR() != 0U) ||
        (__get_PRIMASK() != 0U))
    {
        return DEBUG_LOG_SWITCH_OFF;
    }

    if (module == NULL)
    {
        module = "UNKNOWN";
    }

    tick_ms = bsp_systick_getTick();

    printf(
        "[%010lu][%c][%s] ",
        (unsigned long)tick_ms,
        level_code[level],
        module);

    return DEBUG_LOG_SWITCH_ON;

#else

    (void)level;
    (void)module;

    return DEBUG_LOG_SWITCH_OFF;

#endif
}