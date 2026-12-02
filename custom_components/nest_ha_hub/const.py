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

DEFAULT_NODE_ID = "nest_ha"
TOPIC_PREFIX = "nest_ha"

GLANCE_MAX = 5
PAGE_ITEMS_MAX = 5
FORECAST_DAYS = 5
FORECAST_HOURS = 4
CALENDAR_DAYS = 7
LAYOUT_VERSION = 1

# Domains that can be put on the Nest as a device screen.
ENTITY_DOMAINS = ["light", "switch", "fan", "input_boolean", "media_player", "scene", "script"]

# Screen order tokens (besides entity ids and "room:<area_id>").
TOKEN_FORECAST = "forecast"
TOKEN_CALENDAR = "page:calendar"
TOKEN_GLANCE = "page:glance"
ROOM_PREFIX = "room:"

WEATHER_INTERVAL_MIN = 30
PAGES_INTERVAL_MIN = 5
