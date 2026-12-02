"""JSON payloads for the Nest's screen, built from plain data.

No Home Assistant imports here, so these are unit-tested on their own. The shapes are
the same as the ones the project's earlier automation blueprint sent; the topics are
described in docs/ui.md.
"""

from __future__ import annotations

from collections.abc import Iterable
from datetime import date, datetime, timedelta, tzinfo
from typing import Any

from .const import (
    CALENDAR_DAYS,
    FORECAST_DAYS,
    FORECAST_HOURS,
    LAYOUT_VERSION,
    PAGE_ITEMS_MAX,
    ROOM_PREFIX,
    TOKEN_CALENDAR,
    TOKEN_FORECAST,
    TOKEN_GLANCE,
)

LABEL_MAX = 38   # the Nest keeps 39 bytes of a label
VALUE_MAX = 26   # ... and 27 of a value


def _round(x: float) -> int:
    """Round half up, like Jinja's round(0) (Python's round() rounds half to even)."""
    return int(x + 0.5) if x >= 0 else -int(-x + 0.5)


def _hour12(dt: datetime, minutes: bool) -> str:
    """'4 PM' / '4:05 PM' without relying on the platform's strftime('%-I')."""
    h = dt.hour % 12 or 12
    ampm = "AM" if dt.hour < 12 else "PM"
    return f"{h}:{dt.minute:02d} {ampm}" if minutes else f"{h} {ampm}"


# ---- device states -------------------------------------------------------------------

def is_dimmable(entity_id: str, attrs: dict[str, Any]) -> bool:
    """False only for lights whose color modes are all 'onoff' (plugs, relays)."""
    if not entity_id.startswith("light."):
        return True
    modes = attrs.get("supported_color_modes") or []
    return any(m != "onoff" for m in modes)


# Climate supported_features bits (homeassistant.components.climate.ClimateEntityFeature).
CLIMATE_TARGET_TEMPERATURE = 1
CLIMATE_TARGET_TEMPERATURE_RANGE = 2
CLIMATE_FAN_MODE = 8
CLIMATE_PRESET_MODE = 16
CLIMATE_NAMES_MAX = 6


def climate_payload(attrs: dict[str, Any], temperature_unit: str | None) -> dict[str, Any]:
    """The "climate" part of a climate entity's state message: only what the entity supports.

    Works for any HA thermostat: one target or a low/high range, any hvac_modes, any preset
    and fan mode names, °C or °F (HA reports climate temperatures in its own unit system).
    """
    feat = int(attrs.get("supported_features") or 0)
    unit = "F" if temperature_unit and "F" in temperature_unit else "C"
    out: dict[str, Any] = {
        "cur": attrs.get("current_temperature"),
        "target": attrs.get("temperature") if feat & CLIMATE_TARGET_TEMPERATURE else None,
        "low": attrs.get("target_temp_low") if feat & CLIMATE_TARGET_TEMPERATURE_RANGE else None,
        "high": attrs.get("target_temp_high") if feat & CLIMATE_TARGET_TEMPERATURE_RANGE else None,
        "min": attrs.get("min_temp"),
        "max": attrs.get("max_temp"),
        "step": attrs.get("target_temp_step"),
        "unit": unit,
        "action": attrs.get("hvac_action"),
        "hum": attrs.get("current_humidity"),
        "modes": [str(m) for m in (attrs.get("hvac_modes") or [])],
        "preset": attrs.get("preset_mode") if feat & CLIMATE_PRESET_MODE else None,
        "presets": [str(p) for p in (attrs.get("preset_modes") or [])][:CLIMATE_NAMES_MAX]
        if feat & CLIMATE_PRESET_MODE else [],
        "fan": attrs.get("fan_mode") if feat & CLIMATE_FAN_MODE else None,
        "fans": [str(f) for f in (attrs.get("fan_modes") or [])][:CLIMATE_NAMES_MAX]
        if feat & CLIMATE_FAN_MODE else [],
    }
    return out


def state_payload(entity_id: str, state: str | None, attrs: dict[str, Any],
                  temperature_unit: str | None = None) -> dict[str, Any]:
    """ui/state/<entity_id>: {"state": ..., "level": 0..100 or None, "dim": bool}
    (+ "climate": {...} for thermostats; their state is the HVAC mode)."""
    domain = entity_id.split(".", 1)[0]
    if domain == "climate":
        return {"state": state if state is not None else "unknown", "level": None, "dim": True,
                "climate": climate_payload(attrs, temperature_unit)}
    dim = is_dimmable(entity_id, attrs)
    level: int | None = None
    if domain == "light" and dim:
        level = _round((attrs.get("brightness") or 0) * 100 / 255) if state == "on" else 0
    elif domain == "media_player" and attrs.get("volume_level") is not None:
        level = _round(attrs["volume_level"] * 100)
    return {"state": state if state is not None else "unknown", "level": level, "dim": dim}


# ---- entity list, rooms, layout ------------------------------------------------------

def room_light_name(friendly_name: str, area_name: str) -> str:
    """'Kitchen Table Chandelier' in Kitchen -> 'Table Chandelier'."""
    if friendly_name.lower().startswith(area_name.lower() + " "):
        return friendly_name[len(area_name):].strip()
    return friendly_name


def entities_payload(entities: Iterable[tuple[str, str]], room_items: Iterable[dict[str, str]]) -> list[dict[str, str]]:
    """ui/entities: picked entities [{id, name}] then room lights [{id, name, room}]."""
    out: list[dict[str, str]] = [{"id": e, "name": n} for e, n in entities]
    out.extend({"id": r["id"], "name": r["name"], "room": r["room"]} for r in room_items)
    return out


def layout_payload(order: Iterable[str], room_names: dict[str, str], theme: str | None = None) -> dict[str, Any]:
    """ui/layout from the screen order tokens.

    Tokens: "forecast", "page:calendar", "page:glance", an entity id, or "room:<area_id>"
    (room_names maps area_id -> the room name used in ui/entities). Rooms with no name
    (unknown area) are left out.
    """
    screens: list[dict[str, str]] = []
    for tok in order:
        if tok == TOKEN_FORECAST:
            screens.append({"type": "forecast"})
        elif tok in (TOKEN_CALENDAR, TOKEN_GLANCE):
            screens.append({"type": "page", "id": tok.split(":", 1)[1]})
        elif tok.startswith(ROOM_PREFIX):
            name = room_names.get(tok[len(ROOM_PREFIX):])
            if name:
                screens.append({"type": "room", "name": name})
        elif "." in tok:
            screens.append({"type": "entity", "entity_id": tok})
    return {"version": LAYOUT_VERSION, "theme": theme, "screens": screens}


def default_order(entities: list[str], rooms: list[str], has_calendar: bool, has_glance: bool) -> list[str]:
    """The default order: forecast, calendar, glance, entities, rooms."""
    order = [TOKEN_FORECAST]
    if has_calendar:
        order.append(TOKEN_CALENDAR)
    if has_glance:
        order.append(TOKEN_GLANCE)
    order.extend(entities)
    order.extend(ROOM_PREFIX + a for a in rooms)
    return order


def resolve_order(saved: list[str] | None, entities: list[str], rooms: list[str],
                  has_calendar: bool, has_glance: bool) -> list[str]:
    """The saved order, minus screens no longer picked, plus new ones at the default spot (the end)."""
    valid = default_order(entities, rooms, has_calendar, has_glance)
    if not saved:
        return valid
    order = [t for t in saved if t in valid]
    order.extend(t for t in valid if t not in order)
    return order


def move_screen(order: list[str], token: str, position: int) -> list[str]:
    """Move one screen to a 1-based position (clamped); unknown tokens leave the order as is."""
    if token not in order:
        return list(order)
    rest = [t for t in order if t != token]
    i = max(0, min(len(rest), int(position) - 1))
    return rest[:i] + [token] + rest[i:]


# ---- weather -------------------------------------------------------------------------

def _unit(temperature_unit: str | None) -> str:
    return "F" if temperature_unit and "F" in temperature_unit else "C"


def weather_payload(condition: str | None, attrs: dict[str, Any], daily: list[dict[str, Any]],
                    night: bool) -> dict[str, Any]:
    """ui/weather: condition, outdoor temperature, today's high/low, day/night."""
    today = daily[0] if daily else {}
    return {
        "condition": condition if condition is not None else "unknown",
        "temperature": attrs.get("temperature"),
        "unit": _unit(attrs.get("temperature_unit")),
        "high": today.get("temperature"),
        "low": today.get("templow"),
        "night": night,
    }


def _local(dt_str: str, tz: tzinfo) -> datetime:
    dt = datetime.fromisoformat(dt_str.replace("Z", "+00:00"))
    if dt.tzinfo is None:
        dt = dt.replace(tzinfo=tz)
    return dt.astimezone(tz)


def forecast_payload(daily: list[dict[str, Any]], hourly: list[dict[str, Any]], temperature_unit: str | None,
                     tz: tzinfo) -> dict[str, Any]:
    """ui/forecast: 5 days (from today) and the next 4 hours (skipping the current one)."""
    days = []
    for f in daily[:FORECAST_DAYS]:
        days.append({
            "day": _local(f["datetime"], tz).strftime("%a"),
            "cond": f.get("condition"),
            "hi": f.get("temperature"),
            "lo": f.get("templow"),
            "rain": f.get("precipitation_probability"),
        })
    hours = []
    for f in hourly[1:FORECAST_HOURS + 1]:
        hours.append({
            "time": _hour12(_local(f["datetime"], tz), minutes=False),
            "cond": f.get("condition"),
            "temp": f.get("temperature"),
        })
    return {"unit": _unit(temperature_unit), "days": days, "hours": hours}


# ---- pages (calendar, glance) --------------------------------------------------------

def calendar_items(events: list[dict[str, Any]], now: datetime, tz: tzinfo) -> list[dict[str, str]]:
    """The next events: 'Dentist' / 'Today 3:30 PM', 'Tomorrow, all day', 'Fri Dec 5 9:00 AM'.

    events are calendar.get_events responses ({"start", "summary", ...}) from all calendars.
    """
    today = now.astimezone(tz).date()
    items = []
    for e in sorted(events, key=lambda e: str(e.get("start", "")))[:PAGE_ITEMS_MAX]:
        start = str(e.get("start", ""))
        allday = "T" not in start
        if allday:
            d: datetime | date = date.fromisoformat(start[:10])
            dd = d
        else:
            d = _local(start, tz)
            dd = d.date()
        if dd == today:
            day = "Today"
        elif dd == today + timedelta(days=1):
            day = "Tomorrow"
        else:
            day = f"{dd.strftime('%a %b')} {dd.day}"
        value = day + (", all day" if allday else " " + _hour12(d, minutes=True))  # type: ignore[arg-type]
        items.append({"label": (e.get("summary") or "Event")[:LABEL_MAX], "value": value})
    return items


def glance_label(friendly_name: str, device_name: str | None) -> str:
    """Drop the device name HA puts in front: 'blink Home Blink' on device 'blink Home' -> 'Blink'."""
    if device_name and friendly_name.startswith(device_name + " "):
        return friendly_name[len(device_name):].strip()
    return friendly_name


def glance_item(label: str, value: str, unit: str | None) -> dict[str, str]:
    return {"label": label[:LABEL_MAX], "value": (value + (" " + unit if unit else ""))[:VALUE_MAX]}


def pages_payload(calendar: list[dict[str, str]] | None, glance: list[dict[str, str]] | None) -> list[dict[str, Any]]:
    """ui/pages. A page is only sent when its calendars / entities are configured."""
    pages: list[dict[str, Any]] = []
    if calendar is not None:
        pages.append({"id": "calendar", "title": "Calendar", "items": calendar})
    if glance is not None:
        pages.append({"id": "glance", "title": "Glance", "items": glance[:PAGE_ITEMS_MAX]})
    return pages


# ---- theme ---------------------------------------------------------------------------

def valid_hex(color: str | None) -> str | None:
    """'#AbC123' / 'abc123' -> '#abc123'; None if not a 6-digit hex colour."""
    if not isinstance(color, str):
        return None
    c = color.strip().lstrip("#").lower()
    if len(c) != 6 or any(ch not in "0123456789abcdef" for ch in c):
        return None
    return "#" + c


def _darken(color: str, f: float) -> str:
    r, g, b = (int(color[i:i + 2], 16) for i in (1, 3, 5))
    return "#" + "".join(f"{int(v * (1 - f)):02x}" for v in (r, g, b))


def theme_payload(theme: str | None, accent: str | None, accent_hex: str | None = None) -> dict[str, Any]:
    """ui/theme: resolved colours for the Nest (it needs no list of presets).

    accent: "theme" (the preset's own), "custom" (accent_hex) or a key of ACCENTS. On a light
    theme a picked accent is darkened so it stays readable on the pale background.
    """
    from .const import ACCENT_CUSTOM, ACCENTS, DEFAULT_THEME, THEMES

    preset = THEMES.get(theme or DEFAULT_THEME, THEMES[DEFAULT_THEME])
    out: dict[str, Any] = {"version": LAYOUT_VERSION, **preset}
    picked = ACCENTS.get(accent or "") or (valid_hex(accent_hex) if accent == ACCENT_CUSTOM else None)
    if picked:
        out["accent"] = _darken(picked, 0.3) if preset["light"] else picked
    return out


# ---- commands from the ring ----------------------------------------------------------

def _climate_command(cmd: dict[str, Any], eid: str, act: str,
                     attrs: dict[str, Any] | None) -> tuple[str, str, dict[str, Any]] | None:
    """set_temperature (one or low/high), set_hvac_mode, set_preset_mode, set_fan_mode; names must
    be ones the entity offers (when its attributes are known), temperatures within min/max."""
    attrs = attrs or {}
    target = {"entity_id": eid}

    def temp(key: str) -> float | None:
        try:
            v = float(cmd[key])
        except (KeyError, TypeError, ValueError):
            return None
        if v != v or v in (float("inf"), float("-inf")):
            return None
        lo, hi = attrs.get("min_temp"), attrs.get("max_temp")
        if lo is not None:
            v = max(float(lo), v)
        if hi is not None:
            v = min(float(hi), v)
        return v

    def offered(value: Any, key: str) -> bool:
        if not isinstance(value, str) or not value:
            return False
        names = attrs.get(key)
        return names is None or value in names

    if act == "set_temperature":
        if "low" in cmd or "high" in cmd:
            low, high = temp("low"), temp("high")
            if low is None or high is None or low >= high:
                return None
            return ("climate", "set_temperature", {**target, "target_temp_low": low, "target_temp_high": high})
        t = temp("temperature")
        return None if t is None else ("climate", "set_temperature", {**target, "temperature": t})
    if act == "set_hvac_mode" and offered(cmd.get("mode"), "hvac_modes"):
        return ("climate", "set_hvac_mode", {**target, "hvac_mode": cmd["mode"]})
    if act == "set_preset_mode" and offered(cmd.get("preset"), "preset_modes"):
        return ("climate", "set_preset_mode", {**target, "preset_mode": cmd["preset"]})
    if act == "set_fan_mode" and offered(cmd.get("fan"), "fan_modes"):
        return ("climate", "set_fan_mode", {**target, "fan_mode": cmd["fan"]})
    if act in ("turn_on", "turn_off", "toggle"):
        return ("climate", act, target)
    return None


def command_to_service(cmd: Any, allowed: Iterable[str],
                       attrs: dict[str, Any] | None = None) -> tuple[str, str, dict[str, Any]] | None:
    """Map a ui/cmd message to (domain, service, data), or None if it is refused.

    Only entities in `allowed` (picked entities + lights in picked rooms) are accepted,
    and only these actions: toggle (play/pause for speakers), turn_on, turn_off,
    activate (scene/script), set_level (light brightness %, speaker volume %).
    """
    if not isinstance(cmd, dict):
        return None
    eid, act = cmd.get("entity_id"), cmd.get("action")
    if not isinstance(eid, str) or not isinstance(act, str) or eid not in set(allowed):
        return None
    dom = eid.split(".", 1)[0]
    if dom == "climate":
        return _climate_command(cmd, eid, act, attrs)
    target = {"entity_id": eid}
    try:
        lvl = int(float(cmd.get("level", 0) or 0))
    except (TypeError, ValueError):
        lvl = 0
    lvl = max(0, min(100, lvl))
    if act == "toggle":
        if dom == "media_player":
            return ("media_player", "media_play_pause", target)
        return ("homeassistant", "toggle", target)
    if act in ("turn_on", "turn_off"):
        return ("homeassistant", act, target)
    if act == "activate" and dom in ("scene", "script"):
        return (dom, "turn_on", target)
    if act == "set_level" and dom == "light":
        return ("light", "turn_on", {**target, "brightness_pct": lvl})
    if act == "set_level" and dom == "media_player":
        return ("media_player", "volume_set", {**target, "volume_level": lvl / 100})
    return None


__all__ = [
    "CALENDAR_DAYS",
    "calendar_items",
    "climate_payload",
    "command_to_service",
    "default_order",
    "entities_payload",
    "forecast_payload",
    "glance_item",
    "glance_label",
    "is_dimmable",
    "layout_payload",
    "move_screen",
    "pages_payload",
    "theme_payload",
    "valid_hex",
    "resolve_order",
    "room_light_name",
    "state_payload",
    "weather_payload",
]
