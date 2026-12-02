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


NEST = {"hvac_modes": ["off", "heat", "cool", "heat_cool"], "min_temp": 50, "max_temp": 90,
        "current_temperature": 70, "temperature": None, "target_temp_low": 68, "target_temp_high": 75,
        "current_humidity": 45, "hvac_action": "cooling", "fan_modes": ["on", "off"], "fan_mode": "off",
        "preset_modes": ["none", "eco"], "preset_mode": "none", "supported_features": 411}
BOILER = {"hvac_modes": ["heat", "off"], "min_temp": 7, "max_temp": 30, "target_temp_step": 0.5,
          "current_temperature": 19.5, "temperature": 21, "supported_features": 1 | 128 | 256}
HEAT_PUMP = {"hvac_modes": ["off", "auto", "cool", "dry", "fan_only"], "min_temp": 16, "max_temp": 30,
             "current_temperature": 23.5, "temperature": None, "hvac_action": "fan",
             "fan_modes": ["auto", "low", "medium", "high", "top", "turbo", "quiet"], "fan_mode": "low",
             "preset_modes": ["boost", "sleep"], "preset_mode": None, "supported_features": 1 | 8 | 16}


def test_climate_payloads():
    nest = P.state_payload("climate.nest", "heat_cool", NEST, "°F")
    assert nest["state"] == "heat_cool" and nest["level"] is None
    c = nest["climate"]
    assert c["unit"] == "F" and c["low"] == 68 and c["high"] == 75 and c["target"] is None
    assert c["modes"] == ["off", "heat", "cool", "heat_cool"] and c["presets"] == ["none", "eco"]
    assert c["fans"] == ["on", "off"] and c["action"] == "cooling" and c["hum"] == 45

    boiler = P.state_payload("climate.boiler", "heat", BOILER, "°C")["climate"]
    assert boiler["unit"] == "C" and boiler["target"] == 21 and boiler["step"] == 0.5
    assert boiler["low"] is None and boiler["presets"] == [] and boiler["fans"] == [] and boiler["action"] is None

    pump = P.state_payload("climate.pump", "fan_only", HEAT_PUMP, "°C")["climate"]
    assert pump["target"] is None and pump["low"] is None                     # no range feature
    assert pump["fans"] == ["auto", "low", "medium", "high", "top", "turbo"]  # capped at 6
    assert pump["presets"] == ["boost", "sleep"] and pump["preset"] is None


def test_climate_commands():
    ok = ["climate.nest", "climate.boiler", "climate.pump"]
    c = P.command_to_service
    assert c({"entity_id": "climate.boiler", "action": "set_temperature", "temperature": 21.5}, ok, BOILER) == (
        "climate", "set_temperature", {"entity_id": "climate.boiler", "temperature": 21.5})
    assert c({"entity_id": "climate.boiler", "action": "set_temperature", "temperature": 99}, ok, BOILER)[2][
        "temperature"] == 30                                                    # clamped to max
    assert c({"entity_id": "climate.nest", "action": "set_temperature", "low": 67, "high": 77}, ok, NEST) == (
        "climate", "set_temperature", {"entity_id": "climate.nest", "target_temp_low": 67.0, "target_temp_high": 77.0})
    assert c({"entity_id": "climate.nest", "action": "set_temperature", "low": 77, "high": 67}, ok, NEST) is None
    assert c({"entity_id": "climate.nest", "action": "set_hvac_mode", "mode": "cool"}, ok, NEST) == (
        "climate", "set_hvac_mode", {"entity_id": "climate.nest", "hvac_mode": "cool"})
    assert c({"entity_id": "climate.nest", "action": "set_hvac_mode", "mode": "dry"}, ok, NEST) is None  # not offered
    preset = c({"entity_id": "climate.nest", "action": "set_preset_mode", "preset": "eco"}, ok, NEST)
    assert preset[1] == "set_preset_mode"
    fan = c({"entity_id": "climate.pump", "action": "set_fan_mode", "fan": "turbo"}, ok, HEAT_PUMP)
    assert fan[2]["fan_mode"] == "turbo"
    assert c({"entity_id": "climate.pump", "action": "set_fan_mode", "fan": "jet"}, ok, HEAT_PUMP) is None
    assert c({"entity_id": "climate.pump", "action": "set_temperature", "temperature": "nan"}, ok, HEAT_PUMP) is None
    assert c({"entity_id": "climate.other", "action": "set_hvac_mode", "mode": "off"}, ok, NEST) is None  # not picked
    assert c({"entity_id": "climate.nest", "action": "set_level", "level": 5}, ok, NEST) is None
