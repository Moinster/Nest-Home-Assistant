# Plan

Started 2026-11-27. Target: "full" build (option 2 below).

## Goal

Nest Learning Thermostat Gen 2 (02A), powered from its rear USB port, no HVAC wiring,
acting as a Home Assistant device:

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
5. **HA side**: install Mosquitto broker add-on + MQTT integration, then dashboards and
   automations that map ring events to lights/volume.

## Open questions

- Does the backplate power up from the display's USB power alone? (step 1)
- Where exactly is the temp/humidity sensor: backplate or display unit? (step 1 + 4a)
- Wi-Fi: Gen 2 is 2.4 GHz only and probably needs WPA2 (not WPA3-only). Check the home
  network has a compatible SSID before step 3.
- Does the battery charge and stay healthy on permanent USB power with no backplate power?

## Decisions log

- 2026-11-27: Fresh project. Target is option 2. App written in plain C99 with no external
  deps (own minimal MQTT client) so it builds with NoLongerEvil's 2008-era ARM toolchain
  and runs against the device's old glibc/kernel.
