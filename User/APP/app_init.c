/**
 * @file app_init.c
 * APP 软件初始化总入口。硬件初始化仍由 main 负责。
 * EN: APP software initialization entry; main retains hardware initialization ownership.
 */

#include "app_init.h"

/**
 * @brief 统一建立 APP 与 UI 软件状态，最后允许业务入口步进。
 * EN: Initialize APP/UI software state before enabling the main business step.
 */
status_t app_init(const app_init_params_t *params)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (params == NULL)
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 硬件已由 main 初始化；这里仅按依赖顺序建立软件状态。
     * 任一模块失败立即返回，之前已初始化的模块不会自动回滚。
     * EN: main already initialized hardware. Establish software dependencies in order; return on
     *     failure without rolling back earlier modules.
     */
    RETURN_IF_ERROR(app_control_init(&params->control_state));
    RETURN_IF_ERROR(app_input_init());
    RETURN_IF_ERROR(app_sensor_init(bsp_systick_getTick()));
    RETURN_IF_ERROR(ui_core_init());

    /*
     * 全部软件模块准备好后才允许 app_main_step 运行。
     * 传入的硬件启动状态只独立保存，不等同于本函数的软件初始化返回值。
     * EN: Enable app_main_step only after software modules are ready. Preserve the supplied
     *     hardware startup result separately from this software initialization outcome.
     */
    return app_main_init(params->driver_init_status);
}