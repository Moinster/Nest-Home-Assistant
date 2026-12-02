"""Payload builders: the JSON the Nest expects (docs/ui.md)."""

from datetime import datetime, timedelta, timezone

from custom_components.nest_ha_hub import payloads as P

EST = timezone(timedelta(hours=-5))


def test_state_light_dimmable_on_off():
    attrs = {"supported_color_modes": ["brightness"], "brightness": 128}
    assert P.state_payload("light.k", "on", attrs) == {"state": "on", "level": 50, "dim": True}
    assert P.state_payload("light.k", "off", attrs) == {"state": "off", "level": 0, "dim": True}
    # 127.5 -> 50 rounds half up (Jinja), not to even
    assert P.state_payload("light.k", "on", {"supported_color_modes": ["xy"], "brightness": 255})["level"] == 100


def test_state_onoff_light_and_others():
    plug = {"supported_color_modes": ["onoff"]}
    assert P.state_payload("light.plug", "on", plug) == {"state": "on", "level": None, "dim": False}
    assert P.state_payload("switch.fan", "off", {}) == {"state": "off", "level": None, "dim": True}
    assert P.state_payload("media_player.s", "playing", {"volume_level": 0.255}) == {
        "state": "playing", "level": 26, "dim": True}
    assert P.state_payload("light.gone", None, {})["state"] == "unknown"


def test_room_light_name():
    assert P.room_light_name("Kitchen Table Chandelier", "Kitchen") == "Table Chandelier"
    assert P.room_light_name("kitchen lights", "Kitchen") == "lights"
    assert P.room_light_name("Island", "Kitchen") == "Island"
    assert P.room_light_name("Kitchenette", "Kitchen") == "Kitchenette"


def test_entities_payload():
    out = P.entities_payload([("light.a", "A")], [{"id": "light.k1", "name": "Ceiling", "room": "Kitchen"}])
    assert out == [{"id": "light.a", "name": "A"}, {"id": "light.k1", "name": "Ceiling", "room": "Kitchen"}]


def test_order_and_layout():
    order = P.default_order(["light.a", "switch.b"], ["kitchen"], True, False)
    assert order == ["forecast", "page:calendar", "light.a", "switch.b", "room:kitchen"]
    lay = P.layout_payload(order, {"kitchen": "Kitchen"})
    assert lay == {"version": 1, "theme": None, "screens": [
        {"type": "forecast"}, {"type": "page", "id": "calendar"},
        {"type": "entity", "entity_id": "light.a"}, {"type": "entity", "entity_id": "switch.b"},
        {"type": "room", "name": "Kitchen"}]}
    # unknown room dropped
    assert P.layout_payload(["room:gone"], {})["screens"] == []


def test_resolve_order_keeps_saved_drops_removed_adds_new():
    saved = ["switch.b", "forecast", "light.gone", "light.a"]
    out = P.resolve_order(saved, ["light.a", "switch.b", "light.new"], [], False, True)
    assert out == ["switch.b", "forecast", "light.a", "page:glance", "light.new"]
    assert P.resolve_order(None, ["light.a"], [], False, False) == ["forecast", "light.a"]


def test_weather_and_forecast():
    daily = [{"datetime": "2026-12-02T05:00:00+00:00", "condition": "rainy", "temperature": 47,
              "templow": 36, "precipitation_probability": 60}]
    hourly = [{"datetime": "2026-12-02T20:00:00+00:00", "condition": "x", "temperature": 1},
              {"datetime": "2026-12-02T21:00:00+00:00", "condition": "cloudy", "temperature": 44}]
    w = P.weather_payload("rainy", {"temperature": 43, "temperature_unit": "°F"}, daily, True)
    assert w == {"condition": "rainy", "temperature": 43, "unit": "F", "high": 47, "low": 36, "night": True}
    assert P.weather_payload(None, {"temperature_unit": "°C"}, [], False)["high"] is None
    f = P.forecast_payload(daily, hourly, "°F", EST)
    assert f == {"unit": "F", "days": [{"day": "Wed", "cond": "rainy", "hi": 47, "lo": 36, "rain": 60}],
                 "hours": [{"time": "4 PM", "cond": "cloudy", "temp": 44}]}


def test_calendar_items():
    now = datetime(2026, 12, 2, 10, 0, tzinfo=EST)
    events = [
        {"start": "2026-12-05", "summary": "Trip"},
        {"start": "2026-12-02T20:00:00-05:00", "summary": "Meds"},
        {"start": "2026-12-03T13:30:00+00:00", "summary": None},
        {"start": "2026-12-03", "summary": "x" * 50},
    ]
    assert P.calendar_items(events, now, EST) == [
        {"label": "Meds", "value": "Today 8:00 PM"},
        {"label": "x" * 38, "value": "Tomorrow, all day"},
        {"label": "Event", "value": "Tomorrow 8:30 AM"},
        {"label": "Trip", "value": "Sat Dec 5, all day"},
    ]


def test_glance():
    assert P.glance_label("blink Home Blink", "blink Home") == "Blink"
    assert P.glance_label("Trash day", None) == "Trash day"
    assert P.glance_item("Energy", "14.2", "kWh") == {"label": "Energy", "value": "14.2 kWh"}
    assert P.glance_item("Lights on", "a" * 40, None)["value"] == "a" * 26


def test_pages():
    assert P.pages_payload(None, None) == []
    assert P.pages_payload([], [{"label": "a", "value": "b"}] * 7) == [
        {"id": "calendar", "title": "Calendar", "items": []},
        {"id": "glance", "title": "Glance", "items": [{"label": "a", "value": "b"}] * 5}]


def test_commands_allow_list():
    ok = ["light.k", "media_player.s", "scene.m", "switch.f"]
    c = P.command_to_service
    assert c({"entity_id": "light.k", "action": "toggle"}, ok) == ("homeassistant", "toggle", {"entity_id": "light.k"})
    assert c({"entity_id": "media_player.s", "action": "toggle"}, ok)[1] == "media_play_pause"
    assert c({"entity_id": "switch.f", "action": "turn_off"}, ok) == (
        "homeassistant", "turn_off", {"entity_id": "switch.f"})
    assert c({"entity_id": "scene.m", "action": "activate"}, ok) == ("scene", "turn_on", {"entity_id": "scene.m"})
    assert c({"entity_id": "light.k", "action": "set_level", "level": 60}, ok) == (
        "light", "turn_on", {"entity_id": "light.k", "brightness_pct": 60})
    assert c({"entity_id": "media_player.s", "action": "set_level", "level": 250}, ok) == (
        "media_player", "volume_set", {"entity_id": "media_player.s", "volume_level": 1.0})
    # refused
    assert c({"entity_id": "lock.front", "action": "toggle"}, ok) is None          # not picked
    assert c({"entity_id": "light.k", "action": "unlock"}, ok) is None              # unknown action
    assert c({"entity_id": "switch.f", "action": "activate"}, ok) is None           # wrong domain
    assert c({"entity_id": "switch.f", "action": "set_level", "level": 5}, ok) is None
    assert c(["light.k"], ok) is None
    assert c({"action": "toggle"}, ok) is None


def test_theme_payload():
    classic = P.theme_payload(None, None)
    assert classic == {"version": 1, "name": "Classic", "bg": "#000000", "surface": "#2a2f38", "text": "#f2f2f2",
                       "dim": "#8a8a8a", "faint": "#2a2a2a", "accent": "#ffb030", "light": False}
    assert P.theme_payload("midnight", "theme")["accent"] == "#5aa9ff"
    assert P.theme_payload("midnight", "teal")["accent"] == "#2ec4b6"
    assert P.theme_payload("warm", "custom", "#00AA88")["accent"] == "#00aa88"
    assert P.theme_payload("warm", "custom", "bad")["accent"] == "#ff8c42"         # falls back to the theme's
    light = P.theme_payload("light", "blue")
    assert light["light"] is True and light["accent"] == "#2c70b2"                  # darkened for the pale bg
    assert P.theme_payload("nope", None)["name"] == "Classic"
    assert P.valid_hex("ABCDEF") == "#abcdef" and P.valid_hex("#12345") is None and P.valid_hex(None) is None


def test_move_screen():
    order = ["forecast", "page:calendar", "light.a", "room:k"]
    assert P.move_screen(order, "room:k", 1) == ["room:k", "forecast", "page:calendar", "light.a"]
    assert P.move_screen(order, "forecast", 3) == ["page:calendar", "light.a", "forecast", "room:k"]
    assert P.move_screen(order, "forecast", 99) == ["page:calendar", "light.a", "room:k", "forecast"]
    assert P.move_screen(order, "forecast", 0) == order
    assert P.move_screen(order, "light.gone", 1) == order
