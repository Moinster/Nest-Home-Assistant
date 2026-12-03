"""Sensors on the Nest's device.

- Readings (temperature, humidity, ambient light) from nest_ha/<node>/state, once the app
  has handed its own MQTT entities over (app 0.4.3+, see migrate.py).
- Diagnostics from nest_ha/<node>/system/info: app version, boot mode, last boot.
"""

from __future__ import annotations

from datetime import datetime, timedelta
from typing import Any

from homeassistant.components.sensor import SensorDeviceClass, SensorEntity, SensorStateClass
from homeassistant.const import PERCENTAGE, EntityCategory, UnitOfTemperature
from homeassistant.core import HomeAssistant
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from .entity import NestHubEntity
from .hub import NestHub

BOOT_NEST_HA = "nest_ha"
BOOT_STOCK = "nest_app"


async def async_setup_entry(hass: HomeAssistant, entry: Any, async_add_entities: AddEntitiesCallback) -> None:
    hub = entry.runtime_data
    async_add_entities([AppVersionSensor(hub), BootModeSensor(hub), LastBootSensor(hub)])
    hub.on_app_entities(lambda: async_add_entities(
        [ReadingSensor(hub, k, f, dc, unit) for k, f, dc, unit in READINGS]))


# key (translation + unique id), field in the app's state JSON, device class, unit
READINGS = [
    ("temperature", "temperature", SensorDeviceClass.TEMPERATURE, UnitOfTemperature.CELSIUS),
    ("humidity", "humidity", SensorDeviceClass.HUMIDITY, PERCENTAGE),
    # Raw visible count from the backplate's light sensor: not lux, so no class or unit.
    ("ambient_light", "light", None, None),
]


class ReadingSensor(NestHubEntity, SensorEntity):
    """One reading from the app's state topic (published every 30 s, retained)."""

    _attr_state_class = SensorStateClass.MEASUREMENT

    def __init__(self, hub: NestHub, key: str, field: str, device_class: SensorDeviceClass | None,
                 unit: str | None) -> None:
        super().__init__(hub, key)
        self._field = field
        self._attr_device_class = device_class
        self._attr_native_unit_of_measurement = unit
        if key == "temperature":
            self._attr_suggested_display_precision = 1
        if key == "ambient_light":
            self._attr_icon = "mdi:brightness-5"

    @property
    def available(self) -> bool:
        return self.hub.online and self.hub.state is not None

    @property
    def native_value(self) -> float | None:
        v = (self.hub.state or {}).get(self._field)
        return v if isinstance(v, (int, float)) and not isinstance(v, bool) else None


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
