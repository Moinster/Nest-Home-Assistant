# Nest HA

Turn a Nest Learning Thermostat **Gen 2 (model 02A)** into a Home Assistant
sensor + control hub ("Nest HA Hub").

- Reports temperature, humidity, motion/occupancy and light level to HA.
- Uses the round display, rotary ring and click as a physical controller for HA
  (lights, scenes, volume, ...).

Hardware: the display unit stays on its **stock Nest backplate, powered by a 24 V AC
transformer on Rh/Rc + C**. Keeping the backplate powered does two things:

- it keeps the Nest running full time so it can control things around the house through HA;
- it keeps the backplate's sensors available (SHT20 temperature/humidity behind the
  backplate's STM32, plus proximity and ambient light, which also appear to come through
  the backplate), so the Nest doubles as an HA temperature/humidity sensor.

The display talks to the backplate over a UART (`/dev/ttyO2`, 115200 baud); see
[docs/device-inventory.md](docs/device-inventory.md). Micro-USB is only used for bench
work and flashing. A custom **ESP32 "smart base"** that replaces the backplate is parked
as a later option ([docs/04-smart-base.md](docs/04-smart-base.md)).

Built on top of [NoLongerEvil](https://github.com/codykociemba/NoLongerEvil-Thermostat)
(custom x-loader / U-Boot / kernel flashed over the OMAP USB boot interface).

## Status

See [docs/PLAN.md](docs/PLAN.md) for the roadmap and current status.

| Step | What | Status |
|---|---|---|
| 1 | Bench test: does the backplate work on USB power only? | **Waiting on Brian** ([guide](docs/01-bench-test.md)) |
| 2 | Set up flashing (Ubuntu live USB, or WSL + usbipd) | Guide ready ([guide](docs/02-flashing.md)) |
| 3 | Flash NoLongerEvil, confirm Wi-Fi + SSH | **Done** (2026-11-29): flashed, on Wi-Fi, SSH key login works |
| 4a | On-device inventory over SSH | **Done** ([device-inventory.md](docs/device-inventory.md)) |
| 4b | Decode the backplate serial protocol | **Done** (2026-12-01): confirmed from a raw capture ([backplate-protocol.md](docs/backplate-protocol.md)) |
| 4c | Backplate driver on the Nest | **Tested on the device** (2026-12-01): temperature, humidity, occupancy and ring events reached HA |
| 4d | Screen UI (LVGL): home + HA entity carousel, ring control | Built and tested on the PC with screenshots ([ui.md](docs/ui.md)); HA blueprint written, not imported yet. Not run on the Nest yet |
| 4 | Cross toolchain + custom app (sensors, MQTT, then UI) | Toolchain ready; app builds for ARM and works in sim mode ([guide](docs/03-toolchain.md)) |
| 4e | ESP32 smart base: map 20-pin connector, parts, ESPHome | Parked (stock backplate on 24 V AC chosen 2026-11-28) |
| 5 | HA side: MQTT broker, entities, dashboards, automations | Mosquitto + MQTT integration set up; sim app verified end-to-end in HA (2026-11-27) |

## Layout

```
docs/          Plan, hardware notes, step-by-step guides
app/           nest-ha: the on-device Linux app (C; only dependency is vendored LVGL)
ha/           Home Assistant blueprint for the screen UI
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
./scripts/test.sh         # host build + protocol/driver unit tests inside Docker
```
