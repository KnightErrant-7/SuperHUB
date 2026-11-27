#include "com_error.h"
#include "bsp_systick.h"

/* Fixed-size circular storage for recent errors. / 保存近期错误的定长环形缓冲区。 */
static err_info_t s_error_log[ERR_LOG_SIZE];

static uint8_t s_error_next_index = 0;
static uint8_t s_error_count = 0;
static uint8_t s_error_flag = 0;

/* Lifetime count; error_clear() intentionally preserves it. / 生命周期累计数，清除记录时保留。 */
static uint32_t s_error_total_count = 0;

/** @brief Restore the manager to its power-on state. / 将错误管理器恢复为上电初始状态。 */
void error_manager_init(void)
{
    uint8_t i;
    
    for (i = 0; i < ERR_LOG_SIZE; i++)
    {
        s_error_log[i].valid = 0;
        s_error_log[i].seq = 0;
        s_error_log[i].level = ERR_LEVEL_INFO;
        s_error_log[i].module = MOD_NONE;
        s_error_log[i].status = STATUS_OK;
        s_error_log[i].timestamp = 0;
        s_error_log[i].line = 0;
        s_error_log[i].detail = 0;

    }

    s_error_next_index = 0;
    s_error_count = 0;
    s_error_flag = 0;
    s_error_total_count = 0;
}

/**
 * @brief Store an error atomically in the circular buffer.
 *        以原子方式将错误写入环形缓冲区。
 *
 * PRIMASK is restored on exit, preserving the caller's interrupt state.
 * 返回时恢复原PRIMASK，从而保持调用者原有的中断状态。
 */
void error_report(mod_id_t module, err_level_t level, status_t status, uint16_t line, uint32_t detail)
{
    uint32_t primask;
    uint8_t index;

    /* Enter a critical section so no partial record is observed. / 进入临界区，避免读取半更新记录。 */
    primask = __get_PRIMASK();
    __disable_irq();

    index = s_error_next_index;
    s_error_log[index].seq = s_error_total_count + 1;
    s_error_log[index].level = level;
    s_error_log[index].module = module;
    s_error_log[index].status = status;
    s_error_log[index].timestamp = bsp_systick_getTick();
    s_error_log[index].line = line;
    s_error_log[index].detail = detail;
    /* Publish validity only after every field is populated. / 全部字段写完后再标记有效。 */
    s_error_log[index].valid = 1;

    s_error_next_index ++;

    if (s_error_next_index >= ERR_LOG_SIZE)
    {
        s_error_next_index = 0;
    }

    if (s_error_count < ERR_LOG_SIZE)
    {
        s_error_count++;
    }

    s_error_total_count++;

    s_error_flag = 1;

    __set_PRIMASK(primask);

}

/** @brief Return the number of currently retained records. / 返回当前保留记录数。 */
uint8_t error_get_count(void)
{
    return s_error_count;
}

/** @brief Return whether an error has occurred since init/clear. / 返回初始化或清除后是否出现错误。 */
uint8_t error_get_flag(void)
{
    return s_error_flag;
}

/** @brief Return the lifetime number of reports. / 返回生命周期累计上报数。 */
uint32_t error_get_total_count(void)
{
    return s_error_total_count;
}

/** @brief Copy the newest record into the caller's structure. / 复制最新错误记录。 */
status_t error_get_latest(err_info_t *error_info)
{
    uint32_t primask;
    uint8_t index;

    if (error_info == 0)
    {
        return STATUS_INVALID_PARAM; 
    }

    if (s_error_count == 0)
    {
        return STATUS_NO_DATA; 
    }

    primask = __get_PRIMASK();
    __disable_irq();

    if (s_error_next_index == 0)
    {
        index = ERR_LOG_SIZE - 1;
    }
    else
    {
        index = s_error_next_index - 1;
    }

    if (s_error_log[index].valid == 0)
    {
        __set_PRIMASK(primask);
        return STATUS_NO_DATA; 
    }

    *error_info = s_error_log[index];

    __set_PRIMASK(primask);

    return STATUS_OK;
}

/**
 * @brief Copy a retained record using newest-first indexing.
 *        按从新到旧的索引顺序复制记录。
 */
status_t error_get_record(uint8_t index, err_info_t *error_info)
{
    uint32_t primask;
    uint8_t actual_index;

    if (error_info == 0)
    {
        return STATUS_INVALID_PARAM; 
    }

    if (index >= s_error_count)
    {
        return STATUS_INVALID_PARAM; 
    }

    primask = __get_PRIMASK();
    __disable_irq();

    if(s_error_next_index >= (index + 1))
    {
        actual_index = s_error_next_index - (index + 1);
    }
    else
    {
        actual_index = ERR_LOG_SIZE + s_error_next_index - (index + 1);
    }

    if (s_error_log[actual_index].valid == 0)
    {
        __set_PRIMASK(primask);
        return STATUS_NO_DATA; 
    }

    *error_info = s_error_log[actual_index];

    __set_PRIMASK(primask);

    return STATUS_OK;
}

/**
 * @brief Clear retained records and active flag, preserving lifetime total.
 *        清除当前记录及活动标志，但保留生命周期累计数。
 */
void error_clear(void)
{
    uint32_t primask;
    uint8_t i;

    primask = __get_PRIMASK();
    __disable_irq();

    for (i = 0; i < ERR_LOG_SIZE; i++)
    {
        s_error_log[i].valid = 0;
        s_error_log[i].seq = 0;
        s_error_log[i].level = ERR_LEVEL_INFO;
        s_error_log[i].module = MOD_NONE;
        s_error_log[i].status = STATUS_OK;
        s_error_log[i].timestamp = 0;
        s_error_log[i].line = 0;
        s_error_log[i].detail = 0;
    }

    s_error_next_index = 0;
    s_error_count = 0;
    s_error_flag = 0;

    __set_PRIMASK(primask);
}
