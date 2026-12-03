"""Nest HA Hub: drives the screen of a Nest running the nest-ha app.

Replaced the earlier "Nest HA screen" blueprint: picks what the Nest shows, publishes it over
MQTT and carries out the commands from the Nest's ring. See docs/integration.md.
"""

from __future__ import annotations

from homeassistant.components import mqtt
from homeassistant.config_entries import ConfigEntry
from homeassistant.const import Platform
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import ConfigEntryNotReady
from homeassistant.helpers import device_registry as dr

from .const import CONF_NODE_ID, DOMAIN
from .hub import NestHub

type NestHubConfigEntry = ConfigEntry[NestHub]

# The app update, Restart / Switch to Nest app and diagnostic sensors (docs/updates.md).
PLATFORMS = [Platform.BUTTON, Platform.SENSOR, Platform.UPDATE]


async def async_setup_entry(hass: HomeAssistant, entry: NestHubConfigEntry) -> bool:
    if not await mqtt.async_wait_for_mqtt_client(hass):
        raise ConfigEntryNotReady("MQTT is not available")
    node_id = entry.data[CONF_NODE_ID]

    # The integration's device for this Nest. Since HA 2026.11 a device belongs to one
    # integration, so this is not the app's MQTT device (sensors, ring): HA shows the two as
    # linked devices through the shared ("mqtt", node_id) identifier.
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
    await hass.config_entries.async_forward_entry_setups(entry, PLATFORMS)
    entry.async_on_unload(entry.add_update_listener(_async_reload))
    return True


async def async_unload_entry(hass: HomeAssistant, entry: NestHubConfigEntry) -> bool:
    ok = await hass.config_entries.async_unload_platforms(entry, PLATFORMS)
    await entry.runtime_data.async_stop()
    return ok


async def _async_reload(hass: HomeAssistant, entry: NestHubConfigEntry) -> None:
    """Options changed: start over with the new picks (and re-announce to the Nest).

    Other entry updates don't reload: MQTT discovery updates the entry (its discovery keys)
    when the Nest first announces itself, and a reload then would drop an update in progress."""
    if dict(entry.options) == entry.runtime_data.options:
        return
    await hass.config_entries.async_reload(entry.entry_id)
