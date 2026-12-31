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

#include <cmath>
#include <cstdint>
#include <optional>

#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/projdefs.h"
#include "hal/adc_types.h"

#include "controller_board.hpp"
#include "nvs.h"
#include "nvs_flash.h"
#include "victron_ble.hpp"
#include "wifi_manager.hpp"

/* Definitions for hardware pins. */
static constexpr auto LED_ALARM = GPIO_NUM_5;
static constexpr auto LED_NAV = GPIO_NUM_19;
static constexpr auto LED_STATUS = GPIO_NUM_23;

static constexpr auto POWER_NW = GPIO_NUM_18;
static constexpr auto POWER_1 = GPIO_NUM_32;
static constexpr auto POWER_2 = GPIO_NUM_33;
static constexpr auto POWER_3 = GPIO_NUM_25;

// Singleton instance of controller board hardware.
ControllerBoard hw;

// Battery ADC handle.
static adc_oneshot_unit_handle_t battery_handle;

// Logging tag.
static constexpr auto TAG = "v4revB";

struct calibration_point_t {
    int32_t victron_10mv;
    int32_t raw_adc;

    bool is_empty() const { return victron_10mv == 0 && raw_adc == 0; }
};

struct calibration_data_t {
    float scalar_calibration;
    struct {
        float slope;
        float intercept;
    } linear_calibration;
    calibration_point_t low_point;
    calibration_point_t high_point;
};

/**
 * @brief Calibrates an analog reading with a victron BLE packet
 *
 * The calibrator takes values from victron readings and ADC readings at the same
 * point and generates a calibration curve. This can then be used when the victron
 * is not readable as a backup measure.
 */
class Calibrator {
  private:
    /**
     * @brief minimum distance between readings for a linear calibration (x10mV).
     */
    static constexpr auto MIN_LINEAR_CALIBRATION_DIFF = 50;

    /**
     * @brief stores the current calibration data.
     */
    calibration_data_t calibration_data;

    /**
     * @brief write the current calibration data to nvs.
     */
    esp_err_t write_calibration_to_nvs();

  public:
    static constexpr auto NVS_NAMESPACE = "calibrator";
    static constexpr auto NVS_CALIBRATION_KEY = "calibration";

    /**
     * @brief default constructor.
     */
    Calibrator();

    /**
     * @brief initialises the Calibrator.
     */
    esp_err_t init();

    /**
     * @brief takes a victron reading and ADC pair and improves the calibration.
     *
     * @param[in] victron_reading Voltage value with 10mV increments.
     * @param[in] raw_adc_reading raw value from ADC.
     *
     * @returns err
     */
    esp_err_t new_point(int32_t victron_reading, int32_t raw_adc_reading);

    /**
     * @brief calculates the actual value from the raw ADC using the current
     * calibration
     *
     * @param[in] raw_adc raw value from the ADC.
     *
     * @returns calibrated_value calibrated using the best calibration available
     * rounded to an integer where the smallest increment is 10mV.
     */
    int32_t apply(int32_t raw_adc) const;
};

// Singleton instance of calibrator.
Calibrator calibrator;

Calibrator::Calibrator() {};

esp_err_t Calibrator::init()
{
    // Initialise NVS.
    auto err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) return err;

    nvs_handle_t nvs_handle;
    err = nvs_open(Calibrator::NVS_NAMESPACE, NVS_READWRITE, &nvs_handle);
    if (err != ESP_OK) return err;

    size_t read_size = sizeof(calibration_data);
    err = nvs_get_blob(nvs_handle, Calibrator::NVS_CALIBRATION_KEY, &(this->calibration_data), &read_size);
    if (err != ESP_OK) {
        this->calibration_data = {};
        ESP_LOGI(TAG, "couldn't read calibration data from NVS: %s", esp_err_to_name(err));
    } else if (read_size != sizeof(this->calibration_data)) {
        this->calibration_data = {};
        ESP_LOGE(TAG, "read incorrect size of data from NVS");
    }

    nvs_close(nvs_handle);

    return ESP_OK;
}

esp_err_t Calibrator::write_calibration_to_nvs()
{
    nvs_handle_t nvs_handle;
    auto err = nvs_open(Calibrator::NVS_NAMESPACE, NVS_READWRITE, &nvs_handle);
    if (err != ESP_OK) return err;

    err = nvs_set_blob(nvs_handle, Calibrator::NVS_CALIBRATION_KEY, &(this->calibration_data),
                       sizeof(this->calibration_data));
    if (err == ESP_OK) err = nvs_commit(nvs_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "couldn't write calibration data to NVS: %s", esp_err_to_name(err));
    }

    nvs_close(nvs_handle);
    return err;
}

esp_err_t Calibrator::new_point(int32_t victron, int32_t raw_adc)
{
    auto changed = false;

    // We base the highest and lowest readings on the victron reading.
    if (this->calibration_data.high_point.is_empty() || this->calibration_data.low_point.is_empty()) {
        // If either reading is zero, we update both of them to the current reading.
        calibration_point_t point = {.victron_10mv = victron, .raw_adc = raw_adc};
        this->calibration_data.high_point = point;
        this->calibration_data.low_point = point;
        changed = true;
    } else if (victron > this->calibration_data.high_point.victron_10mv) {
        this->calibration_data.high_point = {
            .victron_10mv = victron,
            .raw_adc = raw_adc,
        };
        changed = true;
    } else if (victron < this->calibration_data.low_point.victron_10mv) {
        this->calibration_data.low_point = {
            .victron_10mv = victron,
            .raw_adc = raw_adc,
        };
        changed = true;
    }

    if (!changed) return ESP_OK;

    auto v_hi = this->calibration_data.high_point.victron_10mv;
    auto v_lo = this->calibration_data.low_point.victron_10mv;

    auto adc_hi = this->calibration_data.high_point.raw_adc;
    auto adc_lo = this->calibration_data.low_point.raw_adc;

    if (this->calibration_data.high_point.victron_10mv - this->calibration_data.low_point.victron_10mv <=
        Calibrator::MIN_LINEAR_CALIBRATION_DIFF) {
        // SINGLE POINT CALIBRATION.
        if (adc_hi == 0) {
            ESP_LOGE(TAG, "ADC high reading is 0, cancelling calibration");
            return ESP_FAIL;
        }
        this->calibration_data.scalar_calibration = float(v_hi) / float(adc_hi);
        ESP_LOGI(TAG, "updated scalar calibration: %d/%d = %0.2f", v_hi, adc_hi,
                 this->calibration_data.scalar_calibration);
    } else {
        // TWO POINT CALIBRATION.
        if ((adc_hi - adc_lo) == 0) {
            ESP_LOGE(TAG, "two point ADC difference is 0, cancelling calibration");
            return ESP_FAIL;
        }
        float m = float(v_hi - v_lo) / float(adc_hi - adc_lo);
        float b = v_lo - m * adc_lo;
        ESP_LOGI(TAG, "updated two-point linear calibration: m=%0.2f, b=%0.2f", m, b);
        this->calibration_data.linear_calibration = {.slope = m, .intercept = b};
    }

    return write_calibration_to_nvs();
}

int32_t Calibrator::apply(int32_t raw_adc) const
{
    auto linear = this->calibration_data.linear_calibration;
    if (linear.slope != 0) {
        return std::lround(linear.slope * raw_adc + linear.intercept);
    }

    auto scalar = this->calibration_data.scalar_calibration;
    if (scalar != 0) {
        return std::lround(scalar * raw_adc);
    }

    ESP_LOGW(TAG, "no calibration available, returning raw adc value");
    return raw_adc;
}

ControllerBoard::ControllerBoard() {}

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

esp_err_t ControllerBoard::init()
{
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
    adc_oneshot_unit_init_cfg_t init_config1 = {
        .unit_id = ADC_UNIT_2,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
#pragma GCC diagnostic pop

    auto err = adc_oneshot_new_unit(&init_config1, &battery_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "unable to get new adc oneshot handle for battery: %s", esp_err_to_name(err));
        return err;
    }

    adc_oneshot_chan_cfg_t config = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    err = adc_oneshot_config_channel(battery_handle, ADC_CHANNEL_0, &config);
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
        err = adc_oneshot_read(battery_handle, ADC_CHANNEL_0, &raw);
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

namespace {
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
