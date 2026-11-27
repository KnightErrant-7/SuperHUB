# SuperHUB_超级拓展坞

[中文](#中文) · [English](#english)

## 中文

本仓库提供 SuperHUB 超级拓展坞的 STM32F103C8 固件。固件在触摸屏上显示四个下行端口和一个上行端口（UFP）的电压、电流和功率，并提供风扇温控、屏幕休眠、SD 卡和音频开关控制。

拓展坞的详细硬件设计请参考立创开源硬件平台上的 [SuperHUB 硬件项目](https://oshwhub.com/terrant/project_rdsmrzkh)。

### 编译

在 Keil MDK 中安装 `STM32F1xx_DFP` 器件包和 ARM Compiler 6。打开 [STM32-F103.uvprojx](project/STM32-F103.uvprojx)，选择 `Target 1` 并执行 Build。当前工程使用 ARM Compiler 6.23 和 `STM32F1xx_DFP` 2.4.1。

编译、使用和参数修改见[使用与定制指南](Doc/user-guide.md)。固件使用的接线、引脚和 INA3221 端口映射见[固件硬件接口](Doc/hardware.md)。

### 许可

SuperHUB 的原创固件、文档和随项目发布的原创硬件设计采用 [CC BY-NC-SA 4.0 国际许可](LICENSE)。随附的第三方组件适用各自的许可，详见[第三方许可说明](THIRD_PARTY_NOTICES.md)。

## English

This repository contains the STM32F103C8 firmware for the SuperHUB USB-C dock. The firmware displays voltage, current, and power for four downstream ports and one upstream-facing port (UFP) on a touchscreen. It also provides temperature-based fan control, display sleep, and on/off controls for the SD card and audio.

For the dock's detailed hardware design, see the [SuperHUB hardware project on OSHWHub](https://oshwhub.com/terrant/project_rdsmrzkh).

### Build

Install the `STM32F1xx_DFP` device pack and ARM Compiler 6 in Keil MDK. Open [STM32-F103.uvprojx](project/STM32-F103.uvprojx), select `Target 1`, and build it. This project uses ARM Compiler 6.23 and `STM32F1xx_DFP` 2.4.1.

See the [Usage and Customization Guide](Doc/user-guide.md) for build instructions, operation, and configuration. See the [Firmware Hardware Interface](Doc/hardware.md) for wiring, pin assignments, and INA3221 port mapping. Both documents are in Chinese.

### License

This work is licensed under the Creative Commons Attribution-NonCommercial-ShareAlike 4.0 International License.

The [project license](LICENSE) applies to SuperHUB's original firmware, documentation, and original hardware designs distributed with the project. Bundled third-party components are covered by their respective licenses. See the [Third-Party Notices](THIRD_PARTY_NOTICES.md), which are in Chinese.
