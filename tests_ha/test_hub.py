"""Runtime: what the integration publishes for the Nest, and the commands it accepts."""

import json

from homeassistant.core import HomeAssistant
from homeassistant.helpers import area_registry as ar
from homeassistant.helpers import device_registry as dr
from homeassistant.helpers import entity_registry as er
from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    async_fire_mqtt_message,
    async_mock_service,
)

from custom_components.nest_ha_hub.const import DOMAIN
from custom_components.nest_ha_hub.devices import hub_device

BASE = "nest_ha/nest_ha/ui"


def _published(mqtt_mock) -> dict[str, object]:
    """Last retained payload per topic."""
    out = {}
    for call in mqtt_mock.async_publish.call_args_list:
        topic, payload, _qos, retain = call.args
        assert retain, topic
        out[topic] = json.loads(payload)
    return out


async def _setup(hass: HomeAssistant, options: dict) -> MockConfigEntry:
    entry = MockConfigEntry(domain=DOMAIN, data={"node_id": "nest_ha"}, unique_id="nest_ha",
                            title="Nest HA Hub", options=options)
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    await hass.async_block_till_done()
    return entry


async def test_announce_publishes_everything(hass: HomeAssistant, mqtt_mock) -> None:
    # A room with a dimmable light, an on/off plug (via its device) and a light group.
    area = ar.async_get(hass).async_create("Kitchen")
    ents = er.async_get(hass)
    ents.async_get_or_create("light", "test", "k1", suggested_object_id="kitchen_table")
    ents.async_update_entity("light.kitchen_table", area_id=area.id)
    cfg = MockConfigEntry(domain="test")
    cfg.add_to_hass(hass)
    dev = dr.async_get(hass).async_get_or_create(config_entry_id=cfg.entry_id, identifiers={("test", "plug")})
    dr.async_get(hass).async_update_device(dev.id, area_id=area.id)
    ents.async_get_or_create("light", "test", "k2", suggested_object_id="kitchen_plug", device_id=dev.id)
    ents.async_get_or_create("light", "test", "k3", suggested_object_id="kitchen_group")
    ents.async_update_entity("light.kitchen_group", area_id=area.id)
    hass.states.async_set("light.kitchen_table", "on", {"friendly_name": "Kitchen Table", "brightness": 255,
                                                        "supported_color_modes": ["brightness"]})
    hass.states.async_set("light.kitchen_plug", "off", {"friendly_name": "Plug", "supported_color_modes": ["onoff"]})
    hass.states.async_set("light.kitchen_group", "on", {"entity_id": ["light.kitchen_table"]})
    hass.states.async_set("switch.fan", "off", {"friendly_name": "Fan"})
    hass.states.async_set("sensor.trash", "Tuesday", {"friendly_name": "Trash day"})

    await _setup(hass, {"entities": ["switch.fan"], "rooms": [area.id], "glance_entities": ["sensor.trash"],
                        "screen_order": ["room:" + area.id, "switch.fan", "forecast", "page:glance"]})
    pub = _published(mqtt_mock)

    assert pub[f"{BASE}/entities"] == [
        {"id": "switch.fan", "name": "Fan"},
        {"id": "light.kitchen_table", "name": "Table", "room": "Kitchen"},
        {"id": "light.kitchen_plug", "name": "Plug", "room": "Kitchen"},
    ]
    assert pub[f"{BASE}/theme"]["name"] == "Classic" and pub[f"{BASE}/theme"]["accent"] == "#ffb030"
    assert pub[f"{BASE}/layout"] == {"version": 1, "theme": "classic", "screens": [
        {"type": "room", "name": "Kitchen"}, {"type": "entity", "entity_id": "switch.fan"},
        {"type": "forecast"}, {"type": "page", "id": "glance"}]}
    assert pub[f"{BASE}/state/light.kitchen_table"] == {"state": "on", "level": 100, "dim": True}
    assert pub[f"{BASE}/state/light.kitchen_plug"] == {"state": "off", "level": None, "dim": False}
    assert f"{BASE}/state/light.kitchen_group" not in pub
    assert pub[f"{BASE}/pages"] == [{"id": "glance", "title": "Glance",
                                     "items": [{"label": "Trash day", "value": "Tuesday"}]}]

    # A state change is published; the Nest saying "online" re-sends everything.
    mqtt_mock.async_publish.reset_mock()
    hass.states.async_set("light.kitchen_plug", "on", {"friendly_name": "Plug", "supported_color_modes": ["onoff"]})
    await hass.async_block_till_done()
    assert _published(mqtt_mock) == {f"{BASE}/state/light.kitchen_plug": {"state": "on", "level": None, "dim": False}}
    mqtt_mock.async_publish.reset_mock()
    async_fire_mqtt_message(hass, "nest_ha/nest_ha/status", "online")
    await hass.async_block_till_done()
    assert f"{BASE}/entities" in _published(mqtt_mock)

    # The integration's device for the Nest (linked to the app's MQTT device by the shared
    # ("mqtt", node_id) identifier).
    entry = hass.config_entries.async_entries(DOMAIN)[0]
    dev = hub_device(hass, entry.entry_id, "nest_ha")
    assert dev is not None and ("mqtt", "nest_ha") in dev.identifiers


async def test_commands(hass: HomeAssistant, mqtt_mock) -> None:
    hass.states.async_set("light.lamp", "off")
    hass.states.async_set("media_player.sonos", "paused")
    toggles = async_mock_service(hass, "homeassistant", "toggle")
    light_on = async_mock_service(hass, "light", "turn_on")
    play = async_mock_service(hass, "media_player", "media_play_pause")
    await _setup(hass, {"entities": ["light.lamp", "media_player.sonos"]})

    async_fire_mqtt_message(hass, f"{BASE}/cmd", json.dumps({"entity_id": "light.lamp", "action": "toggle"}))
    async_fire_mqtt_message(hass, f"{BASE}/cmd",
                            json.dumps({"entity_id": "light.lamp", "action": "set_level", "level": 40}))
    async_fire_mqtt_message(hass, f"{BASE}/cmd", json.dumps({"entity_id": "media_player.sonos", "action": "toggle"}))
    # Refused: not picked, bad JSON.
    async_fire_mqtt_message(hass, f"{BASE}/cmd", json.dumps({"entity_id": "lock.front", "action": "toggle"}))
    async_fire_mqtt_message(hass, f"{BASE}/cmd", "not json")
    await hass.async_block_till_done()

    assert [c.data["entity_id"] for c in toggles] == ["light.lamp"]
    assert light_on[0].data == {"entity_id": "light.lamp", "brightness_pct": 40}
    assert len(play) == 1


async def test_weather_and_calendar(hass: HomeAssistant, mqtt_mock) -> None:
    from homeassistant.core import ServiceCall, SupportsResponse

    async def forecasts(call: ServiceCall):
        if call.data["type"] == "daily":
            fc = [{"datetime": "2026-12-02T12:00:00+00:00", "condition": "rainy", "temperature": 47,
                   "templow": 36, "precipitation_probability": 60}]
        else:
            fc = [{"datetime": "2026-12-02T12:00:00+00:00", "condition": "x", "temperature": 1},
                  {"datetime": "2026-12-02T13:00:00+00:00", "condition": "cloudy", "temperature": 44}]
        return {"weather.home": {"forecast": fc}}

    async def events(call: ServiceCall):
        return {"calendar.family": {"events": [{"start": "2030-01-01", "summary": "Later"}]}}

    hass.services.async_register("weather", "get_forecasts", forecasts, supports_response=SupportsResponse.ONLY)
    hass.services.async_register("calendar", "get_events", events, supports_response=SupportsResponse.ONLY)
    hass.states.async_set("weather.home", "rainy", {"temperature": 43, "temperature_unit": "°F"})
    hass.states.async_set("sun.sun", "below_horizon")
    await _setup(hass, {"weather_entity": "weather.home", "calendars": ["calendar.family"]})
    pub = _published(mqtt_mock)
    assert pub[f"{BASE}/weather"] == {"condition": "rainy", "temperature": 43, "unit": "F",
                                      "high": 47, "low": 36, "night": True}
    assert pub[f"{BASE}/forecast"]["days"][0]["cond"] == "rainy"
    assert pub[f"{BASE}/forecast"]["hours"][0]["cond"] == "cloudy"
    assert pub[f"{BASE}/pages"][0]["id"] == "calendar"
    assert pub[f"{BASE}/pages"][0]["items"][0]["label"] == "Later"
    assert [s["type"] for s in pub[f"{BASE}/layout"]["screens"]] == ["forecast", "page"]

    # Sun elevation updates don't re-send the weather; day/night changes do.
    mqtt_mock.async_publish.reset_mock()
    hass.states.async_set("sun.sun", "below_horizon", {"elevation": -3})
    await hass.async_block_till_done()
    assert f"{BASE}/weather" not in _published(mqtt_mock)
    hass.states.async_set("sun.sun", "above_horizon")
    await hass.async_block_till_done()
    assert _published(mqtt_mock)[f"{BASE}/weather"]["night"] is False


async def test_climate(hass: HomeAssistant, mqtt_mock) -> None:
    hass.states.async_set("climate.hall", "heat", {
        "hvac_modes": ["off", "heat", "cool"], "temperature": 70, "current_temperature": 68, "min_temp": 50,
        "max_temp": 90, "hvac_action": "heating", "preset_modes": ["none", "eco"], "preset_mode": "none",
        "supported_features": 1 | 16, "friendly_name": "Hall"})
    set_temp = async_mock_service(hass, "climate", "set_temperature")
    set_mode = async_mock_service(hass, "climate", "set_hvac_mode")
    await _setup(hass, {"entities": ["climate.hall"]})
    st = _published(mqtt_mock)[f"{BASE}/state/climate.hall"]
    assert st["state"] == "heat" and st["climate"]["target"] == 70 and st["climate"]["presets"] == ["none", "eco"]
    assert st["climate"]["unit"] == ("F" if "F" in hass.config.units.temperature_unit else "C")
    async_fire_mqtt_message(hass, f"{BASE}/cmd", json.dumps(
        {"entity_id": "climate.hall", "action": "set_temperature", "temperature": 72}))
    async_fire_mqtt_message(hass, f"{BASE}/cmd", json.dumps(
        {"entity_id": "climate.hall", "action": "set_hvac_mode", "mode": "cool"}))
    async_fire_mqtt_message(hass, f"{BASE}/cmd", json.dumps(
        {"entity_id": "climate.hall", "action": "set_hvac_mode", "mode": "heat_cool"}))   # not offered
    await hass.async_block_till_done()
    assert [c.data["temperature"] for c in set_temp] == [72.0]
    assert [c.data["hvac_mode"] for c in set_mode] == ["cool"]


async def test_unload(hass: HomeAssistant, mqtt_mock) -> None:
    entry = await _setup(hass, {"entities": []})
    assert await hass.config_entries.async_unload(entry.entry_id)
    await hass.async_block_till_done()
