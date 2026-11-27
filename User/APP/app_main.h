/**
 * @file app_main.h
 * 裸机主循环协调与业务事件路由，诊断副本不参与控制。
 * EN: Bare-metal main-loop coordination and business routing; diagnostic copies never drive
 *     control.
 */

#ifndef APP_MAIN_H
#define APP_MAIN_H

#include "stm32f10x.h"
#include "bsp_systick.h"
#include "drv_init.h"
#include "app_init.h"
#include "debug_config.h"
#include "com_status.h"
#include "app_config.h"
#include "bsp_exti.h"

/**
 * @brief 初始化 APP 入口的软件状态，保存外部驱动初始化结果。
 * BSP/Driver 已由 main 初始化，本函数不初始化硬件。
 * 仅在主循环上下文调用。
 * 首次软件初始化成功返回 STATUS_OK，重复调用返回 STATUS_BUSY。
 * 硬件初始化结果通过 app_main_get_init_status 独立查询。
 * EN: Initialize the APP entry's software state and retain the external Driver initialization
 *     result. main already initialized BSP/Driver. Main-loop-only; first initialization returns
 *     OK and repeated calls BUSY. Query hardware startup status separately through
 *     app_main_get_init_status.
 */
status_t app_main_init(status_t init_status);

/**
 * @brief 推进一次APP主循环；初始化前不执行工作，不从ISR调用。
 * 协调输入、采集、控制、UI和诊断；BSP/Driver启动初始化仍由main负责。
 * 输入/采集I2C调用返回后，按门限和冷却统一安排一次运行恢复，冷却不暂停其他任务。
 * 总线恢复OK仅表示线路/外设就绪，各器件还需后续真实通讯成功确认。
 * EN: Advance cooperative tasks after initialization, in the main loop only. Startup hardware
 *     initialization stays in main. Once input/acquisition I2C calls return, schedule at most one
 *     runtime recovery under its threshold/cooldown. Other tasks continue, and bus readiness
 *     still requires successful device I/O to confirm communication.
 */
void app_main_step(void);

/**
 * @brief 获取初次驱动初始化结果。
 * 初始化前返回 STATUS_NO_DATA。
 * 此结果不是器件实时健康状态。
 * EN: Return the initial Driver startup result, or NO_DATA before initialization. It is not
 *     current device health.
 */
status_t app_main_get_init_status(void);

#endif /* APP_MAIN_H */