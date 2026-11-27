/**
 * @file app_control.h
 * 统一输出控制、风扇策略和屏幕电源状态机；不在运行层初始化硬件。
 * EN: Unified output control, fan policy and screen power progression without hardware
 *     initialization here.
 */

#ifndef APP_CONTROL_H
#define APP_CONTROL_H

#include "stm32f10x.h"
#include "com_status.h"
#include "drv_port_ctrl.h"
#include "app_config.h"
#include "drv_init.h"
#include "app_sensor.h"
#include "bsp_systick.h"

/*
 * 控制输出的逻辑状态：0 关闭，1 打开；不是负载健康反馈。
 * EN: Logical configured switch state: zero OFF, one ON; it is not load-health feedback.
 */
typedef enum
{
    APP_SWITCH_OFF = 0,
    APP_SWITCH_ON
} app_switch_state_t;

/*
 * 用户选择的风扇策略，与 Driver 当前输出模式不同。
 * EN: The user-selected fan policy differs from the Driver's current output mode.
 */
typedef enum
{
    APP_FAN_MODE_AUTO = 0,
    APP_FAN_MODE_ALWAYS_ON,
    APP_FAN_MODE_ALWAYS_OFF
} app_fan_mode_t;

typedef enum
{
    APP_FAN_CURVE_QUIET = 0,
    APP_FAN_CURVE_AGGRESSIVE
} app_fan_curve_t;

/*
 * 位编号复用现有物理端口编号，只定义四路下行。
 * EN: Use physical port IDs as bit positions, defining the four downstream ports only.
 */
#define APP_FAN_PORT_DOWN_A_VERTICAL   ((uint8_t)(1U << APP_PORT_DOWN_USB_A_VERTICAL))

#define APP_FAN_PORT_DOWN_C_HORIZONTAL ((uint8_t)(1U << APP_PORT_DOWN_USB_C_HORIZONTAL))

#define APP_FAN_PORT_DOWN_A_HORIZONTAL ((uint8_t)(1U << APP_PORT_DOWN_USB_A_HORIZONTAL))

#define APP_FAN_PORT_DOWN_C_VERTICAL   ((uint8_t)(1U << APP_PORT_DOWN_USB_C_VERTICAL))

#define APP_FAN_DOWNSTREAM_MASK                                                \
    ((uint8_t)(APP_FAN_PORT_DOWN_A_VERTICAL | APP_FAN_PORT_DOWN_C_HORIZONTAL | \
               APP_FAN_PORT_DOWN_A_HORIZONTAL | APP_FAN_PORT_DOWN_C_VERTICAL))

/*
 * 本次控制调用的输入。
 * sensor可为NULL，表示当前没有可用测量快照。
 * 非NULL时，快照必须在本次调用结束前保持有效。
 * control不保存指针、不修改快照。
 * EN: Input borrowed for this control call only. sensor may be NULL; a supplied snapshot must
 *     remain valid until the call returns. Control never retains its pointer or modifies it.
 */
typedef struct
{
    const app_sensor_snapshot_t *sensor;

    /*
     * 位号沿用物理端口枚举，四个下行位不等同于连续的最低四位。
     * 只有 ports_valid 启用时才解释掩码，UFP/保留位不参与数量和指定口项；UFP功率独立处理。
     * EN: Bits follow physical port IDs, not simply the lowest four positions. Interpret the
     *     mask only when ports_valid is enabled; exclude upstream/reserved bits from count/per-port
     *     terms. UFP power compensation is independent.
     */
    uint8_t active_ports_mask;

    /*
     * APP_ENABLED：位图来自有效的稳定端口状态。
     * APP_DISABLED：状态未知，暂不使用数量/特定口补偿。
     * EN: APP_ENABLED means the mask comes from valid stable usage states. APP_DISABLED suspends
     *     count/per-port compensation while those states are unknown.
     */
    uint8_t ports_valid;
} app_control_fan_input_t;

/**
 * @brief 独立计算补偿温度，单位0.1°C，不访问硬件。
 * curve为QUIET/AGGRESSIVE，不是AUTO/常开/常关。
 * 总量＝数量补偿＋特定口附加值＋UFP功率最高命中级的目标补偿，等级之间不累加。
 * ports_valid无效只跳过数量/特定口项；UFP的has_value/valid/last_status独立判断。
 * sensor须由当前时刻的get_snapshot取得，valid已包含过期判断；NULL或无效UFP仅跳过功率项。
 * 功率使用有符号mW，严格超过正/负门限才命中；本查询无锁存/隐式回差。
 * 返回值供AUTO等效温度启停/调速及UI等效点共用，不回写NTC温度。
 * 可在control初始化前调用。
 * 非法参数、功率表范围/顺序错误或总补偿超出uint16_t范围返回INVALID_PARAM，
 * 失败不修改compensation_decic。
 * EN: Pure compensation query in deci-degrees, without hardware access. curve selects
 *     QUIET/AGGRESSIVE, not AUTO/manual mode. Sum count/per-port additions and the highest UFP
 *     power tier target; do not accumulate power tiers. ports_valid gates downstream terms only.
 *     Supply a snapshot freshly checked by get_snapshot: UFP has_value/valid/status gate power
 *     independently; NULL/unavailable UFP skips this term. Signed mW must strictly cross either
 *     threshold. No hidden latch/hysteresis; AUTO and UI share the addition without rewriting
 *     NTC temperature. Works before initialization. Invalid input, power
 *     table ranges/order or uint16_t total overflow leave compensation_decic unchanged.
 */
status_t app_control_get_fan_compensation(app_fan_curve_t curve,
    const app_control_fan_input_t *input,
    uint16_t *compensation_decic);

/**
 * @brief 主循环推进AUTO调速及常关超温保护，不从ISR调用。
 * 时间单位ms，input仅在本次同步调用期间借用。
 * AUTO以真实NTC＋总补偿的等效温度统一判断启停/回差并计算PWM。
 * 常关仍只按真实温度决定OFF/MAX；补偿不改变NTC有效性或原始测量值。
 * 常开由模式设置接口立即执行MAX。
 * OK：完成一次有效控制。
 * NO_DATA：未初始化、未到期、常开模式或温度不可用。
 * AUTO/常关温度不可用时保持实际输出及保护记忆。
 * EN: Main-loop-only AUTO control and ALWAYS_OFF overtemperature protection. Time is
 *     milliseconds and input is borrowed for the call. AUTO uses actual NTC plus total
 *     compensation for both hysteresis and duty. ALWAYS_OFF gates OFF/MAX from actual NTC only;
 *     the mode setter applies ALWAYS_ON/MAX immediately. Measurements and NTC validity stay real.
 *     OK means one valid control action; NO_DATA covers uninitialized, not due, ALWAYS_ON or
 *     unavailable temperature. Invalid temperature retains actual output and hysteresis memory.
 */
status_t app_control_step(uint32_t now_ms, const app_control_fan_input_t *input);

/*
 * 用户选择，与背光当前是否开启分开。
 * EN: User preference is separate from whether the backlight is currently enabled.
 */
typedef enum
{
    APP_SCREEN_MODE_AUTO = 0,
    APP_SCREEN_MODE_ALWAYS_ON
} app_screen_mode_t;

/*
 * 屏幕业务阶段，不代替Driver的背光和面板状态。
 * EN: Business screen phase is separate from the Driver's backlight and panel states.
 */
typedef enum
{
    APP_SCREEN_PHASE_NORMAL = 0,
    APP_SCREEN_PHASE_DIM,
    APP_SCREEN_PHASE_OFF,
    APP_SCREEN_PHASE_WAKING,

    APP_SCREEN_PHASE_ENTERING_SLEEP,
    APP_SCREEN_PHASE_SLEEP
} app_screen_phase_t;

/*
 * 统一控制状态。
 * 初始化由 main 完整填写，运行时由 app_control 维护。
 * 对外只提供副本；配置状态不代表负载健康或实测转速。
 * EN: Unified control state: main supplies startup values and app_control maintains runtime
 *     values. Getters return copies; configured output is not load feedback or measured fan
 *     speed.
 */

typedef struct
{
    app_switch_state_t sd_state;
    app_switch_state_t audio_state;

    /*
     * 用户正常亮度设定，0～100%。
     * 自动预暗不修改这个值，现有滑条继续使用此字段。
     * EN: The user's normal 0..100-percent brightness. Automatic dimming preserves it, and the
     *     slider edits this setting.
     */
    uint8_t brightness_percent;

    /*
     * 实际CCR配置，0～100%。
     * 关背光后仍保留；此时不代表背光正在输出。
     * EN: Actual configured CCR percentage, retained when backlight is OFF; it does not imply
     *     light is currently being output.
     */
    uint8_t backlight_percent;

    drv_lcd_backlight_state_t backlight_state;
    drv_lcd_panel_state_t lcd_panel_state;

    /*
     * mode 为用户偏好，phase 为软件转换阶段；背光和面板各保留真实配置字段。
     * 常亮选择不意味着跳过安全睡醒事务或直接根据背光推断面板状态。
     * EN: mode is user preference and phase is software progression; backlight and panel retain
     *     independent configuration. Always-on does not bypass safe transaction sequencing.
     */
    app_screen_mode_t screen_mode;
    app_screen_phase_t screen_phase;

    /*
     * 红警期间临时保持亮屏，不改写用户screen_mode。
     * EN: Hold normal visibility temporarily during a red alarm without overwriting the user's
     *     screen_mode.
     */
    uint8_t screen_alarm_hold;

    /*
     * APP拥有的唤醒展示元数据，位号对应app_port_id_t；不是端口真实usage。
     * reveal_mask指定暂用旧颜色的下行口，previous_active_mask中1为旧活跃、0为旧空闲。
     * 仅端口触发的暗屏唤醒设置，背光成功恢复后短暂保持；0表示正常显示。
     * main无需填写，app_control_init清零；UI只借用随帧冻结的副本。
     * EN: APP-owned wake presentation metadata, indexed by app_port_id_t, not actual usage.
     *     reveal_mask selects downstream cards held in their prior colors; previous bits encode
     *     prior ACTIVE (one) or IDLE (zero). Arm only on a port-triggered dark wake and hold
     *     briefly after successful backlight restore. Init clears these fields; main need not
     *     populate them. UI consumes immutable frame copies only.
     */
    uint8_t screen_port_reveal_mask;
    uint8_t screen_port_previous_active_mask;

    /*
     * mode/curve 是用户策略，output_state/pwm 是执行后的输出配置。
     * 保护可以使常关策略暂时输出 MAX，显示时不能只看用户模式推断实际百分比。
     * EN: Mode/profile describe user policy while output mode/PWM describe configured execution.
     *     Protection may force MAX under ALWAYS_OFF, so mode alone cannot determine actual duty.
     */
    app_fan_mode_t fan_mode;
    app_fan_curve_t fan_curve;

    drv_fan_state_t fan_output_state;

    /*
     * OFF/MAX时仍可保留，不代表当前有效输出百分比。
     * EN: OFF/MAX may retain this old CCR setting; it is not necessarily the effective output
     *     percentage.
     */
    uint8_t fan_pwm_percent;
} app_control_state_t;

/**
 * @brief 验证并复制完整启动状态，不保存外部指针、不写硬件。
 * 前置条件：main 已完成 BSP/Driver 初始化及状态读取。
 * 非法参数返回 INVALID_PARAM，重复初始化返回 BUSY。
 * 不要求背光和面板同时开启或关闭。
 * 所有公共接口仅在主循环调用。
 * EN: Validate and copy complete startup state without retaining pointers or programming
 *     hardware. main must already initialize BSP/Driver and read initial states. Invalid input
 *     returns INVALID_PARAM and repeated initialization BUSY. Backlight and panel need not be
 *     enabled/disabled together. Public control APIs are main-loop-only.
 */
status_t app_control_init(const app_control_state_t *initial_state);

/**
 * @brief 设置对应开关，只接受 APP_SWITCH_OFF/ON。
 * 初始化前返回 NO_DATA，非法值不改变输出和软件状态。
 * EN: Set SD/audio using APP_SWITCH_OFF/ON only. Return NO_DATA before initialization; invalid
 *     values preserve hardware and software output.
 */
status_t app_control_set_sd(app_switch_state_t state);

/**
 * @brief 将音频逻辑开关传给 Driver，并保存已配置状态。
 * EN: Set the audio switch through Driver and store its configured state.
 */
status_t app_control_set_audio(app_switch_state_t state);

/**
 * @brief 根据当前软件状态翻转开关，内部使用同一设置入口。
 * EN: Toggle from the current software state through the same setter path.
 */
status_t app_control_toggle_sd(void);

/**
 * @brief 根据当前配置翻转音频开关，复用统一设置接口。
 * EN: Toggle audio from current state through the shared setter.
 */
status_t app_control_toggle_audio(void);

/**
 * @brief 设置用户正常亮度，单位%，允许0～100。
 * 预暗阶段实际输出按配置比例换算，用户设定仍保存原值。
 * 仅接受NORMAL/DIM且背光PWM、面板ACTIVE的状态，
 * 否则返回BUSY，不自动唤醒。
 * UI仍使用现有1～100%调节范围。
 * EN: Set normal brightness, 0..100 percent. DIM applies the configured fraction to actual
 *     output but retains the requested normal setting. Only NORMAL/DIM with PWM backlight and
 *     ACTIVE panel may adjust; otherwise return BUSY without waking. The UI slider retains its
 *     1..100 range.
 */
status_t app_control_set_brightness(uint8_t brightness_percent);

/**
 * @brief 切换背光模式，只接受 LCD_BACKLIGHT_OFF/PWM。
 * 保留 CCR 中的亮度配置。
 * 不发送 DISPON/SLPOUT，不改变面板输出或休眠状态。
 * EN: Select LCD_BACKLIGHT_OFF/PWM while retaining CCR. Do not send DISPON/SLPOUT or change
 *     panel display/sleep state.
 */
status_t app_control_set_backlight(drv_lcd_backlight_state_t mode);

/**
 * @brief 选择风扇策略，保留所选曲线。
 * ALWAYS_ON立即设置MAX。
 * AUTO/ALWAYS_OFF先保存模式并请求及时重算，
 * 保留当前输出，下一次step使用有效温度执行。
 * 常关超温时可临时输出MAX，用户模式仍为常关。
 * 温度不可用时保持输出，切模式不直接清除保护记忆。
 * OK表示请求已接受，不保证实际输出已经变化。
 * 初始化前返回NO_DATA，非法参数返回INVALID_PARAM。
 * EN: Select a fan policy and preserve its profile. ALWAYS_ON applies MAX now; AUTO/ALWAYS_OFF
 *     store policy, retain output and request the next step to evaluate valid temperature first.
 *     OFF protection may force MAX without changing the selected mode. Unavailable temperature
 *     retains output and protection memory. OK acknowledges the request, not necessarily an
 *     output change; NO_DATA means uninitialized and INVALID_PARAM invalid input.
 */
status_t app_control_set_fan_mode(app_fan_mode_t mode);

/**
 * @brief 选择 QUIET/AGGRESSIVE 曲线。
 * 保存选择，不立即改变输出；后续自动控制使用该选择。
 * 以上接口仅在主循环调用。
 * 初始化前返回 NO_DATA，非法参数返回 INVALID_PARAM。
 * EN: Select QUIET/AGGRESSIVE for later automatic control without immediately changing output.
 *     Main-loop-only; return NO_DATA before initialization or INVALID_PARAM for an invalid
 *     profile.
 */
status_t app_control_set_fan_curve(app_fan_curve_t curve);

/**
 * @brief 复制当前状态，不暴露内部变量。
 * 空指针或初始化前调用时，不修改调用者的输出。
 * 所有接口仅在主循环调用，不从 ISR 调用。
 * EN: Copy current state without exposing internal variables. NULL output or calls before
 *     initialization leave output unchanged. Main-loop-only, not ISR-safe.
 */
status_t app_control_get_state(app_control_state_t *state);

/**
 * @brief 查询不含端口/功率补偿的基础曲线。
 * temperature_decic：基础曲线横轴温度，单位0.1°C，范围0～1000。
 * 查询内部传0补偿，绘图时该横轴代表等效温度；不把运行补偿重复加到曲线上。
 * previous_output：计算前的输出状态，接受OFF/PWM/MAX。
 *   OFF用于观察升温启动分支；
 *   PWM/MAX用于观察降温停止分支。
 * 不操作硬件、不依赖control初始化，不改变真实输出。
 * 成功写入0～100%；失败不修改调用者输出。
 * EN: Query the base profile at 0..1000 deci-degrees with zero additions. The graph treats
 *     this axis as effective temperature; runtime additions move the marker, not the curve.
 *     previous_output accepts OFF/PWM/MAX: OFF shows the heating-start branch and PWM/MAX the
 *     cooling-stop branch. No hardware, initialization dependency or control side effects. Write
 *     0..100 percent only on success.
 */
status_t app_control_get_fan_base_pwm(app_fan_curve_t curve,
    uint16_t temperature_decic,
    drv_fan_state_t previous_output,
    uint8_t *pwm_percent);

/**
 * @brief 设置自动/常亮模式，同时作为一次有效操作重新计时。
 * 息屏时请求唤醒；入睡事务已受理时先完成该事务。
 * EN: Select AUTO/ALWAYS_ON and restart inactivity timing as a user action. Request wake when
 *     dark; an accepted sleep transaction completes before reversing direction.
 */
status_t app_control_set_screen_mode(app_screen_mode_t mode, uint32_t now_ms);

/**
 * @brief 通知一次有效用户操作。
 * DIM恢复亮度；OFF/SLEEP请求唤醒。
 * 入睡事务已受理时仅保存唤醒请求，不交错面板命令。
 * 不直接打开息屏背光，触摸整组消费由输入路由负责。
 * EN: Record a user action: restore normal brightness from DIM or request wake from OFF/SLEEP.
 *     An accepted sleep transaction first records a pending wake, avoiding interleaved panel
 *     commands. Do not directly light a dark panel; app_main owns wake-touch sequence
 *     suppression.
 */
status_t app_control_screen_activity(uint32_t now_ms);

/**
 * @brief 屏幕实体键操作，仅主循环调用。
 * NORMAL/DIM：关闭背光，请求LCD深睡。
 * OFF/SLEEP：请求唤醒主页面并恢复原设定亮度。
 * ENTERING_SLEEP/WAKING：沿用已有事务与唤醒合并逻辑。
 * 不改变正常亮度设定及自动/常亮选择。
 * OK表示请求已接受，不表示面板事务已完成。
 * 初始化前返回NO_DATA。
 * EN: Main-loop screen-key action: NORMAL/DIM disables backlight and requests deep sleep;
 *     OFF/SLEEP wakes HOME with saved brightness. ENTERING_SLEEP/WAKING reuse
 *     transaction/request coalescing. Preserve normal brightness and screen preference. OK means
 *     accepted, not panel completion; uninitialized returns NO_DATA.
 */
status_t app_control_screen_toggle(uint32_t now_ms);

/**
 * @brief 主循环推进预暗、息屏、深睡及报警策略。
 * 内部独占推进面板事务并消费面板结果，不消费像素DMA结果。
 * sensor仅在调用期间借用；NULL时保留此前报警状态。
 * 不等待DMA或整帧，不调用硬件初始化。
 * EN: Advance dim/off/deep-sleep and alarm policy in the main loop. Own panel stepping/result
 *     consumption only, not pixel-DMA results. Borrow sensor for the call; NULL preserves prior
 *     alarm state. Never wait for DMA/full frames or initialize hardware here.
 */
status_t app_control_screen_step(uint32_t now_ms, const app_sensor_snapshot_t *sensor);

/**
 * @brief 仅由ui_core反馈。
 * ENABLED表示旧帧、renderer及其结果均已释放；
 * 启动任何新帧前必须反馈DISABLED。
 * 依赖renderer是唯一像素发送者的既有约定。
 * 非ENABLED值按DISABLED处理。
 * EN: Only ui_core reports this handshake. ENABLED means its old frame, renderer and pending
 *     result are released; report DISABLED before starting another frame. This depends on
 *     renderer being the sole runtime pixel sender. Treat other values as DISABLED.
 */
void app_control_screen_set_ui_quiet(uint8_t quiet);

/**
 * @brief ENABLED表示当前业务阶段允许绘图，面板ACTIVE，
 * 且没有本模块尚未消费的面板事务。
 * 不表示像素DMA空闲，不消费任何结果。
 * EN: ENABLED permits drawing only in allowed business phases with ACTIVE panel and no
 *     unconsumed panel transaction. It does not mean pixel DMA is idle and consumes no results.
 */
uint8_t app_control_screen_can_render(void);

/**
 * @brief 仅供UI在本次新HOME整帧成功后调用。
 * 面板必须已经ACTIVE，且面板事务结果已释放。
 * 恢复背光和用户亮度，重新开始无操作计时。
 * EN: Only UI calls this after a complete new HOME wake frame. Require an ACTIVE panel and
 *     consumed panel result, then restore backlight/normal brightness and restart inactivity
 *     timing.
 */
status_t app_control_screen_finish_wake(uint32_t now_ms);

#endif /* APP_CONTROL_H */