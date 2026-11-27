/**
 * @file ui_model.c
 * 显示模型转换。只解释传入快照，不读取实时硬件或执行控制。
 * EN: Display model conversion. Interpret supplied snapshots without live hardware access or
 *     control actions.
 */

#include "ui_model.h"

#include <stdio.h>

/**
 * @brief 将 APP 开关映射为显示枚举，非法值保留为 UNKNOWN。
 * EN: Map APP switches to display enums and preserve unexpected values as UNKNOWN.
 */
static ui_draw_switch_t ui_model_switch_state(app_switch_state_t state)
{
    switch (state)
    {
    case APP_SWITCH_OFF:
        return UI_DRAW_SWITCH_OFF;

    case APP_SWITCH_ON:
        return UI_DRAW_SWITCH_ON;

    default:
        return UI_DRAW_SWITCH_UNKNOWN;
    }
}

/**
 * @brief 将用户风扇模式映射为图标状态，与实际输出百分比分开。
 * EN: Map the selected fan mode to icon state independently of the actual output percentage.
 */
ui_draw_switch_t ui_model_fan_icon_state(const ui_model_t *model)
{
    /* 检查快照可用性，避免使用旧模式。 / Reject unavailable snapshots and stale modes. */
    if ((model == 0) || (model->control_status != STATUS_OK))
    {
        return UI_DRAW_SWITCH_UNKNOWN;
    }

    /*
     * OFF保持灰色；AUTO及常开点亮，包括AUTO低温停转或OFF超温保护运行。
     * 百分比和运行标签仍依据真实输出，不在这里推断或修改硬件状态。
     * EN: OFF stays dim; AUTO and always-on stay lit, even during an AUTO stop or an OFF
     *     thermal override. Percentages and running labels still use actual output;
     *     this conversion neither infers nor changes hardware state.
     */
    switch (model->control.fan_mode)
    {
    case APP_FAN_MODE_ALWAYS_OFF:
        return UI_DRAW_SWITCH_OFF;

    case APP_FAN_MODE_AUTO:
    case APP_FAN_MODE_ALWAYS_ON:
        return UI_DRAW_SWITCH_ON;

    default:
        return UI_DRAW_SWITCH_UNKNOWN;
    }
}

/**
 * @brief 综合快照状态、有效标志及量程判断温度能否显示。
 * EN: Combine snapshot status, validity flags and range to determine displayable temperature.
 */
uint8_t ui_model_ntc_valid(const ui_model_t *model)
{
    const app_sensor_ntc_t *ntc;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if (model == 0)
    {
        return APP_DISABLED;
    }

    ntc = &model->sensor.ntc;

    return ((model->sensor_status == STATUS_OK) && (ntc->has_value == APP_ENABLED) &&
               (ntc->valid == APP_ENABLED) && (ntc->last_status == STATUS_OK) &&
               (ntc->temperature_decic <= 1000U))
               ? APP_ENABLED
               : APP_DISABLED;
}

/**
 * @brief 按数据可用性及 APP 报警生成总灯颜色，不重新累计故障次数。
 * EN: Derive health from data availability and APP alarms without recounting failures.
 */
static ui_draw_health_t ui_model_health(const ui_model_t *model)
{
    uint8_t i;

    if (model->sensor_status != STATUS_OK)
    {
        return UI_DRAW_HEALTH_WARNING;
    }

    /*
     * 只消费APP报警，不在UI累计失败次数。
     * EN: Consume APP alarm state; do not accumulate another failure counter in the UI.
     */
    for (i = 0U; i < APP_INA_COUNT; ++i)
    {
        if (model->sensor.ina[i].alarm_active != APP_DISABLED)
        {
            return UI_DRAW_HEALTH_ERROR;
        }
    }

    /*
     * 在已检查 INA 报警之后，再将温度无效或尚未就绪显示为黄色。
     * 这样同一有效快照中的红色设备报警不会被普通等待状态覆盖。
     * EN: After checking INA alarms, map unavailable temperature to warning. A device alarm in
     *     an available snapshot therefore takes priority over ordinary waiting.
     */
    if (ui_model_ntc_valid(model) != APP_ENABLED)
    {
        return UI_DRAW_HEALTH_WARNING;
    }

    for (i = 0U; i < APP_INA_COUNT; ++i)
    {
        if (model->sensor.ina[i].last_status != STATUS_OK)
        {
            return UI_DRAW_HEALTH_WARNING;
        }
    }

    /*
     * 即使设备级最近通信成功，也逐路确认已有有效采样；全部满足后才显示正常。
     * EN: Even when device communication succeeded, require valid data for every port before
     *     returning normal health.
     */
    for (i = 0U; i < APP_PORT_COUNT; ++i)
    {
        const app_sensor_port_t *port = &model->sensor.ports[i];

        if ((port->has_value != APP_ENABLED) || (port->valid != APP_ENABLED) ||
            (port->last_status != STATUS_OK))
        {
            return UI_DRAW_HEALTH_WARNING;
        }
    }

    return UI_DRAW_HEALTH_NORMAL;
}

/**
 * @brief 从同一份模型生成拥有字符串的公共显示内容，成功后整体提交。
 * EN: Build shared display content with owned strings from one model and commit it on success.
 */
status_t ui_model_prepare_statusbar(const ui_model_t *model, ui_draw_statusbar_content_t *content)
{
    ui_draw_statusbar_content_t value = { .audio_state = UI_DRAW_SWITCH_UNKNOWN,
        .sd_state = UI_DRAW_SWITCH_UNKNOWN,
        .fan_state = UI_DRAW_SWITCH_UNKNOWN,
        .health = UI_DRAW_HEALTH_WARNING,
        .fan_text = "--%",
        .temperature_text = "--" UI_TEXT_CELSIUS_UTF8,
        .temperature_level = UI_DRAW_TEMPERATURE_LEVEL_EMPTY };

    uint8_t fan_percent = 0U;
    uint8_t fan_valid = APP_DISABLED;
    uint16_t temperature_decic;
    int written;

    /*
     * 检查参数及前置状态。
     * EN: Validate arguments and required state.
     */
    if ((model == 0) || (content == 0))
    {
        return STATUS_INVALID_PARAM;
    }

    /*
     * 所有显示字段先写局部 value。中途格式化失败时保留调用方原有输出，
     * 完整准备成功后才整体赋值给 content。
     * EN: Build every field in local value so formatting errors preserve caller output; commit
     *     content only after complete preparation.
     */
    value.health = ui_model_health(model);

    if (model->control_status == STATUS_OK)
    {
        value.audio_state = ui_model_switch_state(model->control.audio_state);

        value.sd_state = ui_model_switch_state(model->control.sd_state);

        /*
         * OFF/MAX时CCR可能保留旧值，
         * 必须根据实际输出模式确定有效百分比。
         * EN: OFF and MAX may retain an old CCR value. Derive the visible percentage from the
         *     actual output mode.
         */
        switch (model->control.fan_output_state)
        {
        case FAN_OFF:
            fan_percent = 0U;
            fan_valid = APP_ENABLED;
            break;

        case FAN_MAX:
            fan_percent = 100U;
            fan_valid = APP_ENABLED;
            break;

        case FAN_PWM:
            if (model->control.fan_pwm_percent <= 100U)
            {
                fan_percent = model->control.fan_pwm_percent;

                fan_valid = APP_ENABLED;
            }
            break;

        default:
            break;
        }
    }

    if (fan_valid == APP_ENABLED)
    {
        written =
            snprintf(value.fan_text, sizeof(value.fan_text), "%u%%", (unsigned int)fan_percent);

        if ((written < 0) || ((size_t)written >= sizeof(value.fan_text)))
        {
            return STATUS_INVALID_PARAM;
        }

        value.fan_state = (fan_percent == 0U) ? UI_DRAW_SWITCH_OFF : UI_DRAW_SWITCH_ON;
    }

    if (ui_model_ntc_valid(model) == APP_ENABLED)
    {
        temperature_decic = model->sensor.ntc.temperature_decic;

        /*
         * 每100个0.1°C对应10°C。
         * 0～9.9°C为1格，90～100°C最多10格。
         * EN: Each 100 deci-degrees equals 10 degrees Celsius. Show one segment for 0-9.9 C and
         *     cap 90-100 C at ten segments.
         */
        value.temperature_level = (uint8_t)(temperature_decic / 100U + 1U);

        if (value.temperature_level > UI_DRAW_TEMPERATURE_LEVEL_MAX)
        {
            value.temperature_level = UI_DRAW_TEMPERATURE_LEVEL_MAX;
        }

        written = snprintf(value.temperature_text,
            sizeof(value.temperature_text),
            "%u.%u" UI_TEXT_CELSIUS_UTF8,
            (unsigned int)(temperature_decic / 10U),
            (unsigned int)(temperature_decic % 10U));

        if ((written < 0) || ((size_t)written >= sizeof(value.temperature_text)))
        {
            return STATUS_INVALID_PARAM;
        }
    }

    *content = value;

    return STATUS_OK;
}