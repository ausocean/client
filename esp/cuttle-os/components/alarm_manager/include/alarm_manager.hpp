/*
  Name:
    alarm_manager.hpp - alarm management for CuttleOS.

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
#include "esp_system.h"
#include "esp_timer.h"

/**
 * @brief handles alarm state.
 */
class AlarmManager {
  public:
    /**
     * @brief enums to describe the current state.
     */
    enum class State : uint8_t {
        Normal,     /*< Alarm is not triggered */
        LowVoltage, /*< Low voltage alarm has been triggered */
        Transient,  /*< A transient alarm is active */
        Both,       /*< Both alarms are active */
    };

    uint64_t alarm_period = 0; /*< Time in microseconds for transient alarm.  */
    uint64_t auto_restart = 0; /*< Time in microseconds for auto restart. */

    /**
     * @brief Default constructor.
     */
    AlarmManager();

    /**
     * @brief Default destructor.
     */
    ~AlarmManager();

    // Rule of 5.
    AlarmManager(const AlarmManager &) = delete;
    AlarmManager &operator=(const AlarmManager &) = delete;
    AlarmManager(AlarmManager &&) = delete;
    AlarmManager &operator=(AlarmManager &&) = delete;

    /**
     * @brief initialises the alarm manager.
     *
     * @return ESP_OK on success.
     */
    esp_err_t init();

    /**
     * @brief Gets the current state of the alarm state machine.
     *
     * @return Current state.
     */
    State get_state() const;

    /**
     * @brief Get the count of alarms since last boot.
     *
     * @return Alarm count since reboot.
     */
    uint32_t get_count() const;

    /**
     * @brief battery below cutoff voltage.
     *
     * This is not a transient alarm, if the voltage does not recover, the
     * system will stay alarmed until the auto restart time exceeded. If the
     * voltage is still low after the restart, the alarm will re-enable.
     *
     * @return ESP_OK on success.
     */
    esp_err_t low_voltage();

    /**
     * @brief battery above recovery voltage.
     *
     * This clears the alarm if the current alarm is _only_ due to a low
     * voltage.
     *
     * @return ESP_OK on success.
     */
    esp_err_t recovery_voltage();

    /**
     * @brief network failures exceeded limits.
     *
     * This is a transient alarm which will clear after the configured alarm
     * period (AlarmPeriod variable).
     *
     * @return ESP_OK on success.
     */
    esp_err_t network_failure();

    /**
     * @brief alarm triggered by user.
     *
     * This is a transient alarm, @see network_failure().
     */
    esp_err_t user_alarm();

    // Restart function methods for mocking in testing.
    using RestartFn = void (*)();
    RestartFn restart_fn = esp_restart;
    inline void set_restart_handler(RestartFn fn) { this->restart_fn = fn; }

  private:
    /**
     * @brief Defines the policy for already running timers on a new alarm
     * trigger.
     */
    enum class TimerPolicy : uint8_t {
        Continue, /*< Timer continues, and is not restarted */
        Restart,  /*< Timer is restarted */
    };

    mutable std::mutex mu;                      /*< Mutex for concurrent requests. */
    esp_timer_handle_t alarm_timer = nullptr;   /*< Timer for transient alarms. */
    esp_timer_handle_t restart_timer = nullptr; /*< Timer for auto restart. */
    State state = State::Normal;                /*< Current alarm state. */
    uint32_t count = 0;                         /*< Count of alarms since restart. */

    /**
     * @brief Triggers a generic transient alarm, optionally resetting the
     * alarm timer.
     *
     * A transient alarm can be triggered by different conditions, but the
     * behaviour is similar, and bundled into this core helper. The alarm
     * timer can be optionally reset, as in the case of a user alarm. The
     * caller must first obtain a unique lock of the mutex.
     *
     * @param[in] lock A unique lock acquired by the caller. If the caller does
     * not have the lock, the call fails.
     * @param[in] reset_alarm_timer If an alarm timer is active, setting this
     * true will result in the alarm timer being reset.
     *
     * @return ESP_OK on success
     */
    esp_err_t trigger_transient_alarm(std::unique_lock<std::mutex> &lock, TimerPolicy policy);

    // Handles transient alarm timer callbacks.
    static void transient_alarm_callback(void *arg);
    // Handles auto restart timer callbacks.
    static void restart_alarm_callback(void *arg);
};

/**
 * @brief Start an alarm timer, or restart the ESP after successive
 * failures.
 *
 * Tries to start a timer with multiple reattempts with short delays
 * between attempts. If after too many retries the timer cannot be started
 * the ESP will be restarted to prevent a non-timed alarm condition which
 * could result in deadlock.
 *
 * @param[in] timer handle to timer to be started
 * @param[in] timeout_us timeout period in microseconds
 * @param[in] name name of timer to display in log messages
 */
static void start_timer_or_restart(esp_timer_handle_t timer, uint64_t timeout_us, const char *name);

// Singleton.
extern AlarmManager alarm_manager;
