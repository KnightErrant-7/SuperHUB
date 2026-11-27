#ifndef UI_MODEL_H
#define UI_MODEL_H

/*
 * 把APP快照转换为显示状态；不访问实时硬件或修改控制状态。
 * EN: Convert APP snapshots into display values without accessing hardware or changing business
 *     state.
 */

#include "app_sensor.h"
#include "app_control.h"
#include "ui_draw.h"

/*
 * 一帧使用的APP状态副本。
 * renderer借用期间保持不变，不是另一套控制真值。
 * EN: The APP state copy used by one frame. Keep it immutable during the renderer loan; it is
 *     not an independent source of control truth.
 */
typedef struct
{
    app_sensor_snapshot_t sensor;
    app_control_state_t control;

    /*
     * 获取副本的状态与副本里的各项数据有效性分开保存。
     * 读取失败不能仅凭副本中某个旧数值推断整体仍然有效。
     * EN: Getter statuses are separate from per-value validity; an old value alone cannot
     *     establish snapshot validity after a failed read.
     */
    status_t sensor_status;
    status_t control_status;
} ui_model_t;

/**
 * @brief 顶部栏与控制中心共用的风扇图标模式状态：OFF灰色，AUTO/常开点亮。
 * 空指针、无效控制快照或非法模式返回UNKNOWN；不访问硬件，不修改model。
 * 该状态不代表风扇正在转动；输出百分比和运行标签应继续使用实际输出。
 * EN: Shared fan icon state for the top bar and control center: dim for OFF, lit for AUTO
 *     and always-on. NULL, unavailable control or an invalid mode returns UNKNOWN. No hardware
 *     access or model mutation. This is not running status; use actual output for labels/duty.
 */
ui_draw_switch_t ui_model_fan_icon_state(const ui_model_t *model);

/**
 * @brief 判断本帧NTC数据是否可显示。
 * 沿用当前Driver的0～100°C范围，不访问硬件。
 * 空指针返回APP_DISABLED。
 * EN: Test whether this frame's NTC value is displayable within the current Driver range 0..100
 *     Celsius. No hardware access; NULL returns APP_DISABLED.
 */
uint8_t ui_model_ntc_valid(const ui_model_t *model);

/**
 * @brief 从给定模型准备公共显示内容。
 * 输出拥有字符串，不保存model指针。
 * 不访问硬件、getter、时钟或页面管理状态。
 * 成功后调用方应保持输出不变，直到对应帧结束。
 * 失败不修改content。
 * EN: Prepare shared display content from the supplied model. Output owns its strings and never
 *     retains model pointers. No hardware, getters, clock or page-state access. Freeze
 *     successful output for its frame; failure leaves content unchanged.
 */
status_t ui_model_prepare_statusbar(const ui_model_t *model, ui_draw_statusbar_content_t *content);

#endif /* UI_MODEL_H */