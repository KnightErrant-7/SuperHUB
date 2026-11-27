/**
 * @file app_init.h
 * APP 软件初始化总入口。硬件初始化仍由 main 负责。
 * EN: APP software initialization entry; main retains hardware initialization ownership.
 */

#ifndef APP_INIT_H
#define APP_INIT_H

#include "stm32f10x.h"
#include "com_status.h"
#include "app_control.h"
#include "app_input.h"
#include "app_sensor.h"
#include "app_main.h"
#include "bsp_systick.h"

#include "ui_render.h"
#include "ui_core.h"

/*
 * main 提供的启动信息，APP 复制需要的数据。
 * EN: Startup information provided by main; APP copies the values it needs.
 */
typedef struct
{
    /*
     * Driver 启动结果只供诊断与查询，和 app_init 返回的软件初始化状态分开。
     * control_state 必须由 main 在完成硬件初始化/读取后完整提供。
     * EN: Driver startup status is separate from app_init software status. main supplies a
     *     complete control_state after hardware initialization/readback.
     */
    status_t driver_init_status;
    app_control_state_t control_state;
} app_init_params_t;

/**
 * @brief APP 软件初始化总入口，启动时调用一次。
 * 前置条件：BSP/Driver 初始化已由 main 执行。
 * 返回 APP 软件初始化结果，不代表全部硬件正常。
 * 不调用驱动初始化，不保证失败时回滚已初始化的模块。
 * main 不应再单独调用各 APP 模块 init。
 * EN: APP software initialization entry, once at startup after main initializes BSP/Driver.
 *     Return software initialization status, not proof of hardware health. Never initialize
 *     drivers here and do not promise rollback of modules initialized before a later failure.
 *     main must not separately initialize each APP module again.
 */
status_t app_init(const app_init_params_t *params);

#endif // APP_INIT_H