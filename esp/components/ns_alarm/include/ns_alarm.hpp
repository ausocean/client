/*
  Name:
    ns_alarm.hpp - alarm management for NetSender clients.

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

// Forward declarations.
class Alarm;

// Singleton instance of the alarm.
extern Alarm ns_alarm;

/**
 * @brief Alarm handles the state of the system alarm.
 *
 * See: docs.ausocean.org/netsender/extensions/alarm.html
 */
class Alarm {
  public:
    /**
     * @brief the configured length in seconds of a transient alarm.
     */
    uint32_t alarm_period = 5; // TODO: use kconfig default value.

    /**
     * @brief the configured length in seconds until a system reboot.
     *
     * If an alarm is in a triggered state for longer than the auto-restart
     * time, a system reboot will be requested. If the alarm condition still
     * exists after the reboot, the alarm should be re-armed.
     */
    uint32_t auto_restart = 600; // TODO: use kconfig default value.

    /**
     * @brief default constructor.
     */
    Alarm();

    /**
     * @brief set alarm.
     *
     * @param[in] transient is the alarm temporary and expire after a given time.
     */
    void set(const bool transient);

    /**
     * @brief clear alarm
     */
    void clear();

  private:
    /**
     * @brief Alarm state.
     */
    bool is_alarmed = false;

    /**
     * @brief is the alarm transient.
     */
    bool is_transient = false;

    /**
     * @brief count of alarms since start.
     */
    uint8_t count = 0;

    /**
     * @brief start time of last set alarm in microseconds since start.
     */
    int64_t started = INT64_MIN;
};
