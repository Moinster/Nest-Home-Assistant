"""Finding the integration's own device for a Nest, on old and new device registries.

Since HA 2026.10/11 a device belongs to one config entry and identifiers are unique only
within it; the app's MQTT device and ours are separate (linked) devices.
"""

from __future__ import annotations

from homeassistant.core import HomeAssistant
from homeassistant.helpers import device_registry as dr

from .const import DOMAIN


def hub_device(hass: HomeAssistant, entry_id: str, node_id: str) -> dr.DeviceEntry | None:
    devs = dr.async_get(hass)
    ident = (DOMAIN, node_id)
    by_ident = getattr(devs, "async_get_device_by_identifier", None)
    if by_ident is not None:
        return by_ident(ident, entry_id)
    return devs.async_get_device(identifiers={ident})   # HA before 2026.10
