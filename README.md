# Nest HA

Turn a Nest Learning Thermostat **Gen 2 (model 02A)** into a USB-powered Home Assistant
sensor + control puck. It is **not** connected to HVAC.

- Reports temperature, humidity, motion/occupancy and light level to HA.
- Uses the round display, rotary ring and click as a physical controller for HA
  (lights, scenes, volume, ...).

Hardware: the display unit sits on a custom **ESP32 "smart base"** that replaces Nest's
backplate (power, extra sensors via ESPHome, serial link) — see
[docs/04-smart-base.md](docs/04-smart-base.md).

Built on top of [NoLongerEvil](https://github.com/codykociemba/NoLongerEvil-Thermostat)
(custom x-loader / U-Boot / kernel flashed over the OMAP USB boot interface).

## Status

See [docs/PLAN.md](docs/PLAN.md) for the roadmap and current status.

| Step | What | Status |
|---|---|---|
| 1 | Bench test: does the backplate work on USB power only? | **Waiting on Brian** ([guide](docs/01-bench-test.md)) |
| 2 | Set up flashing (Ubuntu live USB, or WSL + usbipd) | Guide ready ([guide](docs/02-flashing.md)) |
| 3 | Flash NoLongerEvil, confirm Wi-Fi + SSH | Guide ready (same doc) |
| 4 | Cross toolchain + custom app (sensors, MQTT, then UI) | Toolchain ready; app builds for ARM and works in sim mode ([guide](docs/03-toolchain.md)) |
| 4e | ESP32 smart base: map 20-pin connector, parts, ESPHome | Guide + starter config ready; mapping waits on Brian |
| 5 | HA side: MQTT broker, entities, dashboards, automations | Mosquitto + MQTT integration set up; sim app verified end-to-end in HA (2026-11-27) |

## Layout

```
docs/          Plan, hardware notes, step-by-step guides
app/           nest-ha: the on-device Linux app (C, no external deps)
  src/           main loop, minimal MQTT client, HA discovery, sensor backends
stand/         Parametric OpenSCAD desk stand + sensor base (draft, needs measurements)
esphome/       ESPHome config for the ESP32 smart base
toolchain/     Docker image with the same ARM toolchain NoLongerEvil uses
scripts/       Helper scripts (build, deploy over SSH)
```

## Quick start (development on the PC)

The app has a `sim` backend that fakes sensors, so the MQTT/HA side can be built and
tested before the thermostat is ever flashed:

```bash
cd app
make                      # host build
./build/nest-ha --backend sim --host <broker-ip> --user <u> --pass <p>
```

Cross-compile for the Nest:

```bash
./scripts/build-arm.sh    # builds app/build-arm/nest-ha inside Docker
```
