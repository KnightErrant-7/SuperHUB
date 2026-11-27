#ifndef __SPI_H
#define __SPI_H

/**
 * @file bsp_spi.h
 * @brief SPI2 transmit interface for ST7789. / ST7789使用的SPI2发送接口。
 */

#include "stm32f10x.h"
#include "pin_config.h"
#include "com_status.h"
#include "bsp_systick.h"

/** Select data transfer (D/C high). / 选择数据传输（D/C高）。 */
#define LDC_DC_HIGH() GPIO_SetBits(SPI2_GPIO_PORT, SPI2_DC_PIN)
/** Select command transfer (D/C low). / 选择命令传输（D/C低）。 */
#define LDC_DC_LOW()  GPIO_ResetBits(SPI2_GPIO_PORT, SPI2_DC_PIN)
/** Release display chip select. / 释放显示屏片选。 */
#define LCD_CS_HIGH() GPIO_SetBits(SPI2_GPIO_PORT, SPI2_CS_PIN)
/** Assert display chip select. / 选中显示控制器。 */
#define LCD_CS_LOW()  GPIO_ResetBits(SPI2_GPIO_PORT, SPI2_CS_PIN)

/**
 * @brief 初始化 SPI2 和禁用的 DMA 通道，再发布软件空闲状态；须在首次显示操作之前调用。
 * EN: Initialize SPI2 and a disabled DMA channel, then publish idle software state before first
 *     display access.
 */
void bsp_HARD_SPI_Init(void);
/**
 * @brief 旧同步单字节接口：等 TXE 写 DR，再等 BSY 清零；无超时，调用者保证无异步占用。
 * EN: Legacy synchronous byte send waits for TXE then BSY clear without timeout; caller must
 *     ensure no asynchronous ownership.
 */
void bsp_spi_write_byte(uint8_t data);
/**
 * @brief 旧同步字节数组接口；空指针/零长度直接返回，其余无界等待发完，不自行仲裁 DMA。
 * EN: Legacy synchronous byte-array send; NULL/zero is ignored, otherwise waits without a
 *     timeout and does not arbitrate DMA ownership.
 */
void bsp_spi_write_buffer(const uint8_t *data, uint32_t length);
/**
 * @brief 同步重复发送 RGB565 高/低字节，统一等待线上结束；适合启动纯色填充。
 * EN: Synchronously repeat high/low RGB565 bytes and wait for wire completion, suitable for
 *     startup solid fills.
 */
void bsp_spi_write_repeated_u16(uint16_t value, uint32_t repeat_count);
/**
 * @brief 同步发送 uint16_t 像素数组，每像素高字节先发；内存顺序与线上字节顺序分开处理。
 * EN: Synchronously send uint16_t pixels high byte first, explicitly separating memory
 *     representation from wire byte order.
 */
void bsp_spi_write_u16_buffer(const uint16_t *data, uint32_t length);

/*
 * 启动一笔字节 DMA 发送，立即返回。
 * data 至少包含 length 字节，length 范围为 1～65535。
 * OK：已受理，不代表发送完成。
 * BUSY：上一笔未结束、结果未取走或 SPI 总线忙。
 * NO_DATA：尚未初始化。
 * INVALID_PARAM：指针为空或长度不合法。
 * ERROR：SPI 未开启。
 * 成功受理后，直到取走最终结果：
 * 不得修改/释放缓冲区，不得调用同步发送或修改 CS、D/C。
 * 所有 DMA 接口仅在主循环调用；毫秒时基须正常运行。
 * EN: Accept 1..65535 byte DMA transfers and return immediately. The buffer contains at least
 *     length bytes. OK means accepted, BUSY includes unconsumed prior work/result or occupied
 *     SPI, NO_DATA uninitialized, INVALID_PARAM bad input, ERROR disabled SPI. Keep data
 *     valid/unchanged and avoid synchronous sends or CS/D-C changes until consuming the final
 *     result. Main-loop-only with a working tick.
 */
status_t bsp_spi_dma_start(const uint8_t *data, uint32_t length);

/**
 * @brief 轮询 DMA 终态及 SPI 排空；发送/排空分别限时，不等待下一次硬件事件。
 * EN: Poll terminal DMA flags and SPI drain with separate timeouts, yielding instead of waiting
 *     for the next hardware event.
 */
void bsp_spi_dma_step(void);

/**
 * @brief 消费一次终态并释放为 IDLE；BUSY/NO_DATA 不释放正在使用的源缓冲。
 * EN: Consume one terminal result and release to IDLE; BUSY/NO_DATA do not release an active
 *     source buffer.
 */
status_t bsp_spi_dma_get_result(void);

/**
 * @brief 查询发送、排空或结果待取是否占用；不消费结果，未初始化与空闲均返回零。
 * EN: Query ownership during sending, draining or pending result without consuming it;
 *     uninitialized and idle both return zero.
 */
uint8_t bsp_spi_dma_is_busy(void);

/**
 * @brief 有界同步字节发送并确认线上完成；拒绝 DMA 占用，错误时重建 SPI2，不操作 CS/D/C。
 * EN: Boundedly send one byte and confirm wire completion; reject DMA ownership and rebuild SPI2
 *     on fault without changing CS/D-C.
 */
status_t bsp_spi_write_byte_checked(uint8_t data);

#endif /* __SPI_H */
