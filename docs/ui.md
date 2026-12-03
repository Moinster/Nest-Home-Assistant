# Screen UI (step 4d)

The nest-ha app draws its own UI on the Nest's round 320×320 screen with
[LVGL](https://lvgl.io) v8.3.11 (vendored in `app/third_party/lvgl`, MIT). The ring and
click drive it, and it shows and controls Home Assistant entities over MQTT.

Status 2026-12-01: built and tested **on the PC only** (headless simulator, screenshots
below, 165 automated checks). Not run on the Nest yet.

## Screens

| Home | Light | Brightness | Media | Volume |
|---|---|---|---|---|
| ![](screenshots/ui/02-home.png) | ![](screenshots/ui/03-light-on.png) | ![](screenshots/ui/05-light-adjust.png) | ![](screenshots/ui/06-media.png) | ![](screenshots/ui/07-media-volume.png) |

| Light off | Switch | Scene | Home, no entities yet |
|---|---|---|---|
| ![](screenshots/ui/04-light-off.png) | ![](screenshots/ui/08-switch.png) | ![](screenshots/ui/09-scene.png) | ![](screenshots/ui/01-home-no-entities.png) |

### Forecast, Calendar and Glance

| Forecast (hours + days) | Forecast (days only) | Calendar | Glance |
|---|---|---|---|
| ![](screenshots/ui/20-forecast.png) | ![](screenshots/ui/24-forecast-days-only.png) | ![](screenshots/ui/21-calendar.png) | ![](screenshots/ui/22-glance.png) |

### Rooms

| Room stop | Room list |
|---|---|
| ![](screenshots/ui/31-room.png) | ![](screenshots/ui/32-room-list.png) |

### Settings

| Settings stop | List | Brightness | Wi-Fi setup | About |
|---|---|---|---|---|
| ![](screenshots/ui/25-settings-cover.png) | ![](screenshots/ui/26-settings-list.png) | ![](screenshots/ui/28-settings-brightness.png) | ![](screenshots/ui/29-settings-wifi.png) | ![](screenshots/ui/30-settings-about.png) |

### Weather backdrop (home screen)

| Sunny | Partly cloudy | Cloudy | Rain | Snow |
|---|---|---|---|---|
| ![](screenshots/ui/10-weather-sunny.png) | ![](screenshots/ui/11-weather-partly.png) | ![](screenshots/ui/12-weather-cloudy.png) | ![](screenshots/ui/13-weather-rain.png) | ![](screenshots/ui/14-weather-snow.png) |

| Thunderstorm | Fog | Clear night | Partly cloudy, night |
|---|---|---|---|
| ![](screenshots/ui/15-weather-storm.png) | ![](screenshots/ui/16-weather-fog.png) | ![](screenshots/ui/17-weather-clear-night.png) | ![](screenshots/ui/18-weather-cloudy-night.png) |

(Grey corners = outside the round panel. Screenshots use sample data; the clock shows the
container's UTC time.)

- **Home:** clock, room temperature (°F by default, `--units C`), and humidity from the
  backplate.
- **Weather:** once HA sends the weather, the home screen gets a dark sky gradient
  (blue by day, navy at night) with a faded picture at the top: sun, moon and stars,
  clouds, rain, snow, fog, wind lines or a lightning bolt. Below the room temperature it
  shows the condition and outdoor temperature, and today's high/low. The clock moves to
  the bottom. Everything is static (no animation) and only redrawn when the sky changes.
  With no weather received, the home screen stays plain black. Outdoor temperatures are
  converted to the screen's unit if HA uses the other one.
- **Ring order:** Home → **Forecast** → **Calendar** → **Glance** → your devices (and
  counter-clockwise from home goes straight to the last device). A screen with nothing to
  show is skipped.
- **Forecast:** the next 4 hours (time, icon, temperature) and the next 4 days (or 5 days
  when HA has no hourly forecast): day, icon, rain chance when HA provides it and it's
  20 % or more, high and low.
- **Calendar:** the next 4 upcoming events from the chosen calendars, merged in time
  order: title, and "Today 3:30 PM" / "Tomorrow 5:00 PM" / "Thu Dec 4, all day".
- **Glance:** up to 4 entities you pick, as name + value (trash day, packages, energy,
  door locks...). Numbers use HA's display precision, other states HA's translated names.
- **Settings** (the last stop on the ring; also reachable when HA has sent nothing):
  click to open the list, turn to pick a row, click to change. The top row, **‹ Back**,
  goes back (holding the ring is also a shortcut back, except in the dial).
  - **Wi-Fi:** shows the network, signal and IP, plus a QR code for the setup page and a
    4-digit PIN (see below).
  - **Brightness** (turn to set, 10-100 %), **Ring click** off/classic/soft/sharp (classic = the stock Nest click: 2 kHz for ~5.5 ms on the pwm-beeper, measured by tracing the Nest's app),
    **Units** °F/°C, **Clock** 12 h (5:38 PM) / 24 h, **Ring speed** fast/normal/slow
    (36/52/72 sensor counts per step; default Normal), **Screen off** after 1/2/5/10 min or never.
  - **About:** app version, IP, Wi-Fi network, uptime.
  - **Restart:** click twice within 4 s to reboot the Nest (the first click shows "Confirm?" and
    "Click again to restart").
  - Saved to `/media/data/nest-ha.conf` (survives reboots; `--config` to change).
    `--units`, `--ring-step` and `--click` on the command line override the file.
  - Clockwise moves forward (the ring sensor counts the other way, so the driver negates
    it; `--ring-reverse 1` restores the raw direction).
- **Rooms:** pick HA areas in the integration and each becomes one stop ("Kitchen, 2 of 3
  on"). Click it for a list: **‹ Back**, **All lights** (turns everything off if any light
  is on, otherwise all on), then each light. Click a light to open its dial (below); it
  controls only that light, and a click goes back to the list.
- **Browse:** one entity per screen. **Turn** the ring to step through the entities
  (Home sits between the last stop, Settings, and the first one; it has no number).
  **Click** opens the device's dial, or runs a scene/script.
  **Long-press** goes back home.
- **The dial** (one control for every device, thick ring and big % or On/Off):
  - **Turn**, dimmable lights and speakers: brightness or volume in 5 % steps, down to 0 %
    (off). From off, the first notch clockwise turns the light back on at its last
    brightness. Commands are throttled to 4 per second and the final value is always sent.
  - **Turn**, on/off devices (plugs, switches, fans, lights HA reports as `onoff` only):
    clockwise = on, counter-clockwise = off.
  - **Long-press:** on/off (play/pause for a speaker).
  - **Click** (or 10 s idle): close the dial, back to browsing or the room list.
- **Long text** (names, calendar events, glance values, the selected row in a room or
  Settings, the Wi-Fi network name) scrolls
  sideways instead of being cut off, pausing ~1.5 s at the start of each loop.
- **Idle:** after 30 s with no input the screen returns home and dims to 20 %. After 2 min
  the backlight turns off. Motion (the backplate's far PIR, someone walking up) or a hand near the screen (near-PIR) or the ring wakes it. A
  ring turn or click while the screen is off only wakes it, so nothing is toggled blind.
- The ring and click are still published to HA as the `Ring` event entity, so HA
  automations can use them too.

## MQTT topics

`<base>` = `nest_ha/<node-id>` (default `nest_ha/nest_ha`).

| Topic | Direction | Payload |
|---|---|---|
| `<base>/ui/entities` | HA → Nest, retained | `[{"id":"light.kitchen","name":"Kitchen"}, ...]` in display order. Optional `"type"` (otherwise taken from the domain) and `"room"` (entities with the same room share one Room stop). Max 16 entities. |
| `<base>/ui/state/<entity_id>` | HA → Nest, retained | `{"state":"on","level":60,"dim":true}`. `level` is 0–100 (brightness % / volume %) or null; `dim` false marks an on/off-only light (the dial then works by direction). A bare `on`/`off` also works. |
| `<base>/ui/weather` | HA → Nest, retained | `{"condition":"cloudy","temperature":43,"unit":"F","high":47,"low":36,"night":false}`. HA condition names; high/low may be null. |
| `<base>/ui/forecast` | HA → Nest, retained | `{"unit":"F","days":[{"day":"Tue","cond":"rainy","hi":47,"lo":36,"rain":60}],"hours":[{"time":"4 PM","cond":"cloudy","temp":44}]}`. Up to 5 days and 4 hours; `rain` may be null. |
| `<base>/ui/pages` | HA → Nest, retained | `[{"id":"calendar","title":"Calendar","items":[{"label":"Dentist","value":"Today 3:30 PM"}]},{"id":"glance","title":"Glance","items":[...]}]`. Up to 3 pages of 5 items, shown in this order; empty pages are skipped. |
| `<base>/ui/theme` | HA → Nest, retained | Screen colours, see [Theme](#theme) below. Optional: Classic without it. |
| `<base>/ui/layout` | HA → Nest, retained | The ring rotation, see [Layout](#layout) below. Optional: without it the rotation is derived from `entities` and `pages`. |
| `<base>/ui/cmd` | Nest → HA | `{"entity_id":"light.kitchen","action":"toggle"}`, `{"entity_id":"light.kitchen","action":"set_level","level":60}`, `{"entity_id":"scene.movie","action":"activate"}`, `{"entity_id":"light.k1","action":"turn_on"}` / `turn_off` (the dial and a room's All lights) |

Supported domains: `light` (toggle, brightness), `switch`/`fan`/`input_boolean` (toggle),
`media_player` (play/pause, volume), `scene`/`script` (activate), `climate` (see Thermostats).

### Thermostats

Any HA `climate` entity works, whatever its integration. The integration sends what the entity
supports, inside its state message:

```json
{"state": "heat_cool", "level": null, "dim": true, "climate": {
  "cur": 70, "target": null, "low": 68, "high": 75, "min": 50, "max": 90, "step": null,
  "unit": "F", "action": "cooling", "hum": 45, "modes": ["off", "heat", "cool", "heat_cool"],
  "preset": "none", "presets": ["none", "eco"], "fan": "off", "fans": ["on", "off"]}}
```

- **Screen:**
  - What the HVAC is doing (Heating, Cooling, Drying, Fan, Idle, Off).
  - The setpoint, big: one target, `low - high` in a range mode, or the mode name when there's no setpoint (e.g. fan only).
  - Below it, "Inside 70°", the mode and the preset.
  - The ring is orange when heating, blue when cooling, amber when drying, teal for the fan, and grey when idle.
- **Dial (click):**
  - Turning changes the setpoint in the entity's `step` (1 °F / 0.5 °C by default), within min/max. **Nothing is sent while turning**, so the HVAC doesn't chase every notch. The pending value is drawn in the accent colour with "Click: set".
  - **A click sets it** and closes the dial. In a range, the first click moves from the low setpoint to the high one, and the second sends both.
  - **Leaving without that click drops the change:** the dial closing itself after 10 s, or holding for the mode list.
- **Modes (hold):** a list of the entity's HVAC modes, presets (e.g. Eco, Away) and fan modes. Click one to set it, hold to go back.
- **Commands** (`ui/cmd`):
  - `{"action":"set_temperature","temperature":71}`, or `"low"`/`"high"` for a range
  - `{"action":"set_hvac_mode","mode":"cool"}`
  - `{"action":"set_preset_mode","preset":"eco"}`
  - `{"action":"set_fan_mode","fan":"auto"}`
- **Checks on the HA side:** the integration only accepts names the entity offers and temperatures within its min/max.

| Heating | Range dial | Modes |
|---|---|---|
| ![](screenshots/ui/50-thermostat-heating.png) | ![](screenshots/ui/53-thermostat-range-dial.png) | ![](screenshots/ui/55-thermostat-modes.png) |

### Layout

`<base>/ui/layout` (retained) lists the screens the ring steps through, in order:

```json
{"version": 1, "theme": null, "screens": [
  {"type": "forecast"},
  {"type": "page", "id": "calendar"},
  {"type": "page", "id": "glance"},
  {"type": "entity", "entity_id": "light.great_room_lights"},
  {"type": "room", "name": "Kitchen"}
]}
```

| Screen `type` | Key | Shows |
|---|---|---|
| `forecast` | — | the forecast screen (from `ui/forecast`) |
| `page` | `id` | the `ui/pages` page with that id (`calendar`, `glance`) |
| `entity` | `entity_id` | one device; it must also be in `ui/entities` (that is where its name and type come from, and HA only accepts commands for listed entities) |
| `room` | `name` | a Room stop for the `ui/entities` entries whose `"room"` is this name |

Rules:
- **Home and Settings are always there:** Home sits before the first screen and Settings is the last stop. Neither is listed in the layout. `"screens": []` leaves only those two.
- **Empty screens are skipped:** a screen with nothing to show, such as an entity that isn't in `ui/entities`, an empty page or a missing forecast, is skipped until its data arrives. Unknown `type`s, or screens without their key, are ignored, so newer layouts still work on older Nests.
- **Live changes:** a new layout takes effect at once, with no restart. The Nest stays on the screen it was showing, wherever that moved to. If that screen is gone, it goes Home.
- **Bad or cleared layouts:** malformed JSON is ignored and the previous layout is kept. An empty retained message clears the layout. With no layout at all, the Nest uses the derived rotation: forecast, pages, then the entities, with rooms at their first light.
- **Versioning:** `version` is 1. Fields a Nest doesn't know are ignored. `theme` is reserved for later and is null for now.
- **Size:** at most 24 screens.

The integration publishes the order set in its options (default: forecast, calendar,
glance, devices, rooms).

### Theme

`<base>/ui/theme` (retained) sets the screen colours. Every colour is `"#rrggbb"`:

```json
{"version": 1, "name": "Midnight", "bg": "#060d1f", "surface": "#1c2a47", "text": "#e6edfb",
 "dim": "#8595b5", "faint": "#18233a", "accent": "#5aa9ff", "light": false}
```

| Field | Used for |
|---|---|
| `bg` | background of every screen. The weather sky on the home screen fades into it. |
| `surface` | the highlighted row in lists, the Back button |
| `text` / `dim` | main text / secondary text and hints |
| `faint` | the empty part of the rings |
| `accent` | lights that are on, the rings of rooms and lights, the setting being changed, the Wi-Fi PIN |
| `light` | true for a light background: the weather sky is drawn paler |

- **Applied live:** the theme takes effect at once, with no restart.
- **Missing or bad colours:** a missing or invalid colour keeps the Classic one.
- **No theme:** an empty retained message, or no theme at all, means Classic (black, Nest orange).
- **Fixed colours:** speakers (blue), switches (green), the forecast's rain and the Wi-Fi QR code (black on white) keep their colours in every theme.
- **Presets live in HA:** the integration sends fully resolved colours, so new presets need no app update. Its presets are Classic, Midnight, Warm, Light and High contrast. Accents can be the theme's own, Nest orange, blue, green, purple, teal, red, or a custom hex colour.

| Midnight | Warm | Light | High contrast |
|---|---|---|---|
| ![](screenshots/ui/41-theme-midnight-room.png) | ![](screenshots/ui/40-theme-warm-home.png) | ![](screenshots/ui/40-theme-light-home.png) | ![](screenshots/ui/42-theme-contrast-list.png) |

## Home Assistant side

The **Nest HA Hub** integration ([integration.md](integration.md), installed from HACS)
sends all of these topics and carries out the commands. Everything is set in HA's UI:
devices, rooms, weather, calendars, glance, screen order and theme. Commands are only
accepted for the entities picked there (and the lights in the picked rooms), so anything
else that can publish to the broker can't reach other devices.

(An automation blueprint did this job before the integration. It was removed once the
integration had been proven on the Nest. Its JSON was the same.)

## Wi-Fi setup page

The app serves a small page on port **8081** (`--setup-port`, 0 = off; port 8080 is
NoLongerEvil's). It only accepts a change while **Settings › Wi-Fi** is open on the Nest,
and only with the 4-digit PIN shown there. The PIN works once, and 5 wrong tries get a
new one. So changing the Wi-Fi needs someone standing at the Nest.

1. On the Nest: Settings › Wi-Fi. Scan the QR code (or type the address shown).
2. On the page: enter the PIN, pick a network (or type a hidden one), enter the password.
3. The app writes a connman provisioning file (`nest-ha-wifi.config`), and connman joins
   that network. If it's a different network, the Nest gets a new address there.

The page scans with `iw` when it opens, which blocks the app for a couple of seconds.
On the Nest, `/var/lib/connman` links to `/media/user-config/connman` (persistent), and
its connman (Nest build) loads `*.config` provisioning files from there via inotify
(checked read-only on 2026-12-01).

## Running it

```sh
# On the PC (inside the toolchain container): tests + screenshots
scripts/test.sh                      # screenshots land in app/build/screenshots/

# On the Nest (later; needs nlclient stopped, see docs/backplate-protocol.md)
nest-ha --backend nest --backplate /dev/ttyO2 --display fb --units F
```

`--display fb` takes over `/dev/fb0` (pans to page 0) and the LM3530 backlight
(`/sys/class/backlight/3-0036`). It must not run while nlclient is drawing.
It also switches the Linux console on that framebuffer (`/dev/tty0`) to graphics mode
and turns its blanking off, as nlclient does. Left alone, the console blanks the panel
after 10 minutes without a key press and repaints its own black screen when the ring is
clicked, so the screen stayed dark on motion and came back half-drawn. Waking from
backlight off also redraws the whole screen.

## Code

| File | What |
|---|---|
| `app/src/ui.c` | LVGL screens, state machine, idle/backlight, command queue |
| `app/src/ui_weather.c` | Weather backdrop: sky gradient + shapes drawn with LVGL primitives |
| `app/src/settings.c` | Settings file (key=value, integers only) |
| `app/src/net.c` | Wi-Fi status/scan (`iw`, SIOCGIFADDR) and connman provisioning; fake network for the PC |
| `app/src/websetup.c` | Wi-Fi setup page: tiny non-blocking HTTP server, PIN, form handling |
| `app/src/disp.c` | `/dev/fb0` driver, headless sim, backlight, PNG screenshots (no zlib) |
| `app/src/ui_model.c` | Entity list/state from MQTT, command JSON (no LVGL; unit-tested) |
| `app/src/json.c` | Tiny JSON reader for those messages |
| `app/src/lv_conf.h` | LVGL config: 32-bit colour, 192 KB pool, Montserrat 14/20/28/48, dark theme |
| `app/tests/test_ui_model.c`, `test_ui_flow.c` | JSON/model tests; scripted ring/click run through the real UI |

Known limits / next: ambient light isn't shown on screen (HA gets the raw ALS count, not lux);
entity names are ASCII-only with the built-in fonts; the arc doesn't animate.
