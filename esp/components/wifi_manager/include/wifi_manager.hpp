/*
  Name:
    wifi_manager.hpp - wifi management for ESP devices.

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

#include "esp_err.h"
#include "esp_event_base.h"

// Declare event base for the wifi manager.
ESP_EVENT_DECLARE_BASE(WIFI_MANAGER_EVENT);

// Forward declare class.
class WifiManager;

// WiFi Manager singleton.
extern WifiManager wifi_man;

/**
 * @brief wifi management for configuring, initialising, and synchronising.
 */
class WifiManager {
  public:
    /**
     * @brief event IDs for wifi_manager events.
     */
    enum event_id : uint8_t {
        WIFI_FAILED, /* WiFi has failed to connect */
    };

    /**
     * @brief Initialises WiFi
     *
     * @returns err
     */
    esp_err_t init();

    /**
     * @brief waits to get ownership of the lock before performing actions.
     */
    std::unique_lock<std::mutex> get_wifi_lock();

    /**
     * @brief turns off WiFi.
     *
     * wifi_off can be used to turn off wifi, and prevent reconnections. This can be
     * used to temporarily disable wifi whilst making an ADC reading.
     *
     * @returns err
     */
    esp_err_t off(std::unique_lock<std::mutex> &lock);

    /**
     * @brief turns on and reconnects WiFi.
     *
     * wifi_on can be used to turn on wifi after it has been previously configured
     * using init_wifi.
     *
     * @returns err
     */
    esp_err_t on(std::unique_lock<std::mutex> &lock);

    /**
     * @brief sets ssid and password for WiFi connections
     *
     * uses a comma separated ssid and pass (<SSID>,<PASS>)
     *
     * @returns err
     */
    esp_err_t set_credentials(std::unique_lock<std::mutex> &lock, const char *credentials);

  private:
    /**
     * @brief mutex for wifi syncing.
     *
     * Callers can only perform actions if they own the lock.
     */
    mutable std::mutex mu;
};
