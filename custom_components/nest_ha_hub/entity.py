"""Base for the integration's own entities on the Nest's device (update, buttons, sensors)."""

from __future__ import annotations

from homeassistant.core import callback
from homeassistant.helpers.device_registry import DeviceInfo
from homeassistant.helpers.dispatcher import async_dispatcher_connect
from homeassistant.helpers.entity import Entity

from .const import DOMAIN
from .hub import NestHub


class NestHubEntity(Entity):
    """Updated from nest_ha/<node>/system/info and the app's online/offline status."""

    _attr_has_entity_name = True
    _attr_should_poll = False

    def __init__(self, hub: NestHub, key: str) -> None:
        self.hub = hub
        self._attr_translation_key = key
        self._attr_unique_id = f"{hub.node_id}_{key}"
        self._attr_device_info = DeviceInfo(identifiers={(DOMAIN, hub.node_id)})

    async def async_added_to_hass(self) -> None:
        self.async_on_remove(async_dispatcher_connect(self.hass, self.hub.signal, self._on_system))

    @callback
    def _on_system(self) -> None:
        self.async_write_ha_state()

    @property
    def available(self) -> bool:
        """Needs the app to be running (buttons, update)."""
        return self.hub.online and self.hub.info is not None
