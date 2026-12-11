/*
  Name:
    ns_alarm.cpp - alarm management for NetSender clients.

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

#include "include/ns_alarm.hpp"

#include <mutex>

#include "esp_err.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"

Alarm ns_alarm;

// Logging Tag.
constexpr auto TAG = "Alarm";

Alarm::Alarm() {}

void Alarm::init()
{
    if (this->transient_timer_handle != nullptr) return;

    // Create transient timer.
    esp_timer_create_args_t transient_timer_args = {
        .callback = transient_alarm_callback,
        .arg = this,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "transient_timer",
        .skip_unhandled_events = false,
    };
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_create(&transient_timer_args, &this->transient_timer_handle));

    // Create restart timer.
    esp_timer_create_args_t restart_timer_args = {
        .callback = restart_alarm_callback,
        .arg = this,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "restart_timer",
        .skip_unhandled_events = false,
    };
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_create(&restart_timer_args, &this->restart_timer_handle));
}

void Alarm::set(const bool transient)
{
    std::scoped_lock<std::mutex> lock(this->mu);

    // Increment alarm count.
    this->count++;

    // Handle new alarm.
    if (!this->is_alarmed) {
        this->is_alarmed = true;
        this->is_transient = transient;
        this->start_restart_timer();
        if (transient) this->start_transient_timer();
        return;
    }

    if (this->is_transient && !transient) {
        // Only overwrite transient alarms. We don't want a transient alarm to
        // overwrite a non-transient alarm, which then results in an early
        // clear.
        this->is_transient = false;

        // Stop the transient timer from calling an early clear.
        esp_timer_stop(transient_timer_handle);
    }
}

void Alarm::clear()
{
    std::scoped_lock<std::mutex> lock(this->mu);
    clear_locked();
}

bool Alarm::alarmed() const
{
    std::scoped_lock<std::mutex> lock(this->mu);
    return this->is_alarmed;
}

bool Alarm::transient() const
{
    std::scoped_lock<std::mutex> lock(this->mu);
    return this->is_transient;
}

uint8_t Alarm::alarm_count() const
{
    std::scoped_lock<std::mutex> lock(this->mu);
    return this->count;
}

void Alarm::clear_locked()
{
    this->is_alarmed = false;
    this->is_transient = false;
    esp_timer_stop(restart_timer_handle);
    esp_timer_stop(transient_timer_handle);
}

void Alarm::transient_alarm_callback(void *arg)
{
    auto a = static_cast<Alarm *>(arg);

    std::scoped_lock<std::mutex> lock(a->mu);

    // If a new timer has been started (timer is active), than don't clear.
    if (!a->is_transient || esp_timer_is_active(a->transient_timer_handle)) return;

    a->clear_locked();
}

void Alarm::start_transient_timer()
{
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_start_once(this->transient_timer_handle, this->alarm_period * 1'000'000));
}

void Alarm::restart_alarm_callback(void *arg)
{
    auto a = static_cast<Alarm *>(arg);
    std::scoped_lock<std::mutex> lock(a->mu);
    if (!a->is_alarmed) return;

    ESP_LOGE(TAG, "auto restart time exceeded in alarm, forcing reboot");
    esp_restart();
}

void Alarm::start_restart_timer()
{
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_start_once(this->restart_timer_handle, this->auto_restart * 1'000'000));
}
