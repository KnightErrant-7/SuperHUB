#ifndef __DRV_NTC_H
#define __DRV_NTC_H

/**
 * @file drv_ntc.h
 * @brief NTC分压及温阻查表整数换算；实装B3380，现表待校准。
 * EN: Integer NTC divider/table conversion for installed B3380; current table awaits
 *     calibration.
 */

#include "stm32f10x.h"

/*
 * 换算假设固定分压电阻为10kΩ、ADC满量程4095，温度范围0～100°C。
 * 实装B值为3380（用户确认），现表更接近B3435估算，表值本轮不改。
 * 后续需核对实装R25、B值定义区间及厂家温阻表；0xFFFF表示无效。
 * EN: The conversion assumes a 10-kilohm fixed divider and the existing resistance table. The
 *     user confirmed actual B=3380; current table values are close to a B3435 estimate, so
 *     verify the exact thermistor/R25/manufacturer table separately without changing data in
 *     this annotation pass. ADC full scale is 4095, displayed range 0..100 Celsius and 0xFFFF is
 *     an invalid sentinel.
 */

/**
 * @brief 按 10kΩ 上拉、NTC 下接地分压计算 Ω；0 返回 0，满量程或超 uint16_t 返回 0xFFFF。
 * EN: Calculate ohms for a 10-kilohm pull-up and grounded NTC; zero returns zero, full
 *     scale/uint16_t overflow returns 0xFFFF.
 */
uint16_t drv_ntc_get_resistor_value(uint16_t adc_value);
/**
 * @brief 在现有递减温阻表中整数插值，返回 0.1°C 或 0xFFFF；实装 B3380 与现表差异待独立校准。
 * EN: Integer-interpolate the existing decreasing resistance table, returning 0.1 Celsius or
 *     0xFFFF; installed B3380/table mismatch awaits separate calibration.
 */
uint16_t drv_ntc_get_temperature(uint16_t resistor_value);

#endif /* __DRV_NTC_H */
