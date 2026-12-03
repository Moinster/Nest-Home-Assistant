"""Update entity "Nest app": installs the nest-ha build bundled with this integration.

Install sends {"cmd": "update", version, url, sha256, size} to the Nest over MQTT. The Nest
downloads the build from FirmwareView, checks it, restarts into it and rolls back by itself
if the new build doesn't connect (docs/updates.md). Progress comes from system/info.
"""

from __future__ import annotations

import asyncio
import logging
from typing import Any

from homeassistant.components.update import UpdateEntity, UpdateEntityFeature
from homeassistant.core import HomeAssistant, callback
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from .const import FIRMWARE_URL, RELEASES_URL, UPDATE_TIMEOUT_S
from .entity import NestHubEntity
from .firmware import Firmware, get_view, load_firmware
from .hub import NestHub

_LOGGER = logging.getLogger(__name__)

_BUSY = ("downloading", "installing", "restarting")


async def async_setup_entry(hass: HomeAssistant, entry: Any, async_add_entities: AddEntitiesCallback) -> None:
    firmware = await hass.async_add_executor_job(load_firmware)
    async_add_entities([NestAppUpdate(entry.runtime_data, firmware)])


async def firmware_base_url(hass: HomeAssistant) -> str:
    """http://<HA's LAN address>:<port>: the Nest has no TLS and can't resolve .local names."""
    from homeassistant.components.network import async_get_source_ip  # noqa: PLC0415

    if hass.http is None:
        raise HomeAssistantError("Home Assistant's web server isn't running")
    if hass.http.ssl_certificate:
        raise HomeAssistantError(
            "Home Assistant serves https only; the Nest can download over plain http only "
            "(see docs/updates.md)")
    ip = await async_get_source_ip(hass)
    return f"http://{ip}:{hass.http.server_port}"


class NestAppUpdate(NestHubEntity, UpdateEntity):
    _attr_supported_features = UpdateEntityFeature.INSTALL | UpdateEntityFeature.PROGRESS
    _attr_title = "nest-ha"

    def __init__(self, hub: NestHub, firmware: Firmware | None) -> None:
        super().__init__(hub, "app")
        self.firmware = firmware
        self._installing = False
        self._changed = asyncio.Event()

    @callback
    def _on_system(self) -> None:
        self._changed.set()
        super()._on_system()

    @property
    def _update(self) -> dict[str, Any]:
        upd = (self.hub.info or {}).get("update")
        return upd if isinstance(upd, dict) else {}

    @property
    def installed_version(self) -> str | None:
        return (self.hub.info or {}).get("version")

    @property
    def latest_version(self) -> str | None:
        # Nothing bundled (a checkout of main): nothing to offer.
        return self.firmware.version if self.firmware else self.installed_version

    @property
    def release_url(self) -> str | None:
        return f"{RELEASES_URL}/tag/v{self.latest_version}" if self.firmware else RELEASES_URL

    @property
    def in_progress(self) -> bool:
        return self._installing or self._update.get("state") in _BUSY

    @property
    def update_percentage(self) -> int | None:
        if self._update.get("state") == "downloading":
            return int(self._update.get("progress") or 0)
        return None

    @property
    def extra_state_attributes(self) -> dict[str, Any]:
        upd = self._update
        return {"last_result": upd.get("error") or upd.get("result") or None}

    async def async_install(self, version: str | None, backup: bool, **kwargs: Any) -> None:
        fw = self.firmware
        if fw is None:
            raise HomeAssistantError("No Nest app build comes with this version of the integration")
        if version and version != fw.version:
            raise HomeAssistantError(f"Only version {fw.version} can be installed")
        if not self.hub.online or self.hub.info is None:
            raise HomeAssistantError(
                "The Nest isn't running an app that can update from Home Assistant "
                "(0.4.0 or later). Install it once from the PC: scripts/install.sh")
        url = await firmware_base_url(self.hass) + FIRMWARE_URL.format(token=get_view(self.hass).issue(fw.path))
        self._installing = True
        self.async_write_ha_state()
        try:
            self._changed.clear()
            await self.hub.async_send_system(
                {"cmd": "update", "version": fw.version, "url": url, "sha256": fw.sha256, "size": fw.size})
            async with asyncio.timeout(UPDATE_TIMEOUT_S):
                await self._wait(fw.version)
        except TimeoutError as err:
            raise HomeAssistantError(
                f"The Nest didn't report {fw.version} within {UPDATE_TIMEOUT_S // 60} minutes") from err
        finally:
            self._installing = False
            self.async_write_ha_state()

    async def _wait(self, version: str) -> None:
        """Until the Nest runs `version` (it restarted into it and confirmed) or reports a failure."""
        while True:
            await self._changed.wait()
            self._changed.clear()
            upd = self._update
            if upd.get("state") == "failed":
                raise HomeAssistantError(f"Nest app update failed: {upd.get('error') or 'unknown error'}")
            if self.hub.online and self.installed_version == version and upd.get("state") == "idle":
                _LOGGER.info("Nest %s now runs nest-ha %s", self.hub.node_id, version)
                return
