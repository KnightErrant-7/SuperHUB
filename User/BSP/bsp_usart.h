/**
 * @file bsp_usart.h
 * @brief USART1同步诊断输出与单字节接收通知。
 * EN: USART1 synchronous diagnostics and latest-byte receive notification.
 */

#ifndef __USART_H
#define __USART_H

#include "stm32f10x.h"
#include "pin_config.h"
#include <stdio.h>
#include <stdarg.h>

/*
 * 串口运行配置：硬件引脚/资源在pin_config.h，日志开关在debug_config.h。
 * EN: UART runtime settings; hardware resources are in pin_config.h and log policy in
 *     debug_config.h.
 */
/*
 * 波特率，单位baud；修改后串口工具必须使用相同设置。
 * EN: Baud in bits/s; the host serial tool must use the same rate.
 */
#define DEBUG_USART_BAUDRATE 115200

extern volatile uint8_t g_usart_rx_falg;

/**
 * @brief 配置 USART1 为 115200 8N1 并开启 RXNE；发送仍同步，接收只保留最近一字节通知。
 * EN: Configure USART1 for 115200 8N1 and RXNE IRQ; transmission remains synchronous and
 *     reception retains only the latest-byte notification.
 */
void DEBUG_USART_Init(void);
/**
 * @brief 写入一个字节后等 TXE；要求 USART 已就绪，返回不等于最后停止位已发完，无超时。
 * EN: Write one byte then wait for TXE on a ready USART; return does not guarantee the final
 *     stop bit is sent, and there is no timeout.
 */
void Usart_SendByte(USART_TypeDef *pUSARTx, uint8_t ch);
/**
 * @brief 同步发送非空、非空串的 NUL 结尾字符串并等 TC；现有 do-while 不接受空串，无超时。
 * EN: Send a valid nonempty NUL-terminated string synchronously through TC; the existing
 *     do-while does not accept an empty string and has no timeout.
 */
void Usart_SendString(USART_TypeDef *pUSARTx, char *str);
/**
 * @brief 按高字节→低字节同步发送 16 位数，各字节等 TXE；不额外等最后 TC。
 * EN: Send a 16-bit value high byte then low byte, waiting for TXE after each but not final TC.
 */
void Usart_SendHalfWord(USART_TypeDef *pUSARTx, uint16_t ch);
/**
 * @brief printf 单字符重定向；等 TXE 而非 TC，无超时，仅主循环日志路径使用。
 * EN: Retarget printf output one character at a time; wait for TXE rather than TC without
 *     timeout, for main-loop logging.
 */
int fputc(int ch, FILE *f);
/**
 * @brief 阻塞等 RXNE 后读 DR；用于 C 库输入，现有 IRQ 调用时 RXNE 已置位，不新增等待业务。
 * EN: Block for RXNE then read DR for C input; the existing IRQ caller enters with RXNE already
 *     set, without extra business work.
 */
int fgetc(FILE *f);

#endif /* __USART_H */
