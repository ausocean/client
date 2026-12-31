/*
  Name:
    calibrator.cpp - calibration logic and storage.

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

#include "calibrator.hpp"

#include <cmath>

#include "esp_log.h"

#include "nvs_flash.h"

// Logging tag.
static constexpr auto TAG = "calibrator";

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
