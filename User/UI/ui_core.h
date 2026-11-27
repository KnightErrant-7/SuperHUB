#ifndef UI_CORE_H
#define UI_CORE_H

/*
 * 页面管理和触摸路由：冻结模型、判断脏区、请求刷新及处理切页。
 * EN: Page management and touch routing: freeze models, compare dirty regions, schedule frames
 *     and coordinate navigation.
 */

#include <stdint.h>
#include "com_status.h"
#include "ui_page.h"
#include "ui_draw.h"
#include <stdio.h>

/**
 * @brief 启动时调用一次，内部初始化 ui_render 软件状态。
 * 不初始化硬件；重复调用返回 BUSY。
 * EN: Initialize UI software once at startup, including the renderer. No hardware initialization
 *     is performed; repeat calls return BUSY.
 */
status_t ui_core_init(void);

/**
 * @brief 合并页面请求。
 * OK 只表示受理，实际提交需等待旧帧安全结束。
 * 相同页面只请求刷新，不重复 enter/leave。
 * 未初始化返回 NO_DATA，非法 ID 返回 INVALID_PARAM。
 * EN: Coalesce page requests. OK means accepted; the actual switch waits for safe completion of
 *     the old frame. Requesting the current page redraws without enter/leave. Return NO_DATA
 *     before initialization or INVALID_PARAM for an invalid ID.
 */
status_t ui_core_request_page(ui_page_id_t page);

/**
 * @brief 合并刷新请求，不修改 renderer 正在使用的模型。
 * EN: Coalesce redraw requests without changing the model currently borrowed by the renderer.
 */
void ui_core_request_refresh(void);

/**
 * @brief app_main 取到触摸事件后调用一次。
 * 本函数不读取输入队列或 I2C。
 * 忽略事件、短滑和异常取消正常返回 OK。
 * EN: Called by app_main for one dequeued event. This function does not read the input queue or
 *     I2C. Ignored events, short swipes and cancelled gestures normally return OK.
 */
status_t ui_core_handle_touch(const app_touch_event_t *event);

/**
 * @brief APP 每轮主循环末尾调用。
 * 内部独占推进 renderer 和消费其结果。
 * EN: Called at the end of each APP main-loop iteration. This is the exclusive owner of renderer
 *     stepping and result consumption.
 */
void ui_core_step(void);

/**
 * @brief 当前已提交页；未初始化返回 UI_PAGE_COUNT。
 * EN: Return the currently committed page, or UI_PAGE_COUNT before initialization.
 */
ui_page_id_t ui_core_get_page(void);

/**
 * @brief APP_ENABLED：当前页首帧成功，且没有待切页面。
 * 普通数据刷新不清除此就绪状态。
 * EN: APP_ENABLED means the first frame succeeded and no different page is pending. Ordinary
 *     data refreshes do not clear readiness.
 */
uint8_t ui_core_is_ready(void);

#endif /* UI_CORE_H */