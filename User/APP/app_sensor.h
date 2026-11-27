/**
 * @file app_sensor.h
 * INA 分步整轮采集与独立 NTC ADC 批次，统一有效性与端口状态。
 * EN: Incremental INA rounds and independent NTC ADC batches with validity and usage estimates.
 */

#ifndef APP_SENSOR_H
#define APP_SENSOR_H

#include "stm32f10x.h"
#include "com_status.h"
#include "app_config.h"
#include "bsp_init.h"
#include "drv_init.h"

/*
 * 物理端口编号；UP/DW 是 INA 芯片标签。
 * EN: Physical port IDs; UP/DW are INA board labels.
 */
typedef enum
{
    APP_PORT_DOWN_USB_A_VERTICAL = 0, /* UP CH1 */
    APP_PORT_DOWN_USB_C_HORIZONTAL,   /* UP CH2 */
    APP_PORT_UP_USB_C_VERTICAL,       /* DW CH1 */
    APP_PORT_DOWN_USB_A_HORIZONTAL,   /* DW CH2 */
    APP_PORT_DOWN_USB_C_VERTICAL,     /* DW CH3 */

    APP_PORT_COUNT
} app_port_id_t;

typedef enum
{
    APP_INA_UP = 0,
    APP_INA_DW,

    APP_INA_COUNT
} app_ina_device_id_t;

typedef enum
{
    APP_SENSOR_RATE_FAST = 0,
    APP_SENSOR_RATE_SLOW
} app_sensor_rate_t;

/*
 * 电流估计的使用状态，不代表 USB 枚举或物理连接结果。
 * EN: Current-based usage estimate, not USB enumeration or proof of physical connection.
 */
typedef enum
{
    APP_PORT_USAGE_UNKNOWN = 0,
    APP_PORT_USAGE_IDLE,
    APP_PORT_USAGE_ACTIVE
} app_port_usage_t;

/*
 * 单端口测量；数值保留方向，功率单位为 mW。
 * EN: Signed measurements in mV/mA/mW retain current/power direction.
 */
typedef struct
{
    int16_t voltage_mv;
    int16_t current_ma;
    int32_t power_mw;

    /*
     * 最后成功读取所在主循环的时间，单位 ms。
     * 不是 INA 内部转换时刻。
     * EN: Main-loop timestamp of the last complete successful read, in milliseconds; not the
     *     INA's internal conversion time.
     */
    uint32_t last_success_ms;

    status_t last_status;

    /*
     * 是否曾经成功取得完整 V/I。
     * EN: Whether a complete V/I sample has ever succeeded.
     */
    uint8_t has_value;

    /*
     * 最近读取成功，且数据未过期。
     * EN: The latest read succeeded and its data remains fresh.
     */
    uint8_t valid;

    app_port_usage_t usage;

    /*
     * 每次确认 IDLE -> ACTIVE 后递增，允许自然回绕。
     * 初始/故障恢复后的 UNKNOWN -> ACTIVE 不递增。
     * 后续唤醒逻辑可比较序号是否变化，不按 ACTIVE 电平反复唤醒。
     * EN: Increment on confirmed IDLE-to-ACTIVE only, allowing wraparound. Initial/recovered
     *     UNKNOWN-to-ACTIVE does not increment. Consumers compare sequence changes rather than
     *     waking repeatedly on an ACTIVE level.
     */
    uint32_t activation_sequence;

} app_sensor_port_t;

/*
 * 每颗 INA 的完整一轮通讯状态。
 * EN: Per-INA communication outcome for a complete software round.
 */
typedef struct
{
    /*
     * 本轮首个错误，全成功则为 OK。
     * EN: First error in the round, or OK if all required channels succeeded.
     */
    status_t last_status;

    /*
     * 在配置门限处饱和。
     * EN: Saturate at the configured failure threshold.
     */
    uint8_t consecutive_failures;
    uint8_t alarm_active;
} app_sensor_ina_t;

/*
 * 数值及成功时间仅在完整换算成功后更新。
 * 失败时保留历史值，通过last_status和valid判断能否使用。
 * EN: Replace numbers and success time only after complete conversion succeeds. On failure
 *     retain history and use last_status/valid to decide whether it is usable.
 */
typedef struct
{
    uint16_t adc_average;
    uint16_t resistance_ohm;

    /*
     * 单位0.1°C，沿用现有Driver的0～100°C范围。
     * EN: Temperature in 0.1 Celsius units, retaining the Driver range 0..100 Celsius.
     */
    uint16_t temperature_decic;

    /*
     * 最后成功批次的BSP完成确认时间，单位ms。
     * EN: BSP-confirmed completion time of the last successful batch, in milliseconds.
     */
    uint32_t last_success_ms;

    /*
     * 每发布一次成功或失败结果递增，等待和纯过期不递增。
     * EN: Increment for each published success/failure, not for waiting or freshness-only
     *     expiration.
     */
    uint32_t sequence;

    status_t last_status;
    uint8_t has_value;
    uint8_t valid;
} app_sensor_ntc_t;

typedef struct
{
    /*
     * 按物理端口 ID 索引，不按主页卡片显示顺序排列。
     * INA 五路按轮发布，NTC 独立发布，因此两类数据的时间和序号应分别读取。
     * EN: Index ports by physical ID, not HOME card position. INA publishes complete rounds and
     *     NTC publishes independently; inspect their separate times/sequences.
     */
    app_sensor_port_t ports[APP_PORT_COUNT];
    app_sensor_ina_t ina[APP_INA_COUNT];

    /*
     * 保持原义：以下两个字段只表示INA整轮更新。
     * EN: These two fields describe INA round publication only.
     */
    uint32_t sequence;
    uint32_t publish_tick_ms;

    /*
     * 温度独立更新，不等待INA整轮完成。
     * EN: Temperature publishes independently without waiting for the INA round.
     */
    app_sensor_ntc_t ntc;
} app_sensor_snapshot_t;

/*
 * 以下接口仅在主循环上下文调用，不从 ISR 调用。
 * 快照由模块维护，对外复制；调用方不持有内部指针。
 * EN: All interfaces are main-loop-only, not ISR APIs. The module owns snapshots and returns
 *     copies, never borrowed internal pointers.
 */

/*
  * app_sensor_step每轮同时推进NTC和INA，INA每次仍至多读取一路。
  * set_rate和request_refresh只影响INA，不改变NTC周期。
  * get_snapshot的now_ms应使用本轮采集推进后取得的当前时间，
  * 避免早于本轮ADC完成时间。
  * EN: Each step advances NTC and INA, reading at most one INA port. Rate/refresh requests
  *     affect INA only. Pass a fresh current time obtained after acquisition advancement to
  *     get_snapshot so it cannot precede this iteration's ADC completion time.
  */

/**
 * @brief 只初始化软件状态，不访问硬件。
 * 默认快档，并请求首轮立即读取。
 * 首次返回 OK；重复初始化返回 BUSY。
 * EN: Initialize software without hardware access. Default to FAST with an immediate first-round
 *     request. Return OK once and BUSY on repeat initialization.
 */
status_t app_sensor_init(uint32_t now_ms);

/**
 * @brief 每次主循环调用；一次至多读取一个端口。
 * 五路完成后发布整轮软件快照，不代表硬件同步采样。
 * EN: Call every main-loop iteration, reading at most one INA port. Publish after all five ports
 *     are attempted; this is software consistency, not simultaneous hardware sampling.
 */
void app_sensor_step(uint32_t now_ms);

/**
 * @brief 档位变化时安排一次及时读取；相同档位不重复触发。
 * 不打断当前整轮。非法档位返回 INVALID_PARAM；
 * 初始化前返回 NO_DATA。
 * EN: A changed rate requests a prompt next round without interrupting the current one;
 *     unchanged rates do not retrigger. Invalid rates return INVALID_PARAM; uninitialized
 *     returns NO_DATA.
 */
status_t app_sensor_set_rate(app_sensor_rate_t rate);

/**
 * @brief 请求及时读取；多个请求合并为一次。
 * 当前忙时保留请求，待本轮结束后受理。
 * 初始化前返回 NO_DATA。
 * EN: Coalesce refresh requests. A busy round retains the request for its end. Return NO_DATA
 *     before initialization.
 */
status_t app_sensor_request_refresh(void);

/**
 * @brief 复制已发布快照，并按 now_ms 重新判断数据过期。
 * 返回 OK 仅表示复制成功，使用数值前仍须检查 valid。
 * 首轮发布前，各路 has_value/valid 为 0，状态为 NO_DATA。
 * 空指针返回 INVALID_PARAM；初始化前返回 NO_DATA，
 * 这两种失败均不修改输出。
 * EN: Copy the published snapshot and recalculate age using now_ms. OK means copy success; check
 *     each value's valid flag before use. Before initial publication, INA ports have no values
 *     and report NO_DATA. NULL/uninitialized calls return INVALID_PARAM/NO_DATA without changing
 *     output.
 */
status_t app_sensor_get_snapshot(uint32_t now_ms, app_sensor_snapshot_t *snapshot);

/**
 * @brief 查询指定端口当前的使用状态，仅在主循环调用。
 * now_ms 使用当前毫秒 tick。
 * OK 表示查询成功，结果仍可能是 UNKNOWN。
 * 非法参数返回 INVALID_PARAM；初始化前返回 NO_DATA；
 * 这些失败均不修改输出。
 * EN: Query current estimated port usage using a current millisecond tick, from the main loop
 *     only. OK may still return UNKNOWN. Invalid input gives INVALID_PARAM and uninitialized
 *     NO_DATA; failure preserves output.
 */
status_t app_sensor_get_port_usage(uint32_t now_ms, app_port_id_t port_id, app_port_usage_t *usage);

#endif /* APP_SENSOR_H */