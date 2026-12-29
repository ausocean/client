/*
  Name:
    netsender-helpers.hpp - Helper functions for NetSender implementation.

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
#include <mutex>
#include <optional>

#include "netsender.hpp"
#include "netsender_vars.hpp"

/**
 * @brief Callback for NetSender to parse a JSON variable response and update device state.
 *
 * Extracts the device ID and registered variables from @p var_resp. If the varsum (`vs`)
 * has changed, updates the shared variable state in a thread-safe manner and persists
 * the new state to NVS.
 *
 * @param[in] var_resp Null-terminated JSON string containing the variable response.
 * @return
 *      - ESP_OK: Variables parsed and saved, or varsum was unchanged.
 *      - ESP_FAIL: Failed to extract the device ID from @p var_resp.
 *      - Other esp_err_t: NVS write failure.
 */
esp_err_t parse_vars(const char *var_resp);

/**
 * @brief Loads previously saved device variables from NVS into the shared state.
 *
 * Thread-safely updates the internal variable state if stored values are found.
 *
 * @return The stored varsum (`vs`) if variables were loaded successfully, or
 *         `std::nullopt` if no variables exist in NVS.
 */
std::optional<int32_t> load_stored_vars();

/**
 * @brief Callback for NetSender to apply updated system configuration.
 *
 * Applies the WiFi credentials provided in @p config.
 *
 * @param[in] config Pointer to the NetSender configuration structure.
 * @return ESP_OK on success, or an error code from `wifi_set_credentials()`.
 */
esp_err_t config_callback(netsender_configuration_t *config);

/**
 * @brief Reads the current battery voltage from the controller board hardware.
 *
 * @return Battery voltage reading from the hardware pin, or `std::nullopt` if
 *         the reading failed.
 */
std::optional<long long> read_battery_pin();

/**
 * @brief returns a read only copy of the current netsender variables.
 *
 * @return A copy of the current variable state.
 */
std::optional<netsender::device_var_state_t> get_vars();

/**
 * @brief network hook to get a lock on the network resource.
 *
 * @return a unique lock to verify ownership of the current network lock.
 */
std::optional<std::unique_lock<std::mutex>> get_network_lock();
