/**
 * @file drv_lcd.c
 * @brief ST7789背光/面板/像素事务和CST816D快照；各自所有权独立。
 * EN: ST7789 backlight/panel/pixel transactions and CST816D snapshots with separate ownership.
 */

#include "drv_lcd.h"

#define DRV_LCD_MONO_CHUNK_PIXELS 32U

/* Software state corresponding to TIM3_CH4 mode. / TIM3_CH4模式的软件状态。 */
static drv_lcd_backlight_state_t s_lcd_backlight_state = LCD_BACKLIGHT_OFF;
/* Software state corresponding to ST7789 display/sleep commands. / ST7789显示及休眠命令的软件状态。 */
static drv_lcd_panel_state_t s_lcd_panel_state = LCD_PANEL_DISPLAY_OFF;

/*
 * 像素事务状态和面板电源状态各自保存；BSP DMA结果由像素step领取，
 * 像素终态再由UI刷新器消费，禁止上层直接越级取BSP结果。
 * EN: Pixel ownership and panel power state are separate. Pixel step consumes BSP DMA results,
 *     then UI renderer consumes the pixel result; upper layers must not bypass this ownership
 *     chain.
 */
typedef enum
{
    LCD_TX_UNINITIALIZED = 0,
    LCD_TX_IDLE,
    LCD_TX_SENDING,
    LCD_TX_READY
} drv_lcd_tx_state_t;

/*
 * 仅主循环访问，不由 ISR 修改。
 * EN: Main-loop state only; no ISR writes it.
 */
static drv_lcd_tx_state_t s_lcd_tx_state = LCD_TX_UNINITIALIZED;
static status_t s_lcd_tx_result = STATUS_NO_DATA;

#define DRV_LCD_CMD_SWRESET      0x01U
#define DRV_LCD_CMD_SLPIN        0x10U
#define DRV_LCD_CMD_SLPOUT       0x11U
#define DRV_LCD_CMD_DISPOFF      0x28U
#define DRV_LCD_CMD_DISPON       0x29U

/*
 * 手册最小间隔为5/120ms。
 * 1ms tick各增加一个刻度，覆盖时间戳取整误差。
 * EN: Datasheet minima are 5/120 ms; add one 1 ms tick to cover timestamp quantization.
 */
#define DRV_LCD_COMMAND_GUARD_MS 6U
#define DRV_LCD_SLEEP_GUARD_MS   121U
#define DRV_LCD_RESET_GUARD_MS   121U

/*
 * 软件事务保护值，不是LCD手册规定的等待时间。
 * EN: Software transaction watchdog, not a delay mandated by the LCD datasheet.
 */
#define DRV_LCD_PANEL_TIMEOUT_MS 1000U

typedef enum
{
    LCD_PANEL_OP_UNINITIALIZED = 0,
    LCD_PANEL_OP_IDLE,
    LCD_PANEL_OP_DISPLAY_OFF,
    LCD_PANEL_OP_ENTER_SLEEP,
    LCD_PANEL_OP_WAIT_SLEEP,
    LCD_PANEL_OP_EXIT_SLEEP,
    LCD_PANEL_OP_WAIT_WAKE,
    LCD_PANEL_OP_DISPLAY_ON,
    LCD_PANEL_OP_READY
} drv_lcd_panel_op_t;

typedef struct
{
    uint32_t start_ms;
    /*
     * 0表示无有效守卫，start_ms可以为0。
     * EN: Zero duration disables the guard; start_ms itself may validly be zero.
     */
    uint32_t duration_ms;
} drv_lcd_guard_t;

/*
 * 仅主循环访问，不由ISR修改。
 * EN: Main-loop state only, not ISR-owned.
 */
static drv_lcd_panel_op_t s_lcd_panel_op = LCD_PANEL_OP_UNINITIALIZED;

static status_t s_lcd_panel_result = STATUS_NO_DATA;
static uint32_t s_lcd_panel_start_ms = 0U;

static drv_lcd_guard_t s_lcd_command_guard = { 0U, 0U };
static drv_lcd_guard_t s_lcd_sleep_guard = { 0U, 0U };

/**
 * @brief 仅检查像素/BSP 所有权，供面板事务内部使用，避免把自身判忙而自锁。
 * EN: Check only pixel/BSP ownership inside panel transactions, avoiding a self-busy deadlock.
 */
static uint8_t drv_lcd_pixel_is_busy(void)
{
    return ((s_lcd_tx_state != LCD_TX_UNINITIALIZED) && (s_lcd_tx_state != LCD_TX_IDLE)) ||
           (bsp_spi_dma_is_busy() != RESET);
}

/**
 * @brief 用无符号毫秒差判断守卫，过期即清 duration；调用方传有效私有守卫指针。
 * EN: Use unsigned elapsed milliseconds for a guard and clear duration on expiry; caller
 *     provides a valid private guard pointer.
 */
static uint8_t drv_lcd_guard_active(drv_lcd_guard_t *guard)
{
    if (guard->duration_ms == 0U)
    {
        return RESET;
    }

    if ((uint32_t)(bsp_systick_getTick() - guard->start_ms) >= guard->duration_ms)
    {
        guard->duration_ms = 0U;
        return RESET;
    }

    return SET;
}

/**
 * @brief 在实际电源命令发送后设守卫；传输失败仍保留保守间隔，避免误把未知接收当未发送。
 * EN: Set guards after the actual power-command attempt; retain conservative intervals on
 *     failure because command reception is uncertain.
 */
static void drv_lcd_note_power_command(uint8_t command)
{
    uint32_t now_ms;

    if ((command != DRV_LCD_CMD_SWRESET) && (command != DRV_LCD_CMD_SLPIN) &&
        (command != DRV_LCD_CMD_SLPOUT))
    {
        return;
    }

    now_ms = bsp_systick_getTick();

    s_lcd_command_guard.start_ms = now_ms;

    if (command == DRV_LCD_CMD_SWRESET)
    {
        s_lcd_command_guard.duration_ms = DRV_LCD_RESET_GUARD_MS;

        s_lcd_sleep_guard.duration_ms = 0U;
    }
    else
    {
        s_lcd_command_guard.duration_ms = DRV_LCD_COMMAND_GUARD_MS;

        if (command == DRV_LCD_CMD_SLPOUT)
        {
            s_lcd_sleep_guard.start_ms = now_ms;
            s_lcd_sleep_guard.duration_ms = DRV_LCD_SLEEP_GUARD_MS;
        }
    }
}

/**
 * @brief 面板状态机专用短命令入口；遵守像素占用和协议守卫，异常后标记 UNKNOWN。
 * EN: Panel-only short-command path respecting pixel ownership and protocol guards; mark UNKNOWN
 *     after uncertain transmission.
 */
static status_t drv_lcd_panel_write_command(uint8_t command)
{
    status_t status;

    if ((drv_lcd_pixel_is_busy() != RESET) || (drv_lcd_guard_active(&s_lcd_command_guard) != RESET))
    {
        return STATUS_BUSY;
    }

    if ((command == DRV_LCD_CMD_SLPIN) && (drv_lcd_guard_active(&s_lcd_sleep_guard) != RESET))
    {
        return STATUS_BUSY;
    }

    LCD_CS_LOW();
    LDC_DC_LOW();

    status = bsp_spi_write_byte_checked(command);

    /*
     * 这两种返回表示没有开始发送。
     * EN: BUSY and NO_DATA mean no command transmission started.
     */
    if ((status == STATUS_BUSY) || (status == STATUS_NO_DATA))
    {
        return status;
    }

    drv_lcd_note_power_command(command);

    if (status != STATUS_OK)
    {
        /*
         * 无法确定命令是否已经被LCD接收。
         * 不把上一次记录的状态当成本次成功结果。
         * EN: Command reception is uncertain on failure; do not treat the previous recorded
         *     panel state as a successful new state.
         */
        s_lcd_panel_state = LCD_PANEL_UNKNOWN;
        LCD_CS_HIGH();
    }

    return status;
}

/**
 * @brief 发布面板终态但保留所有权直到 get_result；将进行中的 NO_DATA 转为 ERROR。
 * EN: Publish panel completion while retaining ownership until get_result; convert an active
 *     NO_DATA outcome into ERROR.
 */
static void drv_lcd_panel_finish(status_t status)
{
    /*
     * 进行中的事务不能以“没有数据”作为最终结果。
     * EN: An in-progress accepted transaction cannot terminate with NO_DATA.
     */
    if (status == STATUS_NO_DATA)
    {
        status = STATUS_ERROR;
    }

    s_lcd_panel_result = status;
    s_lcd_panel_op = LCD_PANEL_OP_READY;
}

/**
 * @brief 只受理 ACTIVE/SLEEP，目标已达也生成待取结果；不操作背光，不支持中途取消。
 * EN: Accept ACTIVE/SLEEP only, producing a consumable result even if already reached; leave
 *     backlight unchanged and do not cancel mid-transition.
 */
status_t drv_lcd_panel_request(drv_lcd_panel_state_t target)
{
    if ((target != LCD_PANEL_ACTIVE) && (target != LCD_PANEL_SLEEP))
    {
        return STATUS_INVALID_PARAM;
    }

    if ((s_lcd_panel_op == LCD_PANEL_OP_UNINITIALIZED) || (s_lcd_tx_state == LCD_TX_UNINITIALIZED))
    {
        return STATUS_NO_DATA;
    }

    if ((s_lcd_panel_op != LCD_PANEL_OP_IDLE) || (drv_lcd_pixel_is_busy() != RESET))
    {
        return STATUS_BUSY;
    }

    s_lcd_panel_start_ms = bsp_systick_getTick();
    s_lcd_panel_result = STATUS_BUSY;

    if (target == s_lcd_panel_state)
    {
        drv_lcd_panel_finish(STATUS_OK);
        return STATUS_OK;
    }

    if (target == LCD_PANEL_SLEEP)
    {
        s_lcd_panel_op = (s_lcd_panel_state == LCD_PANEL_DISPLAY_OFF) ? LCD_PANEL_OP_ENTER_SLEEP
                                                                      : LCD_PANEL_OP_DISPLAY_OFF;
    }
    else
    {
        /*
         * DISPLAY_OFF只需DISPON。
         * SLEEP或UNKNOWN先通过SLPOUT建立已知状态。
         * EN: DISPLAY_OFF needs DISPON only; SLEEP/UNKNOWN first use SLPOUT to establish known
         *     state.
         */
        s_lcd_panel_op = (s_lcd_panel_state == LCD_PANEL_DISPLAY_OFF) ? LCD_PANEL_OP_DISPLAY_ON
                                                                      : LCD_PANEL_OP_EXIT_SLEEP;
    }

    return STATUS_OK;
}

/**
 * @brief 每次最多一条短命令或一个等待阶段；6/121ms 约束均跨主循环等待，不阻塞其它业务。
 * EN: Advance at most one short command or wait stage per call; 6/121-ms protocol guards yield
 *     across main-loop iterations.
 */
void drv_lcd_panel_step(void)
{
    status_t status;

    /*
     * 即使空闲，也及时清除已经过期的保护记录。
     * EN: Expire old guards even while otherwise idle.
     */
    (void)drv_lcd_guard_active(&s_lcd_command_guard);
    (void)drv_lcd_guard_active(&s_lcd_sleep_guard);

    if ((s_lcd_panel_op == LCD_PANEL_OP_UNINITIALIZED) || (s_lcd_panel_op == LCD_PANEL_OP_IDLE) ||
        (s_lcd_panel_op == LCD_PANEL_OP_READY))
    {
        return;
    }

    if ((uint32_t)(bsp_systick_getTick() - s_lcd_panel_start_ms) >= DRV_LCD_PANEL_TIMEOUT_MS)
    {
        drv_lcd_panel_finish(STATUS_TIMEOUT);
        return;
    }

    /*
     * 休眠链：DISPOFF→SLPIN→等待6tick→SLEEP；唤醒链：SLPOUT→等待6tick→DISPON。
     * SLPOUT后再SLPIN仍单独守121tick，期间允许普通绘图；面板事务与像素事务各自消费结果。
     * EN: Sleep progresses DISPOFF, SLPIN, six-tick guard, SLEEP; wake progresses SLPOUT,
     *     six-tick guard, DISPON. A separate 121-tick guard blocks reentry to sleep but allows
     *     drawing; panel/pixel results have separate owners.
     */
    switch (s_lcd_panel_op)
    {
    case LCD_PANEL_OP_DISPLAY_OFF:
        status = drv_lcd_panel_write_command(DRV_LCD_CMD_DISPOFF);

        if (status == STATUS_OK)
        {
            s_lcd_panel_state = LCD_PANEL_DISPLAY_OFF;
            s_lcd_panel_op = LCD_PANEL_OP_ENTER_SLEEP;
        }
        break;

    case LCD_PANEL_OP_ENTER_SLEEP:
        status = drv_lcd_panel_write_command(DRV_LCD_CMD_SLPIN);

        if (status == STATUS_OK)
        {
            s_lcd_panel_state = LCD_PANEL_UNKNOWN;
            s_lcd_panel_op = LCD_PANEL_OP_WAIT_SLEEP;
        }
        break;

    case LCD_PANEL_OP_WAIT_SLEEP:
        if (drv_lcd_guard_active(&s_lcd_command_guard) != RESET)
        {
            return;
        }

        s_lcd_panel_state = LCD_PANEL_SLEEP;
        drv_lcd_panel_finish(STATUS_OK);
        return;

    case LCD_PANEL_OP_EXIT_SLEEP:
        status = drv_lcd_panel_write_command(DRV_LCD_CMD_SLPOUT);

        if (status == STATUS_OK)
        {
            s_lcd_panel_state = LCD_PANEL_UNKNOWN;
            s_lcd_panel_op = LCD_PANEL_OP_WAIT_WAKE;
        }
        break;

    case LCD_PANEL_OP_WAIT_WAKE:
        if (drv_lcd_guard_active(&s_lcd_command_guard) != RESET)
        {
            return;
        }

        s_lcd_panel_state = LCD_PANEL_DISPLAY_OFF;
        s_lcd_panel_op = LCD_PANEL_OP_DISPLAY_ON;
        return;

    case LCD_PANEL_OP_DISPLAY_ON:
        status = drv_lcd_panel_write_command(DRV_LCD_CMD_DISPON);

        if (status == STATUS_OK)
        {
            s_lcd_panel_state = LCD_PANEL_ACTIVE;
            drv_lcd_panel_finish(STATUS_OK);
            return;
        }
        break;

    default:
        drv_lcd_panel_finish(STATUS_ERROR);
        return;
    }

    /*
     * BUSY通常表示协议保护时间未结束，下轮继续。
     * EN: BUSY commonly means a protocol guard is still active; continue next iteration.
     */
    if ((status != STATUS_OK) && (status != STATUS_BUSY))
    {
        drv_lcd_panel_finish(status);
    }
}

/**
 * @brief 只消费面板事务终态并释放 IDLE，不消费像素 DMA；只有最终 OK 确认目标转换成功。
 * EN: Consume only the panel result and release IDLE, leaving pixel DMA untouched; only final OK
 *     confirms the requested transition.
 */
status_t drv_lcd_panel_get_result(void)
{
    status_t result;

    if ((s_lcd_panel_op == LCD_PANEL_OP_UNINITIALIZED) || (s_lcd_panel_op == LCD_PANEL_OP_IDLE))
    {
        return STATUS_NO_DATA;
    }

    if (s_lcd_panel_op != LCD_PANEL_OP_READY)
    {
        return STATUS_BUSY;
    }

    result = s_lcd_panel_result;

    s_lcd_panel_result = STATUS_NO_DATA;
    s_lcd_panel_op = LCD_PANEL_OP_IDLE;

    DEBUG_LOG_D(DRV_LCD,
        "panel done state=%u status=%s elapsed_ms=%lu",
        (unsigned int)s_lcd_panel_state,
        status_to_string(result),
        (unsigned long)(uint32_t)(bsp_systick_getTick() - s_lcd_panel_start_ms));

    return result;
}

/**
 * @brief 供旧启动接口的阻塞包装；每次等待 1ms，运行期 APP 使用 request/step/get_result。
 * EN: Blocking wrapper for legacy startup interfaces, waiting 1 ms per iteration; runtime APP
 *     uses request/step/get_result.
 */
static status_t drv_lcd_panel_run_sync(drv_lcd_panel_state_t target)
{
    status_t status;

    status = drv_lcd_panel_request(target);

    if (status != STATUS_OK)
    {
        return status;
    }

    do
    {
        drv_lcd_panel_step();
        status = drv_lcd_panel_get_result();

        if (status == STATUS_BUSY)
        {
            Delay_ms(1U);
        }
    } while (status == STATUS_BUSY);

    return status;
}

/**
 * @brief 同步绘图仅裁剪右/下越界；空尺寸、空尺寸指针或屏外起点返回 INVALID_PARAM。
 * EN: Clip right/bottom overflow for synchronous drawing; reject empty geometry, NULL size
 *     pointers or off-screen origins.
 */
static status_t drv_lcd_clip_rect(uint16_t x, uint16_t y, uint16_t *width, uint16_t *height)
{
    if ((width == 0) || (height == 0) || (*width == 0U) || (*height == 0U) ||
        (x >= DRV_LCD_WIDTH) || (y >= DRV_LCD_HEIGHT))
    {
        return STATUS_INVALID_PARAM;
    }

    if (*width > (DRV_LCD_WIDTH - x))
    {
        *width = DRV_LCD_WIDTH - x;
    }
    if (*height > (DRV_LCD_HEIGHT - y))
    {
        *height = DRV_LCD_HEIGHT - y;
    }

    return STATUS_OK;
}

/**
 * @brief 同步绘图设置闭区间窗口并发送 RAMWR，再置 D/C 为数据；几何裁剪由调用方先完成。
 * EN: Set an inclusive window, issue RAMWR and select data for synchronous drawing; callers
 *     perform geometric clipping first.
 */
static status_t drv_lcd_begin_pixel_write(uint16_t x, uint16_t y, uint16_t width, uint16_t height)
{
    status_t status;

    status = drv_lcd_set_address_window(x, x + width - 1U, y, y + height - 1U);
    if (status != STATUS_OK)
    {
        return status;
    }

    drv_lcd_write_command(0x2c); /* RAMWR: begin sequential pixel data. / 开始连续写像素。 */
    LDC_DC_HIGH();

    return STATUS_OK;
}

/**
 * @brief 限幅 0～100% 并写 CCR4；非 PWM 模式仍写 CCR 但返回 ERROR，不开启面板输出。
 * EN: Clamp to 0..100 percent and write CCR4; non-PWM modes still write CCR but return ERROR,
 *     without enabling panel output.
 */
status_t drv_lcd_set_backlight(uint8_t brightness)
{
    if (brightness > 100)
    {
        brightness = 100;
    }

    bsp_Set_PWM(LCD_PWM_TIM_CHANNEL, brightness * 10);

    if (s_lcd_backlight_state == LCD_BACKLIGHT_PWM)
    {
        return STATUS_OK;
    }
    else
    {
        return STATUS_ERROR;
    }
}

/**
 * @brief 按 CCR4 返回配置百分比；背光强制关闭后仍保留原 CCR，读数不等于实际发光。
 * EN: Return configured CCR4 percent; forced-off retains CCR, so the value does not guarantee
 *     actual illumination.
 */
uint8_t drv_lcd_backlight_get_backlight(void)
{
    uint16_t brightness = TIM_GetCapture4(PWM_TIM);
    return (brightness + 5) / 10;
}

/**
 * @brief 读取独立背光模式，不据此推断面板显示/休眠状态。
 * EN: Read the independent backlight mode without inferring panel display/sleep state.
 */
drv_lcd_backlight_state_t drv_lcd_backlight_get_state(void)
{
    return s_lcd_backlight_state;
}

/**
 * @brief 强制关闭或恢复 PWM1，保持 CCR；不发送 LCD 显示/休眠命令。
 * EN: Force backlight off or restore PWM1 while retaining CCR; send no LCD display/sleep
 *     commands.
 */
void drv_lcd_backlight_set_mode(drv_lcd_backlight_state_t mode)
{
    if (s_lcd_backlight_state == mode)
    {
        return;
    }

    /*
     * 背光只切 TIM3_CH4 输出模式，不清 CCR，也不改变 ST7789 输出/睡眠。
     * APP/UI负责恢复新HOME帧后再开背光，不能仅凭这里的PWM状态判断LCD已醒。
     * EN: Backlight changes only TIM3_CH4 mode, retaining CCR and leaving ST7789 display/sleep
     *     untouched. APP/UI restore a new HOME frame before lighting; PWM alone does not prove
     *     an awake panel.
     */
    switch (mode)
    {
    case LCD_BACKLIGHT_OFF:
        TIM_ForcedOC4Config(PWM_TIM, TIM_ForcedAction_InActive);
        s_lcd_backlight_state = LCD_BACKLIGHT_OFF;
        break;

    case LCD_BACKLIGHT_PWM:
        TIM_SelectOCxM(PWM_TIM, LCD_PWM_TIM_CHANNEL, TIM_OCMode_PWM1);
        TIM_CCxCmd(PWM_TIM, LCD_PWM_TIM_CHANNEL, TIM_CCx_Enable);
        s_lcd_backlight_state = LCD_BACKLIGHT_PWM;
        break;

    default:
        break;
    }
}

/**
 * @brief 返回命令流程记录的面板状态，非硬件读回；与背光模式完全独立。
 * EN: Return software panel state recorded by the command flow, not hardware readback,
 *     independently of backlight mode.
 */
drv_lcd_panel_state_t drv_lcd_get_panel_state(void)
{
    return s_lcd_panel_state;
}

/**
 * @brief 旧同步命令入口，先检查总占用，CS 低且 D/C 低；异常仅报告，void 不向上传状态。
 * EN: Legacy synchronous command entry checks aggregate ownership, asserts CS and clears D/C;
 *     failures are reported through the void interface.
 */
void drv_lcd_write_command(uint8_t command)
{
    if (drv_lcd_tx_is_busy() != RESET)
    {
        REPORT_IF_ERROR(STATUS_BUSY);
        return;
    }

    LCD_CS_LOW();
    LDC_DC_LOW();

    bsp_spi_write_byte(command);
    drv_lcd_note_power_command(command);
}

/**
 * @brief 旧同步参数入口，确保 CS 低、D/C 高；禁止与异步像素/面板事务交叉。
 * EN: Legacy synchronous parameter entry asserts CS and sets D/C high; do not interleave with
 *     asynchronous pixel/panel work.
 */
void drv_lcd_write_data_byte(uint8_t data)
{
    if (drv_lcd_tx_is_busy() != RESET)
    {
        REPORT_IF_ERROR(STATUS_BUSY);
        return;
    }

    LCD_CS_LOW();
    LDC_DC_HIGH();
    bsp_spi_write_byte(data);
}

/**
 * @brief 启动兼容包装：同步切 ACTIVE；不改背光，运行期优先非阻塞面板接口。
 * EN: Startup compatibility wrapper synchronously requests ACTIVE without changing backlight;
 *     prefer asynchronous panel APIs at runtime.
 */
void drv_lcd_display_on(void)
{
    REPORT_IF_ERROR(drv_lcd_panel_run_sync(LCD_PANEL_ACTIVE));
}

/**
 * @brief 同步关闭显示输出并保留显存；不关闭背光，也不等同 SLPIN。
 * EN: Synchronously disable display output while retaining GRAM; leave backlight unchanged and
 *     do not equate this with SLPIN.
 */
void drv_lcd_display_off(void)
{
    status_t status;

    if (drv_lcd_tx_is_busy() != RESET)
    {
        REPORT_IF_ERROR(STATUS_BUSY);
        return;
    }

    if (s_lcd_panel_state != LCD_PANEL_ACTIVE)
    {
        return;
    }

    status = drv_lcd_panel_write_command(DRV_LCD_CMD_DISPOFF);

    if (status == STATUS_OK)
    {
        s_lcd_panel_state = LCD_PANEL_DISPLAY_OFF;
    }

    REPORT_IF_ERROR(status);
}

/**
 * @brief 启动兼容包装：同步完成 SLEEP 事务；运行期由 APP 非阻塞推进。
 * EN: Startup compatibility wrapper synchronously completes SLEEP; APP uses nonblocking
 *     progression at runtime.
 */
void drv_lcd_enter_sleep(void)
{
    REPORT_IF_ERROR(drv_lcd_panel_run_sync(LCD_PANEL_SLEEP));
}

/**
 * @brief 同步退出休眠并开启显示输出；不负责先画新帧后亮背光的 UI/APP 握手。
 * EN: Synchronously exit sleep and enable output; UI/APP own the new-frame-before-backlight
 *     handshake.
 */
void drv_lcd_exit_sleep(void)
{
    drv_lcd_display_on();
}

/**
 * @brief 保守阻塞初始化模组，保留原电源/Gamma 参数；初始化后显示输出关，像素/面板事务空闲。
 * EN: Conservatively initialize the module synchronously with existing power/Gamma parameters;
 *     leave output off and pixel/panel transactions idle.
 */
void drv_lcd_init(void)
{
    if (drv_lcd_tx_is_busy() != RESET)
    {
        REPORT_IF_ERROR(STATUS_BUSY);
        return;
    }

    s_lcd_tx_state = LCD_TX_UNINITIALIZED;
    s_lcd_tx_result = STATUS_NO_DATA;

    s_lcd_panel_op = LCD_PANEL_OP_UNINITIALIZED;
    s_lcd_panel_result = STATUS_NO_DATA;
    s_lcd_panel_start_ms = 0U;

    s_lcd_command_guard.duration_ms = 0U;
    s_lcd_sleep_guard.duration_ms = 0U;

    /*
     * 初始化允许保守阻塞：现有1秒上电等待、复位后121ms、退出睡眠后121ms均保留。
     * 运行期不重放整套电源/Gamma命令，使用非阻塞面板状态机；CS在仅一个SPI器件时可长期低。
     * EN: Startup retains conservative blocking waits of one second, 121 ms after reset and 121
     *     ms after sleep-out. Runtime uses the panel state machine without replaying all
     *     power/Gamma settings; single-device CS may stay low.
     */
    LCD_CS_HIGH();
    LCD_CS_LOW();
    Delay_s(1U);

    /*
     * 与软件复位后的121tick守卫保持一致。
     * EN: Match the 121-tick guard after software reset.
     */
    drv_lcd_write_command(DRV_LCD_CMD_SWRESET);
    Delay_ms(DRV_LCD_RESET_GUARD_MS);

    /*
     * 仅启动阶段保守等待121ms。
     * 运行期唤醒仍由状态机使用6ms普通命令间隔。
     * EN: Startup conservatively waits 121 ms; runtime wake uses the 6 ms ordinary-command guard
     *     in the state machine.
     */
    drv_lcd_write_command(DRV_LCD_CMD_SLPOUT);
    Delay_ms(DRV_LCD_SLEEP_GUARD_MS);

    /*
     * 模组既有Porch配置：5字节按既定顺序写入，不属于UI可调布局参数。
     * EN: Retain the module five-byte porch configuration; these are not UI layout settings.
     */
    drv_lcd_write_command(0xb2);
    drv_lcd_write_data_byte(0x0c);
    drv_lcd_write_data_byte(0x0c);
    drv_lcd_write_data_byte(0x00);
    drv_lcd_write_data_byte(0x33);
    drv_lcd_write_data_byte(0x33);

    /*
     * 模组门极/VCOM/供电控制参数沿用已验证值；修改需结合实装面板资料，不按颜色需求调整。
     * EN: Retain working gate/VCOM/power parameters; tuning requires the actual panel
     *     documentation, not UI color preferences.
     */
    drv_lcd_write_command(0xb7);
    drv_lcd_write_data_byte(0x35);

    drv_lcd_write_command(0xbb);
    drv_lcd_write_data_byte(0x20);

    drv_lcd_write_command(0xc0);
    drv_lcd_write_data_byte(0x2c);

    drv_lcd_write_command(0xc2);
    drv_lcd_write_data_byte(0x01);
    drv_lcd_write_data_byte(0xFF);

    drv_lcd_write_command(0xc3);
    drv_lcd_write_data_byte(0x0b);

    drv_lcd_write_command(0xc4);
    drv_lcd_write_data_byte(0x20);

    drv_lcd_write_command(0xc6);
    drv_lcd_write_data_byte(0x0f);

    drv_lcd_write_command(0xca);
    drv_lcd_write_data_byte(0x0f);

    drv_lcd_write_command(0xc8);
    drv_lcd_write_data_byte(0x08);

    drv_lcd_write_command(0x55);
    drv_lcd_write_data_byte(0x90);

    drv_lcd_write_command(0xd0);
    drv_lcd_write_data_byte(0xa4);
    drv_lcd_write_data_byte(0xa1);

    /*
     * 正向Gamma曲线的14字节模组参数；不是像素颜色表，不在本轮更改。
     * EN: Retain the module fourteen-byte positive Gamma parameters; this is not a pixel color
     *     table.
     */
    drv_lcd_write_command(0xe0);
    drv_lcd_write_data_byte(0xd0);
    drv_lcd_write_data_byte(0x00);
    drv_lcd_write_data_byte(0x03);
    drv_lcd_write_data_byte(0x08);
    drv_lcd_write_data_byte(0x0a);
    drv_lcd_write_data_byte(0x17);
    drv_lcd_write_data_byte(0x2e);
    drv_lcd_write_data_byte(0x44);
    drv_lcd_write_data_byte(0x3f);
    drv_lcd_write_data_byte(0x29);
    drv_lcd_write_data_byte(0x10);
    drv_lcd_write_data_byte(0x0e);
    drv_lcd_write_data_byte(0x14);
    drv_lcd_write_data_byte(0x18);

    /*
     * 负向Gamma曲线同样按模组原参数；两组需结合面板一并验证。
     * EN: Retain negative Gamma module parameters; validate both Gamma groups against the actual
     *     panel.
     */
    drv_lcd_write_command(0xe1);
    drv_lcd_write_data_byte(0xd0);
    drv_lcd_write_data_byte(0x00);
    drv_lcd_write_data_byte(0x03);
    drv_lcd_write_data_byte(0x08);
    drv_lcd_write_data_byte(0x07);
    drv_lcd_write_data_byte(0x27);
    drv_lcd_write_data_byte(0x2b);
    drv_lcd_write_data_byte(0x44);
    drv_lcd_write_data_byte(0x41);
    drv_lcd_write_data_byte(0x3c);
    drv_lcd_write_data_byte(0x1b);
    drv_lcd_write_data_byte(0x1d);
    drv_lcd_write_data_byte(0x14);
    drv_lcd_write_data_byte(0x18);

    /*
     * MADCTL=0x48：保留当前扫描方向/色序配置；改变后须联动屏幕布局及触摸坐标验证。
     * EN: Retain MADCTL=0x48 orientation/color-order settings; changes require display-layout
     *     and touch-coordinate verification.
     */
    drv_lcd_write_command(0x36);
    drv_lcd_write_data_byte(0x48);

    /*
     * COLMOD=0x55选择16位RGB565；须与2字节像素、字体展开及DMA长度一致。
     * EN: COLMOD=0x55 selects 16-bit RGB565, matching two-byte pixels, font expansion and DMA
     *     lengths.
     */
    drv_lcd_write_command(0x3a);
    drv_lcd_write_data_byte(0x55);

    /*
     * 保持显示输出关闭，供启动流程准备首帧。
     * EN: Keep display output disabled so startup can prepare the first image.
     */
    s_lcd_panel_state = LCD_PANEL_DISPLAY_OFF;

    s_lcd_tx_result = STATUS_NO_DATA;
    s_lcd_tx_state = LCD_TX_IDLE;

    s_lcd_panel_result = STATUS_NO_DATA;
    s_lcd_panel_op = LCD_PANEL_OP_IDLE;
    DEBUG_LOG_I(DRV_LCD,
        "init configured panel=DISPLAY_OFF size=%ux%u",
        (unsigned int)DRV_LCD_WIDTH,
        (unsigned int)DRV_LCD_HEIGHT);
}

/**
 * @brief 同步写 2A/2B 闭区间；参数需有序且全屏内，异步占用期间返回 BUSY，RAMWR由上层另发。
 * EN: Synchronously write inclusive 2A/2B bounds, requiring ordered on-screen geometry and no
 *     asynchronous ownership; the caller issues RAMWR separately.
 */
status_t drv_lcd_set_address_window(uint16_t x_start,
    uint16_t x_end,
    uint16_t y_start,
    uint16_t y_end)
{
    if ((x_start > x_end) || (y_start > y_end) || (x_end >= DRV_LCD_WIDTH) ||
        (y_end >= DRV_LCD_HEIGHT))
    {
        return STATUS_INVALID_PARAM;
    }
    if (drv_lcd_tx_is_busy() != RESET)
    {
        return STATUS_BUSY;
    }

    drv_lcd_write_command(0x2a); /* CASET: column range. / 列地址范围。 */
    drv_lcd_write_data_byte(x_start >> 8);
    drv_lcd_write_data_byte(x_start & 0xff);
    drv_lcd_write_data_byte(x_end >> 8);
    drv_lcd_write_data_byte(x_end & 0xff);

    drv_lcd_write_command(0x2b); /* RASET: row range. / 行地址范围。 */
    drv_lcd_write_data_byte(y_start >> 8);
    drv_lcd_write_data_byte(y_start & 0xff);
    drv_lcd_write_data_byte(y_end >> 8);
    drv_lcd_write_data_byte(y_end & 0xff);

    return STATUS_OK;
}

/**
 * @brief 同步裁剪并填充 RGB565 矩形，无整屏缓冲；运行 UI 使用画布/刷新器异步路径。
 * EN: Synchronously clip/fill an RGB565 rectangle without a framebuffer; runtime UI uses the
 *     canvas/renderer asynchronous path.
 */
status_t drv_lcd_fill_rect(uint16_t x_start,
    uint16_t y_start,
    uint16_t width,
    uint16_t height,
    uint16_t color)
{
    uint32_t pixel_count;
    status_t status;

    status = drv_lcd_clip_rect(x_start, y_start, &width, &height);
    if (status != STATUS_OK)
    {
        return status;
    }

    status = drv_lcd_begin_pixel_write(x_start, y_start, width, height);
    if (status != STATUS_OK)
    {
        return status;
    }

    pixel_count = (uint32_t)width * (uint32_t)height;
    /* Keep D/C high for the complete pixel stream. / 整段像素流保持D/C为高。 */
    bsp_spi_write_repeated_u16(color, pixel_count);

    return STATUS_OK;
}

/**
 * @brief 同步填充全屏的兼容接口；不是运行期整屏 DMA，禁止在中断调用。
 * EN: Compatibility synchronous full-screen fill, not runtime full-screen DMA; do not call from
 *     ISR.
 */
status_t drv_lcd_clear(uint16_t color)
{
    return drv_lcd_fill_rect(0U, 0U, DRV_LCD_WIDTH, DRV_LCD_HEIGHT, color);
}

/**
 * @brief 同步绘制一像素，复用矩形参数校验与占用规则。
 * EN: Synchronously draw one pixel through the common rectangle validation and ownership rules.
 */
status_t drv_lcd_draw_pixel(uint16_t x, uint16_t y, uint16_t color)
{
    return drv_lcd_fill_rect(x, y, 1U, 1U, color);
}

/**
 * @brief 同步绘制一像素高横线，length 单位为像素，右侧越界由矩形路径裁剪。
 * EN: Synchronously draw a one-pixel-high horizontal line, clipping its pixel length at the
 *     right edge.
 */
status_t drv_lcd_draw_hline(uint16_t x, uint16_t y, uint16_t length, uint16_t color)
{
    return drv_lcd_fill_rect(x, y, length, 1U, color);
}

/**
 * @brief 同步绘制一像素宽竖线，length 单位为像素，下方越界由矩形路径裁剪。
 * EN: Synchronously draw a one-pixel-wide vertical line, clipping its pixel length at the bottom
 *     edge.
 */
status_t drv_lcd_draw_vline(uint16_t x, uint16_t y, uint16_t length, uint16_t color)
{
    return drv_lcd_fill_rect(x, y, 1U, length, color);
}

/**
 * @brief 同步绘制一像素边框，窄/矮矩形避免重复边；先裁剪再组合边线。
 * EN: Synchronously draw a one-pixel outline after clipping, avoiding duplicate edges for
 *     narrow/short rectangles.
 */
status_t drv_lcd_draw_rect(uint16_t x, uint16_t y, uint16_t width, uint16_t height, uint16_t color)
{
    status_t status;

    status = drv_lcd_clip_rect(x, y, &width, &height);
    if (status != STATUS_OK)
    {
        return status;
    }

    /* A one-dimensional rectangle is identical to a filled line. / 单行或单列矩形直接作为实线绘制。 */
    if ((width == 1U) || (height == 1U))
    {
        return drv_lcd_fill_rect(x, y, width, height, color);
    }

    status = drv_lcd_draw_hline(x, y, width, color);
    if (status != STATUS_OK)
    {
        return status;
    }
    status = drv_lcd_draw_hline(x, y + height - 1U, width, color);
    if (status != STATUS_OK)
    {
        return status;
    }

    if (height > 2U)
    {
        status = drv_lcd_draw_vline(x, y + 1U, height - 2U, color);
        if (status != STATUS_OK)
        {
            return status;
        }
        status = drv_lcd_draw_vline(x + width - 1U, y + 1U, height - 2U, color);
        if (status != STATUS_OK)
        {
            return status;
        }
    }

    return STATUS_OK;
}

/**
 * @brief 同步画行优先 uint16_t RGB565 图；裁剪后按原图步长跳行，输入至少容纳原 width×height 像素。
 * EN: Synchronously draw row-major uint16_t RGB565, retaining original row stride after
 *     clipping; input holds the original width*height pixels.
 */
status_t drv_lcd_draw_bitmap(uint16_t x,
    uint16_t y,
    uint16_t width,
    uint16_t height,
    const uint16_t *pixels)
{
    uint16_t source_width = width;
    uint16_t row;
    status_t status;

    if (pixels == 0)
    {
        return STATUS_INVALID_PARAM;
    }

    status = drv_lcd_clip_rect(x, y, &width, &height);
    if (status != STATUS_OK)
    {
        return status;
    }

    status = drv_lcd_begin_pixel_write(x, y, width, height);
    if (status != STATUS_OK)
    {
        return status;
    }

    if (width == source_width)
    {
        bsp_spi_write_u16_buffer(pixels, (uint32_t)width * (uint32_t)height);
    }
    else
    {
        /*
         * Preserve the source-row stride when the right side is clipped.
         * 右侧被裁剪时仍按原图宽度跨到下一行。
         */
        for (row = 0U; row < height; row++)
        {
            bsp_spi_write_u16_buffer(&pixels[(uint32_t)row * source_width], width);
        }
    }

    return STATUS_OK;
}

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
    uint16_t background)
{
    /*
     * 32 RGB565 pixels consume only 64 bytes of stack memory.
     * 32个RGB565像素只占用64字节栈空间。
     */
    uint16_t pixel_buffer[DRV_LCD_MONO_CHUNK_PIXELS];
    /*
     * Keep the original width because clipping may reduce the displayed width,
     * while the source bitmap row stride must remain unchanged.
     * 保存原始宽度：裁剪可能缩小显示宽度，但源字模每行跨度不能随之改变。
     */
    uint16_t source_width = width;
    uint16_t row;
    uint16_t column;
    uint16_t source_column;
    uint16_t chunk_size;
    uint16_t i;
    uint32_t source_row_stride;
    uint32_t source_index;
    uint8_t bit_mask;
    status_t status;

    /* The function cannot decode a missing bitmap table. / 字模地址为空时无法解析像素。 */
    if (bitmap == 0)
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * Reject an empty/out-of-screen area and clip only the right or bottom edge.
     * 检查空区域和越界起点，并对超出屏幕的右侧、底部进行裁剪。
     */
    status = drv_lcd_clip_rect(x, y, &width, &height);
    if (status != STATUS_OK)
    {
        return status;
    }

    /*
     * When both colors are identical, bit decoding has no visual effect;
     * use the faster solid-color filling path instead.
     * 前景色与背景色相同时无需解析每一位，直接使用纯色填充以提高效率。
     */
    if (foreground == background)
    {
        return drv_lcd_fill_rect(x, y, width, height, foreground);
    }

    /*
     * Set one address window and issue RAMWR once. Subsequent SPI blocks continue
     * from ST7789's automatically incremented GRAM address.
     * 地址窗口和RAMWR命令只设置一次；后续数据块依靠ST7789显存地址自动递增连续写入。
     */
    status = drv_lcd_begin_pixel_write(x, y, width, height);
    if (status != STATUS_OK)
    {
        return status;
    }

    /*
     * Rows are padded to whole bytes: 8 pixels use 1 byte, 12 pixels use 2 bytes.
     * 每行按完整字节对齐，例如8像素占1字节，12像素占2字节。
     */
    source_row_stride = ((uint32_t)source_width + 7U) / 8U;

    /*
     * Decode the bitmap row by row so its memory layout matches ST7789's
     * left-to-right, top-to-bottom pixel write order.
     * 按行解析字模，对应ST7789从左到右、从上到下的像素写入顺序。
     */
    for (row = 0U; row < height; row++)
    {
        column = 0U;
        while (column < width)
        {
            /*
             * Limit each conversion to the temporary buffer capacity; the last
             * block of a row may contain fewer than 32 pixels.
             * 每次最多转换32个像素，每行最后一块可以不足32个像素。
             */
            chunk_size = width - column;
            if (chunk_size > DRV_LCD_MONO_CHUNK_PIXELS)
            {
                chunk_size = DRV_LCD_MONO_CHUNK_PIXELS;
            }

            for (i = 0U; i < chunk_size; i++)
            {
                source_column = column + i;
                /*
                 * Locate the source byte: row offset + byte number within row.
                 * 定位源字节：所在行的起始偏移量加上该像素在行内的字节序号。
                 */
                source_index = ((uint32_t)row * source_row_stride) + (source_column >> 3);
                /*
                 * Read bits MSB first: column 0 uses 0x80, column 7 uses 0x01.
                 * 按最高位优先读取：第0列掩码为0x80，第7列掩码为0x01。
                 */
                bit_mask = (uint8_t)(0x80U >> (source_column & 0x07U));
                /*
                 * Expand one 1-bit pixel into the selected RGB565 color.
                 * 将一个1位像素展开为对应的RGB565前景色或背景色。
                 */
                pixel_buffer[i] =
                    ((bitmap[source_index] & bit_mask) != 0U) ? foreground : background;
            }

            /*
             * Send the decoded RGB565 block high byte first. The ST7789 write
             * position continues automatically across blocks and rows.
             * 将解码后的RGB565数据按高字节在前发送，块间及行间写入位置自动衔接。
             */
            bsp_spi_write_u16_buffer(pixel_buffer, chunk_size);
            column += chunk_size;
        }
    }

    return STATUS_OK;
}

/**
 * @brief 受理完整屏内矩形及高字节先发的像素缓冲；11 字节窗口头短同步，像素 DMA 借用至最终结果消费。
 * EN: Accept an on-screen rectangle and high-byte-first buffer; send the 11-byte window header
 *     synchronously, then borrow pixels for DMA until result consumption.
 */
status_t drv_lcd_tx_start(uint16_t x,
    uint16_t y,
    uint16_t width,
    uint16_t height,
    const uint8_t *pixels,
    uint32_t length)
{
    /*
     * 窗口头在本函数内同步发完，局部栈数组可安全离开作用域；
     * pixels由调用方持有，DMA最终结果消费前必须保持地址有效且内容不变。
     * EN: The local window header is fully sent synchronously before returning; caller-owned
     *     pixels must remain valid and immutable until the final DMA result is consumed.
     */
    uint8_t header[11];
    uint32_t i;
    uint32_t expected_length;
    uint16_t x_end;
    uint16_t y_end;
    status_t status = STATUS_OK;

    /*
     * 合并核对指针、完整屏内几何、RGB565字节数及事务占用；不裁剪异步源图，避免改变行步长。
     * EN: Validate pointer, fully on-screen geometry, RGB565 byte count and ownership together;
     *     do not clip asynchronous source rows.
     */
    if ((pixels == 0) || (width == 0U) || (height == 0U) || (x >= DRV_LCD_WIDTH) ||
        (y >= DRV_LCD_HEIGHT))
    {
        return STATUS_INVALID_PARAM;
    }

    if ((width > (DRV_LCD_WIDTH - x)) || (height > (DRV_LCD_HEIGHT - y)))
    {
        return STATUS_INVALID_PARAM;
    }

    expected_length = (uint32_t)width * (uint32_t)height * 2U;

    if ((length != expected_length) || (length > 65535U))
    {
        return STATUS_INVALID_PARAM;
    }

    if (s_lcd_tx_state == LCD_TX_UNINITIALIZED)
    {
        return STATUS_NO_DATA;
    }

    if ((drv_lcd_tx_is_busy() != RESET) || (s_lcd_panel_state == LCD_PANEL_SLEEP))
    {
        return STATUS_BUSY;
    }

    x_end = x + width - 1U;
    y_end = y + height - 1U;

    header[0] = 0x2AU;
    header[1] = (uint8_t)(x >> 8);
    header[2] = (uint8_t)x;
    header[3] = (uint8_t)(x_end >> 8);
    header[4] = (uint8_t)x_end;

    header[5] = 0x2BU;
    header[6] = (uint8_t)(y >> 8);
    header[7] = (uint8_t)y;
    header[8] = (uint8_t)(y_end >> 8);
    header[9] = (uint8_t)y_end;

    header[10] = 0x2CU;

    s_lcd_tx_result = STATUS_NO_DATA;
    s_lcd_tx_state = LCD_TX_SENDING;

    /*
     * 正常情况下原本就是低电平，这里不会产生片选翻转。
     * EN: CS is normally already low, so this assertion does not add an edge.
     */
    LCD_CS_LOW();

    for (i = 0U; i < sizeof(header); ++i)
    {
        if ((i == 0U) || (i == 5U) || (i == 10U))
        {
            LDC_DC_LOW();
        }
        else
        {
            LDC_DC_HIGH();
        }

        status = bsp_spi_write_byte_checked(header[i]);

        if (status != STATUS_OK)
        {
            break;
        }
    }

    if (status == STATUS_OK)
    {
        LDC_DC_HIGH();
        status = bsp_spi_dma_start(pixels, length);
    }

    if (status != STATUS_OK)
    {
        /*
         * 未成功启动，不借用像素缓冲，也不生成待取结果。
         * 释放片选，下一笔重新建立完整窗口。
         * EN: An unaccepted transfer borrows no pixel buffer and creates no pending result.
         *     Release CS and rebuild a complete window for the next attempt.
         */
        LCD_CS_HIGH();
        s_lcd_tx_state = LCD_TX_IDLE;
    }

    return status;
}

/**
 * @brief 推进并收取本层拥有的 BSP DMA 结果；异常释放片选，成功保持低并等待上层消费。
 * EN: Advance and collect the owned BSP DMA result; release CS on error, retain low on success
 *     and wait for upper-layer consumption.
 */
void drv_lcd_tx_step(void)
{
    status_t status;

    if (s_lcd_tx_state != LCD_TX_SENDING)
    {
        return;
    }

    bsp_spi_dma_step();
    status = bsp_spi_dma_get_result();

    if (status == STATUS_BUSY)
    {
        return;
    }

    /*
     * 正在等待的一笔不应无故消失，不能将其当作成功。
     * EN: An accepted pending transfer must not disappear without a result; NO_DATA is not
     *     success here.
     */
    if (status == STATUS_NO_DATA)
    {
        status = STATUS_ERROR;
    }

    if (status != STATUS_OK)
    {
        LCD_CS_HIGH();
    }

    /*
     * 正常结束保持 CS 低；缓冲仍保留到上层取走结果。
     * EN: Keep CS low on successful completion; retain the buffer loan until the upper layer
     *     consumes its result.
     */
    s_lcd_tx_result = status;
    s_lcd_tx_state = LCD_TX_READY;
}

/**
 * @brief 消费一次像素事务终态，释放调用方缓冲借用；BUSY/NO_DATA 不是新一笔成功。
 * EN: Consume one terminal pixel result and release the borrowed caller buffer; BUSY/NO_DATA is
 *     not a new successful transfer.
 */
status_t drv_lcd_tx_get_result(void)
{
    status_t result;

    if ((s_lcd_tx_state == LCD_TX_UNINITIALIZED) || (s_lcd_tx_state == LCD_TX_IDLE))
    {
        return STATUS_NO_DATA;
    }

    if (s_lcd_tx_state != LCD_TX_READY)
    {
        return STATUS_BUSY;
    }

    result = s_lcd_tx_result;

    s_lcd_tx_result = STATUS_NO_DATA;
    s_lcd_tx_state = LCD_TX_IDLE;

    return result;
}

/**
 * @brief 统一查询像素、面板、协议守卫及 UNKNOWN 状态；不消费结果，面板私有命令不得反用它。
 * EN: Query aggregate pixel/panel/guard/UNKNOWN ownership without consuming results;
 *     panel-internal commands must not use this self-inclusive check.
 */
uint8_t drv_lcd_tx_is_busy(void)
{
    /*
     * 再入睡守卫不阻止普通绘图，只在这里清理过期记录。
     * EN: The reentry-to-sleep guard does not block normal drawing; expire stale records here
     *     only.
     */
    (void)drv_lcd_guard_active(&s_lcd_sleep_guard);

    return (drv_lcd_pixel_is_busy() != RESET) ||
           ((s_lcd_panel_op != LCD_PANEL_OP_UNINITIALIZED) &&
               (s_lcd_panel_op != LCD_PANEL_OP_IDLE)) ||
           (drv_lcd_guard_active(&s_lcd_command_guard) != RESET) ||
           (s_lcd_panel_state == LCD_PANEL_UNKNOWN);
}

/**
 * @brief 从 0x01 连读 6 字节，先解 12 位 XY，再检查是否可存入 uint8_t；完整成功后才提交输出。
 * EN: Burst-read six bytes from 0x01, decode 12-bit XY and verify uint8_t capacity, committing
 *     output only after complete success.
 */
status_t drv_cst816_get_touch_data(drv_cst816_touch_data_t *sample)
{
    uint8_t raw[DRV_CST816_TOUCH_DATA_BYTES];
    uint16_t x;
    uint16_t y;
    drv_cst816_touch_data_t next_sample;
    status_t status;

    if (sample == 0)
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 依次读取手势、手指数、X高/低字节、Y高/低字节。
     * EN: Burst-read gesture, finger count, X high/low and Y high/low in that order.
     */
    status = HARD_I2C_ReadBytes(CST_ADDR, CST_REG_GESTURE_ID, raw, DRV_CST816_TOUCH_DATA_BYTES);
    if (status != STATUS_OK)
    {
        DEBUG_LOG_D(DRV_LCD,
            "touch read addr8=0x%02X status=%s",
            (unsigned int)CST_ADDR,
            status_to_string(status));
        return status;
    }

    /*
     * 坐标高字节只有低4位有效，先完整解析12位坐标。
     * EN: Only the low nibble of each coordinate high byte is valid; decode the full 12-bit
     *     value first.
     */
    x = (uint16_t)(((uint16_t)(raw[2] & 0x0FU) << 8) | raw[3]);
    y = (uint16_t)(((uint16_t)(raw[4] & 0x0FU) << 8) | raw[5]);

    /*
     * 当前结构体为uint8_t，不能静默截断超出范围的坐标。
     * EN: The current public sample uses uint8_t, so reject values above 255 instead of silently
     *     truncating.
     */
    if ((x > 255U) || (y > 255U))
    {
        DEBUG_LOG_D(DRV_LCD, "touch invalid x=%u y=%u", (unsigned int)x, (unsigned int)y);
        return STATUS_ERROR;
    }

    /*
     * 保留芯片手势结果与XY，不重新推断方向；手指数归零时坐标可能是最后触点。
     * 该函数只取一次快照，30ms跟踪/1秒上限/新中断归属由APP input管理，不在I2C中循环跟踪。
     * EN: Keep chip gesture and XY without re-inferring direction; zero fingers may retain the
     *     last point. This function reads one snapshot; APP input owns 30-ms tracking,
     *     one-second limit and new-interrupt ownership.
     */
    next_sample.x = (uint8_t)x;
    next_sample.y = (uint8_t)y;
    next_sample.finger_count = raw[1];
    next_sample.gesture = raw[0];

    /*
     * 全部成功后才更新调用者的数据。
     * EN: Commit caller output only after complete validation succeeds.
     */
    *sample = next_sample;

#if DEBUG_LOG_IO_TRACE_ENABLE
    DEBUG_LOG_D(DRV_LCD,
        "touch raw gesture=%u fingers=%u x=%u y=%u",
        (unsigned int)sample->gesture,
        (unsigned int)sample->finger_count,
        (unsigned int)sample->x,
        (unsigned int)sample->y);
#endif

    return STATUS_OK;
}

/**
 * @brief 同步写一个 CST816 寄存器并传播状态；调用方保证寄存器和值适用于实装 D 型号。
 * EN: Synchronously write one CST816 register and propagate status; caller verifies
 *     register/value suitability for the installed D variant.
 */
status_t drv_cst816_write_reg(uint8_t reg, uint8_t value)
{
    return HARD_I2C_WriteBytes(CST_ADDR, reg, &value, 1U);
}

/**
 * @brief 同步读单寄存器；输出指针非空，通信失败保持调用者值。
 * EN: Synchronously read one register into a non-NULL output, preserving it on communication
 *     failure.
 */
status_t drv_cst816_read_reg(uint8_t reg, uint8_t *value)
{
    uint8_t data;
    status_t status;

    if (value == 0)
    {
        return STATUS_INVALID_PARAM;
    }

    status = HARD_I2C_ReadBytes(CST_ADDR, reg, &data, 1U);
    if (status != STATUS_OK)
    {
        return status;
    }

    /*
     * 通讯成功后才更新调用者的数据。
     * EN: Update caller output only after communication succeeds.
     */
    *value = data;

    return STATUS_OK;
}

/**
 * @brief 当前仅返回 OK 的预留入口；不改触摸寄存器，也不代表已探测器件健康。
 * EN: Reserved entry currently returning OK only; it neither configures touch registers nor
 *     proves device health.
 */
status_t drv_cst816_init(void)
{
    return STATUS_OK;
}