"""pytest setup for the nest_ha_hub integration (pytest-homeassistant-custom-component).

Run with scripts/test-integration.sh (in Docker; Home Assistant doesn't run on Windows).
"""

import pytest

pytest_plugins = "pytest_homeassistant_custom_component"


@pytest.fixture(autouse=True)
def auto_enable_custom_integrations(enable_custom_integrations):
    yield


@pytest.fixture
def expected_lingering_timers() -> bool:
    """HA 2026.10's MQTT client leaves its own periodic timer after each test (mqtt_mock);
    it isn't ours, and failing every test on it hides real failures."""
    return True
