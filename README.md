# SuperHUB_超级拓展坞

这是 SuperHUB 的 STM32F103C8 固件。它在触摸屏上显示四个下行端口和一个上行 UFP 端口的电压、电流和功率，并提供风扇温控、屏幕休眠以及 SD 卡和音频开关控制。

## 编译

在 Keil MDK 中安装 `STM32F1xx_DFP` 器件包和 ARM Compiler 6。打开 `project/STM32-F103.uvprojx`，选择 `Target 1` 并执行 Build。当前工程使用 ARM Compiler 6.23 和 `STM32F1xx_DFP` 2.4.1。[打开 Keil 工程](project/STM32-F103.uvprojx)

编译、使用和常见参数的修改位置见[使用与定制指南](Doc/user-guide.md)。接线、引脚和 INA3221 的端口映射见[固件硬件接口](Doc/hardware.md)。

## 许可

This work is licensed under the Creative Commons Attribution-NonCommercial-ShareAlike 4.0 International License.

上述许可适用于 SuperHUB 项目的原创固件、文档和随项目发布的原创硬件设计。随附第三方组件适用各自的许可，详见[第三方说明](THIRD_PARTY_NOTICES.md)。[项目许可](LICENSE)
