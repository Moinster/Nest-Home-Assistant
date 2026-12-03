# Onboarding a Nest

From a stock Nest Learning Thermostat Gen 2 to a Nest running nest-ha, shown in Home
Assistant as one device. Steps A to C are needed once per Nest. D is needed once per Nest
too: later versions install from Home Assistant ([updates.md](updates.md)).

## A. Home Assistant, once

1. **MQTT broker:** install the **Mosquitto broker** app and the **MQTT** integration.
2. **A login for the Nest:** Settings → People → Users, add a user `nest` (local only).
   You pick the password; it goes into the PC's `.env` in step 9 and nowhere else.
3. **NoLongerEvil app:** add the NoLongerEvil HomeAssistant app, then set `api_origin` to
   `http://<HA's IP>:9543` *before* the first start, and start it. The stock Nest app
   needs it, during flashing and whenever the Nest runs the stock app. nest-ha doesn't.
   Details: [02-flashing.md](02-flashing.md).

## B. Flash NoLongerEvil

4. Run the NoLongerEvil installer (an Ubuntu live USB works best). Choose **Gen 2** and
   root access. Follow [02-flashing.md](02-flashing.md).
5. Put the Nest into USB boot mode. Connect it by micro-USB straight to a motherboard
   port. The installer sends the bootloader and kernel.
6. When it boots, join it to Wi-Fi (2.4 GHz, WPA2).

The Nest now runs its stock app against the NoLongerEvil server, which adds a thermostat
device to HA over MQTT ("Google Nest", with climate, eco, filter and so on). That device
belongs to the stock app: its entities go unavailable once nest-ha runs (see "Cleaning
up" below).

## C. SSH access

7. Find the Nest's IP (router, or HA's network page). `ssh root@<ip>`, using the
   password NoLongerEvil sets. **Change it at once** with `passwd`.
8. Set up key login and an ssh alias called `nest` in `~/.ssh/config`:

   ```
   Host nest
       HostName <the Nest's IP>
       User root
       IdentityFile ~/.ssh/id_ed25519
   ```

   The project's scripts only use `ssh nest`. They never ask for or store a password.

## D. Install nest-ha (from the PC, once)

9. In a clone of this repository: copy `.env.example` to `.env` and fill in the broker
   (`NEST_HA_HOST`, HA's IP), `NEST_HA_USER=nest` and its password. `.env` is gitignored
   and stays on the PC. The install copies it to the Nest (mode 600).
10. Install the latest release. No build needed:

    ```bash
    scripts/install.sh --release latest --dry-run   # shows what it will change
    scripts/install.sh --release latest --reboot
    ```

    `--release` downloads the release's ARM build (checked against its sha256) and the
    boot files of the same tag. To install your own build instead, run
    `scripts/build-arm.sh` (needs Docker) and leave out `--release`.
11. The Nest reboots. For 5 s the screen says "Click the ring 3 times for the Nest app":
    leave it alone. nest-ha starts and connects to MQTT. Its sensors appear in HA by
    themselves (MQTT discovery): temperature, humidity, ambient light, occupancy, ring.

## E. The Nest HA Hub integration

12. HACS → ⋮ → **Custom repositories** → add
    `https://github.com/Moinster/Nest-Home-Assistant` as an **Integration**. Download
    **Nest HA Hub** (the newest release) and restart Home Assistant.
13. Settings → Devices & services shows **Nest found**. Add it. The integration joins
    the Nest's device, so there is one device with everything on it: sensors, ring,
    the App update, Restart and Switch to Nest app, and the diagnostics.
14. Open **Configure** and pick what the Nest shows: devices, rooms, weather, calendars,
    glance, the order of the screens, and the theme ([integration.md](integration.md)).

## F. From then on

- **Updates:** the device's **App** update entity installs the build that comes with the
  installed integration version, with rollback if it doesn't come up
  ([updates.md](updates.md)). Updating the integration in HACS brings the next one.
- **Restart** and **Switch to Nest app** are buttons on the device page.
- **Back to the stock app** at any time: the button, Settings › Nest app on the Nest, or
  3 clicks at boot ([boot.md](boot.md)).

## Cleaning up

Once nest-ha runs, these are left over and can go:

- **The NoLongerEvil thermostat device** from step B (manufacturer "Google Nest", all
  entities unavailable). Delete it in HA only if you're done with the stock app: while the
  NoLongerEvil app runs and the Nest boots the stock app, it comes back. Stopping the
  NoLongerEvil app first keeps it from coming back.
- **An automation from the old "Nest HA screen" blueprint**, if you used it: the
  integration replaced it.
- **A second "Nest HA Hub" device** from integration versions before 0.4.1. 0.4.1 moves
  its entities to the Nest's device and removes it by itself.

The HACS update entity for the integration itself is also called "Nest HA Hub". It's
HACS's entity, not the Nest's. Rename it (for example to "Nest HA Hub integration") if
the two update entities get confused.
