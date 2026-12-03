# Nest HA

Give a **Nest Learning Thermostat (2nd gen, model 02A)** a second life as a Home Assistant
wall display and controller: its own screen UI, the ring as a physical knob for your
lights and speakers, and the backplate's sensors reported to HA. No Google cloud.

| Home + weather | Forecast | Calendar | A light | Brightness |
|---|---|---|---|---|
| ![](docs/screenshots/ui/13-weather-rain.png) | ![](docs/screenshots/ui/20-forecast.png) | ![](docs/screenshots/ui/21-calendar.png) | ![](docs/screenshots/ui/03-light-on.png) | ![](docs/screenshots/ui/05-light-adjust.png) |

*(Screens from the PC simulator. The same app has run on the real Nest; see Status.)*

## Built on NoLongerEvil

This project stands on the shoulders of **[NoLongerEvil](https://github.com/codykociemba/NoLongerEvil-Thermostat)**
by Cody Kociemba and contributors. It revives Nest thermostats that Google stopped
supporting: a custom bootloader and kernel flashed over the OMAP USB boot interface, root
SSH access, and a self-hosted replacement for the Nest cloud. Its Home Assistant side,
**[NoLongerEvil-HomeAssistant](https://github.com/codykociemba/NoLongerEvil-HomeAssistant)**,
brings the flashed Nest into HA as a thermostat. Without that work, none of this would be
possible. Thank you!

We flash NoLongerEvil first, then (step by step, and reversibly) replace the Nest's own
app with ours.

## What it does

- **Screen UI** on the round 320×320 display ([LVGL](https://lvgl.io)), driven by the ring
  and click:
  - **Home:** clock, room temperature and humidity, with a dark weather backdrop (sun,
    clouds, rain, snow, night sky...) and today's outdoor temperature and high/low.
  - **Forecast:** the next hours and days.
  - **Calendar:** upcoming events from your HA calendars.
  - **Glance:** any HA entities as name + value (lights on, alarm armed, trash day...).
  - **Devices:** your HA lights, switches, fans, speakers and scenes, one per screen.
  - **Thermostats:** any HA climate entity: turn the ring to choose the temperature (or a
    low/high range) and click to set it; hold for HVAC modes, presets (Eco...) and fan modes.
    Turn to choose, click to toggle, turn again to set brightness or volume, hold to go back.
  - **Settings:** Wi-Fi, brightness, ring click, units, ring speed, screen timeout, about,
    restart.
  - Dims when idle and wakes when someone walks up (proximity) or touches the ring.
- **Sensors to HA** over MQTT with auto-discovery: temperature, humidity and occupancy
  from the backplate, and the ring itself as an event entity.
- **A Home Assistant integration, Nest HA Hub** ([`custom_components/nest_ha_hub`](custom_components/nest_ha_hub),
  installed from HACS). It finds the Nest over MQTT, and you pick its devices, rooms,
  weather, calendars, glance items and the order of the screens in HA's settings. It
  feeds the screen and carries out the ring's commands, **only for the entities you
  picked**. Pick a **theme** (Classic, Midnight, Warm, Light, High contrast) and an accent
  colour there too.

## Hardware

- Nest Learning Thermostat **Gen 2** (TI OMAP3630, 64 MB RAM, Linux 2.6.37) on its
  **stock backplate**, powered by a **24 V AC transformer on Rh/Rc + C**. The backplate
  powers the display and keeps the battery charged.
- The backplate's microcontroller provides the **SHT20 temperature/humidity**, PIR,
  proximity and ambient light readings over a serial link (`/dev/ttyO2`, 115200 baud). We
  decoded that protocol and wrote our own driver:
  [docs/backplate-protocol.md](docs/backplate-protocol.md).
- No HVAC wiring is needed. Optional later: an **ESP32 "smart base"** to replace the
  backplate ([docs/04-smart-base.md](docs/04-smart-base.md), parked).

## Status

| Step | What | Status |
|---|---|---|
| 1-3 | Flash NoLongerEvil, Wi-Fi + SSH | **Done** ([flashing guide](docs/02-flashing.md)) |
| 4a | Inventory of the device over SSH | **Done** ([device-inventory.md](docs/device-inventory.md)) |
| 4b | Decode the backplate serial protocol | **Done**, confirmed byte by byte from a capture ([backplate-protocol.md](docs/backplate-protocol.md)) |
| 4c | Backplate driver | **Works on the Nest**: temperature, humidity, occupancy and ring events in HA |
| 4d | Screen UI + HA integration | **Works on the Nest** (first run 2026-12-01): home screen, weather, ring control of HA lights ([ui.md](docs/ui.md)) |
| 4f | Ring speed + click sound, Settings + Wi-Fi setup page | Built and tested on the PC, in review; next on-device run |
| 5 | Run our app at boot instead of the Nest's own | Built, in review: install/uninstall from the PC, fallbacks to the stock app ([boot.md](docs/boot.md)) |
| 4e | ESP32 smart base | Parked |

Roadmap and decisions: [docs/PLAN.md](docs/PLAN.md).

## Getting started

**New Nest:** the whole path, from flashing to one device in Home Assistant, is in
[docs/onboarding.md](docs/onboarding.md). The steps below are for development.

1. **Flash NoLongerEvil** and get SSH: [docs/02-flashing.md](docs/02-flashing.md)
   (follow the NoLongerEvil project for the flashing itself).
2. **Build** (on the PC, no native compiler needed; everything runs in Docker with the
   same 2008 ARM toolchain NoLongerEvil uses): [docs/03-toolchain.md](docs/03-toolchain.md)

   ```bash
   ./scripts/test.sh         # PC build, unit tests, and screenshots of every screen
   ./scripts/build-arm.sh    # app/build-arm/nest-ha for the Nest
   ```

3. **Home Assistant:** an MQTT broker (Mosquitto app) and the MQTT integration, then
   install **Nest HA Hub** from HACS:
   1. HACS → ⋮ → **Custom repositories**. Add
      `https://github.com/Moinster/Nest-Home-Assistant` with type **Integration**.
   2. Download **Nest HA Hub** and restart Home Assistant.
   3. **Settings → Devices & services.** Add the discovered Nest, or use Add integration →
      Nest HA Hub with its node id.
   4. Open **Configure** to pick what the Nest shows.

   Details: [docs/integration.md](docs/integration.md).
4. **On the Nest:** see "Safety" below before running anything.
   [docs/ui.md](docs/ui.md) and [docs/backplate-protocol.md](docs/backplate-protocol.md)
   describe the options (`--backend nest --backplate /dev/ttyO2 --display fb`).

You can try the whole UI on the PC without a Nest: `--backend sim --display sim`, or
`--screenshots DIR` to render every screen to PNG.

## Running it at boot

`scripts/install.sh` makes nest-ha the app the Nest boots into, in place of its own app. It
adds one guarded line to the boot script, and the rest lives in `/media/data/nest-ha`.
`scripts/uninstall.sh` undoes it exactly, and `--dry-run` shows the changes first.

You can always get back to the Nest's own app:
- **Settings › Nest app** on the Nest.
- **Click the ring 3 times while the Nest boots** (the screen asks).
- **On its own:** if nest-ha keeps failing, the Nest boots its own app.

While nest-ha runs, the Nest's own thermostat app and its NoLongerEvil connection are off.
Details: [docs/boot.md](docs/boot.md).

After the first install from the PC, Home Assistant can update the app itself: the
integration has an **App** update entity, plus **Restart** and **Switch to Nest app**
buttons. See [docs/updates.md](docs/updates.md).

## Safety

- **Relays:** our backplate driver can never send the relay (HVAC switching) or backplate
  firmware-update commands. They're blocked in code and covered by tests.
- **The Nest's own app** (nlclient) owns the screen and the backplate port. Our app refuses
  to open the port while nlclient runs. To test, we first tell `monit` to stop watching
  nlclient, then stop it. If monit restarted it 5 times, the Nest's recovery script would
  run, and that **can factory-reset the device**. A reboot brings the Nest's app back.
- `/media/scratch` on the Nest is wiped at every boot; settings live in `/media/data`.
- The Nest's 2008 C library has broken floating-point helpers (`strtod`, `lrint`,
  `isnan`); the app avoids them. Details in the commit history and docs.

## Layout

```
app/           nest-ha: the on-device app (C, gnu99; only dependency is vendored LVGL)
  src/           main loop, MQTT client, HA discovery, backplate driver, UI, settings
  tests/         unit and scripted UI tests (run with scripts/test.sh)
  third_party/   LVGL v8.3.11 (MIT)
custom_components/nest_ha_hub/  Home Assistant integration (HACS), see docs/integration.md
tests_ha/      its tests (scripts/test-integration.sh, in Docker)
docs/          Plan, hardware notes, protocol, UI, guides, screenshots
toolchain/     Docker image with the ARM toolchain
scripts/       Build, test and deploy helpers
esphome/       ESPHome config for the (parked) ESP32 smart base
stand/         OpenSCAD desk stand (draft)
```

## Credits

- [NoLongerEvil](https://github.com/codykociemba/NoLongerEvil-Thermostat) and
  [NoLongerEvil-HomeAssistant](https://github.com/codykociemba/NoLongerEvil-HomeAssistant):
  the foundation this project builds on.
- [LVGL](https://lvgl.io) (MIT): the graphics library behind the screen UI.
- The [Exploitee.rs wiki](https://wiki.exploitee.rs/index.php/Nest_Hacking) and
  [wian007/nest-v2-firmware](https://github.com/wian007/nest-v2-firmware): earlier research
  on the Nest Gen 2 backplate protocol.

Not affiliated with Google or Nest. "Nest" is a trademark of Google LLC.
