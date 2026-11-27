# 第三方组件和资源

本仓库的 [CC BY-NC-SA 4.0 项目许可](LICENSE) 适用于 SuperHUB 的原创内容。第三方文件保留原版权信息，按各自条款使用。

| 文件 | 来源与许可 |
| --- | --- |
| `libraries/STM32F10x_StdPeriph_Driver/` | STMicroelectronics STM32F10x 标准外设库。文件与 Keil STM32F1xx_DFP 2.4.1 内的同名外设库对应，随附包内的 [SLA0044 许可文本](libraries/STM32F10x_StdPeriph_Driver/LICENSE.txt)。[Keil 器件包](https://www.keil.arm.com/packs/stm32f1xx_dfp-keil/versions/) |
| `libraries/CMSIS/Include/` | Arm CMSIS 核心头文件，按文件头的 Apache-2.0 声明及[随附许可](libraries/CMSIS/Include/LICENSE.txt)使用。 |
| `libraries/CMSIS/stm32f10x.h`、`system_stm32f10x.*`、`startup/` | STMicroelectronics 的设备头文件、系统初始化和启动代码，保留文件头中的权利声明。工程内的 `stm32f10x.h`、`system_stm32f10x.c` 和 `startup_stm32f10x_md.s` 与上述器件包中的文件存在差异。 [Keil 器件包](https://www.keil.arm.com/packs/stm32f1xx_dfp-keil/versions/) |
| `User/UI/Resource/Inter*.c` | Inter 的单色位图字模，保留 Inter 的出处及 [SIL Open Font License 1.1](User/UI/Resource/LICENSE-Inter.txt)。[Inter 项目](https://github.com/rsms/inter) |
| `User/UI/Resource/SourceHan16.c` | 思源黑体的单色位图字模，保留 Adobe 的出处及 [SIL Open Font License 1.1](User/UI/Resource/LICENSE-SourceHanSans.txt)。[Source Han Sans 项目](https://github.com/adobe-fonts/source-han-sans) |
