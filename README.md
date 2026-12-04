<p align="center">
  <img src="custom_components/nest_ha_hub/brand/icon@2x.png" width="120" alt="Nest HA Hub icon">
</p>

# Nest HA Hub

Turn a **Nest Learning Thermostat (2nd gen, model 02A)** into a Home Assistant wall display
and controller: its own screen, the ring as a knob for your lights, speakers and
thermostats, and its temperature, humidity, light and motion sensors in Home Assistant.
No Google cloud.

| Home + weather | Forecast | Calendar | A light | Brightness |
|---|---|---|---|---|
| ![](docs/screenshots/ui/13-weather-rain.png) | ![](docs/screenshots/ui/20-forecast.png) | ![](docs/screenshots/ui/21-calendar.png) | ![](docs/screenshots/ui/03-light-on.png) | ![](docs/screenshots/ui/05-light-adjust.png) |

It has two parts:
- **nest-ha**, the app that runs on the Nest in place of its own app.
- **Nest HA Hub**, a Home Assistant integration installed from HACS. You set the Nest up
  there and update it from there.

## Requirements

- A Nest Learning Thermostat **Gen 2** on its stock backplate, powered by a **24 V AC
  transformer on Rh/Rc + C**. No HVAC wiring is needed.
- **Home Assistant 2025.1 or later** with **HACS**, and the **Mosquitto broker** app plus
  the **MQTT** integration.
- A 2.4 GHz WPA2 Wi-Fi network for the Nest.
- A PC for the one-time setup: a USB cable for flashing, and a shell with `ssh` and `curl`
  (Linux, macOS, or Git Bash on Windows) for the install script.

## Install

Step by step, with details: **[docs/onboarding.md](docs/onboarding.md)**.

1. **Flash NoLongerEvil** onto the Nest, with root SSH access, and join it to Wi-Fi
   ([docs/02-flashing.md](docs/02-flashing.md)). Change the root password at once. Set up
   key login and an `ssh nest` alias on the PC.
2. **Get MQTT ready in Home Assistant.** Install the Mosquitto broker app and the MQTT
   integration, and add a Home Assistant user `nest` for the Nest to log in with.
3. **Install the integration.** HACS → ⋮ → **Custom repositories** → add
   `https://github.com/Moinster/Nest-Home-Assistant` as an **Integration**. Download
   **Nest HA Hub**, then restart Home Assistant.
4. **Install the app on the Nest** from a clone of this repository:

   ```bash
   cp .env.example .env        # fill in HA's IP, NEST_HA_USER=nest and its password
   scripts/install.sh --release latest --dry-run   # shows what it will change
   scripts/install.sh --release latest --reboot
   ```

   This downloads the latest release (checked against its sha256) and nothing needs
   building. The Nest reboots into nest-ha.
5. **Add the Nest in Home Assistant.** Settings → Devices & services shows **Nest
   found**: add it. Then **Configure** picks what the screen shows: devices, rooms,
   weather, calendars, glance items, the order of the screens, a theme. Everything sits
   on one device, **Nest HA Hub**.
6. **Updates come from Home Assistant from now on.** When a new version is out, update
   the integration in HACS. Then press **Install** on the Nest's **App** update entity.
   If the new build doesn't come up, the Nest rolls back by itself
   ([docs/updates.md](docs/updates.md)).

## Going back to the stock Nest app

- The **Switch to Nest app** button on the device in Home Assistant, or **Settings › Nest
  app** on the Nest: the stock app runs from the next boot on.
- **Click the ring 3 times while the Nest boots** (the screen asks): the stock app for
  that boot only.
- `scripts/uninstall.sh` removes nest-ha's boot hook exactly as it found it
  (`--dry-run` first). Add `--purge` to delete its files too.
- If nest-ha keeps failing, the Nest boots its stock app by itself.

Details: [docs/boot.md](docs/boot.md).

## Troubleshooting

| Symptom | What to check |
|---|---|
| No "Nest found" in HA | The MQTT login in `.env`. `NEST_HA_HOST` must be HA's IP: the Nest can't resolve `.local` names. Re-run `scripts/install.sh --release latest` after fixing `.env`. |
| `install.sh` can't reach the Nest | `ssh nest` must work without a password. The Nest's Wi-Fi naps; the script retries, so try again. |
| The update failed or rolled back | The App update entity's `last_result` says why. If HA serves https only, the Nest can't download over https: install from the PC instead. |
| Two devices for one Nest | The Nest runs an app older than 0.4.3. Press Install on the App update entity. |
| The screen shows the Linux console or nothing | Restart the Nest with the Restart button, or click the ring 3 times at boot for the stock app. |
| Temperature reads high | The sensor sits in the Nest's base and reads the air there. Compare with a thermometer right next to it. |

More: [docs/onboarding.md](docs/onboarding.md#cleaning-up), [docs/updates.md](docs/updates.md),
[docs/boot.md](docs/boot.md).

## What it does

- **Screen UI** on the round 320×320 display ([LVGL](https://lvgl.io)), driven by the ring
  and click:
  - **Home:** clock, room temperature and humidity, a weather backdrop, today's high/low.
  - **Forecast:** the next hours and days.
  - **Calendar:** upcoming events from your HA calendars.
  - **Glance:** any HA entities as name + value.
  - **Devices:** lights, switches, fans, speakers and scenes, one per screen. Turn to
    choose, click to toggle, turn again for brightness or volume.
  - **Rooms:** every light in an HA area.
  - **Thermostats:** any HA climate entity: target or range, HVAC modes, presets, fan.
  - **Settings:** Wi-Fi, brightness, ring click and speed, units, screen timeout, restart.
  - Dims when idle and wakes when someone walks up or touches the ring.
- **In Home Assistant**, one device per Nest:
  - Readings: temperature, humidity, ambient light, occupancy, backplate link.
  - The ring as an event entity.
  - The App update, Restart and Switch to Nest app, and diagnostics.
  - The integration feeds the screen and carries out the ring's commands, **only for the
    entities you picked** ([docs/integration.md](docs/integration.md)).

## Built on NoLongerEvil

This project stands on **[NoLongerEvil](https://github.com/codykociemba/NoLongerEvil-Thermostat)**
by Cody Kociemba and contributors. It revives Nest thermostats that Google stopped
supporting: a custom bootloader and kernel flashed over USB, root SSH access, and a
self-hosted replacement for the Nest cloud. Its Home Assistant side is
**[NoLongerEvil-HomeAssistant](https://github.com/codykociemba/NoLongerEvil-HomeAssistant)**.
Without that work none of this would be possible. Thank you!

## Hardware and safety

- TI OMAP3630, 64 MB RAM, Linux 2.6.37. The backplate's microcontroller provides the
  SHT20 temperature/humidity, PIR, proximity and ambient light over a serial link. We
  decoded that protocol and wrote our own driver
  ([docs/backplate-protocol.md](docs/backplate-protocol.md)).
- The driver can never send the relay (HVAC switching) or backplate firmware-update
  commands: they're blocked in code and covered by tests.
- nest-ha replaces the Nest's own app, and its NoLongerEvil connection, while it runs.
  Nothing on the system partition is changed except one guarded line in the boot script.
  The stock app is untouched.

## Development

Everything builds and tests in Docker, with the same 2008 ARM toolchain NoLongerEvil
uses ([docs/03-toolchain.md](docs/03-toolchain.md)):

```bash
scripts/test.sh              # PC build, unit tests, screenshots of every screen
scripts/build-arm.sh         # app/build-arm/nest-ha for the Nest
scripts/install.sh --reboot  # install your own build (instead of --release)
scripts/test-integration.sh  # the HA integration's tests
scripts/test-boot.sh         # the boot scripts on a fake Nest
scripts/test-mqtt.sh         # the app against a real MQTT broker
```

Try the whole UI on the PC without a Nest: `--backend sim --display sim`. Plan and
decisions: [docs/PLAN.md](docs/PLAN.md). Releases: tag `vX.Y.Z`; the release workflow
builds the Nest app and packages it inside the integration
([docs/updates.md](docs/updates.md)).

```
app/                            nest-ha, the app on the Nest (C, gnu99, vendored LVGL)
custom_components/nest_ha_hub/  the Home Assistant integration (HACS)
device/                         boot scripts installed on the Nest
docs/                           guides, protocol, hardware notes, brand sources
scripts/                        build, test, install, release
tests_ha/ tests_boot/           integration and boot tests
toolchain/                      Docker image with the ARM toolchain
esphome/ stand/                 parked ESP32 base, desk stand
```

## Credits

- [NoLongerEvil](https://github.com/codykociemba/NoLongerEvil-Thermostat) and
  [NoLongerEvil-HomeAssistant](https://github.com/codykociemba/NoLongerEvil-HomeAssistant).
- [LVGL](https://lvgl.io) (MIT): the graphics library behind the screen UI.
- The [Exploitee.rs wiki](https://wiki.exploitee.rs/index.php/Nest_Hacking) and
  [wian007/nest-v2-firmware](https://github.com/wian007/nest-v2-firmware): earlier research
  on the Gen 2 backplate protocol.

Not affiliated with Google or Nest. "Nest" is a trademark of Google LLC.
