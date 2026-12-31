/*
  Name:
    v4revB.cpp - concrete implementation of the ControllerBoard interface.

  Authors:
    David Sutton <davidsutton@ausocean.org>

  License:
    Copyright (C) 2026 The Australian Ocean Lab (AusOcean).

    This file is part of CuttleOS. CuttleOS is free software: you can
    redistribute it and/or modify it under the terms of the GNU
    General Public License as published by the Free Software
    Foundation, either version 3 of the License, or (at your option)
    any later version.

    CuttleOS is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with CuttleOS in gpl.txt.  If not, see
    <http://www.gnu.org/licenses/>.
*/

#include "freertos/FreeRTOS.h" // IWYU pragma: keep

#include <cstdint>
#include <optional>

#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/projdefs.h"
#include "hal/adc_types.h"

#include "calibrator.hpp"
#include "controller_board.hpp"
#include "victron_ble.hpp"
#include "wifi_manager.hpp"

// Internal linkage for file scope definitions.
namespace {
/* Definitions for hardware pins. */
constexpr auto LED_ALARM = GPIO_NUM_5;
constexpr auto LED_NAV = GPIO_NUM_19;
constexpr auto LED_STATUS = GPIO_NUM_23;

constexpr auto POWER_NW = GPIO_NUM_18;
constexpr auto POWER_1 = GPIO_NUM_32;
constexpr auto POWER_2 = GPIO_NUM_33;
constexpr auto POWER_3 = GPIO_NUM_25;

constexpr auto BATT_ATTEN = ADC_ATTEN_DB_12;
constexpr auto BATT_ADC_UNIT = ADC_UNIT_2;
constexpr auto BATT_ADC_CHANNEL = ADC_CHANNEL_0;

// Battery ADC handle.
adc_oneshot_unit_handle_t battery_handle;

// Logging tag.
constexpr auto TAG = "v4revB";

// Helper function to initialise gpio pins.
esp_err_t init_pins()
{
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << LED_ALARM) |  //
                        (1ULL << LED_NAV) |    //
                        (1ULL << LED_STATUS) | //
                        (1ULL << POWER_NW) |   //
                        (1ULL << POWER_1) |    //
                        (1ULL << POWER_2) |    //
                        (1ULL << POWER_3),     //
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    auto err = gpio_config(&io_conf);

    return err;
}

// Helper function to check errors of repetitive tasks and store the first
// caught error.
void check_err(esp_err_t &ret, esp_err_t err, const char *action)
{
    if (err != ESP_OK) {
        if (ret == ESP_OK) {
            ret = err;
        }
        ESP_LOGE(TAG, "unable to %s: %s", action, esp_err_to_name(err));
    }
}

} // namespace

// Singleton instance of controller board hardware.
ControllerBoard hw;

esp_err_t ControllerBoard::init()
{
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
    adc_oneshot_unit_init_cfg_t init_config1 = {
        .unit_id = BATT_ADC_UNIT,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
#pragma GCC diagnostic pop

    auto err = adc_oneshot_new_unit(&init_config1, &battery_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "unable to get new adc oneshot handle for battery: %s", esp_err_to_name(err));
        return err;
    }

    adc_oneshot_chan_cfg_t config = {
        .atten = BATT_ATTEN,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    err = adc_oneshot_config_channel(battery_handle, BATT_ADC_CHANNEL, &config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "unable to configure channel: %s", esp_err_to_name(err));
        return err;
    }

    // Init victron BLE.
    err = victron_ble_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "unable to init victron BLE: %s", esp_err_to_name(err));
        return err;
    }

    // Init the calibrator.
    err = calibrator.init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "unable to init calibrator: %s", esp_err_to_name(err));
        return err;
    }

    // Init GPIO pins.
    err = init_pins();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "unable to init pins: %s", esp_err_to_name(err));
        return err;
    }

    // Startup flash.
    const auto delay = pdMS_TO_TICKS(200);
    led_alarm(true);
    led_nav(true);
    led_status(true);
    vTaskDelay(delay);
    led_alarm(false);
    led_nav(false);
    led_status(false);

    return ESP_OK;
}

std::optional<int32_t> ControllerBoard::battery_voltage()
{
    // Try getting victron data.
    auto data = victron_ble_get_data();
    if (data.has_value()) {
        ESP_LOGI(TAG, "using victron value: %d", data->battery_voltage);
    } else {
        ESP_LOGW(TAG, "falling back to ADC reading");
    }

    // Get wifi lock.
    auto lock = wifi_man.get_wifi_lock();
    auto err = wifi_man.off(lock);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "failed to turn wifi off: %s", esp_err_to_name(err));
        return std::nullopt;
    }

    constexpr auto ADC_READ_COUNT = 10; // Average 10 ADC readings.

    int raw = 0, total = 0;
    for (auto i = 0; i < ADC_READ_COUNT + 1; i++) {
        err = adc_oneshot_read(battery_handle, BATT_ADC_CHANNEL, &raw);
        if (err != ESP_OK) {
            break;
        }
        if (i == 0) {
            // Throw out first reading.
            continue;
        }
        total += raw;
    }

    auto err_wifi = wifi_man.on(lock);
    if (err_wifi != ESP_OK) {
        ESP_LOGE(TAG, "failed to turn wifi on: %s", esp_err_to_name(err_wifi));
    }
    lock.unlock();

    if (err == ESP_OK) {
        raw = total / ADC_READ_COUNT;
    } else {
        ESP_LOGE(TAG, "failed to read ADC channel 0: %s", esp_err_to_name(err));
        return std::nullopt;
    }

    if (data.has_value()) {
        ESP_LOGI(TAG, "Victron value: %d\t ADC value: %d", data->battery_voltage, raw);
        err = calibrator.new_point(data->battery_voltage, raw);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "unable to use new point in calibration: %s", esp_err_to_name(err));
        }
        return data->battery_voltage;
    } else {
        ESP_LOGI(TAG, "ADC value: %d", raw);
        return calibrator.apply(raw);
    }
}

esp_err_t ControllerBoard::alarm()
{
    esp_err_t ret = ESP_OK;
    // Turn off relays first.
    check_err(ret, power_nw(false), "turn off network power");
    check_err(ret, power_1(false), "turn off power 1");
    check_err(ret, power_2(false), "turn off power 2");
    check_err(ret, power_3(false), "turn off power 3");

    // Turn on Alarm indicator.
    check_err(ret, led_alarm(true), "turn on alarm LED");
    return ret;
}

esp_err_t ControllerBoard::clear_alarm()
{

    esp_err_t ret = ESP_OK;
    check_err(ret, power_nw(true), "turn on network power"); // Turn on network relay.
    check_err(ret, led_alarm(false), "turn off alarm LED");  // Turn off Alarm indicator.
    return ret;
}

esp_err_t ControllerBoard::led_alarm(bool on) { return gpio_set_level(LED_ALARM, on); }
esp_err_t ControllerBoard::led_nav(bool on) { return gpio_set_level(LED_NAV, on); }
esp_err_t ControllerBoard::led_status(bool on) { return gpio_set_level(LED_STATUS, on); }
esp_err_t ControllerBoard::power_nw(bool on) { return gpio_set_level(POWER_NW, on); }
esp_err_t ControllerBoard::power_1(bool on) { return gpio_set_level(POWER_1, on); }
esp_err_t ControllerBoard::power_2(bool on) { return gpio_set_level(POWER_2, on); }
esp_err_t ControllerBoard::power_3(bool on) { return gpio_set_level(POWER_3, on); }
