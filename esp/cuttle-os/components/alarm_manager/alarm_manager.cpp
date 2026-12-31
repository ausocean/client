/*
  Name:
    alarm_manager.cpp - alarm management for CuttleOS.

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

#include "alarm_manager.hpp"
#include "freertos/FreeRTOS.h" // IWYU pragma: keep

#include <mutex>

#include "esp_err.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/projdefs.h"
#include "freertos/task.h"

// Singleton.
AlarmManager alarm_manager;

// Logging Tag.
static constexpr auto TAG = "AlarmManager";

// Alarm names for logging.
static constexpr auto NAME_ALARM = "alarm";
static constexpr auto NAME_RESTART = "auto restart";

AlarmManager::AlarmManager() {}

AlarmManager::~AlarmManager()
{
    std::scoped_lock<std::mutex> lock(this->mu);

    if (this->alarm_timer != nullptr) {
        esp_timer_stop(this->alarm_timer);
        esp_timer_delete(this->alarm_timer);
        this->alarm_timer = nullptr;
    }

    if (this->restart_timer != nullptr) {
        esp_timer_stop(this->restart_timer);
        esp_timer_delete(this->restart_timer);
        this->restart_timer = nullptr;
    }
}

esp_err_t AlarmManager::init()
{
    if (this->alarm_timer != nullptr) return ESP_OK;

    // Create alarm timer.
    esp_timer_create_args_t alarm_timer_args = {
        .callback = transient_alarm_callback,
        .arg = this,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "transient_timer",
        .skip_unhandled_events = false,
    };
    auto err = esp_timer_create(&alarm_timer_args, &this->alarm_timer);
    if (err != ESP_OK) {
        this->alarm_timer = nullptr;
        ESP_LOGE(TAG, "failed creating alarm timer: %s", esp_err_to_name(err));
        return err;
    }

    // Create restart timer.
    esp_timer_create_args_t restart_timer_args = {
        .callback = restart_alarm_callback,
        .arg = this,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "restart_timer",
        .skip_unhandled_events = false,
    };
    err = esp_timer_create(&restart_timer_args, &this->restart_timer);
    if (err != ESP_OK) {
        esp_timer_delete(alarm_timer);
        this->alarm_timer = nullptr;
        this->restart_timer = nullptr;
        ESP_LOGE(TAG, "failed creating restart timer: %s", esp_err_to_name(err));
        return err;
    }

    return ESP_OK;
}

AlarmManager::State AlarmManager::get_state() const
{
    std::scoped_lock<std::mutex> lock(this->mu);
    return this->state;
}

uint32_t AlarmManager::get_count() const
{
    std::scoped_lock<std::mutex> lock(this->mu);
    return this->count;
}

esp_err_t AlarmManager::low_voltage()
{
    std::scoped_lock<std::mutex> lock(this->mu);

    // Prevent calls before init.
    if (this->alarm_timer == nullptr || this->restart_timer == nullptr) {
        ESP_LOGW(TAG, "timers not both initialised, ensure init() has been called before triggering alarm");
        return ESP_ERR_INVALID_STATE;
    }

    switch (state) {
    case State::Normal: {
        // Validate that neither timer is currently running.
        if (esp_timer_is_active(this->alarm_timer) || esp_timer_is_active(this->restart_timer)) {
            ESP_LOGE(TAG, "timer currently running whilst alarm in normal mode");
            esp_timer_stop(this->alarm_timer);
            esp_timer_stop(this->restart_timer);
        }

        // Start auto restart timer.
        start_timer_or_restart(this->restart_timer, this->auto_restart, NAME_RESTART);

        this->count++;                   // Increment alarm count.
        this->state = State::LowVoltage; // Transition to low voltage state.
        break;
    }
    case State::Transient: {
        if (!esp_timer_is_active(this->restart_timer)) {
            ESP_LOGW(TAG, "restart timer not running in transient state, starting now");
            start_timer_or_restart(this->restart_timer, this->auto_restart, NAME_RESTART);
        }

        this->count++;
        this->state = State::Both;
        break;
    }
    case State::LowVoltage:
    case State::Both:
        // We are already in low voltage alarm, just warn about a duplicate call.
        ESP_LOGW(TAG, "low voltage alarm already triggered");
        break;
    default:
        ESP_LOGE(TAG, "invalid alarm state: %d", static_cast<int>(this->state));
        return ESP_ERR_INVALID_STATE;
    }

    return ESP_OK;
}

esp_err_t AlarmManager::recovery_voltage()
{
    std::scoped_lock<std::mutex> lock(this->mu);

    // Prevent calls before init.
    if (this->alarm_timer == nullptr || this->restart_timer == nullptr) {
        ESP_LOGW(TAG, "timers not both initialised, ensure init() has been called before triggering alarm");
        return ESP_ERR_INVALID_STATE;
    }

    switch (state) {
    case State::LowVoltage:
        if (esp_timer_is_active(this->restart_timer)) {
            esp_timer_stop(this->restart_timer);
        } else {
            ESP_LOGW(TAG, "auto restart timer not active in low voltage alarm");
        }

        if (esp_timer_is_active(this->alarm_timer)) {
            ESP_LOGW(TAG, "alarm timer active in low voltage alarm");
            esp_timer_stop(this->alarm_timer);
        }

        this->state = State::Normal;
        break;
    case State::Both:
        // Don't touch the timers, because we don't know which alarm started
        // the restart timer.
        this->state = State::Transient;
        break;
    case State::Normal:
    case State::Transient:
        // Do nothing.
        break;
    default:
        ESP_LOGE(TAG, "invalid alarm state: %d", static_cast<int>(this->state));
        return ESP_ERR_INVALID_STATE;
    }

    return ESP_OK;
}

esp_err_t AlarmManager::network_failure()
{
    std::unique_lock<std::mutex> lock(this->mu);

    // Prevent calls before init.
    if (this->alarm_timer == nullptr || this->restart_timer == nullptr) {
        ESP_LOGW(TAG, "timers not both initialised, ensure init() has been called before triggering alarm");
        return ESP_ERR_INVALID_STATE;
    }

    return trigger_transient_alarm(lock, TimerPolicy::Continue);
}

esp_err_t AlarmManager::user_alarm()
{
    std::unique_lock<std::mutex> lock(this->mu);

    // Prevent calls before init.
    if (this->alarm_timer == nullptr || this->restart_timer == nullptr) {
        ESP_LOGW(TAG, "timers not both initialised, ensure init() has been called before triggering alarm");
        return ESP_ERR_INVALID_STATE;
    }

    return trigger_transient_alarm(lock, TimerPolicy::Restart);
}

esp_err_t AlarmManager::trigger_transient_alarm(std::unique_lock<std::mutex> &lock, TimerPolicy policy)
{
    if (!lock.owns_lock()) {
        ESP_LOGE(TAG, "caller to trigger_transient_alarm does not own the lock on the mutex");
        return ESP_ERR_NOT_ALLOWED;
    }

    switch (state) {
    case State::Normal:
        if (esp_timer_is_active(this->restart_timer)) {
            ESP_LOGW(TAG, "auto restart timer is active in normal state, restarting now");
            esp_timer_stop(this->restart_timer);
        }
        start_timer_or_restart(this->restart_timer, this->auto_restart, NAME_RESTART);

        if (esp_timer_is_active(this->alarm_timer)) {
            ESP_LOGW(TAG, "alarm timer active in normal state, restarting now");
            esp_timer_stop(this->alarm_timer);
        }
        start_timer_or_restart(this->alarm_timer, this->alarm_period, NAME_ALARM);

        this->count++;
        this->state = State::Transient;
        break;
    case State::LowVoltage:
        if (!esp_timer_is_active(this->restart_timer)) {
            ESP_LOGW(TAG, "auto restart timer not active in low voltage alarm, starting now");
            start_timer_or_restart(this->restart_timer, this->auto_restart, NAME_RESTART);
        }
        if (esp_timer_is_active(this->alarm_timer)) {
            ESP_LOGW(TAG, "alarm timer active in low voltage, stopping now");
            esp_timer_stop(this->alarm_timer);
        }
        start_timer_or_restart(this->alarm_timer, this->alarm_period, NAME_ALARM);

        this->count++;
        this->state = State::Both;
        break;
    case State::Both:
    case State::Transient:
        switch (policy) {
        case TimerPolicy::Continue:
            ESP_LOGI(TAG, "transient alarm in progress, not resetting alarm timer");
            break;
        case TimerPolicy::Restart:
            ESP_LOGI(TAG, "forcing reset of transient alarm timer");
            esp_timer_stop(this->alarm_timer);
            start_timer_or_restart(this->alarm_timer, this->alarm_period, NAME_ALARM);
            break;
        default:
            ESP_LOGE(TAG, "invalid TimerPolicy: %d", static_cast<int>(policy));
            return ESP_ERR_INVALID_ARG;
        }
        break;
    default:
        ESP_LOGE(TAG, "invalid alarm state: %d", static_cast<int>(this->state));
        return ESP_ERR_INVALID_STATE;
    }

    return ESP_OK;
}

void AlarmManager::transient_alarm_callback(void *arg)
{
    auto *self = static_cast<AlarmManager *>(arg);
    std::scoped_lock<std::mutex> lock(self->mu);

    switch (self->state) {
    case State::Transient:
        if (esp_timer_is_active(self->restart_timer)) {
            esp_timer_stop(self->restart_timer);
        }
        self->state = State::Normal;
        break;
    case State::Both:
        // Low voltage alarm is still active; keep restart_timer running.
        self->state = State::LowVoltage;
        break;
    default:
        ESP_LOGW(TAG, "transient alarm callback fired in unexpected state: %d", static_cast<int>(self->state));
        break;
    }
}

void AlarmManager::restart_alarm_callback(void *arg)
{
    auto *self = static_cast<AlarmManager *>(arg);
    ESP_LOGW(TAG, "auto restart timeout expired, restarting");

    if (self->restart_fn != nullptr) {
        self->restart_fn();
    } else {
        esp_restart();
    }
}

static void start_timer_or_restart(esp_timer_handle_t timer, uint64_t timeout_us, const char *name)
{
    constexpr auto TIMER_RETRIES = 5;
    for (int attempt = 0; attempt < TIMER_RETRIES; ++attempt) {
        esp_err_t err = esp_timer_start_once(timer, timeout_us);
        if (err == ESP_OK) {
            return;
        }
        ESP_LOGW(TAG, "failed to start %s timer (err=%s), attempt %d/%d", name, esp_err_to_name(err), attempt + 1,
                 TIMER_RETRIES);
        if (err == ESP_ERR_INVALID_STATE) {
            esp_timer_stop(timer);
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    ESP_LOGE(TAG, "unable to start %s timer, restarting now", name);
    esp_restart();
}
