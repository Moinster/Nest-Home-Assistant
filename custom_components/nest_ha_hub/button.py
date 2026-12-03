"""Buttons on the Nest's device: Restart (reboot the Nest) and Switch to Nest app.

"Switch to Nest app" does what Settings > Nest app does on the Nest: the stock app runs
from the next boot on, until nest-ha is installed again (docs/boot.md). HA asks for no
confirmation on button entities; add `confirmation:` to a dashboard button if wanted.
"""

from __future__ import annotations

from typing import Any

from homeassistant.components.button import ButtonDeviceClass, ButtonEntity
from homeassistant.const import EntityCategory
from homeassistant.core import HomeAssistant
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from .entity import NestHubEntity
from .hub import NestHub


async def async_setup_entry(hass: HomeAssistant, entry: Any, async_add_entities: AddEntitiesCallback) -> None:
    hub = entry.runtime_data
    async_add_entities([NestButton(hub, "restart", "reboot"), NestButton(hub, "nest_app", "stock")])


class NestButton(NestHubEntity, ButtonEntity):
    _attr_entity_category = EntityCategory.CONFIG

    def __init__(self, hub: NestHub, key: str, cmd: str) -> None:
        super().__init__(hub, key)
        self._cmd = cmd
        if key == "restart":
            self._attr_device_class = ButtonDeviceClass.RESTART

    async def async_press(self) -> None:
        await self.hub.async_send_system({"cmd": self._cmd})
