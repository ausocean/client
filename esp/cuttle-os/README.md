# CuttleOS

CuttleOS is the ESP-IDF firmware for AusOcean controller buoys (ESP32). It replaces the Arduino `temp-netsender` firmware.

## Status

Early development (not deployable). Target: feature parity with `arduino/temp-netsender`/NetSender behavior, then field testing.

## Current

- ESP-IDF app skeleton with NetSender component integration (`main/cuttle-os.cpp`).
- WiFi STA connect/reconnect, config credential updates, default-credential fallback.
- NetSender var parsing/persistence (NVS) and config callback wiring.
- Battery reading via controller board ADC + Victron BLE auto-calibration (`X3` input registered).
- Battery low/recovered events posted from main loop.
- Alarm/event scaffolding exists (`alarm.*`, `events.*`) but is not fully wired into runtime behavior.

## Parity roadmap (in order)

1. **Core control loop/state**
   - NVS-backed config/mode/boot reason/runtime state (`Normal`/`Offline`, alarm timer, alarm count, etc.).
   - Scheduled run cycle with heartbeat (first boot + offline periodic, retry/suppress-network-alarm semantics).
2. **Alarm/power safety (critical)**
   - Wire event loop + alarm handler; fix alarm state transitions.
   - Continuous/temporary alarm semantics, power/relay control, alarm pin/timer ownership.
   - `LowVoltage` raise/recover flow, service error reporting, auto-restart after `AutoRestart`.
3. **I/O + NetSender behavior**
   - Read configured inputs; support external/binary sensor pin readers.
   - Config/poll/act request flow, reconfig handling, varsum-driven var fetch/persist, normal status indication.
4. **Device outputs/indicators**
   - Nav-light pulsing (`Pulses`/`PulseWidth`/`PulseDutyCycle`/`PulseCycle`, `PulseSuppress`).
   - Status/alarm indicator behavior.
5. **Sensors/parity hardware support**
   - DHT22, DS18B20, TSL2591, GPS, and required board GPIO/power-channel mappings.
6. **Validation**
   - Bench + field tests (alarm/recovery, offline heartbeat, reboot/power-loss, sensor/NVS persistence, network failure modes).

## Notes

- Arduino timing quirks (lag compensation/blocking delay cadence) do not need 1:1 replication; behavior does.
- Behavior reference: `arduino/temp-netsender/note.md`.
