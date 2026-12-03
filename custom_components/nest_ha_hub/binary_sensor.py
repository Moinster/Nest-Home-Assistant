"""Occupancy (the Nest's motion sensors) and the backplate link, from nest_ha/<node>/state.

Added once the app has handed its own MQTT entities over (app 0.4.3+, see migrate.py).
"""

from __future__ import annotations

from typing import Any

from homeassistant.components.binary_sensor import BinarySensorDeviceClass, BinarySensorEntity
from homeassistant.const import EntityCategory
from homeassistant.core import HomeAssistant
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from .entity import NestHubEntity
from .hub import NestHub


async def async_setup_entry(hass: HomeAssistant, entry: Any, async_add_entities: AddEntitiesCallback) -> None:
    hub = entry.runtime_data
    hub.on_app_entities(lambda: async_add_entities([OccupancySensor(hub), BackplateSensor(hub)]))


class _StateBinarySensor(NestHubEntity, BinarySensorEntity):
    @property
    def available(self) -> bool:
        return self.hub.online and self.hub.state is not None


class OccupancySensor(_StateBinarySensor):
    _attr_device_class = BinarySensorDeviceClass.OCCUPANCY

    def __init__(self, hub: NestHub) -> None:
        super().__init__(hub, "occupancy")

    @property
    def is_on(self) -> bool | None:
        v = (self.hub.state or {}).get("occupancy")
        return {"ON": True, "OFF": False}.get(v) if isinstance(v, str) else None


class BackplateSensor(_StateBinarySensor):
    """Is the display talking to its backplate (the base with the temperature sensor)?"""

    _attr_device_class = BinarySensorDeviceClass.CONNECTIVITY
    _attr_entity_category = EntityCategory.DIAGNOSTIC

    def __init__(self, hub: NestHub) -> None:
        super().__init__(hub, "backplate")

    @property
    def is_on(self) -> bool | None:
        v = (self.hub.state or {}).get("backplate")
        return v if isinstance(v, bool) else None
