"""Moving the app's own MQTT entities to the integration's device, keeping their entity ids.

Before 0.4.3 the nest-ha app made its sensors, occupancy and ring with MQTT discovery, on an
MQTT device of its own; HA (2026.11+) can't share a device between two integrations, so the
Nest showed as two devices. From 0.4.3 the integration owns those entities on its single
device, and the app clears its discovery once it sees the integration (system/integration).

Each MQTT entity's registry entry is replaced by the integration's, under the same entity
id: HA keeps history and statistics by entity id, and automations and dashboards keep
working. The user's own changes (name, icon, area, labels, aliases, hidden, display
precision) come along.
"""

from __future__ import annotations

import asyncio
import logging

from homeassistant.config_entries import ConfigEntry
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers import device_registry as dr
from homeassistant.helpers import entity_registry as er

from .const import APP_ENTITIES, DOMAIN

_LOGGER = logging.getLogger(__name__)


def app_unique_id(node_id: str, key: str) -> str:
    return f"{node_id}_{key}"


@callback
def migrated(hass: HomeAssistant, node_id: str) -> bool:
    """The integration already owns the app's entities (a previous run moved them)."""
    ents = er.async_get(hass)
    return any(ents.async_get_entity_id(domain, DOMAIN, app_unique_id(node_id, key))
               for key, (domain, _obj) in APP_ENTITIES.items())


# Removing a live entity's registry entry makes the entity remove itself (and its state) a
# moment later; until then its entity id counts as taken and a new entry would get "_2".
RELEASE_WAIT_S = 5.0


async def async_migrate_app_entities(hass: HomeAssistant, entry: ConfigEntry, node_id: str) -> list[str]:
    """Take over the app's MQTT entities. Returns the entity ids moved."""
    ents = er.async_get(hass)
    olds: list[tuple[str, str, er.RegistryEntry]] = []
    for key, (domain, obj) in APP_ENTITIES.items():
        uid = app_unique_id(node_id, key)
        if ents.async_get_entity_id(domain, DOMAIN, uid):
            continue
        old_id = ents.async_get_entity_id(domain, "mqtt", f"{node_id}_{obj}")
        if old_id is None:
            continue
        old = ents.async_get(old_id)
        assert old is not None
        ents.async_remove(old_id)
        olds.append((domain, uid, old))
    # Wait for the MQTT entities to let go of their ids (normally a loop iteration or two).
    loop = asyncio.get_running_loop()
    deadline = loop.time() + RELEASE_WAIT_S
    while any(hass.states.get(o.entity_id) is not None for _d, _u, o in olds) and loop.time() < deadline:
        await asyncio.sleep(0.05)
    for _d, _u, o in olds:
        if hass.states.get(o.entity_id) is not None:
            _LOGGER.debug("%s still has a state after %s s: removing it", o.entity_id, RELEASE_WAIT_S)
            hass.states.async_remove(o.entity_id)
    moved = []
    for domain, uid, old in olds:
        old_id = old.entity_id
        new = ents.async_get_or_create(domain, DOMAIN, uid, config_entry=entry,
                                       suggested_object_id=old_id.split(".", 1)[1],
                                       disabled_by=old.disabled_by, hidden_by=old.hidden_by)
        ents.async_update_entity(new.entity_id, name=old.name, icon=old.icon, area_id=old.area_id,
                                 labels=set(old.labels), aliases=old.aliases)
        if domain == "sensor" and old.options.get("sensor"):
            ents.async_update_entity_options(new.entity_id, "sensor", dict(old.options["sensor"]))
        if new.entity_id != old_id:
            _LOGGER.warning("%s became %s (the old id was taken)", old_id, new.entity_id)
        moved.append(new.entity_id)
    if moved:
        _LOGGER.info("Nest %s: took over %s from the app's MQTT device", node_id, ", ".join(moved))
    return moved


@callback
def remove_empty_app_device(hass: HomeAssistant, node_id: str) -> bool:
    """The app's MQTT device, once its entities have moved and the app has cleared its
    discovery: MQTT doesn't remove it by itself (its entities were removed before their
    configs), so it would stay as an empty device. Returns True if one was removed."""
    devs = dr.async_get(hass)
    ents = er.async_get(hass)
    removed = False
    for mqtt_entry in hass.config_entries.async_entries("mqtt"):
        for dev in dr.async_entries_for_config_entry(devs, mqtt_entry.entry_id):
            if ("mqtt", node_id) not in dev.identifiers:
                continue
            if er.async_entries_for_device(ents, dev.id, include_disabled_entities=True):
                continue
            devs.async_remove_device(dev.id)
            _LOGGER.info("Nest %s: removed the app's empty MQTT device", node_id)
            removed = True
    return removed
