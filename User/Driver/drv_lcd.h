#ifndef __DRV_LCD_H
#define __DRV_LCD_H

/**
 * @file    drv_lcd.h
 * @brief   ST7789 240x240 RGB565 display and backlight interface.
 *          ST7789 240x240 RGB565显示及背光接口。
 * @note Pixel data uses SPI2; CST816D touch data uses I2C1 separately.
 *       像素数据通过SPI2发送，CST816D触摸数据由I2C1独立读取。
 */

/*
 * 同步绘图/面板接口不得与异步事务交叉使用。
 * 异步发送及结果待取期间：
 * 地址窗口和依赖它的绘图接口返回 BUSY；
 * void 命令/面板接口报告 BUSY 后返回，不执行操作。
 * 同步命令和数据接口会确保 CS 为低。
 * EN: Do not interleave synchronous display access with accepted asynchronous work or pending
 *     results. Window/drawing calls return BUSY; void command/panel wrappers report and return
 *     without acting. Synchronous command/data entries assert CS.
 */

#include "stm32f10x.h"
#include "bsp_spi.h"
#include "bsp_PWM.h"
#include "bsp_iic.h"
#include "com_status.h"
#include "pin_config.h"
#include "Delay.h"
#include "debug_config.h"

/*
 * 本文件同时提供ST7789显示和CST816D触摸接口；寄存器位不是普通调参项。
 * EN: This existing header covers ST7789 and CST816D; register encodings are not ordinary user
 *     tuning values.
 */
/*
 * CST816D目标地址采用7位地址左移格式：0x15 << 1，不填原始7位值。
 * EN: CST816D address uses the SPL left-shifted format 0x15<<1, not the raw seven-bit value.
 */
#define CST_ADDR 0x2A

/*
 * //////触摸部分//////////
 * EN: CST816D touch registers and access interface.
 */

/*
 * 一次触摸寄存器快照，不是事件队列：XY以屏幕像素为单位（uint8_t容量0～255），
 * 指数量和手势保留器件返回值；本项目不额外裁剪到240或旋转坐标。
 * EN: One touch-register snapshot, not an event queue: XY are pixel coordinates limited by
 *     uint8_t storage, while finger count/gesture retain device values. Do not add 240 clipping
 *     or rotation here.
 */
typedef struct
{
    uint8_t x;
    uint8_t y;
    uint8_t finger_count;
    uint8_t gesture;
} drv_cst816_touch_data_t;

#define DRV_CST816_TOUCH_DATA_BYTES 6U /**< CST816D touch data size. / CST816D触摸采样字节数。 */
/*
 * CST816 寄存器地址：每个寄存器为 8 位。
 * EN: CST816 register addresses; each register contains eight bits.
 */
#define CST_REG_GESTURE_ID          0x01U /* 手势 / Gesture ID. */
#define CST_REG_FINGER_NUM          0x02U /* 手指数 / Finger count. */
#define CST_REG_X_POS_H             0x03U /* X 高字节 / X high byte. */
#define CST_REG_X_POS_L             0x04U /* X 低字节 / X low byte. */
#define CST_REG_Y_POS_H             0x05U /* Y 高字节 / Y high byte. */
#define CST_REG_Y_POS_L             0x06U /* Y 低字节 / Y low byte. */

#define CST_REG_CHIP_ID             0xA7U /* 芯片标识 / Chip ID. */
#define CST_REG_PROJECT_ID          0xA8U /* 项目标识 / Project ID. */
#define CST_REG_FW_VERSION          0xA9U /* 固件版本 / Firmware version. */
#define CST_REG_FACTORY_ID          0xAAU /* 厂商标识 / Factory/vendor ID. */

#define CST_REG_BPC0_H              0xB0U
#define CST_REG_BPC0_L              0xB1U
#define CST_REG_BPC1_H              0xB2U
#define CST_REG_BPC1_L              0xB3U

#define CST_REG_SLEEP_MODE          0xE5U /* 深度休眠控制 / Deep-sleep control. */
#define CST_REG_ERR_RESET_CTL       0xEAU /* 异常触摸复位控制 / Abnormal-touch reset control. */
#define CST_REG_LONG_PRESS_TICK     0xEBU /* 长按识别时间 / Long-press detection timing. */
#define CST_REG_MOTION_MASK \
    0xECU /* 连续滑动/双击使能 / Continuous-slide/double-click enable mask. */
#define CST_REG_IRQ_PULSE_WIDTH 0xEDU /* IRQ 脉宽，单位 0.1 ms / IRQ pulse width in 0.1 ms units. */
#define CST_REG_NORMAL_SCAN_PERIOD \
    0xEEU /* 快速扫描周期，单位 10 ms / Normal scan interval in 10 ms units. */
#define CST_REG_MOTION_SL_ANGLE   0xEFU /* 滑动方向分区角度 / Slide-direction sector angle. */

#define CST_REG_LP_SCAN_RAW1_H    0xF0U
#define CST_REG_LP_SCAN_RAW1_L    0xF1U
#define CST_REG_LP_SCAN_RAW2_H    0xF2U
#define CST_REG_LP_SCAN_RAW2_L    0xF3U
/*
 * 低功耗重校正周期，单位 min
 * EN: Low-power recalibration interval in minutes.
 */
#define CST_REG_LP_AUTO_WAKE_TIME 0xF4U
#define CST_REG_LP_SCAN_THRESHOLD 0xF5U
#define CST_REG_LP_SCAN_WINDOW    0xF6U
#define CST_REG_LP_SCAN_FREQ      0xF7U
#define CST_REG_LP_SCAN_IDAC      0xF8U
/*
 * 无触摸后低功耗等待，单位 s
 * EN: Idle delay before low-power mode, in seconds.
 */
#define CST_REG_AUTO_SLEEP_TIME   0xF9U
#define CST_REG_IRQ_CTL           0xFAU /* IRQ 触发条件 / IRQ trigger selection. */
/*
 * 无有效手势自动复位，单位 s
 * EN: Automatic reset without a valid gesture, in seconds.
 */
#define CST_REG_AUTO_RESET        0xFBU
/*
 * 长按自动复位，单位 s
 * EN: Long-press automatic reset timing, in seconds.
 */
#define CST_REG_LONG_PRESS_TIME   0xFCU
#define CST_REG_IO_CTL            0xFDU /* IO 电平及驱动方式 / I/O levels and drive mode. */
#define CST_REG_DIS_AUTO_SLEEP \
    0xFEU /* 非零禁止自动低功耗 / Nonzero disables automatic low-power entry. */

/*
 * 按本屏幕实测方向定义的手势码；上下方向与手册标称相反。
 * EN: Measured project gesture directions; vertical names are opposite the reference manual's
 *     orientation.
 */
#define CST_GESTURE_NONE         0x00U
#define CST_GESTURE_UP           0x02U /* 本屏幕上滑 / Upward swipe on this installed panel. */
#define CST_GESTURE_DOWN         0x01U /* 本屏幕下滑 / Downward swipe on this installed panel. */
#define CST_GESTURE_LEFT         0x03U
#define CST_GESTURE_RIGHT        0x04U
#define CST_GESTURE_CLICK        0x05U
#define CST_GESTURE_DOUBLE_CLICK 0x0BU
#define CST_GESTURE_LONG_PRESS   0x0CU

/*
 * CST_REG_IRQ_CTL 0xFA 位定义。
 * EN: Bit definitions for IRQ_CTL register 0xFA.
 */
#define CST_IRQ_EN_TEST          (1U << 7) /* 周期测试脉冲 / Periodic test pulse. */
#define CST_IRQ_EN_TOUCH        (1U << 6) /* 触摸期间周期中断 / Periodic interrupt while touched. */
#define CST_IRQ_EN_CHANGE       (1U << 5) /* 触摸状态变化中断 / Interrupt on touch-state changes. */
#define CST_IRQ_EN_MOTION       (1U << 4) /* 手势中断 / Interrupt for recognized gestures. */
/*
 * 长按只产生一次中断
 * EN: Issue only one interrupt for a long press.
 */
#define CST_IRQ_ONCE_LONG_PRESS (1U << 0)

/*
 * CST_REG_MOTION_MASK 0xEC 位定义。
 * EN: Bit definitions for MOTION_MASK register 0xEC.
 */
#define CST_MOTION_CONT_LEFT_RIGHT (1U << 2)
#define CST_MOTION_CONT_UP_DOWN    (1U << 1)
#define CST_MOTION_DOUBLE_CLICK    (1U << 0)

/**
 * @brief 从 0x01 连读 6 字节，先解 12 位 XY，再检查是否可存入 uint8_t；完整成功后才提交输出。
 * EN: Burst-read six bytes from 0x01, decode 12-bit XY and verify uint8_t capacity, committing
 *     output only after complete success.
 */
status_t drv_cst816_get_touch_data(drv_cst816_touch_data_t *sample);

/**
 * @brief 同步写一个 CST816 寄存器并传播状态；调用方保证寄存器和值适用于实装 D 型号。
 * EN: Synchronously write one CST816 register and propagate status; caller verifies
 *     register/value suitability for the installed D variant.
 */
status_t drv_cst816_write_reg(uint8_t reg, uint8_t value);

/**
 * @brief 同步读单寄存器；输出指针非空，通信失败保持调用者值。
 * EN: Synchronously read one register into a non-NULL output, preserving it on communication
 *     failure.
 */
status_t drv_cst816_read_reg(uint8_t reg, uint8_t *value);

/**
 * @brief 当前仅返回 OK 的预留入口；不改触摸寄存器，也不代表已探测器件健康。
 * EN: Reserved entry currently returning OK only; it neither configures touch registers nor
 *     proves device health.
 */
status_t drv_cst816_init(void);

/** Physical panel size in pixels. / LCD面板的物理像素尺寸。 */
#define DRV_LCD_WIDTH  240U
#define DRV_LCD_HEIGHT 240U

/** Convert 8-bit RGB components to RGB565. / 将8位RGB分量转换为RGB565。 */
#define DRV_LCD_RGB565(red, green, blue)                                                \
    ((uint16_t)((((uint16_t)(red) & 0xF8U) << 8) | (((uint16_t)(green) & 0xFCU) << 3) | \
                ((uint16_t)(blue) >> 3)))

/* RGB565 color constants. / RGB565颜色常量。 */
#define WHITE   0xFFFFU
#define BLACK   0x0000U
#define BLUE    0x001FU
#define BRED    0xF81FU
#define GRED    0xFFE0U
#define GBLUE   0x07FFU
#define RED     0xF800U
#define MAGENTA 0xF81FU
#define GREEN   0x07E0U
#define CYAN    0x7FFFU
#define YELLOW  0xFFE0U
#define BROWN   0xBC40U /**< Brown. / 棕色。 */
#define BRRED   0xFC07U /**< Brown-red. / 棕红色。 */
#define GRAY    0x8430U /**< Gray. / 灰色。 */

/** LCD backlight output modes. / LCD背光输出模式。 */
typedef enum
{
    LCD_BACKLIGHT_OFF = 0, /**< Force output low. / 强制输出低电平。 */
    LCD_BACKLIGHT_PWM      /**< TIM3 PWM brightness control. / TIM3 PWM亮度控制。 */
} drv_lcd_backlight_state_t;

/*
 * ST7789面板软件状态，不代表硬件回读结果。
 * EN: Software panel state, not a hardware readback.
 */
typedef enum
{
    LCD_PANEL_DISPLAY_OFF =
        0, /* 保留显存，显示输出关闭。 / Display output off while GRAM remains retained. */
    LCD_PANEL_ACTIVE, /* 显示输出开启。 / Display output enabled. */
    LCD_PANEL_SLEEP,  /* 已完成休眠转换。 / Sleep transition completed. */
    /*
     * 正在转换，或发送异常后状态无法确认。
     * EN: Transitioning or uncertain state after a send failure.
     */
    LCD_PANEL_UNKNOWN
} drv_lcd_panel_state_t;

/**
 * @brief 限幅 0～100% 并写 CCR4；非 PWM 模式仍写 CCR 但返回 ERROR，不开启面板输出。
 * EN: Clamp to 0..100 percent and write CCR4; non-PWM modes still write CCR but return ERROR,
 *     without enabling panel output.
 */
status_t drv_lcd_set_backlight(uint8_t brightness);
/**
 * @brief 按 CCR4 返回配置百分比；背光强制关闭后仍保留原 CCR，读数不等于实际发光。
 * EN: Return configured CCR4 percent; forced-off retains CCR, so the value does not guarantee
 *     actual illumination.
 */
uint8_t drv_lcd_backlight_get_backlight(void);
/**
 * @brief 读取独立背光模式，不据此推断面板显示/休眠状态。
 * EN: Read the independent backlight mode without inferring panel display/sleep state.
 */
drv_lcd_backlight_state_t drv_lcd_backlight_get_state(void);
/**
 * @brief 强制关闭或恢复 PWM1，保持 CCR；不发送 LCD 显示/休眠命令。
 * EN: Force backlight off or restore PWM1 while retaining CCR; send no LCD display/sleep
 *     commands.
 */
void drv_lcd_backlight_set_mode(drv_lcd_backlight_state_t mode);

/**
 * @brief 返回命令流程记录的面板状态，非硬件读回；与背光模式完全独立。
 * EN: Return software panel state recorded by the command flow, not hardware readback,
 *     independently of backlight mode.
 */
drv_lcd_panel_state_t drv_lcd_get_panel_state(void);
/**
 * @brief 启动兼容包装：同步切 ACTIVE；不改背光，运行期优先非阻塞面板接口。
 * EN: Startup compatibility wrapper synchronously requests ACTIVE without changing backlight;
 *     prefer asynchronous panel APIs at runtime.
 */
void drv_lcd_display_on(void);
/**
 * @brief 同步关闭显示输出并保留显存；不关闭背光，也不等同 SLPIN。
 * EN: Synchronously disable display output while retaining GRAM; leave backlight unchanged and
 *     do not equate this with SLPIN.
 */
void drv_lcd_display_off(void);
/**
 * @brief 启动兼容包装：同步完成 SLEEP 事务；运行期由 APP 非阻塞推进。
 * EN: Startup compatibility wrapper synchronously completes SLEEP; APP uses nonblocking
 *     progression at runtime.
 */
void drv_lcd_enter_sleep(void);
/**
 * @brief 同步退出休眠并开启显示输出；不负责先画新帧后亮背光的 UI/APP 握手。
 * EN: Synchronously exit sleep and enable output; UI/APP own the new-frame-before-backlight
 *     handshake.
 */
void drv_lcd_exit_sleep(void);

/*
 * 提交非阻塞面板转换，只接受：
 * LCD_PANEL_ACTIVE、LCD_PANEL_SLEEP。
 * OK：已受理，必须继续调用step并获取最终结果。
 * BUSY：已有面板事务/结果待取，或像素/BSP事务尚未释放。
 * NO_DATA：LCD尚未初始化。
 * INVALID_PARAM：目标状态不合法。
 * 请求受理后不支持中途取消；相反请求须等本次结果取走后提交。
 * 已处于目标状态也会生成一笔待取的OK结果。
 * 不改变背光。调用方负责在休眠/唤醒准备期间关闭背光。
 * 所有接口仅在主循环调用。
 * EN: Accept ACTIVE/SLEEP only. OK means accepted and requires continued stepping/result
 *     consumption. BUSY includes an owned/pending result or unreleased pixels/BSP, NO_DATA
 *     uninitialized, INVALID_PARAM bad target. Accepted work is not cancellable; consume it
 *     before a reverse request. An already reached target still yields an OK result to consume.
 *     Do not change backlight here; the caller blanks it during preparation. Main-loop-only.
 */
status_t drv_lcd_panel_request(drv_lcd_panel_state_t target);

/**
 * @brief 每次最多一条短命令或一个等待阶段；6/121ms 约束均跨主循环等待，不阻塞其它业务。
 * EN: Advance at most one short command or wait stage per call; 6/121-ms protocol guards yield
 *     across main-loop iterations.
 */
void drv_lcd_panel_step(void);

/**
 * @brief 只消费面板事务终态并释放 IDLE，不消费像素 DMA；只有最终 OK 确认目标转换成功。
 * EN: Consume only the panel result and release IDLE, leaving pixel DMA untouched; only final OK
 *     confirms the requested transition.
 */
status_t drv_lcd_panel_get_result(void);

/**
 * @brief 旧同步命令入口，先检查总占用，CS 低且 D/C 低；异常仅报告，void 不向上传状态。
 * EN: Legacy synchronous command entry checks aggregate ownership, asserts CS and clears D/C;
 *     failures are reported through the void interface.
 */
void drv_lcd_write_command(uint8_t command);
/**
 * @brief 旧同步参数入口，确保 CS 低、D/C 高；禁止与异步像素/面板事务交叉。
 * EN: Legacy synchronous parameter entry asserts CS and sets D/C high; do not interleave with
 *     asynchronous pixel/panel work.
 */
void drv_lcd_write_data_byte(uint8_t data);
/**
 * @brief 保守阻塞初始化模组，保留原电源/Gamma 参数；初始化后显示输出关，像素/面板事务空闲。
 * EN: Conservatively initialize the module synchronously with existing power/Gamma parameters;
 *     leave output off and pixel/panel transactions idle.
 */
void drv_lcd_init(void);
/**
 * @brief 同步写 2A/2B 闭区间；参数需有序且全屏内，异步占用期间返回 BUSY，RAMWR由上层另发。
 * EN: Synchronously write inclusive 2A/2B bounds, requiring ordered on-screen geometry and no
 *     asynchronous ownership; the caller issues RAMWR separately.
 */
status_t drv_lcd_set_address_window(uint16_t x_start,
    uint16_t x_end,
    uint16_t y_start,
    uint16_t y_end);
/**
 * @brief 同步裁剪并填充 RGB565 矩形，无整屏缓冲；运行 UI 使用画布/刷新器异步路径。
 * EN: Synchronously clip/fill an RGB565 rectangle without a framebuffer; runtime UI uses the
 *     canvas/renderer asynchronous path.
 */
status_t drv_lcd_fill_rect(uint16_t x_start,
    uint16_t y_start,
    uint16_t width,
    uint16_t height,
    uint16_t color);

/**
 * @brief 同步填充全屏的兼容接口；不是运行期整屏 DMA，禁止在中断调用。
 * EN: Compatibility synchronous full-screen fill, not runtime full-screen DMA; do not call from
 *     ISR.
 */
status_t drv_lcd_clear(uint16_t color);
/**
 * @brief 同步绘制一像素，复用矩形参数校验与占用规则。
 * EN: Synchronously draw one pixel through the common rectangle validation and ownership rules.
 */
status_t drv_lcd_draw_pixel(uint16_t x, uint16_t y, uint16_t color);
/**
 * @brief 同步绘制一像素高横线，length 单位为像素，右侧越界由矩形路径裁剪。
 * EN: Synchronously draw a one-pixel-high horizontal line, clipping its pixel length at the
 *     right edge.
 */
status_t drv_lcd_draw_hline(uint16_t x, uint16_t y, uint16_t length, uint16_t color);
/**
 * @brief 同步绘制一像素宽竖线，length 单位为像素，下方越界由矩形路径裁剪。
 * EN: Synchronously draw a one-pixel-wide vertical line, clipping its pixel length at the bottom
 *     edge.
 */
status_t drv_lcd_draw_vline(uint16_t x, uint16_t y, uint16_t length, uint16_t color);
/**
 * @brief 同步绘制一像素边框，窄/矮矩形避免重复边；先裁剪再组合边线。
 * EN: Synchronously draw a one-pixel outline after clipping, avoiding duplicate edges for
 *     narrow/short rectangles.
 */
status_t drv_lcd_draw_rect(uint16_t x, uint16_t y, uint16_t width, uint16_t height, uint16_t color);
/**
 * @brief 同步画行优先 uint16_t RGB565 图；裁剪后按原图步长跳行，输入至少容纳原 width×height 像素。
 * EN: Synchronously draw row-major uint16_t RGB565, retaining original row stride after
 *     clipping; input holds the original width*height pixels.
 */
status_t drv_lcd_draw_bitmap(uint16_t x,
    uint16_t y,
    uint16_t width,
    uint16_t height,
    const uint16_t *pixels);
/**
 * @brief 同步展开每行字节对齐、MSB 优先的 1bpp 位图；栈缓冲仅同步借用，不能直接改为异步发送。
 * EN: Synchronously expand row-aligned MSB-first 1-bpp pixels; the stack chunk is safe only for
 *     synchronous sends, not a direct DMA substitution.
 */
status_t drv_lcd_draw_mono_bitmap(uint16_t x,
    uint16_t y,
    uint16_t width,
    uint16_t height,
    const uint8_t *bitmap,
    uint16_t foreground,
    uint16_t background);

/*
 * 提交一个矩形的 RGB565 像素。
 * pixels 按行连续存放，每个像素高字节在前。
 * 矩形必须完整位于屏内，不自动裁剪；
 * length 必须等于 width * height * 2，且不超过 65535。
 * OK：已受理，不代表像素发送完成。
 * INVALID_PARAM：指针、矩形或长度不合法。
 * NO_DATA：LCD 尚未初始化。
 * BUSY：已有事务/结果待取、底层占用或面板处于休眠。
 * ERROR/TIMEOUT：命令头发送或启动失败。
 * 只有命令头短同步发送，像素通过 DMA 异步发送。
 * 成功受理后，直到取走最终结果，pixels 不可修改或释放。
 * 所有接口仅在主循环调用。
 * EN: Accept a fully on-screen RGB565 rectangle with high-byte-first row-major pixels; do not
 *     clip. length must equal width*height*2 and fit 65535 bytes. OK means accepted, not
 *     complete. INVALID_PARAM reports pointer/geometry/length, NO_DATA uninitialized, BUSY
 *     owned/pending work or sleeping panel, ERROR/TIMEOUT header/start failures. Only the short
 *     header is synchronous; DMA borrows immutable valid pixels until result consumption.
 *     Main-loop-only.
 */
status_t drv_lcd_tx_start(uint16_t x,
    uint16_t y,
    uint16_t width,
    uint16_t height,
    const uint8_t *pixels,
    uint32_t length);

/**
 * @brief 推进并收取本层拥有的 BSP DMA 结果；异常释放片选，成功保持低并等待上层消费。
 * EN: Advance and collect the owned BSP DMA result; release CS on error, retain low on success
 *     and wait for upper-layer consumption.
 */
void drv_lcd_tx_step(void);

/**
 * @brief 消费一次像素事务终态，释放调用方缓冲借用；BUSY/NO_DATA 不是新一笔成功。
 * EN: Consume one terminal pixel result and release the borrowed caller buffer; BUSY/NO_DATA is
 *     not a new successful transfer.
 */
status_t drv_lcd_tx_get_result(void);

/**
 * @brief 统一查询像素、面板、协议守卫及 UNKNOWN 状态；不消费结果，面板私有命令不得反用它。
 * EN: Query aggregate pixel/panel/guard/UNKNOWN ownership without consuming results;
 *     panel-internal commands must not use this self-inclusive check.
 */
uint8_t drv_lcd_tx_is_busy(void);

#endif /* __DRV_LCD_H */
