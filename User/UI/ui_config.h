#ifndef UI_CONFIG_H
#define UI_CONFIG_H

#include "drv_lcd.h"
#include "ui_font.h"

/*
 * UI配置：刷新/导航 → 主题 → 字体/图标 → 公共尺寸 → 页面 → 高级缓冲 → 校验。
 * 尺寸/坐标单位为px，时间单位为ms，颜色使用RGB565。
 * ui_font.h仅提供资源格式/声明；更换用途字体和图标在本文件进行。
 * 页面具体槽位留在各ui_page_*.c顶部，使用同一布局生成绘制/命中/脏区。
 * 注释中的数值说明保留的默认值；修改后以实际宏值为准。
 * EN: Configuration order: refresh/navigation, theme, font/icon mappings, common dimensions,
 *     pages, advanced buffer and validation. Pixels use px, time ms and colors RGB565. ui_font.h
 *     declares resources; select their uses here. Detailed slot geometry stays at the top of
 *     each page and is shared by drawing/hit testing/dirty regions. Commented numbers describe
 *     defaults; the active macro values are authoritative.
 */

/*
 * ==================== 1. 刷新与导航（常用） ====================
 * EN: 1. Refresh and navigation, common settings.
 */

/*
 * 1=区域刷新，0=整屏对照；首帧/切页/唤醒/错误恢复始终全刷。
 * EN: One enables region updates and zero enables full-frame comparison. First frames, page
 *     changes, waking and error recovery always refresh fully.
 */
#define UI_PARTIAL_REFRESH_ENABLE                     1U

/*
 * 普通刷新检查/受理最小间隔80ms；内容不变时不强制发送。
 * EN: Minimum ordinary refresh check/accept interval: 80 ms. Unchanged content is not sent
 *     periodically.
 */
#define UI_REFRESH_MIN_INTERVAL_MS                    80U

/*
 * 绘图/发送错误后的重试间隔1000ms。
 * EN: Retry drawing/transmission failures after 1000 ms.
 */
#define UI_RENDER_RETRY_INTERVAL_MS                   1000U

/*
 * 接收BEGIN/ONCE时允许的最大样本年龄1000ms，不是跟踪时长。
 * EN: Maximum accepted BEGIN/ONCE sample age: 1000 ms; this is not the touch tracking duration.
 */
#define UI_TOUCH_EVENT_MAX_AGE_MS                     1000U

/*
 * 左右切页最小净位移15px；方向沿用芯片手势，不比较主次轴比例。
 * EN: Horizontal navigation requires 15 px net displacement. Keep the controller direction
 *     without comparing primary/secondary axes.
 */
#define UI_NAV_MIN_DISTANCE_PX                        15U

/*
 * 0=到首尾停止，1=业务页循环；下拉控制中心不进入左右导航序列。
 * EN: Zero stops at navigation ends; one loops business pages. The control center is outside the
 *     horizontal sequence.
 */
#define UI_NAV_LOOP_ENABLE                            0U

/*
 * ==================== 2. 主题颜色（常用） ====================
 * EN: 2. Theme colors, common settings.
 */

/*
 * 页面背景，#101820。
 * EN: Page background, #101820.
 */
#define UI_COLOR_PAGE_BACKGROUND                      DRV_LCD_RGB565(0x10U, 0x18U, 0x20U)

/*
 * 控制中心背景随页面背景。
 * EN: Control-center background follows the page background.
 */
#define UI_COLOR_CONTROL_BACKGROUND                   UI_COLOR_PAGE_BACKGROUND

/*
 * 常驻状态栏背景，#243443。
 * EN: Common status-bar background, #243443.
 */
#define UI_COLOR_STATUSBAR_BACKGROUND                 DRV_LCD_RGB565(0x24U, 0x34U, 0x43U)

/*
 * 卡片背景，#1A2430。
 * EN: Card background, #1A2430.
 */
#define UI_COLOR_CARD_BACKGROUND                      DRV_LCD_RGB565(0x1AU, 0x24U, 0x30U)

/*
 * 默认/空闲边框，#5A6D80。
 * EN: Default/idle border, #5A6D80.
 */
#define UI_COLOR_CARD_BORDER_IDLE                     DRV_LCD_RGB565(0x5AU, 0x6DU, 0x80U)

/*
 * 活跃边框，#6E8FA8。
 * EN: Active border, #6E8FA8.
 */
#define UI_COLOR_CARD_BORDER_ACTIVE                   DRV_LCD_RGB565(0x6EU, 0x8FU, 0xA8U)

/*
 * 活跃端口图标，保持原CYAN。
 * EN: Active port icons retain the original CYAN color.
 */
#define UI_COLOR_PORT_ICON_ACTIVE                     CYAN

/*
 * 状态栏启用图标，独立于在线圆点，#75D6B5。
 * EN: Enabled common-bar icons use #75D6B5, independently of online dots.
 */
#define UI_COLOR_STATUSBAR_ICON_ON                    DRV_LCD_RGB565(0x75U, 0xD6U, 0xB5U)

/*
 * 主要文字。
 * EN: Primary text color.
 */
#define UI_COLOR_TEXT_PRIMARY                         WHITE

/*
 * 次要文字，#96A7B7。
 * EN: Secondary text, #96A7B7.
 */
#define UI_COLOR_TEXT_SECONDARY                       DRV_LCD_RGB565(0x96U, 0xA7U, 0xB7U)

/*
 * 空闲文字，#707880。
 * EN: Idle text, #707880.
 */
#define UI_COLOR_TEXT_IDLE                            DRV_LCD_RGB565(0x70U, 0x78U, 0x80U)

/*
 * 主页功率文字，默认跟随主要文字。
 * EN: HOME power text defaults to primary text.
 */
#define UI_COLOR_POWER_TEXT                           UI_COLOR_TEXT_PRIMARY

/*
 * 主页V/I文字，默认跟随主要文字。
 * EN: HOME voltage/current text defaults to primary text.
 */
#define UI_COLOR_DETAIL_TEXT                          UI_COLOR_TEXT_PRIMARY

/*
 * 常驻栏文字，默认跟随主要文字。
 * EN: Common-bar text defaults to primary text.
 */
#define UI_COLOR_STATUSBAR_TEXT                       UI_COLOR_TEXT_PRIMARY

/*
 * 在线圆点与正常总灯，不用于端口图标，#46D96E。
 * EN: Online dots and normal health indicators use #46D96E; port icons use their own color.
 */
#define UI_COLOR_ONLINE                               DRV_LCD_RGB565(0x46U, 0xD9U, 0x6EU)

/*
 * UFP非负电流圆点，含零电流。
 * EN: UFP dot for nonnegative current, including zero.
 */
#define UI_COLOR_POWER_CURRENT_NONNEGATIVE            UI_COLOR_ONLINE

/*
 * UFP负电流圆点，#64B5F6。
 * EN: UFP negative-current dot, #64B5F6.
 */
#define UI_COLOR_POWER_CURRENT_NEGATIVE               DRV_LCD_RGB565(0x64U, 0xB5U, 0xF6U)

/*
 * 开关关闭状态，#50606D。
 * EN: Switch-OFF appearance, #50606D.
 */
#define UI_COLOR_SWITCH_OFF                           DRV_LCD_RGB565(0x50U, 0x60U, 0x6DU)

/*
 * 未知状态，#808080。
 * EN: Unknown appearance, #808080.
 */
#define UI_COLOR_UNKNOWN                              DRV_LCD_RGB565(0x80U, 0x80U, 0x80U)

/*
 * 温度计及普通图标，#A8BAC7。
 * EN: Thermometer and ordinary icon color, #A8BAC7.
 */
#define UI_COLOR_TEMPERATURE_ICON                     DRV_LCD_RGB565(0xA8U, 0xBAU, 0xC7U)

/*
 * 等待/暂时无效，#F6C453。
 * EN: Waiting or temporarily invalid data, #F6C453.
 */
#define UI_COLOR_WARNING                              DRV_LCD_RGB565(0xF6U, 0xC4U, 0x53U)

/*
 * 设备报警，#EF5D5D。
 * EN: Device alarm, #EF5D5D.
 */
#define UI_COLOR_ERROR                                DRV_LCD_RGB565(0xEFU, 0x5DU, 0x5DU)

/*
 * 屏幕自动模式边框基色，#64B5F6。
 * EN: Screen-AUTO border accent, #64B5F6.
 */
#define UI_COLOR_CONTROL_MODE_ACCENT                  DRV_LCD_RGB565(0x64U, 0xB5U, 0xF6U)

/*
 * 屏幕自动模式图标，#74C7D4。
 * EN: Screen-AUTO icon, #74C7D4.
 */
#define UI_COLOR_CONTROL_SCREEN_AUTO_ICON             DRV_LCD_RGB565(0x74U, 0xC7U, 0xD4U)

/*
 * 屏幕自动模式圆点。
 * EN: Screen-AUTO indicator dot.
 */
#define UI_COLOR_CONTROL_SCREEN_AUTO_INDICATOR        UI_COLOR_SWITCH_OFF

/*
 * 屏幕自动模式边框。
 * EN: Screen-AUTO border.
 */
#define UI_COLOR_CONTROL_SCREEN_AUTO_BORDER           UI_COLOR_CONTROL_MODE_ACCENT

/*
 * 常亮图标为在线绿色。
 * EN: Always-on screen icon uses online green.
 */
#define UI_COLOR_CONTROL_SCREEN_ALWAYS_ON_ICON        UI_COLOR_ONLINE

/*
 * 常亮圆点为在线绿色。
 * EN: Always-on screen indicator uses online green.
 */
#define UI_COLOR_CONTROL_SCREEN_ALWAYS_ON_INDICATOR   UI_COLOR_ONLINE

/*
 * 常亮边框为在线绿色。
 * EN: Always-on screen border uses online green.
 */
#define UI_COLOR_CONTROL_SCREEN_ALWAYS_ON_BORDER      UI_COLOR_ONLINE

/*
 * 风扇选中边框及曲线，#69D3CB。
 * EN: Selected fan border and curve, #69D3CB.
 */
#define UI_COLOR_FAN_ACCENT                           DRV_LCD_RGB565(0x69U, 0xD3U, 0xCBU)

/*
 * 风扇选中按钮背景，#25443F。
 * EN: Selected fan-button background, #25443F.
 */
#define UI_COLOR_FAN_SELECTED_BACKGROUND              DRV_LCD_RGB565(0x25U, 0x44U, 0x3FU)

/*
 * 曲线网格，#344955。
 * EN: Graph grid, #344955.
 */
#define UI_COLOR_FAN_GRID                             DRV_LCD_RGB565(0x34U, 0x49U, 0x55U)

/*
 * 真实温度蓝色空心点，#64B5F6。
 * EN: Actual-temperature hollow blue marker, #64B5F6.
 */
#define UI_COLOR_FAN_ACTUAL_POINT                     DRV_LCD_RGB565(0x64U, 0xB5U, 0xF6U)

/*
 * 补偿温度橙色实心点，#FFB454。
 * EN: Compensated-temperature solid orange marker, #FFB454.
 */
#define UI_COLOR_FAN_EFFECTIVE_POINT                  DRV_LCD_RGB565(0xFFU, 0xB4U, 0x54U)

/*
 * ==================== 3. 字体与图标用途（常用） ====================
 * EN: 3. Font and icon use-site mappings, common settings.
 */

/*
 * 普通详情Inter12，实际字模高15px；缺字后查中文备用字库。
 * EN: Detail Inter12 glyphs are actually 15 px tall; missing glyphs use the Chinese fallback.
 */
#define UI_FONT_DETAIL                                (&Inter12)

/*
 * 中文备用SourceHan16，实际16×16；替换须检查槽位是否容纳。
 * EN: SourceHan16 fallback glyphs are 16x16; verify slot capacity when replacing this resource.
 */
#define UI_FONT_CHINESE                               (&SourceHan16)

/*
 * 下行功率Inter18，实际高21px。
 * EN: Downstream power uses Inter18, actual height 21 px.
 */
#define UI_FONT_POWER                                 (&Inter18)

/*
 * UFP功率Inter22，实际高26px。
 * EN: UFP power uses Inter22, actual height 26 px.
 */
#define UI_FONT_UPSTREAM_POWER                        (&Inter22)

/*
 * UFP电压/电流Inter15，实际高19px。
 * EN: UFP voltage/current uses Inter15, actual height 19 px.
 */
#define UI_FONT_UPSTREAM_DETAIL                       (&Inter15)

/*
 * UFP标题Inter18，实际高21px。
 * EN: UFP title uses Inter18, actual height 21 px.
 */
#define UI_FONT_UPSTREAM_TITLE                        (&Inter18)

/*
 * 当前9×18空管图；管内动态填充10格，不拉伸位图。
 * EN: The current native 9x18 empty thermometer supports a ten-pixel dynamic column without
 *     bitmap scaling.
 */
#define UI_ICON_TEMPERATURE                           (&tmp_9x18)

/*
 * 控制中心音频开启图，按原尺寸在28×28槽内居中。
 * EN: Control-center audio-ON image, centered at native size in a 28x28 slot.
 */
#define UI_ICON_CONTROL_AUDIO_ON                      (&sound_on_18x18)

/*
 * 控制中心音频关闭图。
 * EN: Control-center audio-OFF image.
 */
#define UI_ICON_CONTROL_AUDIO_OFF                     (&sound_off_18x18)

/*
 * 控制中心SD开启图。
 * EN: Control-center SD-ON image.
 */
#define UI_ICON_CONTROL_SD_ON                         (&SD_on_18x18)

/*
 * 控制中心SD关闭图。
 * EN: Control-center SD-OFF image.
 */
#define UI_ICON_CONTROL_SD_OFF                        (&SD_off_18x18)

/*
 * 亮度太阳图，原尺寸20×20。
 * EN: Native 20x20 brightness sun icon.
 */
#define UI_ICON_CONTROL_BRIGHTNESS                    (&brightness_sun_20x20)

/*
 * 屏幕自动模式图，原尺寸28×28。
 * EN: Native 28x28 screen-AUTO icon.
 */
#define UI_ICON_CONTROL_SCREEN_AUTO                   (&screen_auto_28x28)

/*
 * 屏幕常亮模式图，原尺寸28×28。
 * EN: Native 28x28 always-on screen icon.
 */
#define UI_ICON_CONTROL_SCREEN_ALWAYS_ON              (&screen_on_28x28)

/*
 * ==================== 4. 公共外观尺寸 ====================
 * EN: 4. Shared appearance dimensions.
 */

/*
 * 端口卡外圆角半径8px。
 * EN: Outer port-card corner radius: 8 px.
 */
#define UI_PORT_CARD_RADIUS_PX                        8U

/*
 * 端口卡向内边框宽1px。
 * EN: Inward port-card border thickness: 1 px.
 */
#define UI_PORT_CARD_BORDER_PX                        1U

/*
 * 常驻状态栏高度28px；改动后须核对槽位及页面顶部布局。
 * EN: Common bar height: 28 px. Changing it requires checking slots and page-top geometry.
 */
#define UI_STATUSBAR_HEIGHT_PX                        28U

/*
 * ==================== 5. HOME端口页 ====================
 * EN: 5. HOME port page.
 */

/*
 * 页面左右边距8px。
 * EN: Left/right page margin: 8 px.
 */
#define UI_HOME_SIDE_MARGIN_PX                        8U

/*
 * 状态栏底部到卡片的间隔2px。
 * EN: Gap below the common bar: 2 px.
 */
#define UI_HOME_TOP_GAP_PX                            2U

/*
 * 两列卡片间距8px。
 * EN: Gap between card columns: 8 px.
 */
#define UI_HOME_COLUMN_GAP_PX                         8U

/*
 * 相邻行间距6px。
 * EN: Gap between card rows: 6 px.
 */
#define UI_HOME_ROW_GAP_PX                            6U

/*
 * 当前卡高64px；最小尺寸及屏内约束在ui_page_home.c检查。
 * EN: Current card height: 64 px. Minimum size and screen-fit checks are in ui_page_home.c.
 */
#define UI_HOME_CARD_HEIGHT_PX                        64U

/*
 * 上行支路标题；五路物理映射不随页面布局修改。
 * EN: Upstream title text; changing layout does not change physical five-port mapping.
 */
#define UI_HOME_UPSTREAM_TITLE                        "UFP"

/*
 * ==================== 6. CONTROL控制中心 ====================
 * EN: 6. CONTROL center.
 */

/*
 * 下拉首样本识别区顶部Y=0。
 * EN: Top of the first-sample pull-down recognition zone: Y=0.
 */
#define UI_CONTROL_PULLDOWN_TOP_PX                    0U

/*
 * 下拉首样本区高80px；全屏宽度。
 * EN: Full-width pull-down start zone height: 80 px.
 */
#define UI_CONTROL_PULLDOWN_HEIGHT_PX                 80U

/*
 * 下拉打开最小向下净位移15px。
 * EN: Opening requires at least 15 px net downward movement.
 */
#define UI_CONTROL_PULLDOWN_MIN_DISTANCE_PX           15U

/*
 * 收起首样本区贴底，高80px。
 * EN: The closing start zone occupies the bottom 80 px.
 */
#define UI_CONTROL_PULLUP_HEIGHT_PX                   80U

/*
 * 由屏高和识别区高度推导，不单独填写。
 * EN: Derived from screen height and zone height; do not set separately.
 */
#define UI_CONTROL_PULLUP_TOP_PX                      (DRV_LCD_HEIGHT - UI_CONTROL_PULLUP_HEIGHT_PX)

/*
 * 上滑收起最小向上净位移15px。
 * EN: Closing requires at least 15 px net upward movement.
 */
#define UI_CONTROL_PULLUP_MIN_DISTANCE_PX             15U

/*
 * 界面可选亮度下限1%；Driver仍保持0～100契约。
 * EN: UI brightness minimum: 1 percent. The Driver contract remains 0..100.
 */
#define UI_CONTROL_BRIGHTNESS_MIN_PERCENT             1U

/*
 * 界面可选亮度上限100%。
 * EN: UI brightness maximum: 100 percent.
 */
#define UI_CONTROL_BRIGHTNESS_MAX_PERCENT             100U

/*
 * UPDATE最少变化2个百分点；点击/正常结束补值不受门限限制。
 * EN: UPDATE requires at least two percentage points of change. Clicks and normal END force the
 *     final value regardless of this threshold.
 */
#define UI_CONTROL_BRIGHTNESS_DRAG_MIN_CHANGE_PERCENT 2U

/*
 * 滑条左右各扩12px；轨道位置在页面布局表，0表示不扩展。
 * EN: Expand the track hit zone 12 px on each horizontal side; zero disables expansion. Track
 *     geometry remains in the page layout.
 */
#define UI_CONTROL_BRIGHTNESS_TOUCH_MARGIN_X_PX       12U

/*
 * 滑条上下各扩20px；当前布局超过23px会与按钮区重叠，需同步改布局。
 * EN: Expand the hit zone 20 px vertically. More than 23 px overlaps the current button area and
 *     requires a layout change.
 */
#define UI_CONTROL_BRIGHTNESS_TOUCH_MARGIN_Y_PX       20U

/*
 * ==================== 7. FAN风扇页 ====================
 * EN: 7. FAN page.
 */

/*
 * 模式/曲线按钮和手动状态条高34px；当前布局允许28～36。
 * EN: Mode/curve buttons and the manual strip are 34 px high; the current layout supports
 *     28..36.
 */
#define UI_FAN_BUTTON_HEIGHT_PX                       34U

/*
 * 图表温度轴下限30°C；这里只用整摄氏度，与APP的DECIC区分。
 * EN: Temperature-axis minimum: 30 whole Celsius degrees, unlike APP deci-degree units.
 */
#define UI_FAN_GRAPH_MIN_C                            30U

/*
 * 图表温度轴上限90°C；只改变显示范围，不改变风扇控制曲线。
 * EN: Temperature-axis maximum: 90 Celsius degrees. This changes display scale only, not fan
 *     control.
 */
#define UI_FAN_GRAPH_MAX_C                            90U

/*
 * 曲线画笔宽2px，范围1～3。
 * EN: Curve stroke width: 2 px, supported range 1..3.
 */
#define UI_FAN_CURVE_WIDTH_PX                         2U

/*
 * 温度轴分6段，当前30/40/50/60/70/80/90°C；范围2～6。
 * EN: Divide the temperature axis into six intervals, currently 30/40/50/60/70/80/90 Celsius.
 *     Supported interval count is 2..6.
 */
#define UI_FAN_GRAPH_X_DIVISIONS                      6U

/*
 * ==================== 8. 刷新缓冲（高级） ====================
 * EN: 8. Advanced refresh buffer.
 */

/*
 * 全宽缓冲4行，共240×4×2=1920B；窄矩形利用同一容量，不是整屏缓冲。
 * EN: Four full-width rows occupy 240x4x2=1920 bytes. Narrow rectangles reuse that capacity;
 *     this is not a full-screen buffer.
 */
#define UI_RENDER_SLICE_ROWS                          4U

/*
 * ==================== 9. 编译期检查（页面局部几何检查仍由页面维护） ====================
 * EN: 9. Compile-time validation; pages retain their own local geometry checks.
 */

#if (UI_PARTIAL_REFRESH_ENABLE != 0U) && (UI_PARTIAL_REFRESH_ENABLE != 1U)
#error "Invalid partial refresh switch"
#endif

#if (UI_CONTROL_PULLDOWN_HEIGHT_PX == 0U) || (UI_CONTROL_PULLDOWN_TOP_PX >= DRV_LCD_HEIGHT) || \
    (UI_CONTROL_PULLDOWN_HEIGHT_PX > (DRV_LCD_HEIGHT - UI_CONTROL_PULLDOWN_TOP_PX))
#error "Invalid control pulldown area"
#endif

#if (UI_CONTROL_PULLUP_HEIGHT_PX == 0U) || (UI_CONTROL_PULLUP_HEIGHT_PX > DRV_LCD_HEIGHT)
#error "Invalid control pullup area"
#endif

#if (UI_CONTROL_PULLDOWN_MIN_DISTANCE_PX == 0U) || (UI_CONTROL_PULLDOWN_MIN_DISTANCE_PX > 255U) || \
    (UI_CONTROL_PULLUP_MIN_DISTANCE_PX == 0U) || (UI_CONTROL_PULLUP_MIN_DISTANCE_PX > 255U)
#error "Invalid control gesture distance"
#endif

#if (UI_CONTROL_BRIGHTNESS_MIN_PERCENT >= UI_CONTROL_BRIGHTNESS_MAX_PERCENT) || \
    (UI_CONTROL_BRIGHTNESS_MAX_PERCENT > 100U)
#error "Invalid control brightness range"
#endif

#if (UI_CONTROL_BRIGHTNESS_DRAG_MIN_CHANGE_PERCENT == 0U) || \
    (UI_CONTROL_BRIGHTNESS_DRAG_MIN_CHANGE_PERCENT >         \
        (UI_CONTROL_BRIGHTNESS_MAX_PERCENT - UI_CONTROL_BRIGHTNESS_MIN_PERCENT))
#error "Invalid brightness drag threshold"
#endif

#if (UI_FAN_BUTTON_HEIGHT_PX < 28U) || (UI_FAN_BUTTON_HEIGHT_PX > 36U)
#error "Fan button height requires layout adjustment"
#endif

#if (UI_FAN_GRAPH_MIN_C >= UI_FAN_GRAPH_MAX_C) || (UI_FAN_GRAPH_MAX_C > 100U)
#error "Invalid fan graph temperature range"
#endif

#if (UI_FAN_CURVE_WIDTH_PX < 1U) || (UI_FAN_CURVE_WIDTH_PX > 3U)
#error "Invalid fan curve width"
#endif

#if (UI_FAN_GRAPH_X_DIVISIONS < 2U) || (UI_FAN_GRAPH_X_DIVISIONS > 6U) || \
    ((UI_FAN_GRAPH_MAX_C - UI_FAN_GRAPH_MIN_C) < UI_FAN_GRAPH_X_DIVISIONS)
#error "Invalid fan graph divisions"
#endif

#if (UI_NAV_LOOP_ENABLE != 0U) && (UI_NAV_LOOP_ENABLE != 1U)
#error "Invalid UI navigation loop option"
#endif

#if (UI_REFRESH_MIN_INTERVAL_MS == 0U) || (UI_REFRESH_MIN_INTERVAL_MS > 0x7FFFFFFFU) ||   \
    (UI_RENDER_RETRY_INTERVAL_MS == 0U) || (UI_RENDER_RETRY_INTERVAL_MS > 0x7FFFFFFFU) || \
    (UI_TOUCH_EVENT_MAX_AGE_MS == 0U) || (UI_TOUCH_EVENT_MAX_AGE_MS > 0x7FFFFFFFU)
#error "Invalid UI timing parameters"
#endif

#if (UI_NAV_MIN_DISTANCE_PX == 0U) || (UI_NAV_MIN_DISTANCE_PX > 255U)
#error "Invalid UI navigation distance"
#endif

#if (UI_CONTROL_BRIGHTNESS_TOUCH_MARGIN_X_PX > DRV_LCD_WIDTH) || \
    (UI_CONTROL_BRIGHTNESS_TOUCH_MARGIN_Y_PX > DRV_LCD_HEIGHT)
#error "Invalid brightness touch margins"
#endif

#if (UI_RENDER_SLICE_ROWS == 0U) || (UI_RENDER_SLICE_ROWS > DRV_LCD_HEIGHT) || \
    ((DRV_LCD_WIDTH * UI_RENDER_SLICE_ROWS * 2U) > 65535U)
#error "Invalid UI render slice size"
#endif

#endif /* UI_CONFIG_H */