/**
 * @file app_config.h
 * APP 业务配置入口。单位、边界和联动约束见各组说明。
 * EN: APP business configuration; each group documents units, limits and coupled constraints.
 */

#ifndef APP_CONFIG_H
#define APP_CONFIG_H

/*
 * APP业务配置：常用参数在前，资源/重试参数在后，校验集中于末尾。
 * 改动后重新编译；所有运行时策略仍由APP执行，初始化仍读取外部硬件状态。
 * 单位后缀：MS=毫秒，MA=毫安，MW=毫瓦，DECIC=0.1°C，PERCENT=百分比。
 * UI显示/手势配置见ui_config.h；日志开关/输出周期见debug_config.h。
 * 本文件不包含UI或日志配置，避免业务配置与显示/诊断互相依赖。
 * 注释中的数值说明保留的默认值；修改后以实际宏值为准。
 * EN: APP business settings place common parameters first, advanced resources/retries later and
 *     validation last. Recompile after edits; runtime policy stays in APP and hardware startup
 *     state is supplied externally. Units: MS=milliseconds, MA=milliamps, MW=milliwatts, DECIC=0.1 Celsius,
 *     PERCENT=percent. UI settings live in ui_config.h and logging in debug_config.h; neither is
 *     included here. Comments describe defaults and active macros remain authoritative.
 */

/*
 * ==================== 0. 固定开关定义（不是用户调参项） ====================
 * EN: 0. Fixed software switch definitions, not tunable parameters.
 */

/*
 * 关闭的软件标记；保持0，不修改。
 * EN: Disabled flag; keep zero.
 */
#define APP_DISABLED                          0

/*
 * 开启的软件标记；保持1，不修改。
 * EN: Enabled flag; keep one.
 */
#define APP_ENABLED                           1

/*
 * ==================== 1. 屏幕休眠与唤醒（常用） ====================
 * EN: 1. Screen sleep and wake, common settings.
 */

/*
 * 无操作累计100秒预暗；单位ms，从最后一次有效操作计时。
 * EN: Dim after 100 seconds of inactivity, measured in milliseconds from the last accepted
 *     action.
 */
#define APP_SCREEN_DIM_AFTER_MS               100000U

/*
 * 无操作累计120秒关闭背光；不是从预暗后重新计时。
 * EN: Backlight-OFF at cumulative 120 seconds, not a new interval after dimming.
 */
#define APP_SCREEN_OFF_AFTER_MS               120000U

/*
 * 无操作累计300秒进入LCD深睡；要求预暗 < 息屏 < 深睡。
 * EN: LCD sleep at cumulative 300 seconds; require DIM < OFF < SLEEP.
 */
#define APP_SCREEN_SLEEP_AFTER_MS             300000U

/*
 * 预暗输出为用户正常亮度的50%；范围1～100，不改正常设定。
 * EN: Dim to 50 percent of normal brightness, supported ratio 1..100; preserve the normal
 *     setting.
 */
#define APP_SCREEN_DIM_PERCENT                50U

/*
 * 总灯非红变红时允许唤醒，使用APP_ENABLED/APP_DISABLED。
 * EN: Enable a non-red-to-red alarm transition to request wake, using APP_ENABLED/DISABLED.
 */
#define APP_SCREEN_ALARM_WAKE_ENABLE          APP_ENABLED

/*
 * 红警持续时允许已亮屏保持正常亮度；不覆盖用户常亮选择。
 * EN: Allow a continuing red alarm to hold an already awake screen at normal brightness without
 *     changing user preference.
 */
#define APP_SCREEN_ALARM_HOLD_ENABLE          APP_ENABLED

/*
 * 允许稳定插入/拔出事件唤醒；持续活跃不反复唤醒。
 * EN: Allow confirmed insertion/removal to wake; a steady ACTIVE level does not retrigger.
 */
#define APP_SCREEN_PORT_WAKE_ENABLE           APP_ENABLED

/*
 * 端口插拔唤醒后，旧卡片颜色的可见保持时间，单位ms；0取消过渡。
 * 从新HOME完整发送且背光恢复成功后计时；亮屏/预暗的端口变化不等待。
 * EN: Hold the triggering port's prior card color for this many milliseconds after the full
 *     HOME wake frame and successful backlight restore. Zero disables; NORMAL/DIM never wait.
 */
#define APP_SCREEN_PORT_REVEAL_MS             200U

/*
 * ==================== 2. 风扇策略与常关保护（常用） ====================
 * EN: 2. Fan profiles and ALWAYS_OFF protection, common settings.
 */

/*
 * 安静曲线等效启动温度60.0°C；DECIC表示0.1°C。
 * AUTO等效温度为真实NTC＋数量/指定口/UFP功率补偿，所有启停/全速门限均使用它。
 * EN: Quiet effective start is 60.0 C; DECIC uses tenths. AUTO uses actual NTC plus count,
 *     per-port and UFP-power additions for all start/stop/full-output thresholds.
 */
#define APP_FAN_QUIET_START_DECIC             600U

/*
 * 安静曲线等效停止温度55.0°C；运行后降到此值或以下停止，必须低于启动门限。
 * EN: Quiet stops at effective <=55.0 C after running; keep this below the start threshold.
 */
#define APP_FAN_QUIET_STOP_DECIC              550U

/*
 * 安静曲线等效全速温度80.0°C；必须高于等效启动温度。
 * EN: Quiet reaches full output at effective 80.0 C, above its effective start threshold.
 */
#define APP_FAN_QUIET_FULL_DECIC              800U

/*
 * 安静曲线最低运行PWM为30%；不是风扇转速或Driver限幅。
 * EN: Quiet minimum running PWM is 30 percent, not measured fan speed or a Driver clamp.
 */
#define APP_FAN_QUIET_MIN_PWM_PERCENT         30U

/*
 * 强劲曲线等效启动温度40.0°C；保留原AGGRESSIVE宏名。
 * EN: Boost starts at effective >=40.0 C; retain the original AGGRESSIVE macro name.
 */
#define APP_FAN_AGGRESSIVE_START_DECIC        400U

/*
 * 强劲曲线等效停止温度35.0°C；已运行时降到此值或以下停止。
 * EN: Once running, Boost stops at effective <=35.0 C.
 */
#define APP_FAN_AGGRESSIVE_STOP_DECIC         350U

/*
 * 强劲曲线等效全速温度70.0°C。
 * EN: Boost reaches full output at effective >=70.0 C.
 */
#define APP_FAN_AGGRESSIVE_FULL_DECIC         700U

/*
 * 强劲曲线最低运行PWM为40%；两条曲线均须在Driver的20～100%范围。
 * EN: Boost minimum running PWM is 40 percent; both profiles must fit the Driver's
 *     20..100-percent PWM range.
 */
#define APP_FAN_AGGRESSIVE_MIN_PWM_PERCENT    40U

/*
 * 常关模式真实温度达到80.0°C临时全速；不使用补偿温度。
 * EN: In ALWAYS_OFF, actual temperature at 80.0 Celsius temporarily forces full output; do not
 *     use compensated temperature.
 */
#define APP_FAN_OFF_PROTECT_TRIGGER_DECIC     800U

/*
 * 常关保护降到75.0°C后关闭；温度无效时保持原输出。
 * EN: Release OFF protection at 75.0 Celsius; unavailable temperature preserves current output.
 */
#define APP_FAN_OFF_PROTECT_RELEASE_DECIC     750U

/*
 * 安静曲线的0～4个活跃下行口补偿；固定5项，20表示2.0°C。
 * EN: Quiet compensation for zero through four active downstream ports: five fixed entries, with
 *     20 meaning 2.0 Celsius.
 */
#define APP_FAN_QUIET_COUNT_COMP_DECIC        { 0U, 20U, 40U, 60U, 80U }

/*
 * 强劲曲线同样固定5项；上行UFP不计入下行数量。
 * EN: Boost also uses five entries; do not count the upstream UFP as downstream.
 */
#define APP_FAN_AGGRESSIVE_COUNT_COMP_DECIC   { 0U, 20U, 40U, 60U, 80U }

/*
 * 竖插USB-A的额外补偿，单位0.1°C，在数量补偿之上累加。
 * EN: Extra vertical USB-A compensation in deci-degrees, added to count compensation.
 */
#define APP_FAN_EXTRA_DOWN_A_VERTICAL_DECIC   0U

/*
 * 横插USB-C的额外补偿，单位0.1°C。
 * EN: Extra horizontal USB-C compensation in deci-degrees.
 */
#define APP_FAN_EXTRA_DOWN_C_HORIZONTAL_DECIC 0U

/*
 * 横插USB-A的额外补偿，单位0.1°C。
 * EN: Extra horizontal USB-A compensation in deci-degrees.
 */
#define APP_FAN_EXTRA_DOWN_A_HORIZONTAL_DECIC 0U

/*
 * 下行竖插USB-C的额外补偿，单位0.1°C。
 * EN: Extra downstream vertical USB-C compensation in deci-degrees.
 */
#define APP_FAN_EXTRA_DOWN_C_VERTICAL_DECIC   0U

/*
 * UFP功率分级温度补偿表，仅用于AUTO；不把UFP计入下行数量。
 * 每行为 { 功率幅值门限mW, 安静补偿0.1°C, 强劲补偿0.1°C }。
 * 当前功率幅值超过8000mW（P>8000或P<-8000）补偿3.0°C，恰好±8000mW不触发。
 * 后续新增行时门限严格递增；取最高命中级的目标温度，不逐级累加。
 * 保留至少一行；最高命中级补偿填0则输出0，不回退到低级。门限0～0x7FFFFFFF，补偿0～65535。
 * 功率无效/过期时只跳过本项，不改变采样故障状态；AUTO按剩余有效补偿维护启停回差。
 * 真实NTC无效仍保持风扇输出，常关保护仍只使用真实NTC。
 * 结构化表的范围/顺序由control运行时校验，非法配置返回INVALID_PARAM且不改控制输出。
 * EN: AUTO-only UFP power tiers: { magnitude threshold in mW, quiet/boost additions in 0.1 C }.
 *     Initially, signed power strictly beyond +/-8000 mW adds 3.0 C; equality does not trigger.
 *     Keep at least one row and strictly ascending thresholds; select the highest matched
 *     tier's target addition, not a sum. A zero target on the highest match yields zero, not
 *     fallback to a lower tier. Thresholds fit signed int32, additions fit uint16. Invalid/stale power skips this term; AUTO hysteresis uses
 *     remaining valid additions. Invalid NTC still holds output and OFF protection stays based
 *     on actual NTC. Sample faults remain; control validates table ranges/order at runtime.
 */
#define APP_FAN_UFP_POWER_COMP_LEVELS         \
    {                                        \
        { 8000U, 30U, 30U }                   \
    }

/*
 * ==================== 3. 端口使用状态估计（常用） ====================
 * EN: 3. Estimated port usage, common settings.
 */

/*
 * 电流幅值达到10mA后候选活跃；必须高于退出门限。
 * EN: Current magnitude at least 10 mA starts an ACTIVE candidate; this must exceed the release
 *     threshold.
 */
#define APP_SENSOR_PORT_ACTIVE_ON_MA          10U

/*
 * 电流幅值不高于5mA后候选空闲；这是近似判断，不是USB枚举。
 * EN: Magnitude at most 5 mA starts an IDLE candidate; this is an estimate, not USB enumeration.
 */
#define APP_SENSOR_PORT_ACTIVE_OFF_MA         5U

/*
 * 活跃候选由后续有效新样本稳定确认500ms。
 * EN: Confirm an ACTIVE candidate with later valid new samples after 500 ms.
 */
#define APP_SENSOR_PORT_ACTIVE_CONFIRM_MS     500U

/*
 * 空闲候选稳定确认1000ms；实际延迟还受INA采集周期影响。
 * EN: Confirm IDLE after 1000 ms; actual detection latency also depends on INA sampling cadence.
 */
#define APP_SENSOR_PORT_IDLE_CONFIRM_MS       1000U

/*
 * ==================== 4. INA与NTC采集（常用） ====================
 * EN: 4. INA and NTC acquisition, common settings.
 */

/*
 * 亮屏HOME的INA整轮快档周期500ms；不是串口打印周期。
 * EN: FAST INA round period on a lit HOME page: 500 ms, independent of serial logging.
 */
#define APP_SENSOR_INA_FAST_PERIOD_MS         500U

/*
 * 其他页面/息屏时的整轮慢档周期1000ms。
 * EN: SLOW round period on other pages or while dark: 1000 ms.
 */
#define APP_SENSOR_INA_SLOW_PERIOD_MS         1000U

/*
 * 达到3000ms未成功更新则数据过期；须大于慢档周期。
 * EN: INA values expire without success for 3000 ms; this must exceed the SLOW period.
 */
#define APP_SENSOR_INA_STALE_MS               3000U

/*
 * 每颗INA连续失败的完整轮数达到10时报警；不是寄存器重试次数。
 * EN: Alarm after ten consecutive failed rounds per INA, not ten register retries.
 */
#define APP_SENSOR_INA_FAIL_LIMIT             10U

/*
 * 每1000ms请求一批NTC ADC采样；每批点数在bsp_adc.h。
 * EN: Request one NTC ADC batch every 1000 ms; batch size is configured in bsp_adc.h.
 */
#define APP_SENSOR_NTC_PERIOD_MS              1000U

/*
 * NTC数据过期时间3000ms；须大于请求周期。
 * EN: NTC freshness limit: 3000 ms, greater than its request period.
 */
#define APP_SENSOR_NTC_STALE_MS               3000U

/*
 * ==================== 5. 按键与触摸行为（常用） ====================
 * EN: 5. Key and touch behavior, common settings.
 */

/*
 * 同键重复下降沿抑制30ms；允许0，不是固定扫描周期或释放消抖。
 * EN: Same-key falling-edge guard: 30 ms, allowing zero. This is not periodic idle-key scanning
 *     or release debounce.
 */
#define APP_INPUT_KEY_GUARD_MS                30U

/*
 * 松开时按持续时间区分长短按，门限1000ms；长按业务当前为空。
 * EN: Classify short/long holds on release at 1000 ms; the long-press business hook currently
 *     does nothing.
 */
#define APP_INPUT_KEY_LONG_PRESS_MS           1000U

/*
 * 单组滑动最长跟踪1000ms；手势方向由CST816D识别。
 * EN: Maximum tracked slide duration: 1000 ms; CST816D supplies direction.
 */
#define APP_INPUT_TOUCH_TRACK_LIMIT_MS        1000U

/*
 * ==================== 6. 调度、重试与缓冲（高级） ====================
 * EN: 6. Scheduling, retries and buffers, advanced settings.
 */

/*
 * 共用I2C运行恢复策略，APP决定触发时机，GPIO/外设恢复动作由BSP执行。
 * ENABLE只控制运行期自动触发；启动恢复与底层统计保留，使用APP_ENABLED/APP_DISABLED。
 * FAIL_LIMIT为1～255次跨器件连续失败尝试；初始建议5次，实际以宏值为准；真实成功清零。
 * INA通道V/I可含两个寄存器事务；参数错误、重复查询、NTC或坐标校验失败不计。
 * 达到门限还需总线异常，日志fail可略超门限；两线高且BUSY/STOP清除时不恢复。
 * RETRY_MS为1～0x7FFFFFFFms，初始建议1000；从每次恢复结束计时，成功/失败都限速。
 * 冷却只跳过恢复，不暂停输入/采集；实际恢复动作仍短暂同步占主循环。
 * 原INA十个失败整轮报警和触摸失败计数独立，不与本事务计数相加。
 * EN: APP owns policy and BSP executes repair. ENABLE affects automatic runtime triggers only.
 *     FAIL_LIMIT is 1..255 shared failed attempts (default five); real I/O success clears it.
 *     INA V/I can use two transactions; exclude bad parameters, polls, NTC/coordinate errors.
 *     Require abnormal bus state at a safe boundary, so fail may exceed the threshold. RETRY_MS
 *     is 1..0x7FFFFFFF ms from completion, throttling both outcomes (default 1000). Cooldown leaves
 *     normal tasks running; the bounded repair itself is synchronous. Keep device counters separate.
 */
#define APP_I2C_RECOVERY_ENABLE               APP_ENABLED
#define APP_I2C_RECOVERY_FAIL_LIMIT           5U
#define APP_I2C_RECOVERY_RETRY_MS             1000U

/*
 * 风扇控制检查周期100ms；温度无效保持输出的规则不由周期决定。
 * EN: Fan control check period: 100 ms. The preserve-output-on-invalid-temperature policy is
 *     independent of this interval.
 */
#define APP_FAN_CONTROL_PERIOD_MS             100U

/*
 * LCD面板事务失败后1000ms再重试；不替代Driver手册时序。
 * EN: Retry failed LCD panel transactions after 1000 ms; do not replace Driver datasheet timing
 *     with this value.
 */
#define APP_SCREEN_PANEL_RETRY_MS             1000U

/*
 * 按键IRQ队列容量8，范围1～255；增加会占用RAM。
 * EN: Key IRQ queue capacity: eight, range 1..255; increasing it consumes RAM.
 */
#define APP_INPUT_KEY_QUEUE_CAPACITY          8U

/*
 * 仅在一次按键跟踪期间每10ms检查释放；要求小于长按门限。
 * EN: Poll release every 10 ms only for tracked presses; require this to be shorter than the
 *     long-press threshold.
 */
#define APP_INPUT_KEY_RELEASE_POLL_MS         10U

/*
 * 滑动期间每15ms读取一次坐标，不在一次调用中循环等待抬手。
 * EN: Read slide coordinates every 15 ms without looping in one call until finger release.
 */
#define APP_INPUT_TOUCH_SAMPLE_PERIOD_MS      15U

/*
 * 跟踪期间最多每30ms发布一次UPDATE；与屏幕刷新周期独立。
 * EN: Publish UPDATE at most every 30 ms during tracking, independently of screen refresh
 *     cadence.
 */
#define APP_INPUT_TOUCH_UPDATE_PERIOD_MS      30U

/*
 * 首次请求长期无样本的超时；默认跟随最长跟踪时间。
 * EN: Timeout for a first request with no sample; default follows the tracking limit.
 */
#define APP_INPUT_TOUCH_REQUEST_TIMEOUT_MS    APP_INPUT_TOUCH_TRACK_LIMIT_MS

/*
 * 连续未取得有效触摸数据300ms后结束跟踪。
 * EN: End tracking after 300 ms without valid touch data.
 */
#define APP_INPUT_TOUCH_DATA_TIMEOUT_MS       300U

/*
 * 异常结束后的释放确认周期100ms。
 * EN: Release-confirmation polling period after abnormal termination: 100 ms.
 */
#define APP_INPUT_TOUCH_RELEASE_POLL_MS       100U

/*
 * 首次快重试阈值3次；不是芯片固定参数。
 * EN: Switch from fast retries at three failures; this is software policy, not a fixed chip
 *     parameter.
 */
#define APP_INPUT_TOUCH_FAST_ATTEMPTS         3U

/*
 * 快重试间隔5ms。
 * EN: Fast retry interval: 5 ms.
 */
#define APP_INPUT_TOUCH_FAST_RETRY_MS         5U

/*
 * 达到阈值后的慢重试间隔1000ms。
 * EN: Slow retry interval after the threshold: 1000 ms.
 */
#define APP_INPUT_TOUCH_SLOW_RETRY_MS         1000U

/*
 * 触摸事件队列容量8，范围4～255；须留出BEGIN/END空间。
 * EN: Touch event capacity: eight, range 4..255; retain room for BEGIN/END boundaries.
 */
#define APP_INPUT_TOUCH_EVENT_CAPACITY        8U

/*
 * ==================== 7. 编译期检查（通常无需修改） ====================
 * EN: 7. Compile-time validation, normally unchanged.
 */

/*
 * 输入定时必须非零或在各自允许范围内，参与无符号时间比较的间隔限制在半个 tick 空间。
 * 容量同时受下标类型和 BEGIN/END 边界预留约束。
 * EN: Validate timing ranges within half the tick space for elapsed comparisons; queue
 *     capacities must fit index types and touch boundary reservations.
 */
#if (APP_INPUT_KEY_RELEASE_POLL_MS == 0U) ||                          \
    (APP_INPUT_KEY_RELEASE_POLL_MS >= APP_INPUT_KEY_LONG_PRESS_MS) || \
    (APP_INPUT_KEY_LONG_PRESS_MS > 0x7FFFFFFFU)
#error "Invalid key tracking timing"
#endif

#if (APP_INPUT_KEY_QUEUE_CAPACITY == 0U) || (APP_INPUT_KEY_QUEUE_CAPACITY > 255U)
#error "Invalid key queue capacity"
#endif

#if APP_INPUT_KEY_GUARD_MS > 0x7FFFFFFFU
#error "Invalid key guard interval"
#endif

#if (APP_INPUT_TOUCH_FAST_ATTEMPTS == 0U) || (APP_INPUT_TOUCH_FAST_ATTEMPTS > 255U)
#error "Invalid touch fast attempt threshold"
#endif

#if (APP_INPUT_TOUCH_FAST_RETRY_MS == 0U) || (APP_INPUT_TOUCH_FAST_RETRY_MS > 0x7FFFFFFFU)
#error "Invalid touch fast retry interval"
#endif

#if (APP_INPUT_TOUCH_SLOW_RETRY_MS == 0U) || (APP_INPUT_TOUCH_SLOW_RETRY_MS > 0x7FFFFFFFU)
#error "Invalid touch slow retry interval"
#endif

#if (APP_INPUT_TOUCH_EVENT_CAPACITY < 4U) || (APP_INPUT_TOUCH_EVENT_CAPACITY > 255U)
#error "Invalid touch event capacity"
#endif

#if (APP_INPUT_TOUCH_SAMPLE_PERIOD_MS == 0U) ||                                                   \
    (APP_INPUT_TOUCH_SAMPLE_PERIOD_MS > 0x7FFFFFFFU) ||                                           \
    (APP_INPUT_TOUCH_UPDATE_PERIOD_MS == 0U) ||                                                   \
    (APP_INPUT_TOUCH_UPDATE_PERIOD_MS > 0x7FFFFFFFU) || (APP_INPUT_TOUCH_TRACK_LIMIT_MS == 0U) || \
    (APP_INPUT_TOUCH_TRACK_LIMIT_MS > 0x7FFFFFFFU) ||                                             \
    (APP_INPUT_TOUCH_REQUEST_TIMEOUT_MS == 0U) ||                                                 \
    (APP_INPUT_TOUCH_REQUEST_TIMEOUT_MS > 0x7FFFFFFFU) ||                                         \
    (APP_INPUT_TOUCH_DATA_TIMEOUT_MS == 0U) || (APP_INPUT_TOUCH_DATA_TIMEOUT_MS > 0x7FFFFFFFU) || \
    (APP_INPUT_TOUCH_RELEASE_POLL_MS == 0U) || (APP_INPUT_TOUCH_RELEASE_POLL_MS > 0x7FFFFFFFU)
#error "Invalid touch timing configuration"
#endif

/*
 * 采集档位、过期阈值和失败门限联动检查；过期阈值必须覆盖正常慢档间隔。
 * 否则只是正常调度等待也会让页面误显示数据无效。
 * EN: Validate acquisition cadence, stale limits and failure thresholds together. Stale time
 *     must exceed normal slow cadence so expected scheduling gaps do not invalidate data.
 */
#if (APP_SENSOR_INA_FAST_PERIOD_MS == 0U) || (APP_SENSOR_INA_FAST_PERIOD_MS > 0x7FFFFFFFU) || \
    (APP_SENSOR_INA_SLOW_PERIOD_MS == 0U) || (APP_SENSOR_INA_SLOW_PERIOD_MS > 0x7FFFFFFFU) || \
    (APP_SENSOR_INA_FAST_PERIOD_MS > APP_SENSOR_INA_SLOW_PERIOD_MS)
#error "Invalid INA sampling periods"
#endif

#if (APP_SENSOR_INA_STALE_MS <= APP_SENSOR_INA_SLOW_PERIOD_MS) || \
    (APP_SENSOR_INA_STALE_MS > 0x7FFFFFFFU)
#error "Invalid INA stale interval"
#endif

#if (APP_SENSOR_INA_FAIL_LIMIT == 0U) || (APP_SENSOR_INA_FAIL_LIMIT > 255U)
#error "Invalid INA failure limit"
#endif

#if (APP_SENSOR_NTC_PERIOD_MS == 0U) || (APP_SENSOR_NTC_PERIOD_MS > 0x7FFFFFFFU) || \
    (APP_SENSOR_NTC_STALE_MS <= APP_SENSOR_NTC_PERIOD_MS) ||                        \
    (APP_SENSOR_NTC_STALE_MS > 0x7FFFFFFFU)
#error "Invalid NTC timing configuration"
#endif

#if (APP_FAN_OFF_PROTECT_RELEASE_DECIC >= APP_FAN_OFF_PROTECT_TRIGGER_DECIC) || \
    (APP_FAN_OFF_PROTECT_TRIGGER_DECIC > 1000U)
#error "Invalid fan OFF protection temperatures"
#endif

#if (APP_FAN_CONTROL_PERIOD_MS == 0U) || (APP_FAN_CONTROL_PERIOD_MS > 0x7FFFFFFFU)
#error "Invalid fan control period"
#endif

/*
 * 检查两条曲线启停回差和线性插值区间，并保证运行 PWM 落在 Driver 接受范围。
 * 这些条件使控制公式无需在运行时处理零分母或反向阈值。
 * EN: Check profile hysteresis, interpolation intervals and Driver PWM bounds, preventing zero
 *     denominators or reversed thresholds in the runtime formula.
 */
#if (APP_FAN_QUIET_STOP_DECIC >= APP_FAN_QUIET_START_DECIC) ||                     \
    (APP_FAN_QUIET_START_DECIC >= APP_FAN_QUIET_FULL_DECIC) ||                     \
    (APP_FAN_QUIET_FULL_DECIC > 1000U) || (APP_FAN_QUIET_MIN_PWM_PERCENT < 20U) || \
    (APP_FAN_QUIET_MIN_PWM_PERCENT > 100U)
#error "Invalid quiet fan curve"
#endif

#if (APP_FAN_AGGRESSIVE_STOP_DECIC >= APP_FAN_AGGRESSIVE_START_DECIC) ||                     \
    (APP_FAN_AGGRESSIVE_START_DECIC >= APP_FAN_AGGRESSIVE_FULL_DECIC) ||                     \
    (APP_FAN_AGGRESSIVE_FULL_DECIC > 1000U) || (APP_FAN_AGGRESSIVE_MIN_PWM_PERCENT < 20U) || \
    (APP_FAN_AGGRESSIVE_MIN_PWM_PERCENT > 100U)
#error "Invalid aggressive fan curve"
#endif

#if (APP_SENSOR_PORT_ACTIVE_OFF_MA >= APP_SENSOR_PORT_ACTIVE_ON_MA) || \
    (APP_SENSOR_PORT_ACTIVE_ON_MA > 32768U)
#error "Invalid port usage current thresholds"
#endif

#if (APP_SENSOR_PORT_ACTIVE_CONFIRM_MS == 0U) ||         \
    (APP_SENSOR_PORT_ACTIVE_CONFIRM_MS > 0x7FFFFFFFU) || \
    (APP_SENSOR_PORT_IDLE_CONFIRM_MS == 0U) || (APP_SENSOR_PORT_IDLE_CONFIRM_MS > 0x7FFFFFFFU)
#error "Invalid port usage confirmation times"
#endif

/*
 * 屏幕三阶段门限均为同一活动起点的累计时间，必须严格递增；
 * 预暗比例、事务重试和唤醒开关也在此统一验证。
 * EN: Screen phase deadlines share one activity origin and must increase strictly. Validate dim
 *     ratio, panel retries and wake switches here too.
 */
#if (APP_SCREEN_DIM_AFTER_MS == 0U) || (APP_SCREEN_DIM_AFTER_MS >= APP_SCREEN_OFF_AFTER_MS) || \
    (APP_SCREEN_OFF_AFTER_MS >= APP_SCREEN_SLEEP_AFTER_MS) ||                                  \
    (APP_SCREEN_SLEEP_AFTER_MS > 0x7FFFFFFFU)
#error "Invalid screen timeout configuration"
#endif

#if (APP_SCREEN_PORT_REVEAL_MS > 0x7FFFFFFFU)
#error "Invalid port wake reveal interval"
#endif

#if (APP_SCREEN_DIM_PERCENT == 0U) || (APP_SCREEN_DIM_PERCENT > 100U)
#error "Invalid screen dim percentage"
#endif

#if (APP_SCREEN_PANEL_RETRY_MS == 0U) || (APP_SCREEN_PANEL_RETRY_MS > 0x7FFFFFFFU)
#error "Invalid screen panel retry interval"
#endif

#if ((APP_SCREEN_ALARM_WAKE_ENABLE != APP_DISABLED) &&    \
     (APP_SCREEN_ALARM_WAKE_ENABLE != APP_ENABLED)) ||    \
    ((APP_SCREEN_ALARM_HOLD_ENABLE != APP_DISABLED) &&    \
        (APP_SCREEN_ALARM_HOLD_ENABLE != APP_ENABLED)) || \
    ((APP_SCREEN_PORT_WAKE_ENABLE != APP_DISABLED) &&     \
        (APP_SCREEN_PORT_WAKE_ENABLE != APP_ENABLED))
#error "Invalid screen wake configuration"
#endif

#if ((APP_I2C_RECOVERY_ENABLE != APP_DISABLED) && (APP_I2C_RECOVERY_ENABLE != APP_ENABLED)) || \
    (APP_I2C_RECOVERY_FAIL_LIMIT == 0U) || (APP_I2C_RECOVERY_FAIL_LIMIT > 255U) || \
    (APP_I2C_RECOVERY_RETRY_MS == 0U) || (APP_I2C_RECOVERY_RETRY_MS > 0x7FFFFFFFU)
#error "Invalid runtime I2C recovery policy"
#endif

#endif /* APP_CONFIG_H */