# SuperHUB 固件使用与定制指南

这套 STM32F103C8 固件用于 SuperHUB_超级拓展坞。它显示四个下行端口和一个上行 UFP 端口的电压、电流及功率，并通过触摸屏和实体按键控制 SD 卡、音频、屏幕和风扇。本指南以 `v1.1.1` 为基线，适合在原硬件上运行固件，或以此为基础修改硬件配置与使用方式。

## 第一次编译和使用

1. 在 Keil MDK 中安装 `STM32F1xx_DFP` 器件包和 ARM Compiler 6。原工程使用器件包 `2.4.1` 和编译器 `6.23`。工程目录和源码目录保持原有相对位置。
2. 打开 `project/STM32-F103.uvprojx`，选择 `Target 1`，核对器件为 `STM32F103C8` 后执行 Build。生成的 HEX 位于 `project/Objects/STM32-F103.hex`。[Keil 工程](../project/STM32-F103.uvprojx)
3. 按板卡接线核对引脚，确认 Keil 的 ST-Link 和 Flash 下载设置，再下载到目标板。串口使用 USART1，默认 `115200 8N1`。[硬件接线与端口映射](hardware.md)

上电后进入主页，左右滑动可在主页和风扇页之间切换。从顶部状态栏区域下拉打开控制中心，从底部上滑收起。短按键 1 控制屏幕睡眠或唤醒，短按键 2 切换 SD 卡，短按键 3 切换音频。默认 SD 关闭、音频开启、风扇为自动安静模式。屏幕和风扇的运行设置在重新上电后恢复启动值。[按键动作实现](../User/APP/app_main.c)

## 文件结构

| 路径 | 职责 |
| --- | --- |
| `User/main.c` | 初始化硬件和应用，然后在主循环中调用 `app_main_step()`。 |
| `User/APP/` | 应用逻辑。`app_init` 初始化软件模块，`app_main` 调度任务，`app_sensor` 采集五路 INA 和 NTC 数据，`app_input` 处理按键和触摸，`app_control` 管理风扇、屏幕和开关。 |
| `User/UI/` | 主页、控制中心和风扇页各在对应的 `ui_page_*.c`。`ui_core` 管页面与导航，`ui_model` 转换显示数据，`ui_draw` 负责绘图，`ui_render` 管分区刷新与 DMA 发送。字模和图标在 `Resource/`。 |
| `User/Driver/` | ST7789 屏幕、CST816D 触摸、INA3221、NTC、风扇和端口开关等器件接口。 |
| `User/BSP/` | STM32 外设配置和接口，包括 GPIO、I²C、SPI、ADC、DMA、PWM、EXTI、USART 和 SysTick。中断入口在 `User/stm32f10x_it.c`。 |
| `User/Common/` | 板级引脚、日志配置、状态码及启动图资源。 |
| `System/`、`libraries/` | 延时辅助、CMSIS、启动文件和 STM32 标准外设库。 |
| `project/`、`Doc/` | Keil 工程配置和项目文档。 |

## 按目标找到修改位置

沿用原板时，先从 `app_config.h`、`ui_config.h` 和 `debug_config.h` 入手。`_MS` 表示毫秒，`_MA` 表示毫安，`_MW` 表示毫瓦，`_DECIC` 表示 0.1°C，`_PERCENT` 表示百分比，`_PX` 表示像素。

| 想改什么 | 修改位置和注意事项 |
| --- | --- |
| 预暗、息屏、深睡与唤醒 | `APP_SCREEN_*`，默认在最后一次有效操作后累计 100 秒预暗、120 秒关背光、300 秒进入 LCD 深睡。修改时保持三个时刻递增。端口插拔和告警唤醒也在同组配置。[app_config.h](../User/APP/app_config.h) |
| 风扇曲线和负载补偿 | `APP_FAN_*`，可分别改安静和强劲的启动、停止、全速温度及最低 PWM。两条 AUTO 曲线用真实 NTC 温度加有效负载补偿来启停和调速。OFF 超温保护直接使用真实 NTC 温度，两个门限单独配置。[app_config.h](../User/APP/app_config.h) |
| 采样、端口活跃和告警 | `APP_SENSOR_*`，可改 INA 快慢档、NTC 周期、数据过期时间、端口活跃电流门限及确认时间。`APP_I2C_RECOVERY_*` 控制总线自动恢复。INA 连续失败报警和总线恢复使用各自的计数。[app_config.h](../User/APP/app_config.h) |
| 短按动作与上电状态 | 短按业务改 `app_main_handle_key_short()`。长按时长改 `APP_INPUT_KEY_LONG_PRESS_MS`。软件启动模式在 `main_capture_control_state()` 中设置。SD、音频和风扇的上电输出在 `drv_init()` 中设置。[app_main.c](../User/APP/app_main.c) · [app_config.h](../User/APP/app_config.h) · [main.c](../User/main.c) · [drv_init.c](../User/Driver/drv_init.c) |
| 配色、字体、布局和手势 | 主题颜色、字体选择、卡片间距和手势门限改 `ui_config.h`。具体控件坐标在对应页面 `.c` 中。挪动按钮或卡片后，同时核对绘制、触摸命中和局部刷新区域。[界面配置](../User/UI/ui_config.h) · [页面源码](../User/UI/) |
| 开机画面 | 用 `DRV_BOOT_LOGO_*` 改开关、停留时间、颜色和位置。更换图案时替换 `superhub_boot_logo.c` 中的单色位图，并核对尺寸与坐标。[显示配置](../User/Driver/drv_init.h) · [位图资源](../User/Common/superhub_boot_logo.c) |
| 串口调试 | `DEBUG_LOG_ENABLE` 控制日志输出，`DEBUG_LOG_LEVEL_LIMIT` 选择等级，当前是 `WARNING`。查看周期性电压、电流、功率和温度明细时，选 `DEBUG` 等级并开启采集明细。端口和 NTC 日志的输出周期可分别配置。[日志配置](../User/Common/debug_config.h) · [串口波特率](../User/BSP/bsp_usart.h) |
| 换板或改接线 | 先核对 `pin_config.h`，再检查对应 BSP 的外设实例、复用映射、中断和 DMA 通道。风扇与背光共用 TIM3，改 PWM 时基会同时影响两路。[引脚配置](../User/Common/pin_config.h) · [硬件资料](hardware.md) |
| 换 INA 通道、分流电阻或 NTC | INA 地址和分流电阻在 `drv_ina3221.h`，地址宏使用左移后的格式，分流电阻以 10mΩ 为单位。五路端口对应的芯片和通道在 `app_sensor.c` 的 `s_port_map`。换 NTC 时按实物修正 `drv_ntc.c` 的分压电阻和温阻表。原板实装 B3380，现有表待校准。[INA 配置](../User/Driver/drv_ina3221.h) · [端口映射](../User/APP/app_sensor.c) · [NTC 换算](../User/Driver/drv_ntc.c) |
| 换 LCD 或触摸屏 | 核对驱动型号、尺寸、方向和触摸坐标。原界面按 240×240 布局，更换分辨率时需同步核对页面坐标、触摸区域和 DMA 缓冲设置。[屏幕与触摸驱动](../User/Driver/drv_lcd.h) · [界面配置](../User/UI/ui_config.h) |

例如，想把 UFP 功率补偿从 3°C 调成 4°C，可将 `APP_FAN_UFP_POWER_COMP_LEVELS` 中的 `{ 8000U, 30U, 30U }` 改为 `{ 8000U, 40U, 40U }`。三列分别是功率幅值门限、安静补偿和强劲补偿。UFP 功率绝对值严格大于 8W 时才进入这一级。以后可按门限升序加行，程序取最高命中档的补偿值。下行端口数量补偿表按 0 到 4 个活跃口排列，UFP 单独处理。[风扇参数](../User/APP/app_config.h)

## 修改后的检查

每次改一组参数后重新编译，核对 Keil 的 `Program Size`。工程预算为 64 KiB Flash 和 20 KiB RAM，`v1.1.1` 发布记录中 Flash 余 6444B。新增字模、开机图或开启详细日志时，重新检查实际占用。如果新增或移动了 `.c` 文件，在 Keil 的对应分组更新编译条目，头文件换目录时也检查包含路径。

上板时优先确认设备能进入主页、五路数据和温度正常，再测试本次改动对应的功能。改温控时先比较真实温度与等效温度，再观察启动、停止和显示的 PWM 百分比。改布局时核对显示、触摸和局部刷新，改睡眠时间时验证息屏和唤醒。
