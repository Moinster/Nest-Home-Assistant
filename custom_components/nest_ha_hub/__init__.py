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
from homeassistant.helpers import entity_registry as er

from .const import CONF_NODE_ID, DOMAIN
from .hub import NestHub

type NestHubConfigEntry = ConfigEntry[NestHub]

# The app update, Restart / Switch to Nest app and diagnostic sensors (docs/updates.md).
PLATFORMS = [Platform.BUTTON, Platform.SENSOR, Platform.UPDATE]


async def async_setup_entry(hass: HomeAssistant, entry: NestHubConfigEntry) -> bool:
    if not await mqtt.async_wait_for_mqtt_client(hass):
        raise ConfigEntryNotReady("MQTT is not available")
    node_id = entry.data[CONF_NODE_ID]

    _one_device(hass, entry, node_id)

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


def _one_device(hass: HomeAssistant, entry: NestHubConfigEntry, node_id: str) -> None:
    """One HA device per Nest: the one the app's MQTT discovery made (sensors, ring; its
    identifier is ("mqtt", node_id)). The integration's entities join it.

    Older versions could end up with a second device of the integration's own with the
    same identifiers. Its entities move over to the app's device and it is removed."""
    devs = dr.async_get(hass)
    ents = er.async_get(hass)
    app_id, own_id = ("mqtt", node_id), (DOMAIN, node_id)
    mqtt_entries = {e.entry_id for e in hass.config_entries.async_entries("mqtt")}
    found = [d for d in devs.devices.values() if app_id in d.identifiers or own_id in d.identifiers]
    target = next((d for d in found if app_id in d.identifiers and set(d.config_entries) & mqtt_entries), None)
    if target is None:
        # The app hasn't announced itself yet: make the device; its discovery joins it.
        devs.async_get_or_create(
            config_entry_id=entry.entry_id,
            identifiers={own_id, app_id},
            manufacturer="Nest (custom firmware)",
            model="Learning Thermostat Gen 2",
            name=entry.title,
        )
        return
    for dup in found:
        if dup.id == target.id:
            continue
        for ent in er.async_entries_for_device(ents, dup.id, include_disabled_entities=True):
            if ent.config_entry_id == entry.entry_id:
                ents.async_update_entity(ent.entity_id, device_id=target.id)
        if set(dup.config_entries) <= {entry.entry_id}:
            devs.async_remove_device(dup.id)
        else:
            devs.async_update_device(dup.id, remove_config_entry_id=entry.entry_id,
                                     new_identifiers=dup.identifiers - {own_id, app_id})
    devs.async_update_device(target.id, add_config_entry_id=entry.entry_id, merge_identifiers={own_id})


async def _async_reload(hass: HomeAssistant, entry: NestHubConfigEntry) -> None:
    """Options changed: start over with the new picks (and re-announce to the Nest).

    Other entry updates don't reload: MQTT discovery updates the entry (its discovery keys)
    when the Nest first announces itself, and a reload then would drop an update in progress."""
    if dict(entry.options) == entry.runtime_data.options:
        return
    await hass.config_entries.async_reload(entry.entry_id)
