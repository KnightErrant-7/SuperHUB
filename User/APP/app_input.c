/**
 * @file app_input.c
 * IRQ 通知、按键释放跟踪与触摸事件队列；ISR 和主循环职责分离。
 * EN: IRQ notifications, key-release tracking and touch events with separate ISR/main-loop
 *     ownership.
 */

#include "app_input.h"
#include "debug_config.h"
#include "app_config.h"
#include "bsp_exti.h"

typedef struct
{
    app_key_id_t key;
    uint32_t tick_ms;
} app_input_key_irq_event_t;

/*
 * 触摸状态：IDLE 无待处理；FIRST 等首样本；TRACK 定时跟踪；
 * RELEASE 是异常结束后的释放确认，不再产生本组移动事件。
 * EN: Touch states: IDLE has no work, FIRST waits for its first sample, TRACK samples movement,
 *     and RELEASE confirms lift after abnormal termination without more movement events.
 */
typedef enum
{
    APP_TOUCH_RUN_IDLE = 0,
    APP_TOUCH_RUN_FIRST,
    APP_TOUCH_RUN_TRACK,
    APP_TOUCH_RUN_RELEASE
} app_touch_run_state_t;

typedef struct
{
    /*
     * ISR 发布，主循环通过短临界区读取。
     * EN: ISR publishes these fields; the main loop reads them in a short critical section.
     */
    volatile uint8_t irq_pending;
    volatile uint32_t irq_sequence;
    volatile uint32_t irq_tick_ms;
    volatile uint16_t merged_irq_count;

    /*
     * 以下成员仅主循环访问。
     * EN: The following fields belong to the main loop only.
     */
    app_touch_run_state_t state;

    /*
     * 主循环锁存的本组序号及毫秒时刻。request_irq_ms 留存硬件通知时间，
     * request_ms 作为首请求超时基准；start/valid/publish 分别用于跟踪、断档和发布节奏。
     * EN: Main-loop sequence/timestamps: retain IRQ time separately, use request acceptance for
     *     first-sample timeout, and track start/valid/publish times independently.
     */
    uint32_t sequence;
    uint32_t request_irq_ms;
    uint32_t request_ms;
    uint32_t start_ms;
    uint32_t last_attempt_ms;
    uint32_t last_valid_ms;
    uint32_t last_publish_ms;

    /*
     * latest 是本组最后一次完整成功读取；gesture 锁存首样本手势。
     * published_x/y 只用于抑制坐标未变化的 UPDATE，不能替代完整 latest。
     * EN: latest holds the last complete successful read and gesture latches its initial
     *     direction. Published coordinates suppress unchanged UPDATE only; they do not replace
     *     the full sample.
     */
    drv_cst816_touch_data_t latest;
    uint8_t gesture;
    uint8_t published_x;
    uint8_t published_y;

    status_t last_status;
    uint8_t consecutive_failures;

    uint16_t interrupted_read_count;
    uint16_t unread_irq_count;
    uint16_t queue_wait_count;

    uint8_t queue_waiting;
    uint8_t prefer_touch;
    uint8_t read_index;
    uint8_t write_index;
    uint8_t count;
} app_input_touch_context_t;

static app_input_touch_context_t s_touch;

static app_input_event_t s_touch_queue[APP_INPUT_TOUCH_EVENT_CAPACITY];

static volatile uint8_t s_input_initialized = APP_DISABLED;

/*
 * 单一生产者：共享 EXTI9_5 ISR。
 * 消费者：主循环，出队时使用短临界区。
 * EN: One producer: the shared EXTI9_5 ISR. The main loop consumes events using a short critical
 *     section.
 */
static volatile app_input_key_irq_event_t s_key_queue[APP_INPUT_KEY_QUEUE_CAPACITY];

static volatile uint8_t s_key_write_index = 0U;
static volatile uint8_t s_key_read_index = 0U;
static volatile uint8_t s_key_count = 0U;
static volatile uint16_t s_key_overflow_count = 0U;

/*
 * 以下重复边沿抑制状态只由主循环访问。
 * EN: These repeated-edge suppression records are main-loop-owned.
 */
static uint32_t s_last_key_ms[APP_KEY_COUNT];
static uint8_t s_key_has_last[APP_KEY_COUNT];

typedef enum
{
    /*
     * 按键状态：IDLE 无跟踪；TRACK 由按下 IRQ 启动并按需查释放；
     * READY 已观察释放，保留时长结果直到消费者取走。
     * EN: Key states: IDLE has no tracking, TRACK polls release after a press IRQ, and READY
     *     preserves an observed-release result until consumed.
     */
    APP_KEY_RUN_IDLE = 0,
    APP_KEY_RUN_TRACK,
    APP_KEY_RUN_READY
} app_input_key_run_state_t;

typedef struct
{
    app_input_key_run_state_t state;
    uint32_t pressed_ms;
    uint32_t last_poll_ms;
    uint32_t released_ms;
} app_input_key_track_t;

/*
 * 仅主循环访问，READY保留结果直到被取走。
 * EN: Main-loop only; READY retains a completed key result until it is consumed.
 */
static app_input_key_track_t s_key_trackers[APP_KEY_COUNT];

/**
 * @brief 在短临界区内初始化输入队列和跟踪状态，最后发布就绪。
 * EN: Initialize input queues/trackers in a critical section and publish readiness last.
 */
status_t app_input_init(void)
{
    uint32_t irq_state;
    uint8_t i;

    /*
     * 保存进入前的 PRIMASK，再暂时屏蔽可屏蔽中断以初始化共享队列。
     * 结束时恢复原掩码，不能直接无条件开中断，避免破坏外层临界区。
     * EN: Save PRIMASK before masking interrupts to initialize shared queues. Restore the saved
     *     mask rather than unconditionally enabling interrupts and breaking an outer critical
     *     section.
     */
    irq_state = __get_PRIMASK();
    __disable_irq();

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (s_input_initialized != APP_DISABLED)
    {
        __set_PRIMASK(irq_state);
        return STATUS_BUSY;
    }

    s_key_write_index = 0U;
    s_key_read_index = 0U;
    s_key_count = 0U;
    s_key_overflow_count = 0U;

    for (i = 0U; i < APP_KEY_COUNT; i++)
    {
        s_last_key_ms[i] = 0U;
        s_key_has_last[i] = APP_DISABLED;
        s_key_trackers[i] = (app_input_key_track_t){ 0 };
    }

    s_touch = (app_input_touch_context_t){ 0 };
    s_touch.last_status = STATUS_NO_DATA;

    /*
     * 队列、计数和跟踪器全部建好后才发布初始化标志；
     * ISR 在此之前直接忽略通知，不会读到半初始化状态。
     * EN: Publish readiness after queues, counters and trackers are initialized. Earlier ISR
     *     notifications are ignored instead of observing partial initialization.
     */
    s_input_initialized = APP_ENABLED;

    __set_PRIMASK(irq_state);

    return STATUS_OK;
}

/**
 * @brief 在按键 ISR 中发布键号与时间，队列满时丢弃新通知并计数。
 * EN: Publish key ID/time from ISR; discard and count new notifications when the queue is full.
 */
void app_input_on_key_irq(app_key_id_t key, uint32_t tick_ms)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (s_input_initialized == APP_DISABLED)
    {
        return;
    }

    if (key != APP_KEY_1 && key != APP_KEY_2 && key != APP_KEY_3)
    {
        return;
    }

    /*
     * 队列满时保留已有通知，丢弃新项并饱和累计诊断计数。
     * ISR 不等待主循环腾空，也不执行按键业务或串口输出。
     * EN: Keep queued items when full, discard the new notification and saturate diagnostics.
     *     ISR never waits for space, runs key business actions or prints.
     */
    if (s_key_count >= APP_INPUT_KEY_QUEUE_CAPACITY)
    {
        if (s_key_overflow_count < 0xFFFFU)
        {
            s_key_overflow_count++;
        }

        return;
    }

    /*
     * 先写完整数据，再发布队列数量。
     * EN: Write the complete item before publishing its queue count.
     */
    s_key_queue[s_key_write_index].key = key;
    s_key_queue[s_key_write_index].tick_ms = tick_ms;

    s_key_write_index++;

    if (s_key_write_index >= APP_INPUT_KEY_QUEUE_CAPACITY)
    {
        s_key_write_index = 0U;
    }

    s_key_count++;
}

/**
 * @brief 此计数也由ISR更新，因此主循环递增时使用短临界区。
 * EN: The ISR also updates this counter, so main-loop increments require a short critical
 *     section.
 */
static void app_input_key_note_lost(void)
{
    uint32_t irq_state = __get_PRIMASK();

    __disable_irq();

    if (s_key_overflow_count < 0xFFFFU)
    {
        ++s_key_overflow_count;
    }

    __set_PRIMASK(irq_state);
}

/**
 * @brief 取走已释放的按键结果，按持续时长区分短按和长按。
 * EN: Consume a released-key result and classify its duration as short or long.
 *
 * @note 内部调用者已检查event非空。
 * 完成结果先交付，避免被后续按下覆盖。
 * EN: The private caller guarantees a non-NULL destination. Deliver completed results first so
 *     later key presses cannot overwrite them.
 */
static status_t app_input_pop_finished_key(app_input_event_t *event)
{
    app_input_event_t output = { 0 };
    app_input_key_track_t *tracker;
    uint32_t duration_ms;
    uint8_t i;

    for (i = 0U; i < APP_KEY_COUNT; ++i)
    {
        tracker = &s_key_trackers[i];

        if (tracker->state != APP_KEY_RUN_READY)
        {
            continue;
        }

        /*
         * 只有已观察到释放的 READY 才形成业务事件。
         * 持续时长采用无符号差以容忍 tick 回绕，长按不会同时再生成一次短按。
         * EN: Only READY after observed release creates a business event. Unsigned duration
         *     tolerates tick wraparound; a long press does not also generate a short press.
         */
        duration_ms = (uint32_t)(tracker->released_ms - tracker->pressed_ms);

        output.type = (duration_ms >= APP_INPUT_KEY_LONG_PRESS_MS)
                          ? APP_INPUT_EVENT_KEY_LONG_PRESS
                          : APP_INPUT_EVENT_KEY_SHORT_PRESS;

        output.tick_ms = tracker->released_ms;
        output.data.key.id = (app_key_id_t)i;
        output.data.key.duration_ms = duration_ms;

        *event = output;
        tracker->state = APP_KEY_RUN_IDLE;

        return STATUS_OK;
    }

    return STATUS_NO_DATA;
}

/**
 * @brief 主循环取走一个原始边沿，临界区内不打印或处理业务。
 * EN: Pop one raw edge in the main loop; do not log or execute business actions inside the
 *     critical section.
 */
static status_t app_input_pop_key_irq(app_input_key_irq_event_t *event)
{
    uint32_t irq_state;

    irq_state = __get_PRIMASK();
    __disable_irq();

    if (s_key_count == 0U)
    {
        __set_PRIMASK(irq_state);
        return STATUS_NO_DATA;
    }

    /*
     * 在同一个短临界区复制完整项并更新下标/数量，防止 ISR 插入打断这组操作。
     * 临界区只保护内存，不进行 GPIO、I2C 或日志操作。
     * EN: Copy the item and update index/count in one short critical section so ISR publication
     *     cannot split the operation. Protect memory only, without GPIO, I2C or logging work.
     */
    *event = s_key_queue[s_key_read_index];

    s_key_read_index++;

    if (s_key_read_index >= APP_INPUT_KEY_QUEUE_CAPACITY)
    {
        s_key_read_index = 0U;
    }

    s_key_count--;

    __set_PRIMASK(irq_state);

    return STATUS_OK;
}

/**
 * @brief 处理有限数量的按下通知，仅对活动键检查释放并生成事件。
 * EN: Process bounded press notifications and poll release only for active keys to produce
 *     events.
 */
static status_t app_input_get_key_event(app_input_event_t *event)
{
    app_input_key_irq_event_t raw;
    app_input_key_track_t *tracker;
    status_t status;
    uint32_t now_ms;
    uint16_t attempt;
    uint8_t key_index;
    uint8_t level;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (event == NULL)
    {
        return STATUS_INVALID_PARAM;
    }

    if (s_input_initialized == APP_DISABLED)
    {
        return STATUS_NO_DATA;
    }

    /*
     * 先释放已完成结果，再接收新的按下通知。
     * EN: Consume completed results before accepting new press notifications.
     */
    status = app_input_pop_finished_key(event);

    if (status == STATUS_OK)
    {
        return STATUS_OK;
    }

    /*
     * 一次最多处理一个原始队列容量。
     * EN: Process at most one raw queue capacity per call.
     */
    for (attempt = 0U; attempt < APP_INPUT_KEY_QUEUE_CAPACITY; ++attempt)
    {
        status = app_input_pop_key_irq(&raw);

        if (status == STATUS_NO_DATA)
        {
            break;
        }

        if (status != STATUS_OK)
        {
            return status;
        }

        if ((uint32_t)raw.key >= (uint32_t)APP_KEY_COUNT)
        {
            app_input_key_note_lost();
            continue;
        }

        key_index = (uint8_t)raw.key;

        /*
         * 保留现有30ms重复下降沿抑制，不重置首次按下时间。
         * EN: Retain the configured repeated-falling-edge guard, normally 30 ms; suppressed
         *     edges do not reset the first press time.
         */
        if ((s_key_has_last[key_index] != APP_DISABLED) &&
            ((uint32_t)(raw.tick_ms - s_last_key_ms[key_index]) < APP_INPUT_KEY_GUARD_MS))
        {
            continue;
        }

        s_last_key_ms[key_index] = raw.tick_ms;
        s_key_has_last[key_index] = APP_ENABLED;

        tracker = &s_key_trackers[key_index];

        if (tracker->state == APP_KEY_RUN_TRACK)
        {
            /*
             * 收到新的下降沿，但软件尚未确认上一组释放。
             * 旧组时长无法确认，丢弃旧组，不拼成一次长按。
             * EN: A new falling edge normally follows a return to high that software missed.
             *     Discard the unmeasurable old group instead of combining it into a long press.
             */
            app_input_key_note_lost();
        }

        tracker->pressed_ms = raw.tick_ms;
        tracker->state = APP_KEY_RUN_TRACK;

        /*
         * 首次允许立即检查，使用当前新tick。
         * EN: Allow the first release check immediately using a fresh tick.
         */
        tracker->last_poll_ms = bsp_systick_getTick() - APP_INPUT_KEY_RELEASE_POLL_MS;
    }

    /*
     * 只对已经由下降沿进入 TRACK 的键检查抬起，空闲键不读取 GPIO。
     * 每个活动键按配置间隔检查一次，未到期直接让出本轮执行。
     * EN: Poll GPIO release only for keys in TRACK after a falling-edge notification. Idle keys
     *     are not scanned; active keys wait for their configured poll interval without blocking.
     */
    for (key_index = 0U; key_index < APP_KEY_COUNT; ++key_index)
    {
        tracker = &s_key_trackers[key_index];

        if (tracker->state != APP_KEY_RUN_TRACK)
        {
            continue;
        }

        now_ms = bsp_systick_getTick();

        if ((uint32_t)(now_ms - tracker->last_poll_ms) < APP_INPUT_KEY_RELEASE_POLL_MS)
        {
            continue;
        }

        tracker->last_poll_ms = now_ms;

        /*
         * APP 键号从 0 开始，BSP 接口从 1 开始，因此在边界处加 1。
         * 只在这里读取当前电平；ISR 仍只记录按下通知。
         * EN: APP key IDs are zero-based and BSP IDs one-based, so translate at this boundary.
         *     Read current level here while ISR only records press notifications.
         */
        status = bsp_EXTI_GetKeyLevel((uint8_t)(key_index + 1U), &level);

        if (status != STATUS_OK)
        {
            tracker->state = APP_KEY_RUN_IDLE;
            app_input_key_note_lost();
            return status;
        }

        if (level == BSP_EXTI_KEY_LEVEL_RELEASED)
        {
            /*
             * 记录观察到释放的时间。
             * 实际释放时刻存在轮询间隔和主循环延迟误差。
             * EN: Timestamp the observed release. Its estimate includes polling-interval and
             *     main-loop scheduling error.
             */
            tracker->released_ms = bsp_systick_getTick();
            tracker->state = APP_KEY_RUN_READY;
        }
    }

    return app_input_pop_finished_key(event);
}

/**
 * @brief 读取累计丢失计数，不清零，不改变队列或跟踪状态。
 * EN: Read cumulative key loss without clearing counters or changing queues/trackers.
 */
uint16_t app_input_get_key_overflow_count(void)
{
    uint32_t irq_state;
    uint16_t count;

    irq_state = __get_PRIMASK();
    __disable_irq();

    count = s_key_overflow_count;

    __set_PRIMASK(irq_state);

    return count;
}

/**
 * @brief 饱和递增 16 位诊断计数，避免回绕掩盖历史异常。
 * EN: Saturating-increment a 16-bit diagnostic counter instead of wrapping.
 */
static void app_input_sat_inc_u16(uint16_t *value)
{
    if (*value < 0xFFFFU)
    {
        (*value)++;
    }
}

/**
 * @brief 递增触摸环形队列下标，到容量边界后回到 0。
 * EN: Advance a touch-ring index and wrap at configured capacity.
 */
static uint8_t app_input_touch_next_index(uint8_t index)
{
    index++;

    if (index >= APP_INPUT_TOUCH_EVENT_CAPACITY)
    {
        index = 0U;
    }

    return index;
}

/**
 * @brief 原子取得最新触摸通知序号和时间，并清除待处理标志。
 * EN: Atomically take the latest touch IRQ sequence/time and clear its pending flag.
 */
static uint8_t app_input_take_touch_irq(uint32_t *sequence, uint32_t *tick_ms)
{
    uint32_t irq_state;

    irq_state = __get_PRIMASK();
    __disable_irq();

    if (s_touch.irq_pending == APP_DISABLED)
    {
        __set_PRIMASK(irq_state);
        return APP_DISABLED;
    }

    /*
     * 序号、时刻和 pending 必须在同一临界区一起取得/清除。
     * 随后新来的 IRQ 会形成下一份待处理通知，不会被本次清标志误删。
     * EN: Take sequence/time and clear pending atomically. An IRQ arriving after mask
     *     restoration creates new pending work rather than being erased by this read.
     */
    *sequence = s_touch.irq_sequence;
    *tick_ms = s_touch.irq_tick_ms;
    s_touch.irq_pending = APP_DISABLED;

    __set_PRIMASK(irq_state);

    return APP_ENABLED;
}

/**
 * @brief 在短临界区读取当前硬件通知序号，供 I2C 前后核对。
 * EN: Read the current notification sequence in a critical section for pre/post-I2C checks.
 */
static uint32_t app_input_touch_current_sequence(void)
{
    uint32_t irq_state;
    uint32_t sequence;

    irq_state = __get_PRIMASK();
    __disable_irq();

    sequence = s_touch.irq_sequence;

    __set_PRIMASK(irq_state);

    return sequence;
}

/**
 * @brief 检查非 END 事件能否入队，为终止事件预留一个槽位。
 * EN: Check non-END queue capacity while reserving one slot for termination.
 *
 * @note 非 END 事件入队前必须保留一个槽。
 * 当前 TRACK 最多只会产生一个 END，保证它不会被 UPDATE 挤掉。
 * EN: Reserve one queue slot before emitting non-END events. The active TRACK produces at most
 *     one END, so UPDATE cannot crowd it out.
 */
static uint8_t app_input_touch_has_room(void)
{
    if (s_touch.count < APP_INPUT_TOUCH_EVENT_CAPACITY - 1U)
    {
        s_touch.queue_waiting = APP_DISABLED;
        return APP_ENABLED;
    }

    if (s_touch.queue_waiting == APP_DISABLED)
    {
        s_touch.queue_waiting = APP_ENABLED;
        app_input_sat_inc_u16(&s_touch.queue_wait_count);
    }

    return APP_DISABLED;
}

/**
 * @brief 复制完整触摸事件入队，并合并同组尚未消费的移动事件。
 * EN: Queue a complete touch event and coalesce unconsumed movement within its sequence.
 *
 * @note 仅主循环调用。
 * 非 END 调用前须 has_room 成功；END 使用预留槽。
 * 队列只复制完整事件，不向消费者暴露可变内部指针。
 * EN: Main-loop only. Require has_room before non-END events and use the reserved slot for END.
 *     Copy whole events rather than exposing mutable internal pointers.
 */
static void app_input_touch_emit(app_touch_phase_t phase,
    app_touch_end_reason_t reason,
    uint32_t now_ms)
{
    app_input_event_t event = { 0 };
    uint8_t tail;

    /*
     * 事件生成时刻与原始采样时刻分别保存，raw、手势和序号按整项复制。
     * 后续读取更新内部 latest 时，队列里的旧事件不会随之变化。
     * EN: Keep event creation time separate from sample time, copying raw data, gesture and
     *     sequence together. Later updates to internal latest cannot mutate queued events.
     */
    event.type = APP_INPUT_EVENT_TOUCH_SAMPLE;
    event.tick_ms = now_ms;
    event.data.touch.sequence = s_touch.sequence;
    event.data.touch.sample_tick_ms = s_touch.last_valid_ms;
    event.data.touch.phase = phase;
    event.data.touch.end_reason = reason;
    event.data.touch.gesture = s_touch.gesture;
    event.data.touch.raw = s_touch.latest;

    if (phase == APP_TOUCH_PHASE_BEGIN || phase == APP_TOUCH_PHASE_UPDATE)
    {
        s_touch.last_publish_ms = now_ms;
        s_touch.published_x = s_touch.latest.x;
        s_touch.published_y = s_touch.latest.y;
    }

    /*
     * 只合并队尾同一序号的 UPDATE，不跨序号，也不覆盖 BEGIN/ONCE。
     * 这样慢消费者能取得较新的坐标，同时保留完整的事件边界。
     * EN: Coalesce only a trailing UPDATE from the same sequence, never across sequences or over
     *     BEGIN/ONCE, preserving boundaries while giving slow consumers fresher coordinates.
     */
    if (s_touch.count != 0U)
    {
        tail = (s_touch.write_index == 0U) ? (uint8_t)(APP_INPUT_TOUCH_EVENT_CAPACITY - 1U)
                                           : (uint8_t)(s_touch.write_index - 1U);

        if (s_touch_queue[tail].data.touch.phase == APP_TOUCH_PHASE_UPDATE &&
            s_touch_queue[tail].data.touch.sequence == s_touch.sequence)
        {
            if (phase == APP_TOUCH_PHASE_UPDATE)
            {
                /*
                 * 同组未消费的移动，只保留最新完整样本。
                 * EN: Coalesce unconsumed UPDATE events from the same sequence, retaining the
                 *     latest complete sample.
                 */
                s_touch_queue[tail] = event;
                return;
            }

            if (phase == APP_TOUCH_PHASE_END)
            {
                /*
                 * 最终样本由 END 携带，不再交付过时移动。
                 * EN: END carries the final sample; remove the obsolete trailing UPDATE.
                 */
                s_touch.write_index = tail;
                s_touch.count--;
            }
        }
    }

    s_touch_queue[s_touch.write_index] = event;
    s_touch.write_index = app_input_touch_next_index(s_touch.write_index);
    s_touch.count++;
}

/**
 * @brief 发布携带最后样本的 END，正常抬手与异常终止采用不同后续状态。
 * EN: Emit END with the last sample and select idle versus release-wait according to its reason.
 */
static void app_input_touch_finish(app_touch_end_reason_t reason, uint32_t now_ms)
{
    app_input_touch_emit(APP_TOUCH_PHASE_END, reason, now_ms);

    /*
     * 正常释放后回到 IDLE；异常结束则进入 RELEASE 等待确认手指离开。
     * 后者只确认释放，不把同一残留触摸重新发布成第二组操作。
     * EN: Normal release returns to IDLE; abnormal termination waits in RELEASE until the finger
     *     leaves, without publishing the residual contact as another action.
     */
    s_touch.state = (reason == APP_TOUCH_END_RELEASE) ? APP_TOUCH_RUN_IDLE : APP_TOUCH_RUN_RELEASE;
}

/**
 * @brief 判断 CST816D 手势是否属于四个滑动方向，不重新推断方向。
 * EN: Recognize the controller's four slide gestures without recomputing direction.
 */
static uint8_t app_input_touch_is_slide(uint8_t gesture)
{
    return (gesture == CST_GESTURE_UP || gesture == CST_GESTURE_DOWN ||
               gesture == CST_GESTURE_LEFT || gesture == CST_GESTURE_RIGHT)
               ? APP_ENABLED
               : APP_DISABLED;
}

/**
 * @brief 在触摸 ISR 中更新最新通知及合并计数，不读 I2C。
 * EN: Publish the latest touch notification and merge count in ISR without I2C access.
 */
void app_input_on_touch_irq(uint32_t tick_ms)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (s_input_initialized == APP_DISABLED)
    {
        return;
    }

    if (s_touch.irq_pending != APP_DISABLED)
    {
        if (s_touch.merged_irq_count < 0xFFFFU)
        {
            s_touch.merged_irq_count++;
        }
    }

    /*
     * 序号表示硬件通知，不证明物理手指重新按下。
     * EN: Sequence numbers count hardware notifications, not proven physical finger contacts.
     */
    /*
     * 以“先数据、后 pending”的顺序发布最新通知。
     * 多个尚未处理的通知可合并，序号变化仍能让主循环识别旧请求已被替换。
     * EN: Publish metadata before pending. Notifications may merge, but sequence changes still
     *     let the main loop identify replaced work.
     */
    s_touch.irq_sequence++;
    s_touch.irq_tick_ms = tick_ms;
    s_touch.irq_pending = APP_ENABLED;
}

/**
 * @brief 每轮最多读取一次触摸，非阻塞推进首样本、跟踪、超时和释放确认。
 * EN: Perform at most one touch read per iteration and advance first/track/timeout/release
 *     states.
 */
void app_input_step(uint32_t now_ms)
{
    drv_cst816_touch_data_t sample;
    uint32_t sequence;
    uint32_t irq_tick_ms;
    uint32_t interval_ms;
    status_t status;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (s_input_initialized == APP_DISABLED)
    {
        return;
    }

    /*
     * 新通知优先于旧轨迹：先结束已发布 BEGIN 的旧组，或记录未读首请求被替换。
     * 再切到 FIRST，新旧坐标不会拼接为一条拖动轨迹。
     * EN: A new notification supersedes old tracking: end an already begun group or count an
     *     unread first request as replaced, then enter FIRST without mixing trajectories.
     */
    if (app_input_take_touch_irq(&sequence, &irq_tick_ms) != APP_DISABLED)
    {
        /*
         * 分别检查整组最长时间和连续有效数据的断档时间。
         * 前者限制长期占用，后者处理持续读取失败；两者都只发布异常 END，不等待抬手。
         * EN: Check total tracking duration and the gap since valid data independently. The
         *     first bounds capture lifetime and the second handles read outages; both end
         *     abnormally without waiting for release.
         */
        if (s_touch.state == APP_TOUCH_RUN_TRACK)
        {
            /*
             * 使用旧组最后有效样本结束，不能混入新组坐标。
             * EN: Finish the old sequence with its own last valid sample; never mix in
             *     new-sequence coordinates.
             */
            app_input_touch_finish(APP_TOUCH_END_REPLACED, now_ms);
        }
        else if (s_touch.state == APP_TOUCH_RUN_FIRST)
        {
            app_input_sat_inc_u16(&s_touch.unread_irq_count);
        }

        s_touch.sequence = sequence;
        s_touch.request_irq_ms = irq_tick_ms;

        /*
         * 请求超时以本轮接收时间起算。
         * 刚到的 IRQ tick 可能晚于本轮 now 快照，
         * 不直接相减，避免无符号差值误判超时。
         * EN: Start request timeout at main-loop acceptance. An IRQ tick can be later than this
         *     iteration's now snapshot; subtracting it directly would falsely appear to time out
         *     after unsigned wrap.
         */
        s_touch.request_ms = now_ms;
        s_touch.state = APP_TOUCH_RUN_FIRST;
    }

    if (s_touch.state == APP_TOUCH_RUN_TRACK)
    {
        if ((uint32_t)(now_ms - s_touch.start_ms) >= APP_INPUT_TOUCH_TRACK_LIMIT_MS)
        {
            app_input_touch_finish(APP_TOUCH_END_LIMIT, now_ms);
        }
        else if ((uint32_t)(now_ms - s_touch.last_valid_ms) >= APP_INPUT_TOUCH_DATA_TIMEOUT_MS)
        {
            app_input_touch_finish(APP_TOUCH_END_IO_ERROR, now_ms);
        }
    }

    if (s_touch.state == APP_TOUCH_RUN_FIRST &&
        (uint32_t)(now_ms - s_touch.request_ms) >= APP_INPUT_TOUCH_REQUEST_TIMEOUT_MS)
    {
        /*
         * 尚未交付 BEGIN/ONCE，不制造一个没有开始的 END。
         * EN: No BEGIN/ONCE was delivered, so do not fabricate an END without a start.
         */
        app_input_sat_inc_u16(&s_touch.unread_irq_count);
        s_touch.state = APP_TOUCH_RUN_RELEASE;
    }

    if (s_touch.state == APP_TOUCH_RUN_IDLE)
    {
        return;
    }

    /*
     * 依据失败计数和当前阶段选择下一次读取间隔。
     * 快速重试、慢速退避、滑动采样和释放确认分开计时，不在本函数内循环等待。
     * EN: Choose the next read interval from failure count and state: fast retries, slow
     *     backoff, tracking samples or release confirmation. Never loop here waiting for the
     *     interval.
     */
    if (s_touch.consecutive_failures != 0U)
    {
        interval_ms = (s_touch.consecutive_failures < APP_INPUT_TOUCH_FAST_ATTEMPTS)
                          ? APP_INPUT_TOUCH_FAST_RETRY_MS
                          : APP_INPUT_TOUCH_SLOW_RETRY_MS;
    }
    else if (s_touch.state == APP_TOUCH_RUN_TRACK)
    {
        interval_ms = APP_INPUT_TOUCH_SAMPLE_PERIOD_MS;
    }
    else if (s_touch.state == APP_TOUCH_RUN_RELEASE)
    {
        interval_ms = APP_INPUT_TOUCH_RELEASE_POLL_MS;
    }
    else
    {
        interval_ms =
            0U; /* 新通知首次读取不等待普通采样周期。 / A new notification does not wait for the ordinary sampling period on the normal no-failure path. */
    }

    if ((uint32_t)(now_ms - s_touch.last_attempt_ms) < interval_ms)
    {
        return;
    }

    /*
     * 没有发布空间时暂缓读取，避免先取得样本却无处放置其事件。
     * END 使用预留槽位，因此队列拥堵不会吞掉已经开始的一组结束边界。
     * EN: Defer reading when publication has no room. The reserved END slot protects the
     *     termination boundary of an already started sequence under backpressure.
     */
    if (app_input_touch_has_room() == APP_DISABLED)
    {
        return;
    }

    /*
     * 若刚刚又来新通知，下一轮先处理它，不启动旧请求。
     * EN: If another notification arrived, defer to the next iteration rather than starting the
     *     old request.
     */
    if (app_input_touch_current_sequence() != s_touch.sequence)
    {
        return;
    }

    s_touch.last_attempt_ms = now_ms;

    /*
     * 本轮最多进行一次同步 I2C Driver 读取。
     * 同步仅限这次寄存器事务，下一次采样和等待松手由后续主循环处理。
     * EN: Perform at most one synchronous Driver I2C read this iteration. Only that register
     *     transaction is synchronous; later sampling and release detection run on future
     *     iterations.
     */
    status = drv_cst816_get_touch_data(&sample);
    s_touch.last_status = status;

    /*
     * 通讯计数按实际 Driver 操作结果更新。
     * EN: Communication counters reflect the actual Driver operation result.
     */
    if (status == STATUS_OK)
    {
        s_touch.consecutive_failures = 0U;
    }
    else if (s_touch.consecutive_failures < 0xFFU)
    {
        s_touch.consecutive_failures++;
    }

    /*
     * 读取期间若通知序号改变，寄存器可能已属于新通知。
     * 不把这份结果发布给旧组；新 pending 留待下一轮处理。
     * EN: If the IRQ sequence changes during I2C, the registers may belong to a newer
     *     notification. Do not publish the sample under the old sequence; leave pending work for
     *     the next iteration.
     */
    if (app_input_touch_current_sequence() != s_touch.sequence)
    {
        app_input_sat_inc_u16(&s_touch.interrupted_read_count);
        return;
    }

    if (status != STATUS_OK)
    {
        return;
    }

    /*
     * 同一次读取的完整样本一起保存，x/y 都不丢弃。
     * EN: Store the complete successful sample together, retaining both coordinates.
     */
    s_touch.latest = sample;
    s_touch.last_valid_ms = now_ms;

    /*
     * 首样本锁存芯片已识别的手势；方向手势且手指仍在时发布 BEGIN 并开始跟踪。
     * 其余情况仅发布 ONCE，不额外从坐标推断另一套方向。
     * EN: Latch the controller gesture from the first sample. A slide with finger present emits
     *     BEGIN and tracks; other samples emit ONCE without recomputing direction from
     *     coordinates.
     */
    if (s_touch.state == APP_TOUCH_RUN_FIRST)
    {
        s_touch.gesture = sample.gesture;

        if (app_input_touch_is_slide(sample.gesture) != APP_DISABLED && sample.finger_count != 0U)
        {
            s_touch.start_ms = now_ms;
            s_touch.state = APP_TOUCH_RUN_TRACK;

            app_input_touch_emit(APP_TOUCH_PHASE_BEGIN, APP_TOUCH_END_NONE, now_ms);
        }
        else
        {
            app_input_touch_emit(APP_TOUCH_PHASE_ONCE, APP_TOUCH_END_NONE, now_ms);

            s_touch.state = APP_TOUCH_RUN_IDLE;
        }

        return;
    }

    if (s_touch.state == APP_TOUCH_RUN_RELEASE)
    {
        if (sample.finger_count == 0U)
        {
            s_touch.state = APP_TOUCH_RUN_IDLE;
        }

        return;
    }

    if (sample.finger_count == 0U)
    {
        app_input_touch_finish(APP_TOUCH_END_RELEASE, now_ms);
        return;
    }

    /*
     * 读取周期与事件发布周期相互独立：到发布间隔且 X 或 Y 改变才发 UPDATE。
     * 手指释放的 END 不受该门限限制，仍携带最后一份完整坐标。
     * EN: Sampling and publication are independent: emit UPDATE only when its interval is due
     *     and either coordinate changed. Release END bypasses this threshold and carries
     *     complete final coordinates.
     */
    if ((uint32_t)(now_ms - s_touch.last_publish_ms) >= APP_INPUT_TOUCH_UPDATE_PERIOD_MS &&
        (sample.x != s_touch.published_x || sample.y != s_touch.published_y))
    {
        app_input_touch_emit(APP_TOUCH_PHASE_UPDATE, APP_TOUCH_END_NONE, now_ms);
    }
}

/**
 * @brief 取走一个完整触摸事件，保持 BEGIN/UPDATE/END 的队列顺序。
 * EN: Consume one complete touch event while retaining queued boundary order.
 */
static status_t app_input_pop_touch_event(app_input_event_t *event)
{
    if (s_touch.count == 0U)
    {
        return STATUS_NO_DATA;
    }

    *event = s_touch_queue[s_touch.read_index];
    s_touch.read_index = app_input_touch_next_index(s_touch.read_index);
    s_touch.count--;

    return STATUS_OK;
}

/**
 * @brief 在按键与触摸之间交替交付，避免其中一类持续占用出口。
 * EN: Alternate pending key/touch delivery so neither stream monopolizes the event outlet.
 */
status_t app_input_get_event(app_input_event_t *event)
{
    status_t status;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (event == NULL)
    {
        return STATUS_INVALID_PARAM;
    }

    if (s_input_initialized == APP_DISABLED)
    {
        return STATUS_NO_DATA;
    }

    /*
     * 上次交付按键后优先给一次触摸；否则先推进按键状态，再取触摸。
     * 出口每次只交付一项，避免连续某类输入使另一类长期饥饿。
     * EN: After a key event, prefer one pending touch; otherwise advance keys before taking
     *     touch. Deliver one item per call to prevent either stream starving the other.
     */
    if (s_touch.prefer_touch != APP_DISABLED && s_touch.count != 0U)
    {
        s_touch.prefer_touch = APP_DISABLED;
        return app_input_pop_touch_event(event);
    }

    status = app_input_get_key_event(event);

    if (status == STATUS_OK)
    {
        s_touch.prefer_touch = APP_ENABLED;
        return STATUS_OK;
    }

    if (status != STATUS_NO_DATA)
    {
        return status;
    }

    s_touch.prefer_touch = APP_DISABLED;
    return app_input_pop_touch_event(event);
}

/**
 * @brief 在短临界区取得触摸诊断副本，再复制给调用方。
 * EN: Capture a coherent touch diagnostic snapshot in a critical section and return a copy.
 */
status_t app_input_get_touch_status(app_input_touch_status_t *info)
{
    app_input_touch_status_t snapshot = { 0 };
    uint32_t irq_state;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (info == NULL)
    {
        return STATUS_INVALID_PARAM;
    }

    if (s_input_initialized == APP_DISABLED)
    {
        return STATUS_NO_DATA;
    }

    irq_state = __get_PRIMASK();
    __disable_irq();

    snapshot.last_status = s_touch.last_status;
    snapshot.consecutive_failures = s_touch.consecutive_failures;
    snapshot.merged_irq_count = s_touch.merged_irq_count;
    snapshot.interrupted_read_count = s_touch.interrupted_read_count;
    snapshot.unread_irq_count = s_touch.unread_irq_count;
    snapshot.queue_wait_count = s_touch.queue_wait_count;

    __set_PRIMASK(irq_state);

    *info = snapshot;

    return STATUS_OK;
}