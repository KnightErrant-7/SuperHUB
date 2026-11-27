#include "com_status.h"
#include "bsp_systick.h"

void com_status_report(status_t status, const char *file, uint32_t line)
{
#if DEBUG_ENABLE && DEBUG_LOG_ENABLE && \
    (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_ERROR)
    typedef struct
    {
        const char *file;
        uint32_t line;
        uint32_t last_ms;
        status_t status;
        uint16_t suppressed;
    } report_entry_t;

    static report_entry_t entries[4];
    static uint8_t next;
    report_entry_t *entry = NULL;
    const char *name;
    const char *cursor;
    uint32_t now_ms;
    uint8_t i;

    if ((status == STATUS_OK) || (file == NULL) ||
        (__get_IPSR() != 0U) || (__get_PRIMASK() != 0U))
    {
        return;
    }

    now_ms = bsp_systick_getTick();
    for (i = 0U; i < 4U; ++i)
    {
        if ((entries[i].file == file) && (entries[i].line == line))
        {
            entry = &entries[i];
            break;
        }
    }

    if (entry == NULL)
    {
        entry = &entries[next];
        next = (uint8_t)((next + 1U) % 4U);
        entry->file = file;
        entry->line = line;
        entry->status = STATUS_OK;
        entry->suppressed = 0U;
    }

    if ((entry->status == status) &&
        ((uint32_t)(now_ms - entry->last_ms) < DEBUG_LOG_REPEAT_PERIOD_MS))
    {
        if (entry->suppressed < 0xFFFFU)
        {
            ++entry->suppressed;
        }
        return;
    }

    /* 保留定位信息，只打印文件名，减少串口行长度。 */
    name = file;
    for (cursor = file; *cursor != '\0'; ++cursor)
    {
        if ((*cursor == '/') || (*cursor == '\\'))
        {
            name = cursor + 1;
        }
    }

    DEBUG_LOG_E(COMMON, "file=%s line=%lu status=%s suppressed=%u",
        name, (unsigned long)line, status_to_string(status),
        (unsigned int)entry->suppressed);

    entry->status = status;
    entry->last_ms = now_ms;
    entry->suppressed = 0U;
#else
    (void)status;
    (void)file;
    (void)line;
#endif
}

/**
 * @brief Convert a status code to a readable name for debug output.
 *        将状态码转换为便于调试输出的可读名称。
 */
const char *status_to_string(status_t status)
{
    switch (status)
    {
        /* General statuses. / 通用状态。 */
        case STATUS_OK:
            return "STATUS_OK";
        case STATUS_ERROR:
            return "STATUS_ERROR";
        case STATUS_BUSY:
            return "STATUS_BUSY";
        case STATUS_TIMEOUT:
            return "STATUS_TIMEOUT";
        case STATUS_INVALID_PARAM:
            return "STATUS_INVALID_PARAM";
        case STATUS_NO_DATA:
            return "STATUS_NO_DATA";
        case STATUS_COMMUNICATION_ERROR:
            return "STATUS_COMMUNICATION_ERROR";    

        /* I2C-specific statuses. / I2C专用状态。 */
        case I2C_STATUS_ERR_BUSY:
            return "I2C_STATUS_ERR_BUSY";
        case I2C_STATUS_ERR_TIMEOUT:
            return "I2C_STATUS_ERR_TIMEOUT";
        case I2C_STATUS_ERR_NACK:
            return "I2C_STATUS_ERR_NACK";
        case I2C_STATUS_ERR_BUS:
            return "I2C_STATUS_ERR_BUS";
        case I2C_STATUS_ERR_EV1:
            return "I2C_STATUS_ERR_EV1";
        case I2C_STATUS_ERR_EV2:
            return "I2C_STATUS_ERR_EV2";
        case I2C_STATUS_ERR_EV3:
            return "I2C_STATUS_ERR_EV3";
        case I2C_STATUS_ERR_EV3_2:
            return "I2C_STATUS_ERR_EV3_2";
        case I2C_STATUS_ERR_EV4:
            return "I2C_STATUS_ERR_EV4";
        case I2C_STATUS_ERR_EV5:
            return "I2C_STATUS_ERR_EV5";
        case I2C_STATUS_ERR_EV6:
            return "I2C_STATUS_ERR_EV6";
        case I2C_STATUS_ERR_EV7:
            return "I2C_STATUS_ERR_EV7";
        case I2C_STATUS_ERR_EV8:
            return "I2C_STATUS_ERR_EV8";
        case I2C_STATUS_ERR_EV8_2:
            return "I2C_STATUS_ERR_EV8_2";    
            
        /* Preserve useful output for future unknown values. / 为未知状态保留可读输出。 */
        default:
            return "UNKNOWN_STATUS";
    }
}
