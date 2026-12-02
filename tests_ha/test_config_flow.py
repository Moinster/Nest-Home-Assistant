"""Config flow (MQTT discovery, manual) and options flow."""

from homeassistant import config_entries
from homeassistant.core import HomeAssistant
from homeassistant.data_entry_flow import FlowResultType
from homeassistant.helpers.service_info.mqtt import MqttServiceInfo
from pytest_homeassistant_custom_component.common import MockConfigEntry

from custom_components.nest_ha_hub.const import DOMAIN


def _discovery(topic: str) -> MqttServiceInfo:
    return MqttServiceInfo(topic=topic, payload="online", qos=0, retain=True, subscribed_topic="nest_ha/+/status",
                           timestamp=0)


async def test_user_flow(hass: HomeAssistant, mqtt_mock) -> None:
    result = await hass.config_entries.flow.async_init(DOMAIN, context={"source": config_entries.SOURCE_USER})
    assert result["type"] is FlowResultType.FORM
    result = await hass.config_entries.flow.async_configure(result["flow_id"], {"node_id": "bad id!"})
    assert result["errors"] == {"node_id": "invalid_node_id"}
    result = await hass.config_entries.flow.async_configure(result["flow_id"], {"node_id": "hall"})
    assert result["type"] is FlowResultType.CREATE_ENTRY
    assert result["title"] == "Nest HA Hub (hall)"
    assert result["data"] == {"node_id": "hall"}


async def test_mqtt_discovery_flow(hass: HomeAssistant, mqtt_mock) -> None:
    result = await hass.config_entries.flow.async_init(
        DOMAIN, context={"source": config_entries.SOURCE_MQTT}, data=_discovery("nest_ha/nest_ha/status"))
    assert result["type"] is FlowResultType.FORM and result["step_id"] == "confirm"
    result = await hass.config_entries.flow.async_configure(result["flow_id"], {})
    assert result["type"] is FlowResultType.CREATE_ENTRY
    assert result["title"] == "Nest HA Hub" and result["data"] == {"node_id": "nest_ha"}

    # The same Nest again: already configured.
    result = await hass.config_entries.flow.async_init(
        DOMAIN, context={"source": config_entries.SOURCE_MQTT}, data=_discovery("nest_ha/nest_ha/status"))
    assert result["type"] is FlowResultType.ABORT and result["reason"] == "already_configured"


async def test_mqtt_discovery_bad_topic(hass: HomeAssistant, mqtt_mock) -> None:
    result = await hass.config_entries.flow.async_init(
        DOMAIN, context={"source": config_entries.SOURCE_MQTT}, data=_discovery("nest_ha/a/b/status"))
    assert result["type"] is FlowResultType.ABORT and result["reason"] == "invalid_discovery_info"


async def test_options_flow(hass: HomeAssistant, mqtt_mock) -> None:
    entry = MockConfigEntry(domain=DOMAIN, data={"node_id": "nest_ha"}, unique_id="nest_ha")
    entry.add_to_hass(hass)
    hass.states.async_set("light.a", "on", {"friendly_name": "Lamp"})
    hass.states.async_set("switch.b", "off")

    result = await hass.config_entries.options.async_init(entry.entry_id)
    assert result["step_id"] == "init"
    picks = {"entities": ["light.a", "switch.b"], "calendars": ["calendar.home"],
             "glance_entities": [f"sensor.s{i}" for i in range(6)]}
    result = await hass.config_entries.options.async_configure(result["flow_id"], picks)
    assert result["errors"] == {"glance_entities": "too_many_glance"}

    picks["glance_entities"] = ["sensor.s1"]
    result = await hass.config_entries.options.async_configure(result["flow_id"], picks)
    assert result["step_id"] == "order"
    # Move the lamp to the front; leave the forecast out (it is put back at the end).
    result = await hass.config_entries.options.async_configure(
        result["flow_id"], {"screen_order": ["light.a", "page:glance", "switch.b", "page:calendar"]})
    assert result["step_id"] == "theme"
    result = await hass.config_entries.options.async_configure(
        result["flow_id"], {"theme": "midnight", "accent": "custom", "accent_hex": "nope"})
    assert result["errors"] == {"accent_hex": "invalid_color"}
    result = await hass.config_entries.options.async_configure(
        result["flow_id"], {"theme": "midnight", "accent": "custom", "accent_hex": "#00AA88"})
    assert result["type"] is FlowResultType.CREATE_ENTRY
    assert entry.options["theme"] == "midnight" and entry.options["accent"] == "custom"
    assert entry.options["accent_hex"] == "#00aa88"
    assert entry.options["screen_order"] == ["light.a", "page:glance", "switch.b", "page:calendar", "forecast"]
    assert entry.options["entities"] == ["light.a", "switch.b"]
