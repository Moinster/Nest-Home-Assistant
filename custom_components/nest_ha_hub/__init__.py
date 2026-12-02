"""Nest HA Hub: drives the screen of a Nest running the nest-ha app.

Replaced the earlier "Nest HA screen" blueprint: picks what the Nest shows, publishes it over
MQTT and carries out the commands from the Nest's ring. See docs/integration.md.
"""

from __future__ import annotations

from homeassistant.components import mqtt
from homeassistant.config_entries import ConfigEntry
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import ConfigEntryNotReady
from homeassistant.helpers import device_registry as dr

from .const import CONF_NODE_ID, DOMAIN
from .hub import NestHub

type NestHubConfigEntry = ConfigEntry[NestHub]


async def async_setup_entry(hass: HomeAssistant, entry: NestHubConfigEntry) -> bool:
    if not await mqtt.async_wait_for_mqtt_client(hass):
        raise ConfigEntryNotReady("MQTT is not available")
    node_id = entry.data[CONF_NODE_ID]

    # One HA device per Nest. The nest-ha app's own MQTT discovery (sensors, ring) uses
    # the identifier ("mqtt", node_id): sharing it puts everything on the same device.
    dr.async_get(hass).async_get_or_create(
        config_entry_id=entry.entry_id,
        identifiers={(DOMAIN, node_id), ("mqtt", node_id)},
        manufacturer="Nest (custom firmware)",
        model="Learning Thermostat Gen 2",
        name=entry.title,
    )

    hub = NestHub(hass, node_id, dict(entry.options))
    await hub.async_start()
    entry.runtime_data = hub
    entry.async_on_unload(entry.add_update_listener(_async_reload))
    return True


async def async_unload_entry(hass: HomeAssistant, entry: NestHubConfigEntry) -> bool:
    await entry.runtime_data.async_stop()
    return True


async def _async_reload(hass: HomeAssistant, entry: NestHubConfigEntry) -> None:
    """Options changed: start over with the new picks (and re-announce to the Nest)."""
    await hass.config_entries.async_reload(entry.entry_id)
