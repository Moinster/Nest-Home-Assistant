# Plan

Started 2026-11-27. Target: "full" build (option 2 below).

## Goal

Nest Learning Thermostat Gen 2 (02A) on its stock backplate, powered by a 24 V AC
transformer on Rh/Rc + C (see the 2026-11-28 decision below), acting as a Home Assistant
device. The powered backplate keeps the Nest running full time to control things around the
house through HA, and keeps its sensors (SHT20 temperature/humidity; proximity and light
apparently too) available so the Nest also serves as an HA temperature/humidity sensor:

- Sensors to HA: temperature, humidity, motion/occupancy, ambient light.
- Controls from HA's point of view: ring rotation, click, long-press as events; the
  display shows HA state (e.g. selected light + brightness, volume).

## Two approaches

1. **Quick**: self-host the NoLongerEvil server (there is an HA add-on / self-hosted mode
   in their installer), then bridge its Nest-API copy to HA. Keeps Nest's own UI and
   thermostat logic. Good fallback; does not give us the ring as a general controller.
2. **Full (target)**: keep NoLongerEvil's x-loader/U-Boot/kernel, stop Nest's own app, and
   run our own `nest-ha` app that:
   - reads backplate sensors over UART, plus motion, light, ring and click inputs
   - draws its own screen (LVGL on the framebuffer)
   - publishes to HA over MQTT with auto-discovery
   - uses ring/click to control HA entities

**Hardware: stock backplate on 24 V AC (decided 2026-11-28).** The ESP32 base described
next was the 2026-11-27 plan and is now parked as a later option.

*Parked:* ESP32 "smart base" replaces the Nest backplate.
See [04-smart-base.md](04-smart-base.md). The display unit keeps our Linux app for UI +
ring/click + its own sensors; the ESP32 base supplies power, extra sensors (SHT4x,
LD2410 mmWave, lux) via ESPHome, and a serial link to the display using our own protocol.
This avoids decoding Nest's backplate protocol.

Option 1 can be used temporarily after flashing to confirm the device still reads sensors
correctly before we kill Nest's app.

## Steps

1. **Bench test before flashing** ([01-bench-test.md](01-bench-test.md)) — Brian.
   Decides the hardware design (does the backplate need its own power?).
2. **Flashing setup** ([02-flashing.md](02-flashing.md)). Ubuntu live USB preferred.
3. **Flash NoLongerEvil** with root access enabled; confirm Wi-Fi + SSH.
4. **On-device exploration + custom app** ([03-toolchain.md](03-toolchain.md)):
   a. Over SSH, inventory the device (see "Exploration checklist" in
      [hardware.md](hardware.md)): which UART is the backplate, input devices, ALS path,
      framebuffer format, how Nest's app is started.
   b. Sniff/decode the backplate UART protocol (Nest's app talks to it; we can observe it
      or read prior research) and implement the `nest` backend.
   c. MQTT + discovery (already written, testable with `--backend sim`).
   d. UI with LVGL on `/dev/fb0`.
4e. **Smart base**: map the 20-pin connector (Brian, multimeter + logic analyzer), pick
   parts, bring up ESPHome on the ESP32, then define the base ↔ display serial protocol.
5. **HA side**: install Mosquitto broker add-on + MQTT integration, then dashboards and
   automations that map ring events to lights/volume.

## Open questions

- Does the display unit run happily on USB with no backplate? (bench test A)
- 20-pin connector pinout, logic level (1.8 V vs 3.3 V) and which pin carries power.
- Where exactly is the temp/humidity sensor: backplate or display unit? (step 1 + 4a)
- Wi-Fi: Gen 2 is 2.4 GHz only and probably needs WPA2 (not WPA3-only). Check the home
  network has a compatible SSID before step 3.
- Does the battery charge and stay healthy on permanent USB power with no backplate power?

## Decisions log

- 2026-11-28: **Stock backplate first, ESP32 later.** Brian will run the Nest on its own
  backplate powered by a 24 V AC transformer on Rh + C, flash NoLongerEvil, and build the
  custom interface on that. The ESP32 base is parked. Consequence: temp/humidity come from
  the backplate's SHT20 via its STM32, so decoding the display ↔ backplate serial protocol
  is back in scope (observe Nest's app traffic over SSH before replacing it).

- 2026-11-27: Hardware option A: ESP32 smart base replaces the backplate. Phase 1 power is
  the display's own micro-USB + ESP32 from the same 5 V supply (shared ground only);
  powering through the 20-pin connector waits until it's mapped.

- 2026-11-27: Fresh project. Target is option 2. App written in plain C99 with no external
  deps (own minimal MQTT client) so it builds with NoLongerEvil's 2008-era ARM toolchain
  and runs against the device's old glibc/kernel.
