"""Diagnostic sensors from nest_ha/<node>/system/info: app version, boot mode, last boot."""

from __future__ import annotations

from datetime import datetime, timedelta
from typing import Any

from homeassistant.components.sensor import SensorDeviceClass, SensorEntity
from homeassistant.const import EntityCategory
from homeassistant.core import HomeAssistant
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from .entity import NestHubEntity
from .hub import NestHub

BOOT_NEST_HA = "nest_ha"
BOOT_STOCK = "nest_app"


async def async_setup_entry(hass: HomeAssistant, entry: Any, async_add_entities: AddEntitiesCallback) -> None:
    hub = entry.runtime_data
    async_add_entities([AppVersionSensor(hub), BootModeSensor(hub), LastBootSensor(hub)])


class _InfoSensor(NestHubEntity, SensorEntity):
    _attr_entity_category = EntityCategory.DIAGNOSTIC

    @property
    def available(self) -> bool:
        return self.hub.info is not None


class AppVersionSensor(_InfoSensor):
    """The nest-ha version the Nest last reported (kept while it is offline)."""

    def __init__(self, hub: NestHub) -> None:
        super().__init__(hub, "app_version")

    @property
    def native_value(self) -> str | None:
        return (self.hub.info or {}).get("version")


class BootModeSensor(_InfoSensor):
    """Which app the Nest runs: nest-ha while it is online; the stock app after "Switch to
    Nest app" (from HA or Settings) until nest-ha is back; unknown if it just went offline."""

    _attr_device_class = SensorDeviceClass.ENUM
    _attr_options = [BOOT_NEST_HA, BOOT_STOCK]

    def __init__(self, hub: NestHub) -> None:
        super().__init__(hub, "boot_mode")

    @property
    def native_value(self) -> str | None:
        if self.hub.online:
            return BOOT_STOCK if (self.hub.info or {}).get("next_boot") == "stock" else BOOT_NEST_HA
        if (self.hub.info or {}).get("next_boot") == "stock":
            return BOOT_STOCK
        return None


class LastBootSensor(_InfoSensor):
    """When the Nest last booted (its uptime when the info arrived), to the minute."""

    _attr_device_class = SensorDeviceClass.TIMESTAMP

    def __init__(self, hub: NestHub) -> None:
        super().__init__(hub, "last_boot")

    @property
    def native_value(self) -> datetime | None:
        up = (self.hub.info or {}).get("uptime")
        if not isinstance(up, (int, float)) or self.hub.info_received is None:
            return None
        return (self.hub.info_received - timedelta(seconds=up)).replace(second=0, microsecond=0)
