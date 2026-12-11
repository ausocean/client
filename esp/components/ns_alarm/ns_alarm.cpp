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

#include <cstdint>

#include "esp_timer.h"

Alarm ns_alarm;

// Logging Tag.
constexpr auto TAG = "Alarm";

Alarm::Alarm() {}

void Alarm::set(const bool transient)
{
    this->is_alarmed = true; // Set alarm.
    if (this->is_transient) {
        // Only overwrite transient alarms. We don't want a transient alarm to
        // overwrite a non-transient alarm, which then results in an early
        // clear.
        this->is_transient = transient;
    }
    if (!this->is_alarmed) {
        // Only start the timer if the alarm isn't already set.
        this->started = esp_timer_get_time();
    }
    this->count++; // Increment the alarm counter.
}

void Alarm::clear()
{
    this->is_alarmed = false;  // Clear alarm.
    this->is_transient = true; // Logic won't overwrite a non-transient alarm.
    this->started = INT64_MIN;
}
