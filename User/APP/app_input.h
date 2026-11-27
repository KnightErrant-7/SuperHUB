/**
 * @file app_input.h
 * IRQ 通知、按键释放跟踪与触摸事件队列；ISR 和主循环职责分离。
 * EN: IRQ notifications, key-release tracking and touch events with separate ISR/main-loop
 *     ownership.
 */

#ifndef APP_INPUT_H
#define APP_INPUT_H

#include "stm32f10x.h"
#include "com_status.h"
#include "drv_init.h"
#include "app_config.h"

/*
 * APP 键号从 0 开始，业务在 app_main 中分派；
 * 输入层只报告键号及长短按，不直接控制 SD、声音或背光。
 * EN: APP key IDs start at zero and app_main dispatches business actions. The input layer
 *     reports ID/duration only, without controlling SD, audio or backlight.
 */
typedef enum
{
    APP_KEY_1 = 0,
    APP_KEY_2,
    APP_KEY_3,
    APP_KEY_COUNT
} app_key_id_t;

typedef enum
{
    /*
     * ONCE 为独立事件；连续滑动依次为 BEGIN、若干有变化的 UPDATE、END。
     * 异常结束同样发 END，由 end_reason 告知页面取消而不是提交操作。
     * EN: ONCE is independent; tracked slides emit BEGIN, changed UPDATE values and END.
     *     Abnormal END carries its reason so pages cancel rather than commit.
     */
    APP_TOUCH_PHASE_ONCE = 0,
    APP_TOUCH_PHASE_BEGIN,
    APP_TOUCH_PHASE_UPDATE,
    APP_TOUCH_PHASE_END
} app_touch_phase_t;

typedef enum
{
    /*
     * RELEASE 才是正常抬手；LIMIT 为最长跟踪时间到期，
     * IO_ERROR 为有效数据断档，REPLACED 为新通知替换旧组。
     * EN: RELEASE is normal lift, LIMIT expires tracking duration, IO_ERROR marks a valid-data
     *     outage and REPLACED supersedes the old group with a new notification.
     */
    APP_TOUCH_END_NONE = 0,
    APP_TOUCH_END_RELEASE,
    APP_TOUCH_END_LIMIT,
    APP_TOUCH_END_IO_ERROR,
    APP_TOUCH_END_REPLACED
} app_touch_end_reason_t;

typedef struct
{
    /*
     * IRQ 通知序号，不等同于物理接触次数。
     * EN: IRQ notification sequence, not a physical-contact counter.
     */
    uint32_t sequence;

    /*
     * raw 所属成功读取对应的本轮软件时刻，单位 ms；不是芯片内部采样时刻。
     * EN: Software timestamp associated with the successful raw read, in milliseconds.
     */
    uint32_t sample_tick_ms;

    app_touch_phase_t phase;
    app_touch_end_reason_t end_reason;

    /*
     * 本组锁存手势，后续 raw.gesture 为 0 时仍保留。
     * EN: Latch the sequence gesture even if later raw.gesture becomes zero.
     */
    uint8_t gesture;

    /*
     * 同一次读取的完整样本，始终保留 x 和 y。
     * EN: Retain both coordinates from the same complete read.
     */
    drv_cst816_touch_data_t raw;
} app_touch_event_t;

typedef struct
{
    app_key_id_t id;

    /*
     * 从按下IRQ到主循环观察到松开的估计时长，单位ms。
     * EN: Estimated duration from press IRQ to main-loop observation of release, in
     *     milliseconds.
     */
    uint32_t duration_ms;
} app_key_event_t;

typedef enum
{
    APP_INPUT_EVENT_KEY_SHORT_PRESS = 0,
    APP_INPUT_EVENT_TOUCH_SAMPLE,
    APP_INPUT_EVENT_KEY_LONG_PRESS
} app_input_event_type_t;

/*
 * 短按/长按事件均只在松开后发布。
 * 按键tick_ms：主循环观察到松开的时间。
 * 触摸tick_ms：本轮软件事件生成时间。
 * 根据type读取联合成员。
 * 触摸raw对应时间仍由sample_tick_ms表示。
 * EN: Publish both short/long key events only after release. Key tick_ms is the observed release
 *     time; touch tick_ms is event creation time. Read the union by type; raw touch sample time
 *     remains sample_tick_ms.
 */
typedef struct
{
    app_input_event_type_t type;
    uint32_t tick_ms;

    union
    {
        app_key_event_t key;
        app_touch_event_t touch;
    } data;
} app_input_event_t;

/*
 * 触摸采样诊断，不等同于屏幕报警状态。
 * EN: Touch acquisition diagnostics, separate from screen alarm state.
 */
typedef struct
{
    status_t last_status;
    uint8_t consecutive_failures;

    /*
     * ISR 通知在主循环取走前发生合并，计数饱和。
     * EN: Saturating count of merged notifications while an ISR notification is still pending.
     */
    uint16_t merged_irq_count;

    /*
     * I2C 读取期间通知序号改变，该结果未发布。
     * EN: An IRQ sequence changed during I2C, so that read was not published to the old
     *     sequence.
     */
    uint16_t interrupted_read_count;

    /*
     * 尚未形成首事件的请求被替换或过期。
     * EN: Requests replaced or expired before producing their first event.
     */
    uint16_t unread_irq_count;

    /*
     * 进入队列背压的次数，不等同于硬件丢失次数。
     * EN: Entries into queue backpressure, not a count of hardware-lost samples.
     */
    uint16_t queue_wait_count;
} app_input_touch_status_t;

/**
 * @brief 软件初始化，由 app_init 调用一次。
 * 不初始化 GPIO/EXTI，不改变器件配置。
 * 重复调用返回 BUSY；初始化前的键 IRQ 忽略。
 * EN: Software initialization once through app_init; no GPIO/EXTI initialization or device
 *     configuration. Repeated calls return BUSY; pre-initialization key IRQs are ignored.
 */
status_t app_input_init(void);

/**
 * @brief 仅从共享 EXTI9_5 的按键分支调用。
 * 记录键号与时间，不执行消抖、控制或打印。
 * 队列满时丢弃新项并累计溢出计数。
 * EN: Call only from the key branch of shared EXTI9_5. Store key ID/time only, with no debounce,
 *     control or printing. When full, discard new items and count overflow.
 */
void app_input_on_key_irq(app_key_id_t key, uint32_t tick_ms);

/**
 * @brief 主循环每轮调用，取走一个应用事件。
 * 内部在处理按键时推进活动键的GPIO释放检测，不访问I2C。
 * 键/触摸同时待取时交替交付，触摸保持原队列顺序。
 * 初始化前或无事件返回NO_DATA，空指针返回INVALID_PARAM。
 * 失败不修改输出。
 * EN: Consume one application event from the main loop. Key handling advances GPIO release
 *     checks for active keys without I2C access. Alternate key/touch delivery when both are
 *     pending, preserving touch queue order. NO_DATA means uninitialized or empty; INVALID_PARAM
 *     means NULL; failure leaves output unchanged.
 */
status_t app_input_get_event(app_input_event_t *event);

/**
 * @brief 读取按键丢失累计数，饱和至65535。
 * 包含原始IRQ队列满，以及未观察到释放便被新按下替换。
 * 保留原函数名，仅读取不清零。
 * EN: Read, without clearing, the key loss total saturated at 65535. Include a full raw IRQ
 *     queue and a new press replacing an unobserved release. Keep the historical API name.
 */
uint16_t app_input_get_key_overflow_count(void);

/**
 * @brief 仅从触摸 EXTI 分支调用。
 * 记录最新 IRQ 时间和待处理标志，不访问 I2C。
 * 初始化前的调用忽略。
 * EN: Call only from touch EXTI. Record notification/time without I2C access; calls before
 *     initialization are ignored.
 */
void app_input_on_touch_irq(uint32_t tick_ms);

/**
 * @brief 仅主循环调用，每次至多执行一次同步 Driver 读取。
 * 正常滑动约 15 ms 采样，变化时最小 30 ms 发布 UPDATE。
 * ONCE/BEGIN/END 就绪后立即排队。
 * 单组最长 1000 ms，新 IRQ 会终止旧组并处理新通知。
 * 没有到期工作时立即返回，不等待松手或下一周期。
 * EN: Main-loop only, with at most one synchronous Driver read per call. Default tracking
 *     samples about every 15 ms and publishes changed UPDATE values no faster than 30 ms. Queue
 *     ONCE/BEGIN/END when ready; track at most 1000 ms and replace old sequences on new IRQ.
 *     Return immediately when nothing is due, never waiting for release or a future period.
 */
void app_input_step(uint32_t now_ms);

/**
 * @brief 获取触摸采样诊断。
 * 返回 OK 表示成功取得快照，实际读取结果见 last_status。
 * 尚未尝试读取时 last_status 为 NO_DATA。
 * 连续失败数饱和至 255，读取成功清零。
 * merged_irq_count 统计待取 IRQ 标志已置位时再次到来的 IRQ，
 * 饱和至 65535，不代表全部丢失样本数量。
 * 初始化前返回 NO_DATA，空指针返回 INVALID_PARAM；
 * 失败不修改输出。
 * EN: Copy touch diagnostics; OK means retrieval succeeded, with the read outcome in last_status
 *     (NO_DATA before any attempt). Failure count saturates at 255 and clears on a successful
 *     read. merged_irq_count saturates at 65535 and is not a total loss count. NO_DATA means
 *     uninitialized and INVALID_PARAM NULL output; these failures preserve output.
 */
status_t app_input_get_touch_status(app_input_touch_status_t *info);

#endif /* APP_INPUT_H */