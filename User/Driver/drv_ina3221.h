#ifndef __DRV_INA3221_H
#define __DRV_INA3221_H

/**
 * @file    drv_ina3221.h
 * @brief   Register definitions and measurement interface for two INA3221s.
 *          两片INA3221的寄存器定义及测量接口。
 *
 * Addresses are left-shifted: 0x80/0x82 correspond to 7-bit 0x40/0x41.
 * Business channel mapping belongs to the APP sensor layer.
 * 地址采用左移格式；业务通道映射由app_sensor负责。
 */

#include "stm32f10x.h"
#include "bsp_iic.h"
#include "com_status.h"
#include "debug_config.h"

#define INA3221_UP_ADDR                      0x80U
#define INA3221_DW_ADDR                      0x82U

/*
 * 实装分流电阻参数：单位为10mΩ，3代表30mΩ、8代表80mΩ。
 * 必须与实物及现有换算公式匹配，不能直接把30/80填进这些宏。
 * EN: Configured shunt constants use 10 milliohm units: 3 means 30 milliohm and 8 means 80
 *     milliohm. Match hardware and the existing conversion; do not enter literal 30/80 here.
 */
#define INA3221_UFP_RESISTOR                 3U /* 30 mΩ */
#define INA3221_DFP_RESISTOR                 8U /* 80 mΩ */

/*
 * INA3221 register addresses. / INA3221寄存器地址。
 */
#define INA3221_REG_CONFIG                   0x00U

#define INA3221_REG_CH1_SHUNT_VOLTAGE        0x01U
#define INA3221_REG_CH1_BUS_VOLTAGE          0x02U

#define INA3221_REG_CH2_SHUNT_VOLTAGE        0x03U
#define INA3221_REG_CH2_BUS_VOLTAGE          0x04U

#define INA3221_REG_CH3_SHUNT_VOLTAGE        0x05U
#define INA3221_REG_CH3_BUS_VOLTAGE          0x06U

#define INA3221_REG_CH1_CRITICAL_LIMIT       0x07U
#define INA3221_REG_CH1_WARNING_LIMIT        0x08U

#define INA3221_REG_CH2_CRITICAL_LIMIT       0x09U
#define INA3221_REG_CH2_WARNING_LIMIT        0x0AU

#define INA3221_REG_CH3_CRITICAL_LIMIT       0x0BU
#define INA3221_REG_CH3_WARNING_LIMIT        0x0CU

#define INA3221_REG_SHUNT_VOLTAGE_SUM        0x0DU
#define INA3221_REG_SHUNT_VOLTAGE_SUM_LIMIT  0x0EU

#define INA3221_REG_MASK_ENABLE              0x0FU

#define INA3221_REG_POWER_VALID_UPPER        0x10U
#define INA3221_REG_POWER_VALID_LOWER        0x11U

#define INA3221_REG_MANUFACTURER_ID          0xFEU
#define INA3221_REG_DIE_ID                   0xFFU

/*
 * Register reset/default values. / 寄存器复位及默认值。
 */
#define INA3221_CONFIG_DEFAULT               0x7127U
#define INA3221_LIMIT_DEFAULT                0x7FF8U
#define INA3221_MASK_ENABLE_DEFAULT          0x0002U
#define INA3221_POWER_VALID_UPPER_DEFAULT    0x2710U
#define INA3221_POWER_VALID_LOWER_DEFAULT    0x2328U

#define INA3221_MANUFACTURER_ID_VALUE        0x5449U
#define INA3221_DIE_ID_VALUE                 0x3220U

/*
 * 配置寄存器0x00：复位、通道使能、平均次数、转换时间和工作模式。
 * EN: Configuration register 0x00 selects reset, channels, averaging, conversion time and mode.
 */
#define INA3221_CONFIG_RST                   (1U << 15)

#define INA3221_CONFIG_CH1_EN                (1U << 14)
#define INA3221_CONFIG_CH1_DIS               (0U << 14)
#define INA3221_CONFIG_CH2_EN                (1U << 13)
#define INA3221_CONFIG_CH2_DIS               (0U << 13)
#define INA3221_CONFIG_CH3_EN                (1U << 12)
#define INA3221_CONFIG_CH3_DIS               (0U << 12)

#define INA3221_CONFIG_AVG_SHIFT             9U
#define INA3221_CONFIG_AVG_MASK              (0x7U << INA3221_CONFIG_AVG_SHIFT)

#define INA3221_CONFIG_VBUS_CT_SHIFT         6U
#define INA3221_CONFIG_VBUS_CT_MASK          (0x7U << INA3221_CONFIG_VBUS_CT_SHIFT)

#define INA3221_CONFIG_VSH_CT_SHIFT          3U
#define INA3221_CONFIG_VSH_CT_MASK           (0x7U << INA3221_CONFIG_VSH_CT_SHIFT)

#define INA3221_CONFIG_MODE_SHIFT            0U
#define INA3221_CONFIG_MODE_MASK             (0x7U << INA3221_CONFIG_MODE_SHIFT)

/*
 * Averaging count, bits 11:9. / 平均次数字段。
 */
#define INA3221_CONFIG_AVG_1                 (0x0U << INA3221_CONFIG_AVG_SHIFT)
#define INA3221_CONFIG_AVG_4                 (0x1U << INA3221_CONFIG_AVG_SHIFT)
#define INA3221_CONFIG_AVG_16                (0x2U << INA3221_CONFIG_AVG_SHIFT)
#define INA3221_CONFIG_AVG_64                (0x3U << INA3221_CONFIG_AVG_SHIFT)
#define INA3221_CONFIG_AVG_128               (0x4U << INA3221_CONFIG_AVG_SHIFT)
#define INA3221_CONFIG_AVG_256               (0x5U << INA3221_CONFIG_AVG_SHIFT)
#define INA3221_CONFIG_AVG_512               (0x6U << INA3221_CONFIG_AVG_SHIFT)
#define INA3221_CONFIG_AVG_1024              (0x7U << INA3221_CONFIG_AVG_SHIFT)

/*
 * 转换时间编码：总线VBUSCT位8:6、分流VSHCT位5:3；先选编码再左移，不直接填微秒数。
 * EN: Bus conversion uses bits 8:6 and shunt bits 5:3; select and shift encoded values rather
 *     than literal microseconds.
 */
#define INA3221_CT_140US                     0x0U
#define INA3221_CT_204US                     0x1U
#define INA3221_CT_332US                     0x2U
#define INA3221_CT_588US                     0x3U
#define INA3221_CT_1_1MS                     0x4U
#define INA3221_CT_2_116MS                   0x5U
#define INA3221_CT_4_156MS                   0x6U
#define INA3221_CT_8_244MS                   0x7U

#define INA3221_CONFIG_VBUS_CT_140US         (INA3221_CT_140US << INA3221_CONFIG_VBUS_CT_SHIFT)
#define INA3221_CONFIG_VBUS_CT_204US         (INA3221_CT_204US << INA3221_CONFIG_VBUS_CT_SHIFT)
#define INA3221_CONFIG_VBUS_CT_332US         (INA3221_CT_332US << INA3221_CONFIG_VBUS_CT_SHIFT)
#define INA3221_CONFIG_VBUS_CT_588US         (INA3221_CT_588US << INA3221_CONFIG_VBUS_CT_SHIFT)
#define INA3221_CONFIG_VBUS_CT_1_1MS         (INA3221_CT_1_1MS << INA3221_CONFIG_VBUS_CT_SHIFT)
#define INA3221_CONFIG_VBUS_CT_2_116MS       (INA3221_CT_2_116MS << INA3221_CONFIG_VBUS_CT_SHIFT)
#define INA3221_CONFIG_VBUS_CT_4_156MS       (INA3221_CT_4_156MS << INA3221_CONFIG_VBUS_CT_SHIFT)
#define INA3221_CONFIG_VBUS_CT_8_244MS       (INA3221_CT_8_244MS << INA3221_CONFIG_VBUS_CT_SHIFT)

#define INA3221_CONFIG_VSH_CT_140US          (INA3221_CT_140US << INA3221_CONFIG_VSH_CT_SHIFT)
#define INA3221_CONFIG_VSH_CT_204US          (INA3221_CT_204US << INA3221_CONFIG_VSH_CT_SHIFT)
#define INA3221_CONFIG_VSH_CT_332US          (INA3221_CT_332US << INA3221_CONFIG_VSH_CT_SHIFT)
#define INA3221_CONFIG_VSH_CT_588US          (INA3221_CT_588US << INA3221_CONFIG_VSH_CT_SHIFT)
#define INA3221_CONFIG_VSH_CT_1_1MS          (INA3221_CT_1_1MS << INA3221_CONFIG_VSH_CT_SHIFT)
#define INA3221_CONFIG_VSH_CT_2_116MS        (INA3221_CT_2_116MS << INA3221_CONFIG_VSH_CT_SHIFT)
#define INA3221_CONFIG_VSH_CT_4_156MS        (INA3221_CT_4_156MS << INA3221_CONFIG_VSH_CT_SHIFT)
#define INA3221_CONFIG_VSH_CT_8_244MS        (INA3221_CT_8_244MS << INA3221_CONFIG_VSH_CT_SHIFT)

/*
 * Operating mode, bits 2:0. / 工作模式字段。
 */
#define INA3221_CONFIG_MODE_POWER_DOWN_0     (0x0U << INA3221_CONFIG_MODE_SHIFT)
#define INA3221_CONFIG_MODE_SHUNT_SINGLE     (0x1U << INA3221_CONFIG_MODE_SHIFT)
#define INA3221_CONFIG_MODE_BUS_SINGLE       (0x2U << INA3221_CONFIG_MODE_SHIFT)
#define INA3221_CONFIG_MODE_SHUNT_BUS_SINGLE (0x3U << INA3221_CONFIG_MODE_SHIFT)
#define INA3221_CONFIG_MODE_POWER_DOWN_1     (0x4U << INA3221_CONFIG_MODE_SHIFT)
#define INA3221_CONFIG_MODE_SHUNT_CONT       (0x5U << INA3221_CONFIG_MODE_SHIFT)
#define INA3221_CONFIG_MODE_BUS_CONT         (0x6U << INA3221_CONFIG_MODE_SHIFT)
#define INA3221_CONFIG_MODE_SHUNT_BUS_CONT   (0x7U << INA3221_CONFIG_MODE_SHIFT)

/*
 * Mask/Enable寄存器0x0F：通道求和、报警锁存使能及状态标志；区别于APP通信失败报警。
 * EN: Mask/Enable register 0x0F holds summing, alert latching and status flags, separate from
 *     APP communication-failure alarms.
 */
#define INA3221_MASK_SCC1                    (1U << 14)
#define INA3221_MASK_SCC2                    (1U << 13)
#define INA3221_MASK_SCC3                    (1U << 12)

#define INA3221_MASK_WEN                     (1U << 11)
#define INA3221_MASK_CEN                     (1U << 10)

#define INA3221_MASK_CF1                     (1U << 9)
#define INA3221_MASK_CF2                     (1U << 8)
#define INA3221_MASK_CF3                     (1U << 7)

#define INA3221_MASK_SF                      (1U << 6)

#define INA3221_MASK_WF1                     (1U << 5)
#define INA3221_MASK_WF2                     (1U << 4)
#define INA3221_MASK_WF3                     (1U << 3)

#define INA3221_MASK_PVF                     (1U << 2)
#define INA3221_MASK_TCF                     (1U << 1)
#define INA3221_MASK_CVRF                    (1U << 0)

/*
 * Data conversion
 * 分流电压寄存器：
 * bit15 是符号位，bit14:3 是数据，最低 3 位保留。
 * LSB = 40uV。
 * 总线电压寄存器：
 * bit15 是符号位，bit14:3 是数据，最低 3 位保留。
 * LSB = 8mV。
 * EN: Shunt and bus results are signed with data in bits 14:3 and three reserved low bits. One
 *     decoded shunt count is 40 microvolts; one decoded bus count is 8 millivolts. Keep signed
 *     extension before current arithmetic.
 */
/*
 * Effective encoding: shunt LSB=40 µV and bus LSB=8 mV; low three bits
 * are reserved. / 有效编码：分流电压40 µV/LSB，总线电压8 mV/LSB，低3位保留。
 */
#define INA3221_SHUNT_REG_SHIFT              3U
#define INA3221_BUS_REG_SHIFT                3U
#define INA3221_SUM_REG_SHIFT                1U

#define INA3221_SHUNT_LSB_UV                 40
#define INA3221_BUS_LSB_MV                   8

/** Return the new value; config is not modified in place. / 返回新值，不会原地修改config。 */
#define INA3221_SET_REG_FIELD(config, mask, value) ((config & ~(mask)) | ((value) & (mask)))

/**
 * @brief 同步读两个字节并按大端拼接；Data 必须非空，仅通信成功后写输出。
 * EN: Synchronously read two bytes and assemble big-endian data; Data must be non-NULL and
 *     changes only after successful communication.
 */
status_t drv_ina3221_read_reg(uint8_t SlaveAddress, uint8_t REG_Address, uint16_t *Data);
/**
 * @brief 把 16 位寄存器值拆为高/低字节同步写入，传播总线错误，不在中断调用。
 * EN: Split a 16-bit register into high/low bytes for synchronous writing, propagating bus
 *     errors; do not call from ISR.
 */
status_t drv_ina3221_write_reg(uint8_t SlaveAddress, uint8_t REG_Address, uint16_t Data);
/**
 * @brief 设 16 次平均及连续采集，UP 禁 CH3；硬件 PowerValid 窗口不等同 APP 端口使用判定。
 * EN: Set 16-sample averaging and continuous conversion with UP CH3 disabled; hardware
 *     PowerValid thresholds are separate from APP usage detection.
 */
status_t drv_ina3221_init();
/**
 * @brief 写默认配置叠加复位位；返回仅表示总线写结果，不执行后续重新初始化。
 * EN: Write reset plus default configuration; return reports only the bus write and does not
 *     reinitialize afterward.
 */
status_t drv_ina3221_reset(uint8_t SlaveAddress);
/**
 * @brief 读取 CH1 并输出有符号 mA/mV；DW 按 UFP 电阻、UP 按 DFP 电阻，输出指针由调用者保证。
 * EN: Read signed CH1 mA/mV using UFP shunt for DW and DFP shunt for UP; caller guarantees
 *     output pointers.
 */
status_t drv_ina3221_get_ch1_data(uint8_t SlaveAddress, int16_t *current, int16_t *voltage);
/**
 * @brief 读取 CH2 的有符号 mA/mV，使用 DFP 电阻；仅 OK 才可使用完整输出。
 * EN: Read signed CH2 mA/mV using the DFP shunt; use complete outputs only on OK.
 */
status_t drv_ina3221_get_ch2_data(uint8_t SlaveAddress, int16_t *current, int16_t *voltage);
/**
 * @brief 读取 CH3 的有符号 mA/mV，使用 DFP 电阻；UP 的 CH3 已禁用，业务只采 DW CH3。
 * EN: Read signed CH3 mA/mV using the DFP shunt; UP CH3 is disabled and APP samples only DW CH3.
 */
status_t drv_ina3221_get_ch3_data(uint8_t SlaveAddress, int16_t *current, int16_t *voltage);

#endif /* __DRV_INA3221_H */
