"""Constants for the Nest HA Hub integration."""

DOMAIN = "nest_ha_hub"

# Config entry data
CONF_NODE_ID = "node_id"

# Options
CONF_ENTITIES = "entities"
CONF_ROOMS = "rooms"
CONF_WEATHER = "weather_entity"
CONF_CALENDARS = "calendars"
CONF_GLANCE = "glance_entities"
CONF_ORDER = "screen_order"
CONF_THEME = "theme"
CONF_ACCENT = "accent"
CONF_ACCENT_HEX = "accent_hex"

DEFAULT_NODE_ID = "nest_ha"
TOPIC_PREFIX = "nest_ha"

# System topics (docs/updates.md): nest_ha/<node>/system/info (Nest -> HA, retained) and
# nest_ha/<node>/system/cmd (HA -> Nest, never retained).
TOPIC_SYSTEM_INFO = "system/info"
TOPIC_SYSTEM_CMD = "system/cmd"
# Retained, HA -> Nest: "1" = this integration is set up and will take over the app's own
# MQTT entities; "2" = it has (their registry entries moved, ids kept), so the app (0.4.3+)
# clears its discovery and the Nest is one device. "" when the integration is removed (the
# app's discovery comes back). The app answers in system/info "entities":
# "handover" (saw "1"), "integration" (saw "2") or "app".
TOPIC_SYSTEM_INTEGRATION = "system/integration"
TOPIC_STATE = "state"        # app -> HA, retained: temperature (°C), humidity, light, occupancy, backplate
TOPIC_EVENT = "event"        # app -> HA: ring {"event_type", "steps"}
SIGNAL_EVENT = "nest_ha_hub_event_{}"   # .format(node_id): a ring event
# The app's own discovery entities that move to the integration: our key -> (domain, the
# app's MQTT unique_id suffix). Their entity ids are kept (docs/integration.md).
APP_ENTITIES: dict[str, tuple[str, str]] = {
    "temperature": ("sensor", "temperature"),
    "humidity": ("sensor", "humidity"),
    "ambient_light": ("sensor", "light"),
    "occupancy": ("binary_sensor", "occupancy"),
    "ring": ("event", "ring"),
}
SIGNAL_SYSTEM = "nest_ha_hub_system_{}"   # .format(node_id): info or availability changed

# The nest-ha build bundled with the integration (by the release workflow), served to the
# Nest over HTTP with a short-lived token.
FIRMWARE_DIR = "firmware"
FIRMWARE_MANIFEST = "firmware.json"
FIRMWARE_URL = "/api/nest_ha_hub/firmware/{token}"
FIRMWARE_TOKEN_TTL_S = 900
UPDATE_TIMEOUT_S = 600
RELEASES_URL = "https://github.com/Moinster/Nest-Home-Assistant/releases"

GLANCE_MAX = 5
PAGE_ITEMS_MAX = 5
FORECAST_DAYS = 5
FORECAST_HOURS = 4
CALENDAR_DAYS = 7
LAYOUT_VERSION = 1

# Domains that can be put on the Nest as a device screen.
ENTITY_DOMAINS = ["light", "switch", "fan", "input_boolean", "media_player", "scene", "script", "climate"]

# Screen order tokens (besides entity ids and "room:<area_id>").
TOKEN_FORECAST = "forecast"
TOKEN_CALENDAR = "page:calendar"
TOKEN_GLANCE = "page:glance"
ROOM_PREFIX = "room:"

WEATHER_INTERVAL_MIN = 30
PAGES_INTERVAL_MIN = 5

# Themes: screen colours sent to the Nest on ui/theme. "accent" is the theme's own accent.
THEMES: dict[str, dict] = {
    "classic": {"name": "Classic", "bg": "#000000", "surface": "#2a2f38", "text": "#f2f2f2",
                "dim": "#8a8a8a", "faint": "#2a2a2a", "accent": "#ffb030", "light": False},
    "midnight": {"name": "Midnight", "bg": "#060d1f", "surface": "#1c2a47", "text": "#e6edfb",
                 "dim": "#8595b5", "faint": "#18233a", "accent": "#5aa9ff", "light": False},
    "warm": {"name": "Warm", "bg": "#140d08", "surface": "#3b2a1e", "text": "#f7ecdf",
             "dim": "#a89078", "faint": "#2e2219", "accent": "#ff8c42", "light": False},
    "light": {"name": "Light", "bg": "#f4f3ef", "surface": "#dcdfe5", "text": "#1b1b1b",
              "dim": "#5f5f5f", "faint": "#d4d4d0", "accent": "#d97a00", "light": True},
    "high_contrast": {"name": "High contrast", "bg": "#000000", "surface": "#3a3a3a", "text": "#ffffff",
                      "dim": "#d6d6d6", "faint": "#4a4a4a", "accent": "#ffd000", "light": False},
}
DEFAULT_THEME = "classic"

# Accent choices ("theme" = the theme's own accent, "custom" = accent_hex).
ACCENTS: dict[str, str] = {
    "nest_orange": "#ffb030",
    "blue": "#40a0ff",
    "green": "#50d070",
    "purple": "#b07cff",
    "teal": "#2ec4b6",
    "red": "#ff5a5a",
}
ACCENT_THEME = "theme"
ACCENT_CUSTOM = "custom"
