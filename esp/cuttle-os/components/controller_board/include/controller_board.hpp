/*
  Name:
    controller_board.hpp - abstract hardware info for the controller PCB.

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
#include <optional>

#include "esp_err.h"

/**
 * @brief hardware abstraction for the controller board
 *
 * Defines the interface for reading sensors, and controlling common actuators.
 */
class ControllerBoard {
  public:
    /**
     * @brief default constructor.
     */
    ControllerBoard() = default;

    /**
     * @brief initialise Controller Board Hardware.
     */
    esp_err_t init();

    /**
     * @brief gets the current battery voltage
     *
     * @returns the calibrated battery voltage where the returned value is an
     * integer where the LSB represents 10mV.
     */
    std::optional<int32_t> battery_voltage();

    /**
     * @brief Sets the hardware state for an alarm.
     *
     * Typically alarming the hardware will de-power all connected devices to
     * force a reboot, and conserve power. Additionally, an alarm indicator is
     * also commonly set.
     *
     * @return ESP_OK on success.
     */
    esp_err_t alarm();

    /**
     * @brief clears the current alarm.
     *
     * This does not reset any power pins, except the network power.
     *
     * @returns ESP_OK on success.
     */
    esp_err_t clear_alarm();

    esp_err_t led_alarm(bool on);  /*< Set alarm LED */
    esp_err_t led_nav(bool on);    /*< Set nav LED */
    esp_err_t led_status(bool on); /*< Set status LED */

    esp_err_t power_nw(bool on); /*< Set network power */
    esp_err_t power_1(bool on);  /*< Set power 1 */
    esp_err_t power_2(bool on);  /*< Set power 2 */
    esp_err_t power_3(bool on);  /*< Set power 3 */
};

// Singleton instance of controller board hardware.
extern ControllerBoard hw;
