/*
  Name:
    calibrator.hpp - calibration logic and storage.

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

#pragma once

#include <cstdint>

#include "esp_err.h"

/**
 * @brief Single point relation between voltage and ADC reading.
 */
struct calibration_point_t {
    int32_t victron_10mv;
    int32_t raw_adc;

    /**
     * @brief Determines if the calibration point is empty.
     *
     * @returns true when the calibration point is zeroed.
     */
    bool is_empty() const { return victron_10mv == 0 && raw_adc == 0; }
};

/**
 * @brief Stored calibration data, including raw points, and calibration values.
 */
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
extern Calibrator calibrator;
