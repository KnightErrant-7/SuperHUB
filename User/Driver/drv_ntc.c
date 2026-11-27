/**
 * @file drv_ntc.c
 * @brief NTC分压和查表换算，实装B3380，保留现表待校准。
 * EN: NTC divider/table conversion for installed B3380, retaining the table pending calibration.
 */

#include "drv_ntc.h"
#include "debug_config.h"

/** Number of entries in the NTC lookup table. / NTC查找表项数。 */
#define NTC_TABLE_SIZE (sizeof(s_ntc_table) / sizeof(s_ntc_table[0]))

/*
 * 现有温阻表项；温度为整°C，阻值为Ω。
 * 实装 B=3380（用户确认），表值接近 B3435 估算；本轮保留数据，后续按实装参数校准。
 * EN: Existing table points store whole Celsius degrees and ohms. Actual B is user-confirmed
 *     3380; values approximate B3435 and are preserved pending separate calibration.
 */
typedef struct
{
    uint8_t temperature;
    uint16_t resistor_value;
} ntc_table_t;

/*
 * 现有表：25°C 为 10000Ω，0～100°C 每 5°C 一项。
 * 不再把这份现有数据标为 B3950；本表也尚未按实装 B3380 重新计算。
 * EN: Existing values use 10000 ohms at 25 Celsius and five-degree intervals from 0 to 100. They
 *     are not a B3950 table and have not been recalculated for the installed B3380 part.
 */
static const ntc_table_t s_ntc_table[] = { { 0, 28704 },
    { 5, 22897 },
    { 10, 18410 },
    { 15, 14916 },
    { 20, 12171 },
    { 25, 10000 },
    { 30, 8269 },
    { 35, 6881 },
    { 40, 5759 },
    { 45, 4847 },
    { 50, 4101 },
    { 55, 3488 },
    { 60, 2981 },
    { 65, 2559 },
    { 70, 2207 },
    { 75, 1912 },
    { 80, 1662 },
    { 85, 1451 },
    { 90, 1272 },
    { 95, 1118 },
    { 100, 987 } };

/**
 * @brief 按 10kΩ 上拉、NTC 下接地分压计算 Ω；0 返回 0，满量程或超 uint16_t 返回 0xFFFF。
 * EN: Calculate ohms for a 10-kilohm pull-up and grounded NTC; zero returns zero, full
 *     scale/uint16_t overflow returns 0xFFFF.
 */
uint16_t drv_ntc_get_resistor_value(uint16_t adc_value)
{
    const uint16_t R1 = 10000; /* Fixed resistor, ohms. / 固定电阻，单位Ω。 */
    uint32_t Rntc = 0;

    if (adc_value <= 0)
    {
        return 0;
    }
    else if (adc_value >= 4095)
    {
        return 0xFFFF; /* Prevent a zero denominator. / 防止分母为0。 */
    }
    else
    {
        /*
         * 先提升为32位再乘，避免10000×ADC在16位中溢出；同参考电源的分压比中VCC约去。
         * 表的有效温区与实装B3380准确性分开核对，0xFFFF不是实际阻值或温度。
         * EN: Promote before multiplying to avoid 16-bit overflow; VCC cancels for a divider
         *     sharing the ADC reference. Verify the table range separately from installed B3380
         *     accuracy; 0xFFFF is a sentinel, not a measurement.
         */
        Rntc = (uint32_t)R1 * adc_value / (4095 - adc_value);
    }

    if (Rntc > 0xFFFF)
    {
        return 0xFFFF;
    }

    return (uint16_t)Rntc;
}

/**
 * @brief 在现有递减温阻表中整数插值，返回 0.1°C 或 0xFFFF；实装 B3380 与现表差异待独立校准。
 * EN: Integer-interpolate the existing decreasing resistance table, returning 0.1 Celsius or
 *     0xFFFF; installed B3380/table mismatch awaits separate calibration.
 */
uint16_t drv_ntc_get_temperature(uint16_t resistor_value)
{

    for (uint8_t i = 0; i < NTC_TABLE_SIZE - 1; i++)
    {
        if (resistor_value >= s_ntc_table[i + 1].resistor_value &&
            resistor_value <= s_ntc_table[i].resistor_value)
        {
            /*
             * Multiply temperatures by ten before interpolation to retain one
             * decimal place without floating point. / 温度乘10后插值，以整数保留一位小数。
             */
            uint16_t temp_diff = (s_ntc_table[i + 1].temperature - s_ntc_table[i].temperature) * 10;
            uint16_t res_diff = s_ntc_table[i].resistor_value - s_ntc_table[i + 1].resistor_value;
            uint16_t temp =
                (uint32_t)(s_ntc_table[i].temperature * 10) +
                (uint32_t)temp_diff * (s_ntc_table[i].resistor_value - resistor_value) / res_diff;

            return temp;
        }
    }

    return 0xFFFF;
}
