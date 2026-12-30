/*
  Name:
    cuttle-os.cpp - NetSender implementation for AusOcean controllers.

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

#include <esp_log.h>

#include "esp_err.h"
#include "esp_event.h"
#include "freertos/idf_additions.h"
#include "freertos/projdefs.h"

#include "controller_board.hpp"
#include "events.hpp"
#include "include/netsender_helpers.hpp"
#include "include/netsender_vars.hpp"
#include "netsender.hpp"
#include "ns_alarm.hpp"
#include "portmacro.h"
#include "wifi_manager.hpp"

// Make the app c++ compatible.
extern "C" {
void app_main();
}

static constexpr auto CUTTLE_OS_VERSION = "0.1.0";

// Logging tag.
static constexpr auto LOG_TAG = "CuttleOS";

// NetSender instance.
static Netsender ns;

void app_main(void)
{
    ESP_LOGI(LOG_TAG, "CuttleOS Version: %s", CUTTLE_OS_VERSION);
    ESP_LOGI(LOG_TAG, "ICD Version: %s", netsender::ICD_VERSION);
    ESP_LOGI(LOG_TAG, "NetSender Version: %s", NETSENDER_VERSION);

    ESP_LOGD(LOG_TAG, "Initialising WiFi manager");
    ESP_ERROR_CHECK(wifi_man.init());
    // Get wifi lock.
    auto lock = wifi_man.get_wifi_lock();
    auto err = wifi_man.set_credentials(lock, ns.get_wifi_credentials());
    if (err != ESP_OK) {
        ESP_LOGW(LOG_TAG, "unable to set wifi credentials: %d", esp_err_to_name(err));
    }
    lock.unlock();

    ESP_LOGD(LOG_TAG, "Initialising Event Bus");
    ESP_ERROR_CHECK(init_events());

    ESP_LOGD(LOG_TAG, "Initialising HW");
    ESP_ERROR_CHECK(hw.init());

    ESP_LOGD(LOG_TAG, "Initialising Alarm");
    ns_alarm.init();

    ESP_LOGI(LOG_TAG, "CuttleOS Initialised");

    ESP_ERROR_CHECK(ns.register_variable_parser(parse_vars));
    ESP_ERROR_CHECK(ns.register_config_callback(config_callback));
    ns.register_network_hook(get_network_lock);

    // Load stored variables.
    auto vs = load_stored_vars();
    if (!vs.has_value()) {
        ESP_LOGW(LOG_TAG, "No varsum loaded from stored vars");
    } else {
        ns.set_varsum(vs.value());
    }

    // Register Battery Pin.
    char pin_name[4] = "X3";
    ns.register_input(pin_name, read_battery_pin);

    // Start NetSender Task.
    ns.start();

    std::optional<netsender::device_var_state_t> vars;
    while (true) {
        vars = get_vars();
        if (!vars.has_value()) {
            ESP_LOGE(LOG_TAG, "unable to get vars");
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }
        ns_alarm.alarm_period = vars->AlarmPeriod;
        ns_alarm.auto_restart = vars->AutoRestart;

        // Check the battery voltage.
        auto voltage = hw.battery_voltage();
        if (!voltage.has_value()) {
            ESP_LOGW(LOG_TAG, "hardware battery voltage returned no value");
        } else if (voltage <= vars->AlarmVoltage) {
            ESP_LOGI(LOG_TAG, "voltage dropped below alarm voltage, alarming");
            ns_alarm.set(false);
        } else if (voltage > vars->AlarmRecoveryVoltage) {
            ESP_LOGI(LOG_TAG, "voltage rose above recovery voltage, clearing alarm");
            ns_alarm.clear();
        }

        vTaskDelay(pdMS_TO_TICKS(30'000));
    }
}
