/*
  Name:
    events.hpp - event defininition and management for CuttleOS.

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

#include "esp_err.h"
#include "esp_event_base.h"

// CuttleOS Event base.
ESP_EVENT_DECLARE_BASE(CUTTLE_OS_EVENTS);

/**
 * @brief defines the ID of events in the system.
 */
enum EventID : int8_t {
    BATT_LOW_VOLTAGE,
    BATT_VOLTAGE_RECOVERED,
    NETWORK_FAILED,
};

/**
 * @brief initialises the system event bus.
 */
esp_err_t init_events();
