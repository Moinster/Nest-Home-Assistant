"""Config and options flows for Nest HA Hub.

Adding a Nest: found automatically when it publishes nest_ha/<node id>/status over MQTT,
or added by hand with its node id. What it shows is set in the options (Configure):
entities, rooms, weather, calendars, glance entities, then the order of the screens.
The Nest's own settings (brightness, click, ring speed, Wi-Fi) stay on the Nest.
"""

from __future__ import annotations

import re
from typing import Any

import voluptuous as vol

from homeassistant.config_entries import ConfigFlow, ConfigFlowResult, OptionsFlow
from homeassistant.core import callback
from homeassistant.helpers import area_registry as ar
from homeassistant.helpers import device_registry as dr
from homeassistant.helpers import entity_registry as er
from homeassistant.helpers.selector import (
    AreaSelector,
    AreaSelectorConfig,
    BooleanSelector,
    EntitySelector,
    EntitySelectorConfig,
    NumberSelector,
    NumberSelectorConfig,
    NumberSelectorMode,
    SelectOptionDict,
    SelectSelector,
    SelectSelectorConfig,
    SelectSelectorMode,
    TextSelector,
)
from homeassistant.helpers.service_info.mqtt import MqttServiceInfo

from .const import (
    ACCENT_CUSTOM,
    ACCENT_THEME,
    ACCENTS,
    CONF_ACCENT,
    CONF_ACCENT_HEX,
    CONF_CALENDARS,
    CONF_ENTITIES,
    CONF_GLANCE,
    CONF_NODE_ID,
    CONF_ORDER,
    CONF_ROOMS,
    CONF_THEME,
    CONF_WEATHER,
    DEFAULT_NODE_ID,
    DEFAULT_THEME,
    DOMAIN,
    ENTITY_DOMAINS,
    GLANCE_MAX,
    ROOM_PREFIX,
    THEMES,
    TOKEN_CALENDAR,
    TOKEN_FORECAST,
    TOKEN_GLANCE,
    TOPIC_PREFIX,
)
from .devices import hub_device
from .payloads import default_order, move_screen, resolve_order, valid_hex

NODE_RE = re.compile(r"^[A-Za-z0-9_-]{1,64}$")

# Fields of the screen-order page (not stored).
CONF_MOVE = "move"
CONF_POSITION = "position"
CONF_RESET = "reset_order"


def _title(node_id: str) -> str:
    return "Nest HA Hub" if node_id == DEFAULT_NODE_ID else f"Nest HA Hub ({node_id})"


class NestHubConfigFlow(ConfigFlow, domain=DOMAIN):
    """Add a Nest running the nest-ha app."""

    VERSION = 1

    def __init__(self) -> None:
        self._node_id: str | None = None

    async def async_step_mqtt(self, discovery_info: MqttServiceInfo) -> ConfigFlowResult:
        """A Nest announced itself on nest_ha/<node id>/status."""
        parts = discovery_info.topic.split("/")
        if len(parts) != 3 or parts[0] != TOPIC_PREFIX or parts[2] != "status" or not NODE_RE.match(parts[1]):
            return self.async_abort(reason="invalid_discovery_info")
        self._node_id = parts[1]
        await self.async_set_unique_id(self._node_id)
        self._abort_if_unique_id_configured()
        self.context["title_placeholders"] = {"node_id": self._node_id}
        return await self.async_step_confirm()

    async def async_step_confirm(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        assert self._node_id is not None
        if user_input is not None:
            return self.async_create_entry(title=_title(self._node_id), data={CONF_NODE_ID: self._node_id})
        self._set_confirm_only()
        return self.async_show_form(step_id="confirm", description_placeholders={"node_id": self._node_id})

    async def async_step_user(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """Add a Nest by its node id (the app's --node-id, nest_ha by default)."""
        errors: dict[str, str] = {}
        if user_input is not None:
            node_id = user_input[CONF_NODE_ID].strip()
            if not NODE_RE.match(node_id):
                errors[CONF_NODE_ID] = "invalid_node_id"
            else:
                await self.async_set_unique_id(node_id)
                self._abort_if_unique_id_configured()
                return self.async_create_entry(title=_title(node_id), data={CONF_NODE_ID: node_id})
        return self.async_show_form(
            step_id="user",
            data_schema=vol.Schema({vol.Required(CONF_NODE_ID, default=DEFAULT_NODE_ID): TextSelector()}),
            errors=errors,
        )

    @staticmethod
    @callback
    def async_get_options_flow(config_entry: Any) -> OptionsFlow:
        return NestHubOptionsFlow()


class NestHubOptionsFlow(OptionsFlow):
    """What the Nest shows: the picks, their order, then the theme."""

    def __init__(self) -> None:
        self._picks: dict[str, Any] = {}
        self._order: list[str] | None = None

    async def async_step_init(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        opts = self.config_entry.options
        errors: dict[str, str] = {}
        if user_input is not None:
            if len(user_input.get(CONF_GLANCE, [])) > GLANCE_MAX:
                errors[CONF_GLANCE] = "too_many_glance"
            else:
                self._picks = user_input
                return await self.async_step_order()
        # Suggested values (not defaults), so a field can be cleared.
        schema = self.add_suggested_values_to_schema(vol.Schema({
            vol.Optional(CONF_ENTITIES): EntitySelector(EntitySelectorConfig(
                domain=ENTITY_DOMAINS, multiple=True, reorder=True, exclude_entities=self._own_climate())),
            vol.Optional(CONF_ROOMS): AreaSelector(AreaSelectorConfig(multiple=True)),
            vol.Optional(CONF_WEATHER): EntitySelector(EntitySelectorConfig(domain="weather")),
            vol.Optional(CONF_CALENDARS): EntitySelector(EntitySelectorConfig(domain="calendar", multiple=True)),
            vol.Optional(CONF_GLANCE): EntitySelector(EntitySelectorConfig(multiple=True)),
        }), user_input or dict(opts))
        return self.async_show_form(step_id="init", data_schema=schema, errors=errors)

    async def async_step_order(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """Screen order: the page lists the current order; pick a screen and its new position
        to move it (the page comes back), or submit without one to go on."""
        p = self._picks
        entities = list(p.get(CONF_ENTITIES, []))
        rooms = list(p.get(CONF_ROOMS, []))
        has_cal, has_glance = bool(p.get(CONF_CALENDARS)), bool(p.get(CONF_GLANCE))
        if self._order is None:
            self._order = resolve_order(self.config_entry.options.get(CONF_ORDER), entities, rooms,
                                        has_cal, has_glance)
        if user_input is not None:
            if user_input.get(CONF_RESET):
                self._order = default_order(entities, rooms, has_cal, has_glance)
            elif user_input.get(CONF_MOVE):
                self._order = move_screen(self._order, user_input[CONF_MOVE],
                                          int(user_input.get(CONF_POSITION) or 1))
            else:
                self._picks = {**p, CONF_ORDER: list(self._order)}
                return await self.async_step_theme()
        order = self._order
        schema = vol.Schema({
            vol.Optional(CONF_MOVE): SelectSelector(SelectSelectorConfig(
                options=[SelectOptionDict(value=t, label=f"{i}. {self._label(t)}") for i, t in enumerate(order, 1)],
                mode=SelectSelectorMode.DROPDOWN)),
            vol.Optional(CONF_POSITION): NumberSelector(NumberSelectorConfig(
                min=1, max=max(1, len(order)), step=1, mode=NumberSelectorMode.BOX)),
            vol.Optional(CONF_RESET, default=False): BooleanSelector(),
        })
        listing = "\n".join(f"{i}. {self._label(t)}" for i, t in enumerate(order, 1))
        return self.async_show_form(step_id="order", data_schema=schema,
                                    description_placeholders={"order": listing})

    async def async_step_theme(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """Screen colours: a preset theme and an accent (the theme's own, a preset or custom)."""
        errors: dict[str, str] = {}
        if user_input is not None:
            accent = user_input.get(CONF_ACCENT, ACCENT_THEME)
            hex_ = valid_hex(user_input.get(CONF_ACCENT_HEX))
            if accent == ACCENT_CUSTOM and not hex_:
                errors[CONF_ACCENT_HEX] = "invalid_color"
            else:
                data = {**self._picks, CONF_THEME: user_input.get(CONF_THEME, DEFAULT_THEME), CONF_ACCENT: accent}
                if hex_:
                    data[CONF_ACCENT_HEX] = hex_
                return self.async_create_entry(data=data)
        opts = self.config_entry.options
        schema = self.add_suggested_values_to_schema(vol.Schema({
            vol.Required(CONF_THEME, default=DEFAULT_THEME): SelectSelector(SelectSelectorConfig(
                options=list(THEMES), translation_key=CONF_THEME, mode=SelectSelectorMode.LIST)),
            vol.Required(CONF_ACCENT, default=ACCENT_THEME): SelectSelector(SelectSelectorConfig(
                options=[ACCENT_THEME, *ACCENTS, ACCENT_CUSTOM], translation_key=CONF_ACCENT,
                mode=SelectSelectorMode.DROPDOWN)),
            vol.Optional(CONF_ACCENT_HEX): TextSelector(),
        }), user_input or {k: opts[k] for k in (CONF_THEME, CONF_ACCENT, CONF_ACCENT_HEX) if k in opts})
        return self.async_show_form(step_id="theme", data_schema=schema, errors=errors)

    def _own_climate(self) -> list[str]:
        """Thermostat entities of this Nest itself (e.g. NoLongerEvil's climate for the same
        unit): controlling the hub from its own screen makes no sense. They sit on the hub's
        device, or on a device named like it (the HA device of the same Nest)."""
        devs = dr.async_get(self.hass)
        node_id = self.config_entry.data.get(CONF_NODE_ID)
        hub = hub_device(self.hass, self.config_entry.entry_id, node_id) if node_id else None
        names = {self.config_entry.title.strip().lower()}
        if hub:
            names |= {n.strip().lower() for n in (hub.name, hub.name_by_user) if n}
        out = []
        for ent in er.async_get(self.hass).entities.values():
            if ent.domain != "climate" or not ent.device_id:
                continue
            dev = devs.async_get(ent.device_id)
            if dev is None:
                continue
            dev_names = {n.strip().lower() for n in (dev.name, dev.name_by_user) if n}
            if (hub and dev.id == hub.id) or dev_names & names:
                out.append(ent.entity_id)
        return out

    def _label(self, token: str) -> str:
        if token == TOKEN_FORECAST:
            return "Forecast"
        if token == TOKEN_CALENDAR:
            return "Calendar"
        if token == TOKEN_GLANCE:
            return "Glance"
        if token.startswith(ROOM_PREFIX):
            area = ar.async_get(self.hass).async_get_area(token[len(ROOM_PREFIX):])
            return f"Room: {area.name}" if area else token
        st = self.hass.states.get(token)
        return (st.attributes.get("friendly_name") if st else None) or token

