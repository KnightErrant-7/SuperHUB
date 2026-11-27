#ifndef __BSP_ADC_H
#define __BSP_ADC_H

/**
 * @file    bsp_adc.h
 * @brief   NTC ADC acquisition interface. / NTC热敏电阻ADC采集接口。
 */

#include "stm32f10x.h"
#include "pin_config.h"
#include "com_status.h"
#include "bsp_systick.h"

/*
 * 每批单次DMA采样点数16；不是持续循环采样。
 * 调整会改变缓冲及结果副本的RAM占用，采样周期另见app_config.h。
 * EN: One normal-DMA batch contains 16 samples, not an endless circular stream. Changing size
 *     affects internal/result RAM; APP config controls request cadence separately.
 */
#define NTC_ADC_BUFFER_SIZE 16u

/*
 * 调用方持有的结果副本；样本为右对齐的12位ADC值。
 * EN: Caller-owned copy of right-aligned 12-bit ADC samples.
 */
typedef struct
{
    uint16_t samples[NTC_ADC_BUFFER_SIZE];

    /*
     * 实际软件触发转换附近的毫秒时间。
     * EN: Software millisecond timestamp near actual conversion trigger.
     */
    uint32_t trigger_tick_ms;

    /*
     * 软件确认完成的毫秒时间。
     * 正常由DMA中断记录；中断延迟或轮询补收会引入误差。
     * EN: Software-confirmed completion time, normally recorded by DMA IRQ. ISR latency or
     *     polling collection adds timing uncertainty.
     */
    uint32_t complete_tick_ms;
} bsp_adc_batch_t;

/**
 * @brief 一次性配置并校准 ADC；返回实际状态，成功后保持空闲，重复成功初始化返回 BUSY。
 * EN: Configure and calibrate once, return actual status and leave ADC idle; a repeat after
 *     successful initialization returns BUSY.
 */
status_t bsp_ADC_Init(void);

/**
 * @brief 仅空闲时受理单批请求，立即进入 WARMUP；未取走的结果也占用采集器。
 * EN: Accept a batch only while idle and immediately enter WARMUP; an unconsumed result also
 *     owns the sampler.
 */
status_t bsp_adc_start(void);

/**
 * @brief 每轮推进稳定等待、启动转换和超时；不等待整批完成，真实完成先于超时判定。
 * EN: Advance warmup, trigger and timeout each loop without waiting for a batch; collect actual
 *     completion before considering timeout.
 */
void bsp_adc_step(void);

/**
 * @brief 成功时复制样本及时间戳并消费结果；终态失败也消费，但不改调用者输出。
 * EN: Copy samples/timestamps and consume on success; terminal failures are consumed without
 *     changing caller output.
 */
status_t bsp_adc_get_batch(bsp_adc_batch_t *batch);

/**
 * @brief 取消未完成批次；若停止时发现已完成或错误，保留结果并返回 BUSY，要求先取结果。
 * EN: Cancel unfinished sampling; if stopping reveals completion/error, preserve the result and
 *     return BUSY until consumed.
 */
status_t bsp_adc_cancel(void);

/**
 * @brief DMA1_CH1 中断薄入口：仅短收尾或清遗留标志，不计算温度、不打印。
 * EN: Thin DMA1_CH1 IRQ hook: finalize briefly or clear stale flags, without temperature
 *     calculations or logging.
 */
void bsp_adc_on_dma_irq(void);

#endif /* __BSP_ADC_H */
