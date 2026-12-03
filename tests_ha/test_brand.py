"""The integration's own icon and logo (brand/), as HA 2026.x serves them to its frontend.
HA before the brands component only uses the brands CDN: those versions skip this test."""

import pytest
from homeassistant.core import HomeAssistant
from homeassistant.setup import async_setup_component

pytest.importorskip("homeassistant.components.brands")

PNG = b"\x89PNG\r\n\x1a\n"


@pytest.mark.parametrize("image", ["icon.png", "icon@2x.png", "dark_icon.png", "dark_icon@2x.png",
                                   "logo.png", "logo@2x.png", "dark_logo.png", "dark_logo@2x.png"])
async def test_brand_images_served(hass: HomeAssistant, hass_client, image: str) -> None:
    assert await async_setup_component(hass, "brands", {})
    client = await hass_client()
    resp = await client.get(f"/api/brands/integration/nest_ha_hub/{image}")
    assert resp.status == 200, image
    assert (await resp.read()).startswith(PNG), image
