/*
  Name:
    alarm.cpp - alarm management for CuttleOS controller.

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

#include "alarm.hpp"

#include <cstdint>
#include <mutex>

#include "esp_log.h"
#include "esp_timer.h"

#include "events.hpp"
#include "netsender_helpers.hpp"
#include "netsender_vars.hpp"

// Logging Tag.
constexpr auto TAG = "Alarm";

Alarm::Alarm() {}

void Alarm::set(REASON reason)
{
    if (this->is_alarmed) {
        // Check alarm priority.
        if (reason == REASON::NONE) {
            // This doesn't make sense, warn but continue.
            ESP_LOGW(TAG, "Reason 'NONE' passed to alarm set");
        } else if (reason < this->reason) {
            ESP_LOGI(TAG, "Alarm reason overwritten by higher priority, old: %d, new: %d", this->reason, reason);
        } else {
            ESP_LOGI(TAG, "Alarm already triggered, not being overwritten by lower priority reason");
            return;
        }
    }
    this->is_alarmed = true;  // Set alarm.
    this->reason = reason;    // Set the alarm reason.
    this->expiry = INT64_MAX; // Set the expiry to MAX (unused).
    this->count++;
}

void Alarm::set(REASON reason, int64_t expiry)
{
    if (this->is_alarmed) {
        // Check alarm priority.
        if (reason == REASON::NONE) {
            // This doesn't make sense, warn but continue.
            ESP_LOGW(TAG, "Reason 'NONE' passed to alarm set");
        } else if (reason < this->reason) {
            ESP_LOGI(TAG, "Alarm reason overwritten by higher priority, old: %d, new: %d", this->reason, reason);
        } else {
            ESP_LOGI(TAG, "Alarm already triggered, not being overwritten by lower priority reason");
            return;
        }
    }
    this->is_alarmed = true; // Set alarm.
    this->reason = reason;   // Set the alarm reason.

    // Ensure the expiry is in the future.
    auto now = esp_timer_get_time();
    if (expiry <= now) {
        constexpr auto default_timeout = 5; // Minutes.
        expiry = now + default_timeout * 1000 * 1000 * 60;
    }
    this->expiry = expiry; // Set expiry.

    this->count++; // Increment alarm counter.
}

bool Alarm::is_set()
{
    auto now = esp_timer_get_time();
    if (now >= this->expiry) {
        this->is_alarmed = false;
        this->expiry = INT64_MIN;
    }
    return this->is_alarmed;
}

void Alarm::event_handler(void *handler_arg, esp_event_base_t base, int32_t id, void *event_data)
{
    if (base != CUTTLE_OS_EVENTS) {
        ESP_LOGW(TAG, "CutttleOS event expected, got: %d", base);
        return;
    }

    switch (id) {
    case EventID::BATT_LOW_VOLTAGE:
        // Low battery alarm doesn't time out, it only recovers once the
        // voltage recovers.
        this->set(Alarm::REASON::LOW_BATTERY);
    case EventID::BATT_VOLTAGE_RECOVERED:
        // TODO: Consider case where low battery overwrote a different alarm.
        this->clear();
    case EventID::NETWORK_FAILED: {
        auto now = esp_timer_get_time();
        auto alarm_period = 5; // 5 minutes.

        auto vars = get_vars();
        if (vars.has_value()) {
            alarm_period = vars->AlarmPeriod;
        }

        // Set the expiry to alarm_period minutes into the future.
        // expiry is set in us.
        auto expiry = now + alarm_period * 60 * 1000 * 1000;

        this->set(Alarm::REASON::NETWORK, expiry);
    }
    default:
        ESP_LOGW(TAG, "unhandled event");
    }
}

void Alarm::clear()
{
    this->is_alarmed = false; // Clear alarm.
    this->expiry = INT64_MIN; // Clear expiry.
}
