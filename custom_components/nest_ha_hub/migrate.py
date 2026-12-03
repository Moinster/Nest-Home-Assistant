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

import logging

from homeassistant.config_entries import ConfigEntry
from homeassistant.core import HomeAssistant, callback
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


@callback
def migrate_app_entities(hass: HomeAssistant, entry: ConfigEntry, node_id: str) -> list[str]:
    """Take over the app's MQTT entities. Returns the entity ids moved."""
    ents = er.async_get(hass)
    moved = []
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
