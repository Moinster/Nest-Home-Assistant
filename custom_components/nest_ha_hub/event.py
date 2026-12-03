"""The Nest's ring as an event entity: turns and clicks, from nest_ha/<node>/event.

Added once the app has handed its own MQTT entities over (app 0.4.3+, see migrate.py).
"""

from __future__ import annotations

from typing import Any

from homeassistant.components.event import EventEntity
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers.dispatcher import async_dispatcher_connect
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from .entity import NestHubEntity
from .hub import NestHub

RING_EVENTS = ["rotate_cw", "rotate_ccw", "click", "long_press"]


async def async_setup_entry(hass: HomeAssistant, entry: Any, async_add_entities: AddEntitiesCallback) -> None:
    hub = entry.runtime_data
    hub.on_app_entities(lambda: async_add_entities([RingEvent(hub)]))


class RingEvent(NestHubEntity, EventEntity):
    _attr_event_types = RING_EVENTS

    def __init__(self, hub: NestHub) -> None:
        super().__init__(hub, "ring")

    async def async_added_to_hass(self) -> None:
        await super().async_added_to_hass()
        self.async_on_remove(async_dispatcher_connect(self.hass, self.hub.event_signal, self._on_event))

    @callback
    def _on_event(self, ev: dict[str, Any]) -> None:
        kind = ev.get("event_type")
        if kind not in RING_EVENTS:
            return
        steps = ev.get("steps")
        self._trigger_event(kind, {"steps": steps if isinstance(steps, int) else 1})
        self.async_write_ha_state()

    @property
    def available(self) -> bool:
        return self.hub.online
