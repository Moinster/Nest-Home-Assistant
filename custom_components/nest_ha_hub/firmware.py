"""The nest-ha build bundled with the integration, and the HTTP view the Nest fetches it from.

The release workflow (.github/workflows/release.yml) builds the ARM binary and puts it in
firmware/ next to this file, with firmware/firmware.json:
    {"version": "0.4.0", "sha256": "<hex>", "size": 653052, "file": "nest-ha"}
A checkout of main has no firmware/ (it isn't committed): the update entity then offers
nothing. See docs/updates.md.
"""

from __future__ import annotations

import hashlib
import json
import logging
import secrets
import time
from dataclasses import dataclass
from pathlib import Path

from aiohttp import web

from homeassistant.components.http import HomeAssistantView
from homeassistant.core import HomeAssistant

from .const import FIRMWARE_DIR, FIRMWARE_MANIFEST, FIRMWARE_TOKEN_TTL_S, FIRMWARE_URL

_LOGGER = logging.getLogger(__name__)


@dataclass(frozen=True)
class Firmware:
    version: str
    sha256: str
    size: int
    path: Path


def load_firmware(base: Path | None = None) -> Firmware | None:
    """Read and check the bundled build (blocking: run in the executor)."""
    folder = (base or Path(__file__).parent) / FIRMWARE_DIR
    try:
        meta = json.loads((folder / FIRMWARE_MANIFEST).read_text())
        path = folder / str(meta.get("file") or "nest-ha")
        data = path.read_bytes()
    except FileNotFoundError:
        return None
    except (OSError, ValueError) as err:
        _LOGGER.warning("Bundled Nest app build unreadable: %s", err)
        return None
    version, sha, size = meta.get("version"), str(meta.get("sha256", "")).lower(), meta.get("size")
    if not isinstance(version, str) or not version:
        _LOGGER.warning("Bundled Nest app build has no version")
        return None
    if size != len(data) or hashlib.sha256(data).hexdigest() != sha:
        _LOGGER.warning("Bundled Nest app build %s doesn't match its manifest (corrupt package?)", version)
        return None
    return Firmware(version, sha, size, path)


class FirmwareView(HomeAssistantView):
    """GET /api/nest_ha_hub/firmware/<token>: the build, for one short-lived token.

    No HA login: the Nest has no HA credentials. The token is random, made for one update
    command (sent only to the Nest over MQTT) and expires after FIRMWARE_TOKEN_TTL_S.
    """

    url = FIRMWARE_URL
    name = "api:nest_ha_hub:firmware"
    requires_auth = False

    def __init__(self) -> None:
        self._tokens: dict[str, tuple[Path, float]] = {}

    def issue(self, path: Path) -> str:
        now = time.monotonic()
        self._tokens = {t: v for t, v in self._tokens.items() if v[1] > now}
        token = secrets.token_urlsafe(24)
        self._tokens[token] = (path, now + FIRMWARE_TOKEN_TTL_S)
        return token

    async def get(self, request: web.Request, token: str) -> web.StreamResponse:
        entry = self._tokens.get(token)
        if entry is None or entry[1] < time.monotonic():
            return web.Response(status=404)
        _LOGGER.info("Nest app build fetched by %s", request.remote)
        return web.FileResponse(entry[0], headers={"Content-Type": "application/octet-stream"})


def get_view(hass: HomeAssistant) -> FirmwareView:
    """The one view, registered on first use."""
    key = "nest_ha_hub_firmware_view"
    view = hass.data.get(key)
    if view is None:
        view = hass.data[key] = FirmwareView()
        hass.http.register_view(view)
    return view
