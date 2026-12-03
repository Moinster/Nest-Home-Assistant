# Home Assistant integration: Nest HA Hub

`custom_components/nest_ha_hub` drives the screen of a Nest running the nest-ha app. It
replaced the project's earlier automation blueprint and does the same job:
- picks what the Nest shows
- publishes it over MQTT
- carries out the commands from the Nest's ring, **only for the entities you picked**

The JSON on the wire is the same, so the Nest app works with either.

## Install (HACS custom repository)

1. Home Assistant needs the **MQTT** integration, connected to the same broker as the Nest.
2. In HACS, open the ⋮ menu → **Custom repositories**. Add
   `https://github.com/Moinster/Nest-Home-Assistant` with type **Integration**.
3. Search HACS for **Nest HA Hub**, download it, and restart Home Assistant. HACS offers
   the tagged releases (0.4.0 and later). Each one carries the matching build of the
   Nest's app, which the integration's **App** update entity can install on the Nest
   ([updates.md](updates.md)).
4. **Settings → Devices & services.** A running Nest is usually discovered on its own
   ("Nest found"). If it isn't, choose **Add integration → Nest HA Hub** and enter its
   node id (`nest_ha` unless the app runs with another `--node-id`).
5. Open the Nest's **Configure** to pick what it shows (see below). The Nest gets the new
   screens straight away.

If you still have an automation made from the old "Nest HA screen" blueprint, **disable or
delete it**. Otherwise both answer the Nest.

## Options

| Option | What it does |
|---|---|
| Devices | Lights, switches, fans, speakers, scenes, scripts and **thermostats** (any `climate` entity: setpoint or low/high range, HVAC modes, presets, fan modes). One screen each; drag to reorder. The Nest's own thermostat entity (from another integration, on the hub's device or a device with its name) isn't offered. |
| Rooms | HA areas. One screen per room listing its lights (light groups skipped, the room's name removed from each light's name). |
| Weather | Home screen backdrop, outdoor temperature, Forecast screen. |
| Calendars | Calendar screen with the next 5 events of the coming 7 days. |
| Glance entities | Up to 5 entities shown as name + value. The name comes from HA (rename the entity to change it), without the device name in front. |
| Screen order (2nd page) | The order of all screens: Forecast, Calendar, Glance, each device and each room. The page lists the current order; pick a screen and its new position to move it (the page comes back so you can keep moving), or reset to the default. Submit with no screen picked when it's right. Home is always first and Settings last. |
| Theme (3rd page) | Classic (the original black), Midnight, Warm, Light or High contrast. |
| Accent colour (3rd page) | The theme's own, Nest orange, blue, green, purple, teal, red, or a custom `#rrggbb`. Used for lights that are on, rings and highlights. On the Light theme it is drawn a little darker so it stays readable. |

The Nest's own settings (brightness, ring click, ring speed, units, Wi-Fi) stay on the
Nest, under its Settings screen.

## What it does at run time

All topics are under `nest_ha/<node id>/ui/`, described in [ui.md](ui.md#mqtt-topics).

- **When the Nest comes online** (it publishes `nest_ha/<node id>/status` = `online`) and
  when HA starts, it sends everything, retained:
  - `entities`
  - `layout`
  - every `state/<entity_id>`
  - `weather`
  - `forecast`
  - `pages`
- **States:** a device's state is re-sent whenever it changes. That covers picked entities
  and the lights in picked rooms. `dim` is false for lights that are on/off only.
- **Weather:** sent every 30 minutes, when the weather entity changes, and at
  sunrise/sunset (day/night backdrop).
- **Calendar and Glance:** sent every 5 minutes.
- **Commands** (`cmd`) are carried out in order:
  - `toggle`, which is play/pause for speakers
  - `turn_on`, `turn_off`
  - `activate`, for scenes and scripts
  - `set_level`, which sets light brightness or speaker volume

  A command for an entity that isn't picked, or isn't a light in a picked room, is ignored.
- **One device per Nest**, owned by the integration (see below).

## One device: the integration owns the Nest's entities

HA 2026.11 and later keep one device per integration. So the integration owns every entity
of the Nest on its own device, **Nest HA Hub**:

| Entity | From |
|---|---|
| Temperature, Humidity, Ambient light (raw count, not lux) | `nest_ha/<node>/state`, every 30 s |
| Occupancy (motion), Backplate (link to the base, diagnostic) | `nest_ha/<node>/state` |
| Ring (event: turned clockwise / counter-clockwise, click, long press; `steps`) | `nest_ha/<node>/event` |
| App (update), Restart, Switch to Nest app | [updates.md](updates.md) |
| App version, Boot mode, Last boot (diagnostic) | `nest_ha/<node>/system/info` |

Without the integration, the app makes the readings, occupancy and ring itself with MQTT
discovery, on an MQTT device of its own, as before. The handover between the two, on the
retained topic `nest_ha/<node>/system/integration`:

1. The integration starts and publishes `1`: "I'm here and will take your entities".
2. The app (0.4.3+) keeps its discovery for now and reports `"entities": "handover"` in
   `system/info`. Older apps don't know the topic and keep their own entities: the Nest
   then shows as two linked devices until the App update.
3. The integration moves each of the app's MQTT entities to itself **under the same entity
   id**: history, statistics, automations and dashboards carry on. Your own name, icon,
   area, labels, aliases and display precision come along. (The live MQTT entities need a
   moment to let go of their ids after their registry entries are removed; the integration
   waits for that, otherwise HA hands out `..._2` ids.) Then it publishes `2`.
4. The app clears its discovery (empty retained configs), reports `"entities":
   "integration"`, and the integration removes the app's MQTT device, now empty (MQTT
   doesn't, because its entities were gone before their configs). From then on the app publishes no
   discovery at all, and on later starts it waits for the retained flag before deciding.

Removing the integration clears the flag, and the app's own discovery comes back.

Upgrading needs no PC: update the integration in HACS (restart HA), then press Install on
the **App** update entity.

## Development

The payload builders (`payloads.py`) have no Home Assistant imports. Tests use
[pytest-homeassistant-custom-component](https://github.com/MatthewFlamm/pytest-homeassistant-custom-component)
and run in Docker, because Home Assistant doesn't run on Windows:

```bash
scripts/test-integration.sh
```

They cover:
- the payloads (the JSON the Nest expects, including themes)
- the command allow-list
- the config flow: discovery, manual add, duplicates
- the options flow: the glance limit and the order
- the runtime, against a mocked MQTT: rooms with device-area lights and light groups,
  state changes, the "online" re-announce, weather and calendar, day/night, commands
