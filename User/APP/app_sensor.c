/**
 * @file app_sensor.c
 * INA 分步整轮采集与独立 NTC ADC 批次，统一有效性与端口状态。
 * EN: Incremental INA rounds and independent NTC ADC batches with validity and usage estimates.
 */

#include "app_sensor.h"
#include "debug_config.h"

#define APP_SENSOR_ADC_MAX_VALUE     4095U
#define APP_SENSOR_NTC_INVALID_VALUE 0xFFFFU

/*
 * 沿用 Driver 参数顺序：先电流，后电压。
 * EN: Keep the Driver parameter order: current first, then voltage.
 */
typedef status_t (*app_ina_read_fn_t)(uint8_t address, int16_t *current, int16_t *voltage);

typedef struct
{
    app_ina_device_id_t device;
    app_ina_read_fn_t read;
} app_ina_port_map_t;

/*
 * 物理端口与器件通道的唯一映射。
 * EN: The sampling layer's physical-port to device-channel mapping.
 */
static const app_ina_port_map_t s_port_map[APP_PORT_COUNT] = {
    [APP_PORT_DOWN_USB_A_VERTICAL] = { APP_INA_UP, drv_ina3221_get_ch1_data },

    [APP_PORT_DOWN_USB_C_HORIZONTAL] = { APP_INA_UP, drv_ina3221_get_ch2_data },

    [APP_PORT_UP_USB_C_VERTICAL] = { APP_INA_DW, drv_ina3221_get_ch1_data },

    [APP_PORT_DOWN_USB_A_HORIZONTAL] = { APP_INA_DW, drv_ina3221_get_ch2_data },

    [APP_PORT_DOWN_USB_C_VERTICAL] = { APP_INA_DW, drv_ina3221_get_ch3_data }
};

static const uint8_t s_ina_address[APP_INA_COUNT] = { [APP_INA_UP] = INA3221_UP_ADDR,
    [APP_INA_DW] = INA3221_DW_ADDR };

/*
 * 全部由主循环访问，无须 volatile。
 * EN: All state is main-loop-owned; volatile is unnecessary.
 */
static uint8_t s_started = APP_DISABLED;
static uint8_t s_round_active = APP_DISABLED;
static uint8_t s_refresh_pending = APP_DISABLED;
static uint8_t s_next_port = 0U;

static app_sensor_rate_t s_rate = APP_SENSOR_RATE_FAST;
static uint32_t s_round_start_ms = 0U;

static status_t s_round_status[APP_INA_COUNT];

/*
 * INA暂存只包含INA数据，避免发布时覆盖新温度。
 * EN: The INA working copy contains INA fields only, preventing an INA publication from
 *     overwriting newer independent temperature data.
 */
typedef struct
{
    app_sensor_port_t ports[APP_PORT_COUNT];
    app_sensor_ina_t ina[APP_INA_COUNT];
} app_sensor_ina_work_t;

static app_sensor_ina_work_t s_working;
static app_sensor_snapshot_t s_published;

static uint8_t s_ntc_first_request = APP_ENABLED;
static uint8_t s_ntc_pending = APP_DISABLED;
static uint32_t s_ntc_last_request_ms = 0U;

typedef struct
{
    /*
     * 候选状态必须由后续有效新样本持续确认。
     * last_sample_ms 用于发现采样断档，candidate_since_ms 用于确认目标稳定时长。
     * EN: Require later valid samples to support a candidate. last_sample_ms detects gaps and
     *     candidate_since_ms measures stability of the proposed target.
     */
    app_port_usage_t candidate;
    uint32_t candidate_since_ms;
    uint32_t last_sample_ms;
    uint8_t has_sample;
} app_port_usage_tracker_t;

/*
 * 全部由主循环访问；启动时清零对应 UNKNOWN 和未取得样本。
 * EN: Main-loop-only trackers start as UNKNOWN with no sample.
 */
static app_port_usage_tracker_t s_usage_trackers[APP_PORT_COUNT];

/**
 * @brief 用最后成功状态与无符号数据年龄判断单路采样是否可用。
 * EN: Check a port's successful status and unsigned data age for freshness.
 */
static uint8_t app_sensor_port_is_fresh(const app_sensor_port_t *port, uint32_t now_ms)
{
    return ((port->has_value == APP_ENABLED) && (port->last_status == STATUS_OK) &&
               ((uint32_t)(now_ms - port->last_success_ms) < APP_SENSOR_INA_STALE_MS))
               ? APP_ENABLED
               : APP_DISABLED;
}

/**
 * @brief 只在新样本到来时推进电流回差、候选确认与活跃序号。
 * EN: Advance current hysteresis, candidate confirmation and activation sequence only on new samples.
 *
 * @note 每路本次读结果处理后调用一次，getter 不调用此函数。
 * EN: Update usage only after handling a new port-read result; getters never advance this state
 *     machine.
 */
static void app_sensor_update_port_usage(uint8_t port_id, app_sensor_port_t *port, uint32_t now_ms)
{
    app_port_usage_tracker_t *tracker = &s_usage_trackers[port_id];
    app_port_usage_t target;
    int32_t current_magnitude_ma;
    uint32_t confirm_ms;

    if ((port->last_status != STATUS_OK) || (port->has_value != APP_ENABLED))
    {
        port->usage = APP_PORT_USAGE_UNKNOWN;
        tracker->candidate = APP_PORT_USAGE_UNKNOWN;
        tracker->has_sample = APP_DISABLED;
        return;
    }

    /*
     * 首次读取或采样间隔过大时重新建立基线，
     * 不用过期前的状态产生新的活跃事件。
     * EN: Reestablish the baseline on the first sample or an excessive sample gap. Do not
     *     generate a new activation from a state preceding stale data.
     */
    if ((tracker->has_sample == APP_DISABLED) ||
        ((uint32_t)(now_ms - tracker->last_sample_ms) >= APP_SENSOR_INA_STALE_MS))
    {
        port->usage = APP_PORT_USAGE_UNKNOWN;
        tracker->candidate = APP_PORT_USAGE_UNKNOWN;
    }

    tracker->last_sample_ms = now_ms;
    tracker->has_sample = APP_ENABLED;

    /*
     * 先提升到 int32_t，再取幅值，兼容 -32768。
     * EN: Promote to int32_t before taking magnitude, including signed current -32768.
     */
    current_magnitude_ma = (int32_t)port->current_ma;

    if (current_magnitude_ma < 0)
    {
        current_magnitude_ma = -current_magnitude_ma;
    }

    target = APP_PORT_USAGE_UNKNOWN;

    if (current_magnitude_ma >= APP_SENSOR_PORT_ACTIVE_ON_MA)
    {
        target = APP_PORT_USAGE_ACTIVE;
    }
    else if (current_magnitude_ma <= APP_SENSOR_PORT_ACTIVE_OFF_MA)
    {
        target = APP_PORT_USAGE_IDLE;
    }

    /*
     * 中间区间保留已确认状态，但打断候选。
     * 尚未建立基线时，usage 可以继续保持 UNKNOWN。
     * EN: The current deadband retains confirmed usage but interrupts a pending candidate.
     *     Without a baseline, usage may remain UNKNOWN.
     */
    if ((target == APP_PORT_USAGE_UNKNOWN) || (target == port->usage))
    {
        tracker->candidate = APP_PORT_USAGE_UNKNOWN;
        return;
    }

    /*
     * 新目标先成为候选并记录首次样本时间；必须后续新样本再次支持同一目标，
     * 且确认间隔达到门限后才改变 usage，getter 调用不会推进这个计时确认。
     * EN: Record a new candidate at its first sample and require later supporting samples plus
     *     the confirmation interval before changing usage. Getter calls do not advance
     *     confirmation.
     */
    if (tracker->candidate != target)
    {
        tracker->candidate = target;
        tracker->candidate_since_ms = now_ms;
        return;
    }

    confirm_ms = (target == APP_PORT_USAGE_ACTIVE) ? APP_SENSOR_PORT_ACTIVE_CONFIRM_MS
                                                   : APP_SENSOR_PORT_IDLE_CONFIRM_MS;

    if ((uint32_t)(now_ms - tracker->candidate_since_ms) >= confirm_ms)
    {
        /*
         * 只为已确认的 IDLE→ACTIVE 增加事件序号。
         * 初次识别或故障恢复的 UNKNOWN→ACTIVE 不冒充一次新插入。
         * EN: Increment activation only for confirmed IDLE-to-ACTIVE, never for initial or
         *     recovered UNKNOWN-to-ACTIVE states.
         */
        if ((port->usage == APP_PORT_USAGE_IDLE) && (target == APP_PORT_USAGE_ACTIVE))
        {
            ++port->activation_sequence;
        }

        port->usage = target;
        tracker->candidate = APP_PORT_USAGE_UNKNOWN;
    }
}

/**
 * @brief 从已发布 INA 数据建立暂存轮，清空本轮设备错误并锁定开始时刻。
 * EN: Begin an INA working round from published data and reset round errors/start time.
 */
static void app_sensor_begin_round(uint32_t now_ms)
{
    uint8_t i;

    /*
     * 先复制上次发布的 INA 数据作为本轮暂存基础。
     * 成功读取才覆盖数值，失败保留旧数并更新状态；整个轮完成前对外仍是上一轮。
     * EN: Seed the working round with published INA data. Success replaces numbers and failure
     *     retains them with an error status; readers keep the previous publication until the
     *     round ends.
     */
    for (i = 0U; i < APP_PORT_COUNT; ++i)
    {
        s_working.ports[i] = s_published.ports[i];
    }

    for (i = 0U; i < APP_INA_COUNT; ++i)
    {
        s_working.ina[i] = s_published.ina[i];
        s_round_status[i] = STATUS_OK;
    }

    s_next_port = 0U;
    s_round_start_ms = now_ms;
    s_refresh_pending = APP_DISABLED;
    s_round_active = APP_ENABLED;
}

/**
 * @brief 按设备汇总本轮成败，再整体发布 INA 字段与轮序号。
 * EN: Summarize per-device round outcomes and publish INA fields and round sequence.
 */
static void app_sensor_finish_round(uint32_t now_ms)
{
    uint8_t i;

#if DEBUG_ENABLE && DEBUG_LOG_ENABLE && (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_ERROR)

    static uint32_t last_fault_log_ms[APP_INA_COUNT] = { 0 };

#endif

    /*
     * 每颗 INA 的错误按本轮所需通道汇总；连续失败以完整轮为单位，
     * 达到配置门限才触发报警，全通道恢复后清零。
     * EN: Aggregate required channels per INA. Count consecutive failures per complete round,
     *     raise the alarm at the configured threshold and clear it only after all required reads
     *     succeed.
     */
    for (i = 0U; i < APP_INA_COUNT; ++i)
    {
        app_sensor_ina_t *device = &s_working.ina[i];

#if DEBUG_ENABLE && DEBUG_LOG_ENABLE && (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_ERROR)

        const app_sensor_ina_t *previous = &s_published.ina[i];

        const char *name = (i == APP_INA_UP) ? "UP" : "DW";

#endif

        device->last_status = s_round_status[i];

        if (s_round_status[i] == STATUS_OK)
        {
            /*
             * 必要通道全部成功，才算该设备完整恢复。
             * EN: Require all configured channels for that device to succeed before clearing its
             *     failure history.
             */
            device->consecutive_failures = 0U;
            device->alarm_active = APP_DISABLED;
        }
        else
        {
            /*
             * 同颗 INA 多路失败，本轮仍只累计一次。
             * EN: Multiple failed channels on one INA still add only one failure for this round.
             */
            if (device->consecutive_failures < APP_SENSOR_INA_FAIL_LIMIT)
            {
                ++device->consecutive_failures;
            }

            device->alarm_active = (device->consecutive_failures >= APP_SENSOR_INA_FAIL_LIMIT)
                                       ? APP_ENABLED
                                       : APP_DISABLED;
        }

#if DEBUG_ENABLE && DEBUG_LOG_ENABLE && (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_ERROR)

        if (device->last_status == STATUS_OK)
        {
            if (previous->consecutive_failures != 0U)
            {
                DEBUG_LOG_I(APP_SENSOR,
                    "ina=%s state=RECOVERED previous_fail=%u",
                    name,
                    (unsigned int)previous->consecutive_failures);
            }
            else if (previous->last_status == STATUS_NO_DATA)
            {
                DEBUG_LOG_I(APP_SENSOR, "ina=%s state=READY", name);
            }
        }
        else if ((previous->consecutive_failures == 0U) ||
                 ((previous->alarm_active == APP_DISABLED) &&
                     (device->alarm_active == APP_ENABLED)) ||
                 ((uint32_t)(now_ms - last_fault_log_ms[i]) >= DEBUG_LOG_REPEAT_PERIOD_MS))
        {
            /*
             * 首次失败、进入报警立即输出；
             * 其余持续故障按时间限频。
             * EN: Log initial failure and entry into alarm immediately; rate-limit continued
             *     faults.
             */
            last_fault_log_ms[i] = now_ms;

            if (device->alarm_active == APP_ENABLED)
            {
                DEBUG_LOG_E(APP_SENSOR,
                    "ina=%s state=ALARM status=%s fail=%u/%u",
                    name,
                    status_to_string(device->last_status),
                    (unsigned int)device->consecutive_failures,
                    (unsigned int)APP_SENSOR_INA_FAIL_LIMIT);
            }
            else
            {
                DEBUG_LOG_W(APP_SENSOR,
                    "ina=%s state=FAULT status=%s fail=%u/%u",
                    name,
                    status_to_string(device->last_status),
                    (unsigned int)device->consecutive_failures,
                    (unsigned int)APP_SENSOR_INA_FAIL_LIMIT);
            }
        }

#endif
    }

    /*
     * 只发布INA拥有的字段，不接触NTC。
     * EN: Publish INA-owned fields only and leave NTC untouched.
     */
    for (i = 0U; i < APP_PORT_COUNT; ++i)
    {
#if DEBUG_ENABLE && DEBUG_LOG_ENABLE && (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_INFO) && \
    DEBUG_LOG_APP_SENSOR_ENABLE

        const app_sensor_port_t *previous = &s_published.ports[i];

        const app_sensor_port_t *current = &s_working.ports[i];

        /*
         * 只记录稳定IDLE与ACTIVE互转。
         * UNKNOWN的建立或恢复不当作插拔事件。
         * EN: Log only stable IDLE/ACTIVE transitions. UNKNOWN initialization or recovery is not
         *     a plug/unplug event.
         */
        if (((previous->usage == APP_PORT_USAGE_IDLE) &&
                (current->usage == APP_PORT_USAGE_ACTIVE)) ||
            ((previous->usage == APP_PORT_USAGE_ACTIVE) && (current->usage == APP_PORT_USAGE_IDLE)))
        {
            DEBUG_LOG_I(APP_SENSOR,
                "port=%u usage=%s->%s ma=%d mw=%ld act=%lu",
                (unsigned int)i,
                (previous->usage == APP_PORT_USAGE_ACTIVE) ? "ACTIVE" : "IDLE",
                (current->usage == APP_PORT_USAGE_ACTIVE) ? "ACTIVE" : "IDLE",
                (int)current->current_ma,
                (long)current->power_mw,
                (unsigned long)current->activation_sequence);
        }

#endif

        s_published.ports[i] = s_working.ports[i];
    }

    for (i = 0U; i < APP_INA_COUNT; ++i)
    {
        s_published.ina[i] = s_working.ina[i];
    }

    ++s_published.sequence;
    s_published.publish_tick_ms = now_ms;
    s_round_active = APP_DISABLED;
}

/**
 * @brief 只建立采集软件状态，安排首轮 INA 与首批 ADC 的后续请求。
 * EN: Initialize acquisition software and schedule later first INA/ADC requests.
 */
status_t app_sensor_init(uint32_t now_ms)
{
    uint8_t i;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (s_started != APP_DISABLED)
    {
        return STATUS_BUSY;
    }

    for (i = 0U; i < APP_PORT_COUNT; ++i)
    {
        s_published.ports[i].last_status = STATUS_NO_DATA;
        s_published.ports[i].usage = APP_PORT_USAGE_UNKNOWN;
        s_published.ports[i].activation_sequence = 0U;

        s_usage_trackers[i].candidate = APP_PORT_USAGE_UNKNOWN;
        s_usage_trackers[i].candidate_since_ms = now_ms;
        s_usage_trackers[i].last_sample_ms = now_ms;
        s_usage_trackers[i].has_sample = APP_DISABLED;
    }

    for (i = 0U; i < APP_INA_COUNT; ++i)
    {
        s_published.ina[i].last_status = STATUS_NO_DATA;
    }

    s_published.publish_tick_ms = now_ms;
    s_round_start_ms = now_ms;
    s_rate = APP_SENSOR_RATE_FAST;
    s_refresh_pending = APP_ENABLED;

    /*
     * 仅建立软件状态，硬件请求由step推进。
     * EN: Initialize software only; step submits hardware requests later.
     */
    s_published.ntc.last_status = STATUS_NO_DATA;
    s_ntc_first_request = APP_ENABLED;
    s_ntc_pending = APP_DISABLED;
    s_ntc_last_request_ms = now_ms;

    s_started = APP_ENABLED;

    return STATUS_OK;
}

/**
 * @brief 按档位推进 INA 整轮，每次最多完成一个端口的同步 Driver 读取。
 * EN: Advance an INA round at the selected rate, with at most one synchronous port read per
 *     call.
 */
static void app_sensor_ina_step(uint32_t now_ms)
{
    uint32_t period_ms;
    int16_t current_ma = 0;
    int16_t voltage_mv = 0;
    status_t status;

    const app_ina_port_map_t *mapping;
    app_sensor_port_t *port;

#if DEBUG_ENABLE && DEBUG_LOG_ENABLE && (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_DEBUG) && \
    DEBUG_LOG_APP_SENSOR_ENABLE && DEBUG_LOG_APP_SENSOR_TRACE_ENABLE

    uint32_t trace_interval_ms;
    uint32_t trace_age_ms;
    uint8_t trace_previous_sample;
    app_port_usage_t trace_old_usage;
    app_port_usage_t trace_old_candidate;

#endif

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (s_started == APP_DISABLED)
    {
        return;
    }

    /*
     * 只有空闲时才按快/慢周期启动新轮，刷新请求可以提前启动。
     * 运行中的整轮保持顺序继续，不因页面切换重新从第一路开始。
     * EN: Start a new round only while idle, using FAST/SLOW timing or a pending refresh.
     *     Continue an active round in order instead of restarting on page changes.
     */
    if (s_round_active == APP_DISABLED)
    {
        period_ms = (s_rate == APP_SENSOR_RATE_FAST) ? APP_SENSOR_INA_FAST_PERIOD_MS
                                                     : APP_SENSOR_INA_SLOW_PERIOD_MS;

        if ((s_refresh_pending == APP_DISABLED) &&
            ((uint32_t)(now_ms - s_round_start_ms) < period_ms))
        {
            return;
        }

        app_sensor_begin_round(now_ms);
    }

    mapping = &s_port_map[s_next_port];
    port = &s_working.ports[s_next_port];

    /*
     * 本轮调用只完成一个端口的同步寄存器读取；下一路留给下一次主循环。
     * 五路依次读后统一发布，但 INA 内部转换时刻并未因此同步。
     * EN: Perform one synchronous port register read per call and leave the next port for
     *     another iteration. Publish all five afterward without claiming simultaneous INA
     *     conversions.
     */
    status = mapping->read(s_ina_address[mapping->device], &current_ma, &voltage_mv);

    port->last_status = status;

    if (status == STATUS_OK)
    {
        port->voltage_mv = voltage_mv;
        port->current_ma = current_ma;

        /*
         * mV×mA 得到微瓦量纲，除以 1000 换成 mW。
         * 乘法先提升到 int64_t，保留电流方向并避免中间结果溢出。
         * EN: mV times mA gives microwatts; divide by 1000 for mW. Promote before multiplication
         *     to preserve signed direction and avoid intermediate overflow.
         */
        port->power_mw = (int32_t)(((int64_t)voltage_mv * (int64_t)current_ma) / 1000);

        port->last_success_ms = now_ms;
        port->has_value = APP_ENABLED;
        port->valid = APP_ENABLED;
    }
    else
    {
        /*
         * 失败时保留历史数值，通过状态区分。
         * EN: Retain historical numbers on failure and distinguish them through validity/status.
         */
        port->valid = APP_DISABLED;

        if (s_round_status[mapping->device] == STATUS_OK)
        {
            s_round_status[mapping->device] = status;
        }
    }

#if DEBUG_ENABLE && DEBUG_LOG_ENABLE && (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_DEBUG) && \
    DEBUG_LOG_APP_SENSOR_ENABLE && DEBUG_LOG_APP_SENSOR_TRACE_ENABLE

    trace_interval_ms = (uint32_t)(now_ms - s_usage_trackers[s_next_port].last_sample_ms);

    trace_previous_sample = s_usage_trackers[s_next_port].has_sample;

    trace_old_usage = port->usage;
    trace_old_candidate = s_usage_trackers[s_next_port].candidate;

#endif

    app_sensor_update_port_usage(s_next_port, port, now_ms);

#if DEBUG_ENABLE && DEBUG_LOG_ENABLE && (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_DEBUG) && \
    DEBUG_LOG_APP_SENSOR_ENABLE && DEBUG_LOG_APP_SENSOR_TRACE_ENABLE

    if (s_next_port == APP_PORT_DOWN_USB_C_VERTICAL)
    {
        const app_port_usage_tracker_t *tracker = &s_usage_trackers[s_next_port];

        /*
         * 候选年龄不是测量数据年龄；无候选时输出0。
         * EN: Candidate age is not measurement age; report zero when no candidate exists.
         */
        trace_age_ms = (tracker->candidate != APP_PORT_USAGE_UNKNOWN)
                           ? (uint32_t)(now_ms - tracker->candidate_since_ms)
                           : 0U;

        DEBUG_LOG_D(APP_SENSOR,
            "trace port=%u gap_ms=%lu prev_sample=%u "
            "ma=%d mw=%ld status=%s valid=%u has=%u "
            "usage=%u->%u candidate=%u->%u "
            "candidate_ms=%lu act=%lu",
            (unsigned int)s_next_port,
            (unsigned long)trace_interval_ms,
            (unsigned int)trace_previous_sample,
            (int)port->current_ma,
            (long)port->power_mw,
            status_to_string(port->last_status),
            (unsigned int)port->valid,
            (unsigned int)port->has_value,
            (unsigned int)trace_old_usage,
            (unsigned int)port->usage,
            (unsigned int)trace_old_candidate,
            (unsigned int)tracker->candidate,
            (unsigned long)trace_age_ms,
            (unsigned long)port->activation_sequence);
    }

#endif

    ++s_next_port;

    if (s_next_port >= APP_PORT_COUNT)
    {
        app_sensor_finish_round(now_ms);
    }
}

/**
 * @brief 发布 NTC 批次状态与序号，按状态变化记录故障或恢复。
 * EN: Publish NTC batch status/sequence and log fault/recovery transitions.
 */
static void app_sensor_ntc_publish_status(status_t status)
{
    app_sensor_ntc_t *ntc = &s_published.ntc;

#if DEBUG_ENABLE && DEBUG_LOG_ENABLE && (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_WARNING)

    static uint32_t last_fault_log_ms = 0U;

    status_t previous_status = ntc->last_status;
    uint32_t previous_sequence = ntc->sequence;
    uint32_t now_ms;

#endif

    /*
     * 一次结束的成功/失败都会发布新序号与状态，等待本身不发布。
     * 失败只使当前数据无效，历史数值与最后成功时刻由存储函数另行维护。
     * EN: Publish a new sequence/status for each ended success or failure, not for waiting.
     *     Failure invalidates current use while the storage path separately preserves historical
     *     values/time.
     */
    ++ntc->sequence;
    ntc->last_status = status;
    ntc->valid = (status == STATUS_OK) ? APP_ENABLED : APP_DISABLED;

#if DEBUG_ENABLE && DEBUG_LOG_ENABLE && (DEBUG_LOG_LEVEL_LIMIT >= DEBUG_LOG_LEVEL_WARNING)

    if (status == STATUS_OK)
    {
        if ((previous_sequence == 0U) || (previous_status != STATUS_OK))
        {
            DEBUG_LOG_I(APP_SENSOR,
                "ntc state=%s seq=%lu temp_dC=%u",
                (previous_sequence == 0U) ? "READY" : "RECOVERED",
                (unsigned long)ntc->sequence,
                (unsigned int)ntc->temperature_decic);
        }

        return;
    }

    now_ms = bsp_systick_getTick();

    if ((previous_sequence == 0U) || (previous_status == STATUS_OK) ||
        ((uint32_t)(now_ms - last_fault_log_ms) >= DEBUG_LOG_REPEAT_PERIOD_MS))
    {
        last_fault_log_ms = now_ms;

        DEBUG_LOG_W(APP_SENSOR,
            "ntc state=FAULT seq=%lu status=%s has=%u",
            (unsigned long)ntc->sequence,
            status_to_string(status),
            (unsigned int)ntc->has_value);
    }

#endif
}

/**
 * @brief 先验证和换算，全部成功后才替换历史值。
 * 失败时不修改原有数值、has_value或成功时间。
 * EN: Validate and convert the whole batch before replacing historical values. Failure preserves
 *     numbers, has_value and the last-success timestamp.
 */
static status_t app_sensor_ntc_store_batch(const bsp_adc_batch_t *batch)
{
    app_sensor_ntc_t *ntc = &s_published.ntc;
    uint32_t sum = 0U;
    uint16_t average;
    uint16_t resistance;
    uint16_t temperature;
    uint16_t i;

    /*
     * 按配置批次点数校验每个 12 位 ADC 样本并用 32 位累加求整数平均。
     * 在电阻、温度换算全部通过之前，不修改对外已发布的数值。
     * EN: Validate each configured 12-bit ADC sample and average with a 32-bit sum. Do not
     *     modify published measurements before both resistance and temperature conversion
     *     succeed.
     */
    for (i = 0U; i < NTC_ADC_BUFFER_SIZE; ++i)
    {
        uint16_t value = batch->samples[i];

        if (value > APP_SENSOR_ADC_MAX_VALUE)
        {
            return STATUS_ERROR;
        }

        sum += value;
    }

    average = (uint16_t)(sum / NTC_ADC_BUFFER_SIZE);

    /*
     * 分压端点不能作为本项目的正常温度输入。
     * EN: The divider endpoints are not normal temperature inputs for this project.
     */
    if ((average == 0U) || (average >= APP_SENSOR_ADC_MAX_VALUE))
    {
        return STATUS_ERROR;
    }

    resistance = drv_ntc_get_resistor_value(average);

    if (resistance == APP_SENSOR_NTC_INVALID_VALUE)
    {
        return STATUS_ERROR;
    }

    temperature = drv_ntc_get_temperature(resistance);

    if (temperature == APP_SENSOR_NTC_INVALID_VALUE)
    {
        return STATUS_ERROR;
    }

    /*
     * 0.0°C是合法值。
     * 成功时间沿用批次完成时间，不使用较晚的处理时间。
     * EN: Zero Celsius is valid. Use the batch completion timestamp, not the later processing
     *     time, as sample success time.
     */
    ntc->adc_average = average;
    ntc->resistance_ohm = resistance;
    ntc->temperature_decic = temperature;
    ntc->last_success_ms = batch->complete_tick_ms;
    ntc->has_value = APP_ENABLED;

    return STATUS_OK;
}

/**
 * @brief 周期启动 ADC DMA 批次，后续主循环取回结果，不等待转换完成。
 * EN: Start ADC DMA batches periodically and consume results on later iterations without
 *     waiting.
 */
static void app_sensor_ntc_step(uint32_t now_ms)
{
    bsp_adc_batch_t batch;
    status_t status;

    /*
     * 每轮推进硬件状态机，不把完成处理限制为一秒一次。
     * EN: Advance the hardware state machine every iteration; do not limit completion handling
     *     to the one-second request interval.
     */
    bsp_adc_step();

    /*
     * 仅取走自己成功启动的 ADC 批次。BUSY 时立即返回，
     * INA、输入和 UI 仍可在主循环其他步骤推进，DMA 在硬件侧继续搬运。
     * EN: Consume only the ADC batch this module successfully started. Return immediately on
     *     BUSY so other loop stages can run while DMA continues in hardware.
     */
    if (s_ntc_pending == APP_ENABLED)
    {
        status = bsp_adc_get_batch(&batch);

        if (status == STATUS_BUSY)
        {
            return;
        }

        s_ntc_pending = APP_DISABLED;

        if (status == STATUS_OK)
        {
            status = app_sensor_ntc_store_batch(&batch);
        }

        /*
         * 包括异常NO_DATA在内，结束本次等待并发布实际状态。
         * 失败时旧值保留，valid立即清除。
         * EN: End this pending batch and publish its actual status, including unexpected
         *     NO_DATA. Failure retains old values but immediately clears valid.
         */
        app_sensor_ntc_publish_status(status);
        return;
    }

    if ((s_ntc_first_request == APP_DISABLED) &&
        ((uint32_t)(now_ms - s_ntc_last_request_ms) < APP_SENSOR_NTC_PERIOD_MS))
    {
        return;
    }

    /*
     * 按实际请求所在循环重新计时，不补采错过的历史周期。
     * 启动失败也按此周期限速，避免每轮主循环重试。
     * EN: Schedule from the actual request iteration without catching up missed historical
     *     periods. Failed starts also observe this period instead of retrying every loop.
     */
    s_ntc_first_request = APP_DISABLED;
    s_ntc_last_request_ms = now_ms;

    status = bsp_adc_start();

    if (status == STATUS_OK)
    {
        s_ntc_pending = APP_ENABLED;
    }
    else
    {
        /*
         * BUSY时不擅自取消或取走未知批次。
         * 正确接入后，本模块应是唯一ADC消费者。
         * EN: BUSY does not authorize cancelling or consuming an unknown batch. This module is
         *     intended to be the sole ADC batch consumer.
         */
        app_sensor_ntc_publish_status(status);
    }
}

/**
 * @brief 每轮推进独立 NTC 批次和一路 INA 工作，初始化前不访问硬件。
 * EN: Advance independent NTC work and one INA port per iteration, only after initialization.
 */
void app_sensor_step(uint32_t now_ms)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (s_started == APP_DISABLED)
    {
        return;
    }

    app_sensor_ntc_step(now_ms);
    app_sensor_ina_step(now_ms);
}

/**
 * @brief 切换 INA 快慢档，当前轮结束后合并启动一次及时刷新。
 * EN: Select FAST/SLOW INA cadence and coalesce a prompt refresh after the current round.
 */
status_t app_sensor_set_rate(app_sensor_rate_t rate)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((rate != APP_SENSOR_RATE_FAST) && (rate != APP_SENSOR_RATE_SLOW))
    {
        return STATUS_INVALID_PARAM;
    }

    if (s_started == APP_DISABLED)
    {
        return STATUS_NO_DATA;
    }

    if (s_rate != rate)
    {
        s_rate = rate;

        /*
         * 当前轮继续完成，随后及时开始新轮。
         * 重复请求只保留一个标志。
         * EN: Finish the current round, then start a fresh one promptly. Repeated requests
         *     coalesce into one flag.
         */
        s_refresh_pending = APP_ENABLED;
    }

    return STATUS_OK;
}

/**
 * @brief 合并一次 INA 及时采集请求，不修改 NTC 周期。
 * EN: Coalesce an INA refresh request without changing NTC cadence.
 */
status_t app_sensor_request_refresh(void)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (s_started == APP_DISABLED)
    {
        return STATUS_NO_DATA;
    }

    s_refresh_pending = APP_ENABLED;

    return STATUS_OK;
}

/**
 * @brief 复制已发布数据并重新计算过期状态，不推进内部端口候选。
 * EN: Copy published data and recompute freshness without advancing internal usage candidates.
 */
status_t app_sensor_get_snapshot(uint32_t now_ms, app_sensor_snapshot_t *snapshot)
{
    uint8_t i;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (snapshot == NULL)
    {
        return STATUS_INVALID_PARAM;
    }

    if (s_started == APP_DISABLED)
    {
        return STATUS_NO_DATA;
    }

    /*
     * 先复制完整已发布数据，再只在输出副本里重算过期状态。
     * 过期时保留历史数值和时间，valid 清除并将端口 usage 对外显示为 UNKNOWN。
     * EN: Copy the publication before recomputing freshness only in the output. Retain
     *     historical numbers/time on expiry, clear valid and expose port usage as UNKNOWN.
     */
    *snapshot = s_published;

    for (i = 0U; i < APP_PORT_COUNT; ++i)
    {
        app_sensor_port_t *port = &snapshot->ports[i];

        port->valid = app_sensor_port_is_fresh(port, now_ms);

        if (port->valid == APP_DISABLED)
        {
            port->usage = APP_PORT_USAGE_UNKNOWN;
        }
    }

    snapshot->ntc.valid = APP_DISABLED;

    if ((snapshot->ntc.has_value == APP_ENABLED) && (snapshot->ntc.last_status == STATUS_OK) &&
        ((uint32_t)(now_ms - snapshot->ntc.last_success_ms) < APP_SENSOR_NTC_STALE_MS))
    {
        snapshot->ntc.valid = APP_ENABLED;
    }

    return STATUS_OK;
}

/**
 * @brief 返回指定端口的有效使用状态，过期时给出 UNKNOWN。
 * EN: Return the selected port's fresh usage estimate, or UNKNOWN when stale.
 */
status_t app_sensor_get_port_usage(uint32_t now_ms, app_port_id_t port_id, app_port_usage_t *usage)
{
    const app_sensor_port_t *port;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((usage == NULL) || ((uint32_t)port_id >= (uint32_t)APP_PORT_COUNT))
    {
        return STATUS_INVALID_PARAM;
    }

    if (s_started == APP_DISABLED)
    {
        return STATUS_NO_DATA;
    }

    port = &s_published.ports[port_id];

    *usage = (app_sensor_port_is_fresh(port, now_ms) == APP_ENABLED) ? port->usage
                                                                     : APP_PORT_USAGE_UNKNOWN;

    return STATUS_OK;
}