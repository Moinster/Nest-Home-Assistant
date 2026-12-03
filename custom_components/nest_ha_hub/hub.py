"""Runtime for one Nest: publishes its screen topics and carries out the ring's commands.

It replaced the project's earlier automation blueprint (same JSON). Topics (base =
nest_ha/<node id>/ui) are described in docs/ui.md:
  entities, state/<entity_id>, weather, forecast, pages, layout, theme  (HA -> Nest, retained)
  cmd                                                             (Nest -> HA)
and the system topics (base nest_ha/<node id>/system, docs/updates.md):
  info   app version, boot mode, uptime, update progress           (Nest -> HA, retained)
  cmd    reboot, stock, update                                     (HA -> Nest, not retained)
  integration  "1" while this integration is set up                (HA -> Nest, retained)
and the app's readings: nest_ha/<node id>/state (retained) and .../event (ring).
"""

from __future__ import annotations

import asyncio
import json
import logging
from datetime import timedelta
from typing import Any, Awaitable, Callable

from homeassistant.components import mqtt
from homeassistant.const import EVENT_HOMEASSISTANT_STARTED
from homeassistant.core import CoreState, Event, HomeAssistant, callback
from homeassistant.helpers import area_registry as ar
from homeassistant.helpers import device_registry as dr
from homeassistant.helpers import entity_registry as er
from homeassistant.helpers.dispatcher import async_dispatcher_send
from homeassistant.helpers.event import (
    async_track_state_change_event,
    async_track_time_interval,
)
from homeassistant.helpers.template import Template
from homeassistant.util import dt as dt_util

from . import payloads as P
from .devices import hub_device
from .migrate import remove_empty_app_device
from .const import (
    CALENDAR_DAYS,
    CONF_CALENDARS,
    CONF_ACCENT,
    CONF_ACCENT_HEX,
    CONF_ENTITIES,
    CONF_GLANCE,
    CONF_ORDER,
    CONF_ROOMS,
    CONF_THEME,
    CONF_WEATHER,
    DEFAULT_THEME,
    GLANCE_MAX,
    PAGES_INTERVAL_MIN,
    SIGNAL_EVENT,
    SIGNAL_SYSTEM,
    TOPIC_EVENT,
    TOPIC_PREFIX,
    TOPIC_STATE,
    TOPIC_SYSTEM_CMD,
    TOPIC_SYSTEM_INFO,
    TOPIC_SYSTEM_INTEGRATION,
    WEATHER_INTERVAL_MIN,
)

_LOGGER = logging.getLogger(__name__)

# Same value text the old blueprint showed: rounded numbers (display precision), translated states.
_GLANCE_VALUE = "{{ states(e, rounded=True) if is_number(states(e)) else state_translated(e) }}"


class NestHub:
    """One Nest screen, configured by a config entry's options."""

    def __init__(self, hass: HomeAssistant, node_id: str, options: dict[str, Any]) -> None:
        self.hass = hass
        self.node_id = node_id
        self.options = dict(options)
        self.base = f"{TOPIC_PREFIX}/{node_id}/ui"
        self.entities: list[str] = list(options.get(CONF_ENTITIES, []))
        self.rooms: list[str] = list(options.get(CONF_ROOMS, []))
        self.weather: str | None = options.get(CONF_WEATHER) or None
        self.calendars: list[str] = list(options.get(CONF_CALENDARS, []))
        self.glance: list[str] = list(options.get(CONF_GLANCE, []))[:GLANCE_MAX]
        self.saved_order: list[str] = list(options.get(CONF_ORDER, []))
        self.theme: str = options.get(CONF_THEME) or DEFAULT_THEME
        self.accent: str | None = options.get(CONF_ACCENT)
        self.accent_hex: str | None = options.get(CONF_ACCENT_HEX)
        self.room_items: list[dict[str, str]] = []
        # From nest_ha/<node>/system/info and .../status (docs/updates.md).
        self.online = False
        self.info: dict[str, Any] | None = None
        self.info_received: Any = None          # when info last arrived (for uptime)
        self.signal = SIGNAL_SYSTEM.format(node_id)
        self.event_signal = SIGNAL_EVENT.format(node_id)
        self.state: dict[str, Any] | None = None   # the app's readings (nest_ha/<node>/state)
        # The integration owns the app's entities (sensors, occupancy, ring) once the app says
        # it handed them over (info "entities": "integration", 0.4.3+) or a previous run did.
        self.app_entities = False
        self._app_entity_cbs: list[Callable[[], None]] = []
        self._take_over: Callable[[], Awaitable[Any]] | None = None
        self._taking_over = False
        self._app_device_checked = False
        self.entry_id: str | None = None      # set by __init__ (for the device's app version)
        self._sw: str | None = None
        self._unsubs: list[Any] = []
        self._state_unsub: Any = None
        self._lock = asyncio.Lock()   # commands in order

    # ---- lifecycle ----

    async def async_start(self) -> None:
        self._unsubs.append(await mqtt.async_subscribe(
            self.hass, f"{TOPIC_PREFIX}/{self.node_id}/status", self._on_status))
        self._unsubs.append(await mqtt.async_subscribe(self.hass, f"{self.base}/cmd", self._on_cmd))
        self._unsubs.append(await mqtt.async_subscribe(
            self.hass, f"{TOPIC_PREFIX}/{self.node_id}/{TOPIC_SYSTEM_INFO}", self._on_info))
        self._unsubs.append(await mqtt.async_subscribe(
            self.hass, f"{TOPIC_PREFIX}/{self.node_id}/{TOPIC_STATE}", self._on_state_msg))
        self._unsubs.append(await mqtt.async_subscribe(
            self.hass, f"{TOPIC_PREFIX}/{self.node_id}/{TOPIC_EVENT}", self._on_event_msg))
        # Tell the app we're here (retained). "2" once we own its entities: it then clears its
        # own MQTT discovery; "1" asks it to report "handover" so we can take them over first.
        await self.async_set_present(True)
        if self.weather:
            self._unsubs.append(async_track_state_change_event(
                self.hass, [self.weather, "sun.sun"], self._on_weather_change))
        self._unsubs.append(async_track_time_interval(
            self.hass, self._on_weather_timer, timedelta(minutes=WEATHER_INTERVAL_MIN)))
        self._unsubs.append(async_track_time_interval(
            self.hass, self._on_pages_timer, timedelta(minutes=PAGES_INTERVAL_MIN)))
        if self.hass.state is CoreState.running:
            self.hass.async_create_task(self.async_announce())
        else:
            self._unsubs.append(self.hass.bus.async_listen_once(
                EVENT_HOMEASSISTANT_STARTED, self._on_started))

    async def async_stop(self) -> None:
        for unsub in self._unsubs:
            unsub()
        self._unsubs.clear()
        if self._state_unsub:
            self._state_unsub()
            self._state_unsub = None

    # ---- what the Nest may show / control ----

    def _compute_rooms(self) -> None:
        """Every light in the picked areas (directly or through its device), without light
        groups, without picked entities and without repeats; names lose the room prefix."""
        areas = ar.async_get(self.hass)
        ents = er.async_get(self.hass)
        devs = dr.async_get(self.hass)
        seen: set[str] = set(self.entities)
        items: list[dict[str, str]] = []
        for area_id in self.rooms:
            area = areas.async_get_area(area_id)
            if area is None:
                continue
            ids = [e.entity_id for e in er.async_entries_for_area(ents, area_id)]
            for dev in dr.async_entries_for_area(devs, area_id):
                ids.extend(e.entity_id for e in er.async_entries_for_device(ents, dev.id)
                           if e.area_id is None)
            for eid in ids:
                if not eid.startswith("light.") or eid in seen:
                    continue
                st = self.hass.states.get(eid)
                if st is not None and st.attributes.get("entity_id") is not None:
                    continue                                       # a light group
                seen.add(eid)
                fn = (st.attributes.get("friendly_name") if st else None) or eid
                items.append({"id": eid, "name": P.room_light_name(fn, area.name), "room": area.name})
        self.room_items = items

    @property
    def allowed(self) -> list[str]:
        return self.entities + [r["id"] for r in self.room_items]

    def _room_names(self) -> dict[str, str]:
        areas = ar.async_get(self.hass)
        names = {}
        for area_id in self.rooms:
            area = areas.async_get_area(area_id)
            # Only rooms that have lights get a screen (the Nest skips empty ones anyway).
            if area and any(r["room"] == area.name for r in self.room_items):
                names[area_id] = area.name
        return names

    def order(self) -> list[str]:
        return P.resolve_order(self.saved_order, self.entities, self.rooms,
                               bool(self.calendars), bool(self.glance))

    # ---- publishing ----

    async def _publish(self, topic: str, payload: Any) -> None:
        await mqtt.async_publish(self.hass, f"{self.base}/{topic}", json.dumps(payload), retain=True)

    async def async_announce(self) -> None:
        """Everything, as on the Nest's "online": entity list, layout, states, weather, pages."""
        self._compute_rooms()
        names = []
        for eid in self.entities:
            st = self.hass.states.get(eid)
            names.append((eid, (st.attributes.get("friendly_name") if st else None) or eid))
        await self._publish("entities", P.entities_payload(names, self.room_items))
        await self._publish("theme", P.theme_payload(self.theme, self.accent, self.accent_hex))
        await self._publish("layout", P.layout_payload(self.order(), self._room_names(), self.theme))
        self._track_states()
        for eid in self.allowed:
            await self._publish_state(eid)
        await self.async_publish_weather()
        await self.async_publish_pages()

    def _track_states(self) -> None:
        if self._state_unsub:
            self._state_unsub()
        self._state_unsub = async_track_state_change_event(self.hass, self.allowed, self._on_state)

    async def _publish_state(self, eid: str) -> None:
        st = self.hass.states.get(eid)
        await self._publish(f"state/{eid}", P.state_payload(eid, st.state if st else None,
                                                            dict(st.attributes) if st else {},
                                                            self.hass.config.units.temperature_unit))

    async def _forecasts(self, kind: str) -> list[dict[str, Any]]:
        try:
            resp = await self.hass.services.async_call(
                "weather", "get_forecasts", {"entity_id": self.weather, "type": kind},
                blocking=True, return_response=True)
        except Exception as err:  # noqa: BLE001 - a weather entity without that forecast type
            _LOGGER.debug("No %s forecast from %s: %s", kind, self.weather, err)
            return []
        return list(((resp or {}).get(self.weather) or {}).get("forecast") or [])

    async def async_publish_weather(self) -> None:
        if not self.weather:
            return
        st = self.hass.states.get(self.weather)
        attrs = dict(st.attributes) if st else {}
        daily = await self._forecasts("daily")
        hourly = await self._forecasts("hourly")
        sun = self.hass.states.get("sun.sun")
        await self._publish("weather", P.weather_payload(
            st.state if st else None, attrs, daily, bool(sun and sun.state == "below_horizon")))
        await self._publish("forecast", P.forecast_payload(
            daily, hourly, attrs.get("temperature_unit"), dt_util.get_default_time_zone()))

    async def _calendar(self) -> list[dict[str, str]]:
        try:
            resp = await self.hass.services.async_call(
                "calendar", "get_events",
                {"entity_id": self.calendars, "duration": {"days": CALENDAR_DAYS}},
                blocking=True, return_response=True)
        except Exception as err:  # noqa: BLE001
            _LOGGER.debug("Calendar events unavailable: %s", err)
            resp = {}
        events: list[dict[str, Any]] = []
        for cal in self.calendars:
            events.extend(((resp or {}).get(cal) or {}).get("events") or [])
        return P.calendar_items(events, dt_util.now(), dt_util.get_default_time_zone())

    def _glance(self) -> list[dict[str, str]]:
        devs = dr.async_get(self.hass)
        ents = er.async_get(self.hass)
        items = []
        for eid in self.glance:
            st = self.hass.states.get(eid)
            value = Template(_GLANCE_VALUE, self.hass).async_render({"e": eid}, parse_result=False)
            fn = (st.attributes.get("friendly_name") if st else None) or eid
            entry = ents.async_get(eid)
            dev = devs.async_get(entry.device_id) if entry and entry.device_id else None
            dn = (dev.name_by_user or dev.name) if dev else None
            unit = st.attributes.get("unit_of_measurement") if st else None
            items.append(P.glance_item(P.glance_label(fn, dn), str(value), unit))
        return items

    async def async_publish_pages(self) -> None:
        cal = await self._calendar() if self.calendars else None
        glance = self._glance() if self.glance else None
        await self._publish("pages", P.pages_payload(cal, glance))

    # ---- events (callbacks schedule the async work) ----

    def _run(self, coro: Any) -> None:
        self.hass.async_create_task(coro, eager_start=False)

    @callback
    def _on_started(self, _event: Event) -> None:
        self._run(self.async_announce())

    @callback
    def _on_status(self, msg: mqtt.ReceiveMessage) -> None:
        # The Nest app publishes "online" (retained) whenever it (re)connects.
        online = msg.payload == "online"
        if online:
            self._run(self.async_announce())
        if online != self.online:
            self.online = online
            async_dispatcher_send(self.hass, self.signal)

    @callback
    def _on_info(self, msg: mqtt.ReceiveMessage) -> None:
        try:
            info = json.loads(msg.payload)
        except (TypeError, ValueError):
            return
        if not isinstance(info, dict) or not isinstance(info.get("version"), str):
            return
        self.info = info
        self.info_received = dt_util.utcnow()
        if self.entry_id and info["version"] != self._sw:
            self._sw = info["version"]
            dev = hub_device(self.hass, self.entry_id, self.node_id)
            if dev is not None:
                dr.async_get(self.hass).async_update_device(dev.id, sw_version=f"nest-ha {self._sw}")
        self._maybe_take_over()
        if self.app_entities and info.get("entities") == "integration" and not self._app_device_checked:
            # The app has cleared its discovery: its MQTT device is empty now.
            self._app_device_checked = True
            remove_empty_app_device(self.hass, self.node_id)
        async_dispatcher_send(self.hass, self.signal)

    async def async_set_present(self, present: bool) -> None:
        flag = ("2" if self.app_entities else "1") if present else ""
        await mqtt.async_publish(self.hass, f"{TOPIC_PREFIX}/{self.node_id}/{TOPIC_SYSTEM_INTEGRATION}",
                                 flag, retain=True)

    # ---- the app's entities (sensors, occupancy, ring) ----

    @callback
    def setup_app_entities(self, take_over: Callable[[], Awaitable[Any]], already: bool) -> None:
        """take_over moves the app's MQTT entities to us (migrate.py); already = a previous
        run did. Platforms register with on_app_entities() and add theirs when it happens."""
        self._take_over = take_over
        if already:
            self.app_entities = True

    @callback
    def on_app_entities(self, add: Callable[[], None]) -> None:
        if self.app_entities:
            add()
        else:
            self._app_entity_cbs.append(add)

    @callback
    def _maybe_take_over(self) -> None:
        if (self.app_entities or self._taking_over or not self.info
                or self.info.get("entities") not in ("handover", "integration")):
            return
        self._taking_over = True
        self._run(self._async_take_over())

    async def _async_take_over(self) -> None:
        """The app (0.4.3+) still has its MQTT entities: move them to us first (same entity
        ids; the live MQTT entities have to let go of them, so this waits a moment), add
        ours, then tell the app to clear its discovery."""
        try:
            if self._take_over:
                await self._take_over()
        finally:
            self._taking_over = False
        self.app_entities = True
        cbs, self._app_entity_cbs = self._app_entity_cbs, []
        for add in cbs:
            add()
        await self.async_set_present(True)

    @callback
    def _on_state_msg(self, msg: mqtt.ReceiveMessage) -> None:
        try:
            state = json.loads(msg.payload)
        except (TypeError, ValueError):
            return
        if isinstance(state, dict):
            self.state = state
            async_dispatcher_send(self.hass, self.signal)

    @callback
    def _on_event_msg(self, msg: mqtt.ReceiveMessage) -> None:
        try:
            ev = json.loads(msg.payload)
        except (TypeError, ValueError):
            return
        if isinstance(ev, dict) and isinstance(ev.get("event_type"), str):
            async_dispatcher_send(self.hass, self.event_signal, ev)

    async def async_send_system(self, payload: dict[str, Any]) -> None:
        """A command for the Nest app (never retained: it would repeat after every reconnect)."""
        await mqtt.async_publish(self.hass, f"{TOPIC_PREFIX}/{self.node_id}/{TOPIC_SYSTEM_CMD}",
                                 json.dumps(payload), retain=False)

    @callback
    def _on_state(self, event: Event) -> None:
        self._run(self._publish_state(event.data["entity_id"]))

    @callback
    def _on_weather_change(self, event: Event) -> None:
        if event.data["entity_id"] == "sun.sun":
            old, new = event.data.get("old_state"), event.data.get("new_state")
            if old is not None and new is not None and old.state == new.state:
                return                                  # elevation updates: not day/night
        self._run(self.async_publish_weather())

    @callback
    def _on_weather_timer(self, _now: Any) -> None:
        self._run(self.async_publish_weather())

    @callback
    def _on_pages_timer(self, _now: Any) -> None:
        self._run(self.async_publish_pages())

    @callback
    def _on_cmd(self, msg: mqtt.ReceiveMessage) -> None:
        try:
            cmd = json.loads(msg.payload)
        except (TypeError, ValueError):
            return
        eid = cmd.get("entity_id") if isinstance(cmd, dict) else None
        st = self.hass.states.get(eid) if isinstance(eid, str) else None
        call = P.command_to_service(cmd, self.allowed, dict(st.attributes) if st else None)
        if call is None:
            _LOGGER.debug("Ignored command from %s: %s", self.node_id, msg.payload)
            return
        self._run(self._call(*call))

    async def _call(self, domain: str, service: str, data: dict[str, Any]) -> None:
        async with self._lock:
            await self.hass.services.async_call(domain, service, data, blocking=True)

    @callback
    def describe(self) -> str:
        return f"Nest {self.node_id}: {len(self.entities)} entities, {len(self.room_items)} room lights"
