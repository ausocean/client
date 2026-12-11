/*
  Name:
    alarm.hpp - alarm management for CuttleOS controller.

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
 * The system alarm is a feature where power to external devices is cut, either
 * to save power in the case of a low power alarm, or to force-reset devices
 * including the networking.
 *
 * Simultaneous alarms are not supported, however, priority will be considered
 * based on the behaviour of each alarm type. A higher-priority reason
 * overwrites a lower-priority one:
 * `LOW_BATTERY > NETWORK > USER_TRIGGERED`
 */
class Alarm {
  public:
    /**
     * @brief initialise alarm.
     */
    Alarm();

    /*
     * @brief reasons for alarming.
     */
    enum REASON : uint8_t {
        NONE = 0,       /*< There is no alarm set */
        LOW_BATTERY,    /*< The battery dropped below the low voltage threshold */
        NETWORK,        /*< Too many network requests have failed */
        USER_TRIGGERED, /*< Manually triggered alarm by a user */
    };

    /**
     * @brief set alarm with a reason.
     *
     * @param[in] reason reason for setting alarm.
     */
    void set(REASON reason);

    /**
     * @brief set alarm with reason and expiration time.
     *
     * @param[in] reason reason for setting alarm.
     * @param[in] expiry when the current alarm will expire.
     */
    void set(REASON reason, int64_t expiry);

    /**
     * @brief check to see if the alarm is currently set.
     */
    bool is_set();

    /**
     * @brief clear alarm
     */
    void clear();

  private:
    /**
     * @brief Alarm state.
     */
    bool is_alarmed = 0;

    /**
     * @brief count of alarms since start.
     */
    uint8_t count = 0;

    /**
     * @brief expiry time of last set alarm in microseconds since start.
     */
    int64_t expiry = INT64_MIN;

    /**
     * @brief alarm reason.
     *
     * @see REASON
     */
    REASON reason = REASON::NONE;

    /**
     * @brief handles CuttleOS events and checks for alarm triggers.
     */
    void event_handler(void *handler_arg, esp_event_base_t base, int32_t id, void *event_data);
};
