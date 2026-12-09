/*
  Name:
    events.cpp - event defininition and management for CuttleOS.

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

#include "events.hpp"

#include "esp_err.h"
#include "esp_event.h"
#include "esp_event_base.h"
#include "esp_log.h"
#include "freertos/idf_additions.h"

#include "portmacro.h"
#include "wifi_manager.hpp"

// CuttleOS Event base.
ESP_EVENT_DEFINE_BASE(CUTTLE_OS_EVENTS);

static constexpr auto TAG = "Event";

/**
 * @brief handles events on the wifi_manager event bus and forwards them to the cuttle os event bus.
 */
void wifi_manager_event_loop(void *handler_arg, esp_event_base_t base, int32_t id, void *event_data)
{
    if (base != WIFI_MANAGER_EVENT) {
        ESP_LOGW(TAG, "unexpected event base (%d) expected WIFI_MANAGER_EVENT (%d)", base, WIFI_MANAGER_EVENT);
        return;
    }

    // Forward the event.
    switch (id) {
    case wifi_manager::WIFI_FAILED:
        esp_event_post(CUTTLE_OS_EVENTS, EventID::NETWORK_FAILED, nullptr, 0, portMAX_DELAY);
        break;
    default:
        ESP_LOGW(TAG, "unexpected event id: %d", id);
    }
}

esp_err_t init_events()
{
    // event loop settings.
    esp_event_loop_args_t loop_args = {
        .queue_size = 4,
        .task_name = "wifi_manager_redirect",
        .task_priority = 5,
        .task_stack_size = 2048,
        .task_core_id = tskNO_AFFINITY,
    };
    esp_event_loop_handle_t loop_handle;

    // Create event loop.
    auto err = esp_event_loop_create(&loop_args, &loop_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "unable to create event loop: %s", esp_err_to_name(err));
        return err;
    }

    // register event loop.
    return esp_event_handler_register_with(loop_handle, WIFI_MANAGER_EVENT, ESP_EVENT_ANY_ID, wifi_manager_event_loop,
                                           nullptr);
}
