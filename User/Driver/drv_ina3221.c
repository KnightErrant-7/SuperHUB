/**
 * @file drv_ina3221.c
 * @brief 两片INA3221寄存器配置与有符号mV/mA换算。
 * EN: Two INA3221 register interfaces and signed mV/mA conversion.
 */

#include "drv_ina3221.h"

/**
 * @brief 同步读两个字节并按大端拼接；Data 必须非空，仅通信成功后写输出。
 * EN: Synchronously read two bytes and assemble big-endian data; Data must be non-NULL and
 *     changes only after successful communication.
 */
status_t drv_ina3221_read_reg(uint8_t SlaveAddress, uint8_t REG_Address, uint16_t *Data)
{
    uint8_t raw_Data[2] = { 0 };
    status_t status;

    status = HARD_I2C_ReadBytes(SlaveAddress, REG_Address, raw_Data, 2);
    if (status != STATUS_OK)
    {
        DEBUG_LOG_D(DRV_INA3221,
            "read addr8=0x%02X reg=0x%02X status=%s",
            (unsigned int)SlaveAddress,
            (unsigned int)REG_Address,
            status_to_string(status));
        return status;
    }

    *Data = ((uint16_t)raw_Data[0] << 8) | raw_Data[1];

#if DEBUG_LOG_IO_TRACE_ENABLE
    DEBUG_LOG_D(DRV_INA3221,
        "read addr8=0x%02X reg=0x%02X raw=0x%04X",
        (unsigned int)SlaveAddress,
        (unsigned int)REG_Address,
        (unsigned int)*Data);
#endif

    return STATUS_OK;
}

/**
 * @brief 把 16 位寄存器值拆为高/低字节同步写入，传播总线错误，不在中断调用。
 * EN: Split a 16-bit register into high/low bytes for synchronous writing, propagating bus
 *     errors; do not call from ISR.
 */
status_t drv_ina3221_write_reg(uint8_t SlaveAddress, uint8_t REG_Address, uint16_t Data)
{
    uint8_t raw_Data[2] = { 0 };

    raw_Data[0] = (uint8_t)(Data >> 8);
    raw_Data[1] = (uint8_t)(Data & 0xFF);

    DEBUG_LOG_D(DRV_INA3221,
        "write addr8=0x%02X reg=0x%02X raw=0x%04X",
        (unsigned int)SlaveAddress,
        (unsigned int)REG_Address,
        (unsigned int)Data);

    RETURN_IF_ERROR(HARD_I2C_WriteBytes(SlaveAddress, REG_Address, raw_Data, 2));

    return STATUS_OK;
}

/**
 * @brief 设 16 次平均及连续采集，UP 禁 CH3；硬件 PowerValid 窗口不等同 APP 端口使用判定。
 * EN: Set 16-sample averaging and continuous conversion with UP CH3 disabled; hardware
 *     PowerValid thresholds are separate from APP usage detection.
 */
status_t drv_ina3221_init()
{
    uint16_t config_value = INA3221_CONFIG_DEFAULT;

    /*
     * 默认0x7127改AVG为16次得到DW=0x7527，再关闭CH3得到UP=0x6527。
     * VBUS/VSH各1.1ms，按有效通道和16次平均估算，UP一轮约70.4ms、DW约105.6ms；
     * 这与APP读取周期独立，读寄存器不等于刚刚启动一次转换。
     * EN: AVG16 changes default 0x7127 to DW 0x7527; disabling CH3 gives UP 0x6527. With 1.1-ms
     *     bus/shunt conversion and averaging, estimated rounds are 70.4/105.6 ms for UP/DW. APP
     *     reads on its own cadence rather than starting a conversion.
     */
    config_value =
        INA3221_SET_REG_FIELD(config_value, INA3221_CONFIG_AVG_MASK, INA3221_CONFIG_AVG_16);
    RETURN_IF_ERROR(drv_ina3221_write_reg(INA3221_DW_ADDR, INA3221_REG_CONFIG, config_value));
    config_value =
        INA3221_SET_REG_FIELD(config_value, INA3221_CONFIG_CH3_EN, INA3221_CONFIG_CH3_DIS);
    RETURN_IF_ERROR(drv_ina3221_write_reg(INA3221_UP_ADDR, INA3221_REG_CONFIG, config_value));

    /*
     * 保留原PowerValid阈值编码：名义上限4900mV、下限4000mV。
     * 这是器件硬件有效窗口，不是端口电流使用阈值，也不是APP连续10次通信失败报警。
     * EN: Retain existing PowerValid encodings for nominal 4900/4000-mV bounds. These hardware
     *     thresholds are separate from APP current-based usage and ten-consecutive-failure
     *     alarms.
     */
    RETURN_IF_ERROR(drv_ina3221_write_reg(INA3221_UP_ADDR, INA3221_REG_POWER_VALID_UPPER, 0x1324U));
    RETURN_IF_ERROR(drv_ina3221_write_reg(INA3221_DW_ADDR, INA3221_REG_POWER_VALID_UPPER, 0x1324U));

    RETURN_IF_ERROR(drv_ina3221_write_reg(INA3221_UP_ADDR, INA3221_REG_POWER_VALID_LOWER, 0x0FA0U));
    RETURN_IF_ERROR(drv_ina3221_write_reg(INA3221_DW_ADDR, INA3221_REG_POWER_VALID_LOWER, 0x0FA0U));

    return STATUS_OK;
}

/**
 * @brief 写默认配置叠加复位位；返回仅表示总线写结果，不执行后续重新初始化。
 * EN: Write reset plus default configuration; return reports only the bus write and does not
 *     reinitialize afterward.
 */
status_t drv_ina3221_reset(uint8_t SlaveAddress)
{
    RETURN_IF_ERROR(drv_ina3221_write_reg(SlaveAddress,
        INA3221_REG_CONFIG,
        INA3221_CONFIG_DEFAULT | INA3221_CONFIG_RST));

    return STATUS_OK;
}

/**
 * @brief 读取 CH1 并输出有符号 mA/mV；DW 按 UFP 电阻、UP 按 DFP 电阻，输出指针由调用者保证。
 * EN: Read signed CH1 mA/mV using UFP shunt for DW and DFP shunt for UP; caller guarantees
 *     output pointers.
 */
status_t drv_ina3221_get_ch1_data(uint8_t SlaveAddress, int16_t *current, int16_t *voltage)
{
    uint16_t raw_shunt_voltage = 0;
    uint16_t raw_bus_voltage = 0;

    status_t ret;

    RETURN_IF_ERROR(
        drv_ina3221_read_reg(SlaveAddress, INA3221_REG_CH1_SHUNT_VOLTAGE, &raw_shunt_voltage));
    RETURN_IF_ERROR(
        drv_ina3221_read_reg(SlaveAddress, INA3221_REG_CH1_BUS_VOLTAGE, &raw_bus_voltage));

    /*
     * 总线寄存器低3位保留，解码后每格8mV恰好抵消右移3位，因此原始有符号值直接是mV，
     * 但分辨率仍为8mV。分流寄存器先转int16_t保留负电流，再用int32_t做除法；
     * 40µV与低3位、10mΩ电阻单位合并后为 raw/(2×R)。只在函数最终OK时使用完整输出。
     * EN: Three reserved bus bits cancel the 8-mV decoded LSB, so the signed raw value
     *     numerically equals mV, still at 8-mV resolution. Sign-extend shunt through int16_t
     *     before int32_t division; 40 uV, three low bits and 10-milliohm resistor units simplify
     *     to raw/(2*R). Use full outputs only on final OK.
     */
    *voltage = (int16_t)raw_bus_voltage;

    if (SlaveAddress == INA3221_DW_ADDR)
    {
        *current =
            (int16_t)((int32_t)(int16_t)raw_shunt_voltage / (2 * (int32_t)INA3221_UFP_RESISTOR));
    }
    else if (SlaveAddress == INA3221_UP_ADDR)
    {
        *current =
            (int16_t)((int32_t)(int16_t)raw_shunt_voltage / (2 * (int32_t)INA3221_DFP_RESISTOR));
    }
    else
    {
        return STATUS_INVALID_PARAM;
    }

    return STATUS_OK;
}

/**
 * @brief 读取 CH2 的有符号 mA/mV，使用 DFP 电阻；仅 OK 才可使用完整输出。
 * EN: Read signed CH2 mA/mV using the DFP shunt; use complete outputs only on OK.
 */
status_t drv_ina3221_get_ch2_data(uint8_t SlaveAddress, int16_t *current, int16_t *voltage)
{
    uint16_t raw_shunt_voltage = 0;
    uint16_t raw_bus_voltage = 0;

    status_t ret;

    RETURN_IF_ERROR(
        drv_ina3221_read_reg(SlaveAddress, INA3221_REG_CH2_SHUNT_VOLTAGE, &raw_shunt_voltage));
    RETURN_IF_ERROR(
        drv_ina3221_read_reg(SlaveAddress, INA3221_REG_CH2_BUS_VOLTAGE, &raw_bus_voltage));

    /*
     * 总线寄存器低3位保留，解码后每格8mV恰好抵消右移3位，因此原始有符号值直接是mV，
     * 但分辨率仍为8mV。分流寄存器先转int16_t保留负电流，再用int32_t做除法；
     * 40µV与低3位、10mΩ电阻单位合并后为 raw/(2×R)。只在函数最终OK时使用完整输出。
     * EN: Three reserved bus bits cancel the 8-mV decoded LSB, so the signed raw value
     *     numerically equals mV, still at 8-mV resolution. Sign-extend shunt through int16_t
     *     before int32_t division; 40 uV, three low bits and 10-milliohm resistor units simplify
     *     to raw/(2*R). Use full outputs only on final OK.
     */
    *voltage = (int16_t)raw_bus_voltage;

    *current = (int16_t)((int32_t)(int16_t)raw_shunt_voltage / (2 * (int32_t)INA3221_DFP_RESISTOR));

    return STATUS_OK;
}

/**
 * @brief 读取 CH3 的有符号 mA/mV，使用 DFP 电阻；UP 的 CH3 已禁用，业务只采 DW CH3。
 * EN: Read signed CH3 mA/mV using the DFP shunt; UP CH3 is disabled and APP samples only DW CH3.
 */
status_t drv_ina3221_get_ch3_data(uint8_t SlaveAddress, int16_t *current, int16_t *voltage)
{
    uint16_t raw_shunt_voltage = 0;
    uint16_t raw_bus_voltage = 0;

    status_t ret;

    RETURN_IF_ERROR(
        drv_ina3221_read_reg(SlaveAddress, INA3221_REG_CH3_SHUNT_VOLTAGE, &raw_shunt_voltage));
    RETURN_IF_ERROR(
        drv_ina3221_read_reg(SlaveAddress, INA3221_REG_CH3_BUS_VOLTAGE, &raw_bus_voltage));

    /*
     * 总线寄存器低3位保留，解码后每格8mV恰好抵消右移3位，因此原始有符号值直接是mV，
     * 但分辨率仍为8mV。分流寄存器先转int16_t保留负电流，再用int32_t做除法；
     * 40µV与低3位、10mΩ电阻单位合并后为 raw/(2×R)。只在函数最终OK时使用完整输出。
     * EN: Three reserved bus bits cancel the 8-mV decoded LSB, so the signed raw value
     *     numerically equals mV, still at 8-mV resolution. Sign-extend shunt through int16_t
     *     before int32_t division; 40 uV, three low bits and 10-milliohm resistor units simplify
     *     to raw/(2*R). Use full outputs only on final OK.
     */
    *voltage = (int16_t)raw_bus_voltage;

    *current = (int16_t)((int32_t)(int16_t)raw_shunt_voltage / (2 * (int32_t)INA3221_DFP_RESISTOR));

    return STATUS_OK;
}
