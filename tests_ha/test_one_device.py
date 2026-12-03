"""One device per Nest: the integration takes over the app's MQTT entities (app 0.4.3+),
keeping their entity ids, and the app clears its own discovery (docs/integration.md)."""

import json

from homeassistant.core import HomeAssistant
from homeassistant.helpers import entity_registry as er
from pytest_homeassistant_custom_component.common import MockConfigEntry, async_fire_mqtt_message

from custom_components.nest_ha_hub.const import DOMAIN
from custom_components.nest_ha_hub.devices import hub_device

FLAG = "nest_ha/nest_ha/system/integration"
STATE = json.dumps({"temperature": 26.2, "humidity": 41, "light": 40, "occupancy": "ON", "backplate": True})

# What the app's own discovery made before (MQTT platform): entity id, domain, unique id.
APP_MQTT = [
    ("sensor.nest_ha_hub_app_temperature", "sensor", "nest_ha_temperature"),
    ("sensor.nest_ha_hub_app_humidity", "sensor", "nest_ha_humidity"),
    ("sensor.nest_ha_hub_app_ambient_light", "sensor", "nest_ha_light"),
    ("binary_sensor.nest_ha_hub_app_occupancy", "binary_sensor", "nest_ha_occupancy"),
    ("event.nest_ha_hub_app_ring", "event", "nest_ha_ring"),
]


def _flag(mqtt_mock) -> str | None:
    last = None
    for call in mqtt_mock.async_publish.call_args_list:
        topic, payload, _qos, retain = call.args
        if topic == FLAG:
            assert retain
            last = payload
    return last


def _info(entities: str | None) -> str:
    info = {"version": "0.4.3", "next_boot": "nest-ha", "uptime": 60, "app_uptime": 50,
            "update": {"state": "idle", "progress": 0, "target": "", "error": "", "result": ""}}
    if entities:
        info["entities"] = entities
    return json.dumps(info)


def _app_mqtt_entities(hass: HomeAssistant) -> None:
    ents = er.async_get(hass)
    mqtt_entry = hass.config_entries.async_entries("mqtt")[0]
    for eid, domain, uid in APP_MQTT:
        e = ents.async_get_or_create(domain, "mqtt", uid, config_entry=mqtt_entry,
                                     suggested_object_id=eid.split(".", 1)[1])
        assert e.entity_id == eid
    ents.async_update_entity("sensor.nest_ha_hub_app_temperature", name="Hallway temp", area_id=None)
    ents.async_update_entity_options("sensor.nest_ha_hub_app_temperature", "sensor",
                                     {"suggested_display_precision": 1, "display_precision": 2})


async def _setup(hass: HomeAssistant) -> MockConfigEntry:
    entry = MockConfigEntry(domain=DOMAIN, data={"node_id": "nest_ha"}, unique_id="nest_ha", title="Nest HA Hub")
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    await hass.async_block_till_done()
    return entry


async def test_handover_keeps_entity_ids(hass: HomeAssistant, mqtt_mock) -> None:
    _app_mqtt_entities(hass)
    entry = await _setup(hass)
    ents = er.async_get(hass)
    assert _flag(mqtt_mock) == "1"                          # "take over when you're ready"
    assert ents.async_get("sensor.nest_ha_hub_app_temperature").platform == "mqtt"

    # The 0.4.3 app answers "handover" (it still has its discovery).
    async_fire_mqtt_message(hass, "nest_ha/nest_ha/status", "online")
    async_fire_mqtt_message(hass, "nest_ha/nest_ha/system/info", _info("handover"))
    async_fire_mqtt_message(hass, "nest_ha/nest_ha/state", STATE)
    await hass.async_block_till_done()

    dev = hub_device(hass, entry.entry_id, "nest_ha")
    for eid, _domain, _uid in APP_MQTT:
        e = ents.async_get(eid)
        assert e is not None and e.platform == DOMAIN and e.device_id == dev.id, eid
    t = ents.async_get("sensor.nest_ha_hub_app_temperature")
    assert t.name == "Hallway temp" and t.options["sensor"]["display_precision"] == 2
    assert _flag(mqtt_mock) == "2"                          # "taken: clear your discovery"

    assert float(hass.states.get("sensor.nest_ha_hub_app_temperature").state) == 26.2   # °C (metric test HA)
    assert hass.states.get("sensor.nest_ha_hub_app_humidity").state == "41"
    assert hass.states.get("sensor.nest_ha_hub_app_ambient_light").state == "40"
    assert hass.states.get("binary_sensor.nest_ha_hub_app_occupancy").state == "on"
    backplate = [e for e in er.async_entries_for_config_entry(ents, entry.entry_id) if e.unique_id == "nest_ha_backplate"]
    assert len(backplate) == 1 and hass.states.get(backplate[0].entity_id).state == "on"

    # The ring.
    async_fire_mqtt_message(hass, "nest_ha/nest_ha/event", json.dumps({"event_type": "rotate_cw", "steps": 3}))
    await hass.async_block_till_done()
    st = hass.states.get("event.nest_ha_hub_app_ring")
    assert st.attributes["event_type"] == "rotate_cw" and st.attributes["steps"] == 3

    # Everything on one device: nothing of ours anywhere else.
    assert {e.device_id for e in er.async_entries_for_config_entry(ents, entry.entry_id)} == {dev.id}

    # The app (now "integration") reconnecting changes nothing.
    async_fire_mqtt_message(hass, "nest_ha/nest_ha/system/info", _info("integration"))
    await hass.async_block_till_done()
    assert ents.async_get("sensor.nest_ha_hub_app_temperature").platform == DOMAIN


async def test_older_app_keeps_its_entities(hass: HomeAssistant, mqtt_mock) -> None:
    _app_mqtt_entities(hass)
    await _setup(hass)
    async_fire_mqtt_message(hass, "nest_ha/nest_ha/status", "online")
    async_fire_mqtt_message(hass, "nest_ha/nest_ha/system/info", _info(None))     # 0.4.2: no "entities"
    async_fire_mqtt_message(hass, "nest_ha/nest_ha/state", STATE)
    await hass.async_block_till_done()
    ents = er.async_get(hass)
    for eid, _domain, _uid in APP_MQTT:
        assert ents.async_get(eid).platform == "mqtt", eid
    assert _flag(mqtt_mock) == "1"


async def test_after_takeover_and_restart(hass: HomeAssistant, mqtt_mock) -> None:
    """A later start: the entities are ours already; the flag is "2" straight away."""
    entry = MockConfigEntry(domain=DOMAIN, data={"node_id": "nest_ha"}, unique_id="nest_ha", title="Nest HA Hub")
    entry.add_to_hass(hass)
    er.async_get(hass).async_get_or_create("sensor", DOMAIN, "nest_ha_temperature", config_entry=entry,
                                           suggested_object_id="nest_ha_hub_app_temperature")
    assert await hass.config_entries.async_setup(entry.entry_id)
    await hass.async_block_till_done()
    assert _flag(mqtt_mock) == "2"
    async_fire_mqtt_message(hass, "nest_ha/nest_ha/status", "online")
    async_fire_mqtt_message(hass, "nest_ha/nest_ha/state", STATE)
    await hass.async_block_till_done()
    assert hass.states.get("sensor.nest_ha_hub_app_temperature").state not in ("unavailable", "unknown")


async def test_fresh_install_no_app_entities(hass: HomeAssistant, mqtt_mock) -> None:
    """Nothing to move (the app never made MQTT entities): ours are created by name."""
    entry = await _setup(hass)
    async_fire_mqtt_message(hass, "nest_ha/nest_ha/status", "online")
    async_fire_mqtt_message(hass, "nest_ha/nest_ha/system/info", _info("handover"))
    async_fire_mqtt_message(hass, "nest_ha/nest_ha/state", STATE)
    await hass.async_block_till_done()
    ids = {e.unique_id: e.entity_id for e in er.async_entries_for_config_entry(er.async_get(hass), entry.entry_id)}
    assert ids["nest_ha_temperature"] == "sensor.nest_ha_hub_temperature"
    assert ids["nest_ha_ring"] == "event.nest_ha_hub_ring"
    assert _flag(mqtt_mock) == "2"


async def test_removing_the_integration_gives_the_app_its_discovery_back(hass: HomeAssistant, mqtt_mock) -> None:
    entry = await _setup(hass)
    assert await hass.config_entries.async_remove(entry.entry_id)
    await hass.async_block_till_done()
    assert _flag(mqtt_mock) == ""
