/**
 * @file ui_render.c
 * 矩形分段刷新器。持久缓冲由本模块独占，DMA 结束前保持像素不变。
 * EN: Sliced rectangle renderer. This module owns persistent pixel storage and freezes it until
 *     DMA completes.
 */

#include "ui_render.h"
#include "ui_config.h"
#include "drv_lcd.h"
#include "bsp_systick.h"

/*
 * 缓冲行数由ui_config.h配置，矩形发送仍共用同一持久缓冲。
 * EN: Configure buffer rows in ui_config.h; all rectangles share this persistent pixel buffer.
 */

/*
 * 状态流：未初始化 → IDLE → DRAW → SUBMIT → WAIT_TX → DRAW/READY。
 * SUBMIT 遇 BUSY 保留像素重试；READY 保留结果与上下文，取走后才回 IDLE。
 * EN: State flow: uninitialized -> IDLE -> DRAW -> SUBMIT -> WAIT_TX -> DRAW/READY. SUBMIT
 *     retains pixels on BUSY; READY retains result/context until consumption returns to IDLE.
 */
typedef enum
{
    UI_RENDER_STATE_UNINITIALIZED = 0,
    UI_RENDER_STATE_IDLE,
    UI_RENDER_STATE_DRAW,
    UI_RENDER_STATE_SUBMIT,
    UI_RENDER_STATE_WAIT_TX,
    UI_RENDER_STATE_READY
} ui_render_state_t;

/*
 * 仅主循环访问，不由 ISR 修改。
 * EN: Main-loop state only; no ISR modifies these objects.
 */
static ui_render_state_t s_state = UI_RENDER_STATE_UNINITIALIZED;
static ui_render_frame_t s_frame;
static ui_render_result_t s_result;

static uint8_t s_pixels[DRV_LCD_WIDTH * UI_RENDER_SLICE_ROWS * 2U];

static uint8_t s_cancel_requested = 0U;
static uint8_t s_region_index = 0U;
static uint16_t s_next_y = 0U;
static uint16_t s_slice_rows = 0U;
static uint32_t s_start_ms = 0U;

static const ui_rect_t s_full_screen = { 0, 0, DRV_LCD_WIDTH, DRV_LCD_HEIGHT };

/**
 * @brief 返回当前矩形；region_count 为 0 时使用整屏区域。
 * EN: Select the current rectangle, using the full screen when region_count is zero.
 */
static const ui_rect_t *ui_render_region(void)
{
    return (s_frame.region_count == 0U) ? &s_full_screen : &s_frame.regions[s_region_index];
}

/**
 * @brief 发布最终状态和耗时，保留上下文直到结果被取走。
 * EN: Publish final outcome and elapsed time while retaining context until result consumption.
 */
static void ui_render_finish(ui_render_outcome_t outcome, status_t status)
{
    s_result.frame_id = s_frame.frame_id;
    s_result.outcome = outcome;
    s_result.status = status;
    s_result.elapsed_ms = (uint32_t)(bsp_systick_getTick() - s_start_ms);

    /*
     * 结果未取走前仍保留帧描述和上下文所有权。
     * EN: Retain the frame descriptor and borrowed context until the result is consumed.
     */
    s_state = UI_RENDER_STATE_READY;
}

/**
 * @brief 从脏带掩码收集矩形，只合并相邻且都已变化的横带。
 * EN: Collect rectangles from dirty-band bits, merging only adjacent changed bands.
 */
status_t ui_render_collect_bands(const uint16_t *edges,
    uint8_t band_count,
    uint8_t dirty_mask,
    ui_rect_t *regions,
    uint8_t capacity,
    uint8_t *count)
{
    uint8_t i;
    uint8_t used = 0U;

    if (count == 0)
    {
        return STATUS_INVALID_PARAM;
    }

    *count = 0U;

    if ((edges == 0) || (regions == 0) || (band_count == 0U) || (band_count > 8U) ||
        (dirty_mask >= (1U << band_count)))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 先验证全部边界，再收集横带；边界严格递增，防止出现零高度或倒序区域。
     * EN: Validate all edges before collecting bands; strictly increasing boundaries prevent
     *     empty or reversed rectangles.
     */
    for (i = 0U; i < band_count; ++i)
    {
        if ((edges[i] >= edges[i + 1U]) || (edges[i + 1U] > DRV_LCD_HEIGHT))
        {
            return STATUS_INVALID_PARAM;
        }
    }

    for (i = 0U; i < band_count; ++i)
    {
        if ((dirty_mask & (1U << i)) == 0U)
        {
            continue;
        }

        /*
         * 仅当上一脏区的底边恰好接到当前脏带时扩高；中间未变化的横带不会被合并发送。
         * EN: Extend the previous rectangle only when its bottom touches this dirty band;
         *     unchanged gaps remain unsent.
         */
        if ((used > 0U) && ((uint32_t)regions[used - 1U].y + regions[used - 1U].height == edges[i]))
        {
            regions[used - 1U].height += edges[i + 1U] - edges[i];
        }
        else
        {
            if (used >= capacity)
            {
                return STATUS_INVALID_PARAM;
            }

            regions[used++] = (ui_rect_t){ 0,
                (int16_t)edges[i],
                DRV_LCD_WIDTH,
                (uint16_t)(edges[i + 1U] - edges[i]) };
        }
    }

    *count = used;
    return STATUS_OK;
}

/**
 * @brief 只初始化刷新器软件状态；重复初始化返回 BUSY。
 * EN: Initialize renderer software once; repeated initialization returns BUSY.
 */
status_t ui_render_init(void)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (s_state != UI_RENDER_STATE_UNINITIALIZED)
    {
        return STATUS_BUSY;
    }

    s_state = UI_RENDER_STATE_IDLE;

    return STATUS_OK;
}

/**
 * @brief 校验并复制刷新描述，受理后立即返回，由 step 继续推进。
 * EN: Validate and copy a batch descriptor, then return immediately for step-driven progress.
 */
status_t ui_render_start(const ui_render_frame_t *frame)
{
    uint8_t i;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((frame == 0) || (frame->draw == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    if (frame->region_count > UI_RENDER_MAX_REGIONS)
    {
        return STATUS_INVALID_PARAM;
    }

    for (i = 0U; i < frame->region_count; ++i)
    {
        const ui_rect_t *rect = &frame->regions[i];
        if ((rect->x < 0) || (rect->y < 0) || (rect->width == 0U) || (rect->height == 0U) ||
            ((uint16_t)rect->x >= DRV_LCD_WIDTH) || ((uint16_t)rect->y >= DRV_LCD_HEIGHT) ||
            (rect->width > DRV_LCD_WIDTH - (uint16_t)rect->x) ||
            (rect->height > DRV_LCD_HEIGHT - (uint16_t)rect->y))
        {
            return STATUS_INVALID_PARAM;
        }
    }

    if (s_state == UI_RENDER_STATE_UNINITIALIZED)
    {
        return STATUS_NO_DATA;
    }

    if (s_state != UI_RENDER_STATE_IDLE)
    {
        return STATUS_BUSY;
    }

    if ((drv_lcd_tx_is_busy() != RESET) || (drv_lcd_get_panel_state() == LCD_PANEL_SLEEP))
    {
        return STATUS_BUSY;
    }

    /*
     * 按值保存矩形与回调描述，但 context 指向的数据仍由调用方持有。
     * 受理后到取走结果前，该上下文及本帧绘图缓存必须保持有效、只读。
     * EN: Copy rectangles and callback metadata by value, but borrow the context data. Its owner
     *     must keep it valid and immutable until result consumption.
     */
    s_frame = *frame;
    s_cancel_requested = 0U;
    s_region_index = 0U;
    s_next_y = 0U;
    s_slice_rows = 0U;
    s_result.rows_sent = 0U;
    s_result.pixels_sent = 0U;
    s_start_ms = bsp_systick_getTick();
    s_state = UI_RENDER_STATE_DRAW;

    return STATUS_OK;
}

/**
 * @brief 记录取消请求，不强停正在使用像素缓冲的 DMA。
 * EN: Record cancellation without aborting DMA that still borrows the pixel buffer.
 */
status_t ui_render_cancel(void)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((s_state != UI_RENDER_STATE_DRAW) && (s_state != UI_RENDER_STATE_SUBMIT) &&
        (s_state != UI_RENDER_STATE_WAIT_TX))
    {
        return STATUS_NO_DATA;
    }

    s_cancel_requested = 1U;

    return STATUS_OK;
}

/**
 * @brief 非阻塞推进绘图、提交、等待和收尾，每轮最多提交一个新分段。
 * EN: Advance drawing, submission, waiting and completion without blocking; submit at most one
 *     new slice per call.
 */
void ui_render_step(void)
{
    ui_canvas_t canvas;
    const ui_rect_t *region;
    uint16_t remaining;
    uint16_t capacity_rows;
    status_t status;

    if ((s_state == UI_RENDER_STATE_UNINITIALIZED) || (s_state == UI_RENDER_STATE_IDLE) ||
        (s_state == UI_RENDER_STATE_READY))
    {
        return;
    }

    region = ui_render_region();

    if (s_state == UI_RENDER_STATE_WAIT_TX)
    {
        /*
         * 只有成功启动过本段，才推进并消费 LCD 结果。
         * 不在其他状态取走未知调用方的结果。
         * EN: Advance and consume an LCD result only after this module successfully submitted
         *     that slice. Never consume another caller's result.
         */
        drv_lcd_tx_step();
        status = drv_lcd_tx_get_result();

        if (status == STATUS_BUSY)
        {
            return;
        }

        if (status != STATUS_OK)
        {
            if (status == STATUS_NO_DATA)
            {
                status = STATUS_ERROR;
            }

            ui_render_finish(UI_RENDER_TX_ERROR, status);
            return;
        }

        /*
         * 仅在 Driver 确认本段成功后累计行数和像素并推进游标。
         * 失败段不计为成功，也不会被误当成完整帧。
         * EN: Advance counters and position only after the Driver confirms slice success; a
         *     failed slice cannot count toward a complete frame.
         */
        s_result.rows_sent += s_slice_rows;
        s_result.pixels_sent += (uint32_t)region->width * s_slice_rows;
        s_next_y += s_slice_rows;

        /*
         * 最后一段成功，表示本帧实际已经完整发送。
         * 此完成事实优先于刚到来的取消请求。
         * EN: A successful final slice means the entire batch has actually completed; this fact
         *     takes priority over a late cancellation request.
         */
        if (s_next_y >= region->height)
        {
            ++s_region_index;
            s_next_y = 0U;
            if (s_region_index >= ((s_frame.region_count == 0U) ? 1U : s_frame.region_count))
            {
                ui_render_finish(UI_RENDER_COMPLETE, STATUS_OK);
                return;
            }

            region = ui_render_region();
        }

        s_state = UI_RENDER_STATE_DRAW;
    }

    /*
     * 到这里没有本模块在途的 DMA。
     * 取消只阻止后续段，不回滚已经写入屏幕的内容。
     * EN: No DMA owned by this module is in flight at this point. Cancellation stops future
     *     slices and cannot roll back pixels already sent.
     */
    if (s_cancel_requested != 0U)
    {
        ui_render_finish(UI_RENDER_CANCELLED, STATUS_OK);
        return;
    }

    if (s_state == UI_RENDER_STATE_DRAW)
    {
        /*
         * 由当前矩形宽度计算缓冲能容纳多少行，再取剩余高度的较小值。
         * 窄区域可以在同一缓冲中生成更多行，不另开整屏缓存。
         * EN: Derive row capacity from the current rectangle width and cap it by remaining
         *     height. Narrow regions reuse the same buffer for more rows without a full-screen
         *     allocation.
         */
        remaining = region->height - s_next_y;
        capacity_rows = (uint16_t)(sizeof(s_pixels) / ((uint32_t)region->width * 2U));
        s_slice_rows = (remaining < capacity_rows) ? remaining : capacity_rows;

        status = ui_canvas_bind(&canvas,
            s_pixels,
            (uint32_t)sizeof(s_pixels),
            (uint16_t)region->x,
            (uint16_t)region->y + s_next_y,
            region->width,
            s_slice_rows);

        if (status == STATUS_OK)
        {
            /*
             * 每个待发像素先获得背景值，再叠加本段图形。
             * 这里仅写 RAM，不是先向 LCD 清屏。
             * EN: Initialize every outgoing pixel with the background, then compose graphics in
             *     RAM; this does not clear the LCD first.
             */
            status = ui_canvas_clear(&canvas, s_frame.background);
        }

        if (status == STATUS_OK)
        {
            status = s_frame.draw(&canvas, s_frame.context);
        }

        if (status != STATUS_OK)
        {
            /*
             * 绘图回调必须同步完成，不能通过 BUSY 伪装异步。
             * EN: The draw callback is synchronous. BUSY is not a valid way to defer pixel
             *     generation.
             */
            if ((status == STATUS_BUSY) || (status == STATUS_NO_DATA))
            {
                status = STATUS_ERROR;
            }

            ui_render_finish(UI_RENDER_DRAW_ERROR, status);
            return;
        }

        s_state = UI_RENDER_STATE_SUBMIT;
    }

    if (s_state == UI_RENDER_STATE_SUBMIT)
    {
        status = drv_lcd_tx_start((uint16_t)region->x,
            (uint16_t)region->y + s_next_y,
            region->width,
            s_slice_rows,
            s_pixels,
            (uint32_t)region->width * s_slice_rows * 2U);

        if (status == STATUS_BUSY)
        {
            /*
             * 尚未受理，保留已经生成的像素，下一轮重试。
             * 不重画、不忙等，也不取未知事务的结果。
             * EN: The Driver has not accepted the slice. Keep the generated pixels for retry
             *     without redrawing, busy-waiting or consuming an unrelated result.
             */
            return;
        }

        if (status != STATUS_OK)
        {
            ui_render_finish(UI_RENDER_TX_ERROR, status);
            return;
        }

        /*
         * 只有启动成功才进入 WAIT_TX。此后像素缓冲借给 DMA，
         * 直到结果返回前不能生成下一段或改写缓冲。
         * EN: Enter WAIT_TX only after acceptance. DMA now borrows the pixel buffer; do not
         *     generate another slice or overwrite it until transmission finishes.
         */
        s_state = UI_RENDER_STATE_WAIT_TX;
    }
}

/**
 * @brief 取走刷新结果并释放上下文借用，使刷新器重新接受任务。
 * EN: Consume the render result and release the context loan so another batch can start.
 *
 * @param[out] result 接收最终结果的非空结构体。 / Non-NULL final-result destination.
 * @return INVALID_PARAM：空指针；NO_DATA：无结果；BUSY：尚未结束；OK：已取走。
 *         INVALID_PARAM: NULL output; NO_DATA: no result; BUSY: active; OK: consumed.
 * @note 返回 OK 仅表示取结果成功；刷新是否成功看 outcome/status。
 *       OK confirms retrieval; outcome/status describe rendering success.
 * @note 由主循环调用；成功取走后才结束对 context 的借用。
 *       Call from the main loop; successful consumption releases the context loan.
 */
status_t ui_render_get_result(ui_render_result_t *result)
{
    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (result == 0)
    {
        return STATUS_INVALID_PARAM;
    }

    if ((s_state == UI_RENDER_STATE_UNINITIALIZED) || (s_state == UI_RENDER_STATE_IDLE))
    {
        return STATUS_NO_DATA;
    }

    if (s_state != UI_RENDER_STATE_READY)
    {
        return STATUS_BUSY;
    }

    /*
     * READY 中保存的是最终结果，可能完成、取消或失败。
     * 先完整复制；函数返回 OK 只表示取结果成功，刷新结果仍看 outcome/status。
     * EN: READY holds a final completion, cancellation or failure. Copy it first; OK means
     *     successful retrieval, while outcome/status describe the rendering outcome.
     */
    *result = s_result;

    /*
     * 清除借用引用，结束本批次对回调和上下文的使用。
     * 这里不释放调用方内存，也不修改 context 指向的数据。
     * EN: Clear borrowed references to end this batch ownership. No caller memory is freed and
     *     no context data is modified.
     */
    s_frame.draw = 0;
    s_frame.context = 0;

    /*
     * 清除旧取消标志后再切回 IDLE，避免取消请求影响下一批刷新。
     * EN: Clear the old cancellation flag before returning to IDLE so it cannot affect the next
     *     batch.
     */
    s_cancel_requested = 0U;
    s_state = UI_RENDER_STATE_IDLE;

    return STATUS_OK;
}

/**
 * @brief 将运行中或结果待取都视为占用，防止过早复用帧上下文。
 * EN: Treat active work and pending results as busy to prevent premature context reuse.
 */
uint8_t ui_render_is_busy(void)
{
    return (s_state != UI_RENDER_STATE_UNINITIALIZED) && (s_state != UI_RENDER_STATE_IDLE);
}