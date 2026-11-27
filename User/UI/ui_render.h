#ifndef UI_RENDER_H
#define UI_RENDER_H

/*
 * 矩形分段合成与异步DMA刷新，管理缓冲所有权、取消和结果。
 * EN: Compose and asynchronously send sliced rectangles; manage buffer loans, cancellation and
 *     results.
 */

#include <stdint.h>
#include "com_status.h"
#include "ui_draw.h"

/*
 * 同步生成当前段像素。
 * 不得操作外设、延时、重入刷新器或保留 canvas 指针。
 * 当前段没有可见图形也应返回 OK。
 * EN: Generate slice pixels synchronously. Do not access peripherals, delay, reenter the
 *     renderer or retain canvas pointers. A slice with no visible graphics must still return OK.
 */
typedef status_t (*ui_render_draw_fn_t)(ui_canvas_t *canvas, const void *context);

/*
 * 固定容量：主页五张卡片加状态栏，不分配动态队列。
 * EN: Fixed capacity: five HOME cards plus their common bar. No dynamic queue allocation.
 */
#define UI_RENDER_MAX_REGIONS 6U

/*
 * start 会复制此描述，但不复制 context 指向的数据。
 * 成功受理后，context 必须保持有效且内容不变，
 * 直到 get_result 取走最终结果。
 * 不需要上下文的回调可以使用空 context。
 * EN: start copies the descriptor but borrows context data. On acceptance, keep context valid
 *     and unchanged until get_result consumes the final result. Context-free callbacks may use
 *     NULL.
 */
typedef struct
{
    ui_render_draw_fn_t draw;
    const void *context;
    uint32_t frame_id;
    uint16_t background;

    /*
     * 0：整屏；1～MAX：依次刷新这些全屏坐标矩形。
     * 描述按值复制，所有矩形必须非空且完整位于屏内。
     * 全刷描述也应零初始化，不能留下未初始化的region_count。
     * EN: Zero selects the whole screen; 1..MAX supplies screen-space rectangles in send order.
     *     Descriptors are copied by value; rectangles must be nonempty and fully on screen.
     *     Zero-initialize even full-frame descriptors so region_count is defined.
     */
    uint8_t region_count;
    ui_rect_t regions[UI_RENDER_MAX_REGIONS];
} ui_render_frame_t;

typedef enum
{
    UI_RENDER_COMPLETE = 0,
    UI_RENDER_CANCELLED,
    UI_RENDER_DRAW_ERROR,
    UI_RENDER_TX_ERROR
} ui_render_outcome_t;

typedef struct
{
    uint32_t frame_id;
    ui_render_outcome_t outcome;
    status_t status;

    /*
     * 累计各矩形已成功发送的行，局部批次可超过屏高。
     * EN: Sum of successfully sent rows across rectangles; this can exceed display height for a
     *     partial batch.
     */
    uint16_t rows_sent;

    /*
     * 仅统计确认成功的像素，不含失败段可能已经输出的部分。
     * EN: Only confirmed successful pixels are counted, excluding any pixels possibly sent by a
     *     failed slice.
     */
    uint32_t pixels_sent;

    /*
     * 从受理到软件确认结束的耗时，单位 ms。
     * EN: Software-confirmed elapsed time from acceptance to completion, in milliseconds.
     */
    uint32_t elapsed_ms;
} ui_render_result_t;

/**
 * @brief 纯软件工具：从自上而下的全宽横带收集脏区，不访问刷新器状态。
 * edges含band_count+1个Y边界，严格递增且位于[0,屏高]；band_count为1～8。
 * dirty_mask的第i位表示[edges[i], edges[i+1])变化，相邻脏带合并。
 * count=0表示没有脏区，不代表全刷；由调用方决定是否启动刷新。
 * 容量不足/参数非法返回INVALID_PARAM并置count=0，区域数组内容不可使用。
 * EN: Pure helper that collects dirty, full-width bands without accessing renderer state. edges
 *     contains band_count+1 strictly increasing Y boundaries within the display; band_count is
 *     1..8. Bit i marks [edges[i],edges[i+1]); adjacent dirty bands merge. count=0 here means no
 *     dirty content, not full refresh. Invalid input or capacity overflow returns INVALID_PARAM
 *     with count=0; discard any partial region output.
 */
status_t ui_render_collect_bands(const uint16_t *edges,
    uint8_t band_count,
    uint8_t dirty_mask,
    ui_rect_t *regions,
    uint8_t capacity,
    uint8_t *count);

/**
 * @brief 仅初始化软件状态，由 ui_core 在 APP 初始化时调用；重复调用返回 BUSY。
 * EN: Initialize software only, reached through ui_core during APP initialization. Repeat calls
 *     return BUSY.
 */
status_t ui_render_init(void);

/**
 * @brief 启动一帧，立即返回，不在这里绘图或发送像素。
 * OK：已受理。
 * INVALID_PARAM：描述/回调为空，或区域数量/边界非法。
 * NO_DATA：刷新器尚未软件初始化。
 * BUSY：上一帧/结果未处理，或 LCD 被占用/处于休眠。
 * 失败不借用 context。
 * EN: Accept a batch and return immediately without drawing or transmitting. OK means accepted;
 *     INVALID_PARAM reports descriptor/callback or region errors; NO_DATA means uninitialized;
 *     BUSY means an unconsumed prior batch/result or an occupied/sleeping LCD. Failure does not
 *     borrow context.
 */
status_t ui_render_start(const ui_render_frame_t *frame);

/**
 * @brief 请求停止后续段，不强停在途 DMA。
 * OK 只表示接受取消请求，最终结果仍需 get_result。
 * 若末段已经成功，可报告 COMPLETE。
 * 空闲、未初始化或结果已就绪时返回 NO_DATA。
 * EN: Request that future slices stop, without aborting in-flight DMA. OK acknowledges the
 *     request; consume the final result separately. A final slice that already succeeded can
 *     still yield COMPLETE. Return NO_DATA when idle, uninitialized or already READY.
 */
status_t ui_render_cancel(void);

/**
 * @brief 每轮主循环调用，最多生成并提交一段，不忙等。
 * EN: Call once per main-loop iteration. Generate and submit at most one new slice, without
 *     busy-waiting.
 */
void ui_render_step(void);

/**
 * @brief BUSY：帧仍在进行。
 * NO_DATA：空闲、未初始化或结果已取走。
 * INVALID_PARAM：输出指针为空。
 * OK：已复制并消费结果，释放 context。
 * 此处 OK 是“成功取到结果”，帧是否成功看 outcome/status。
 * EN: BUSY means work is in progress; NO_DATA means idle, uninitialized or already consumed;
 *     INVALID_PARAM means a NULL destination; OK means the result was copied and context
 *     released. Check outcome/status to determine actual rendering success.
 */
status_t ui_render_get_result(ui_render_result_t *result);

/**
 * @brief 非零：帧进行中或结果待取；零不代表 LCD 一定可以发送。
 * EN: Nonzero means a batch is running or a result is pending. Zero does not guarantee the LCD
 *     Driver itself is available.
 */
uint8_t ui_render_is_busy(void);

#endif /* UI_RENDER_H */