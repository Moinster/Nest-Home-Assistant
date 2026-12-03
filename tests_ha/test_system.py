"""App updates from HA, Restart / Switch to Nest app buttons, diagnostic sensors (docs/updates.md)."""

import asyncio
import hashlib
import json
from pathlib import Path
from unittest.mock import patch

import pytest
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers import entity_registry as er
from homeassistant.setup import async_setup_component
from pytest_homeassistant_custom_component.common import MockConfigEntry, async_fire_mqtt_message

from custom_components.nest_ha_hub.const import DOMAIN
from custom_components.nest_ha_hub.firmware import Firmware, load_firmware

INFO = "nest_ha/nest_ha/system/info"
CMD = "nest_ha/nest_ha/system/cmd"
STATUS = "nest_ha/nest_ha/status"
BUILD = b"\x7fELF fake nest-ha build" * 100


def _info(version="0.3.9", state="idle", **kw) -> str:
    upd = {"state": state, "progress": kw.pop("progress", 0), "target": kw.pop("target", ""),
           "error": kw.pop("error", ""), "result": kw.pop("result", "")}
    return json.dumps({"version": version, "next_boot": kw.pop("next_boot", "nest-ha"),
                       "uptime": kw.pop("uptime", 3600), "app_uptime": 60, "update": upd})


@pytest.fixture
def firmware(tmp_path: Path) -> Firmware:
    folder = tmp_path / "firmware"
    folder.mkdir()
    (folder / "nest-ha").write_bytes(BUILD)
    (folder / "firmware.json").write_text(json.dumps(
        {"version": "0.4.0", "sha256": hashlib.sha256(BUILD).hexdigest(), "size": len(BUILD), "file": "nest-ha"}))
    fw = load_firmware(tmp_path)
    assert fw is not None
    return fw


async def _setup(hass: HomeAssistant, fw: Firmware | None) -> None:
    await async_setup_component(hass, "http", {})
    entry = MockConfigEntry(domain=DOMAIN, data={"node_id": "nest_ha"}, unique_id="nest_ha", title="Nest HA Hub")
    entry.add_to_hass(hass)
    with patch("custom_components.nest_ha_hub.update.load_firmware", return_value=fw):
        assert await hass.config_entries.async_setup(entry.entry_id)
    await hass.async_block_till_done()


def _eid(hass: HomeAssistant, platform: str, key: str) -> str:
    eid = er.async_get(hass).async_get_entity_id(platform, DOMAIN, f"nest_ha_{key}")
    assert eid, key
    return eid


def _system_cmds(mqtt_mock) -> list[dict]:
    out = []
    for call in mqtt_mock.async_publish.call_args_list:
        topic, payload, _qos, retain = call.args
        if topic == CMD:
            assert not retain, "system commands must never be retained"
            out.append(json.loads(payload))
    return out


async def _spin() -> None:
    for _ in range(20):
        await asyncio.sleep(0)


def test_load_firmware_checks(tmp_path: Path, firmware: Firmware) -> None:
    assert firmware.version == "0.4.0" and firmware.size == len(BUILD)
    assert load_firmware(tmp_path / "nothing") is None
    (tmp_path / "firmware" / "nest-ha").write_bytes(BUILD + b"x")
    assert load_firmware(tmp_path) is None                       # doesn't match its manifest


async def test_entities_follow_info(hass: HomeAssistant, mqtt_mock, firmware: Firmware) -> None:
    await _setup(hass, firmware)
    upd, ver, boot, last = (_eid(hass, "update", "app"), _eid(hass, "sensor", "app_version"),
                            _eid(hass, "sensor", "boot_mode"), _eid(hass, "sensor", "last_boot"))
    restart, stock = _eid(hass, "button", "restart"), _eid(hass, "button", "nest_app")
    # Nothing heard from the Nest yet (or an app older than 0.4.0).
    for eid in (upd, ver, boot, restart, stock):
        assert hass.states.get(eid).state == "unavailable", eid

    async_fire_mqtt_message(hass, STATUS, "online")
    async_fire_mqtt_message(hass, INFO, _info("0.3.9"))
    await hass.async_block_till_done()
    st = hass.states.get(upd)
    assert st.state == "on"
    assert st.attributes["installed_version"] == "0.3.9" and st.attributes["latest_version"] == "0.4.0"
    assert hass.states.get(ver).state == "0.3.9"
    assert hass.states.get(boot).state == "nest_ha"
    assert hass.states.get(last).state not in ("unknown", "unavailable")
    assert hass.states.get(restart).state == "unknown"            # available, never pressed

    # Up to date.
    async_fire_mqtt_message(hass, INFO, _info("0.4.0"))
    await hass.async_block_till_done()
    assert hass.states.get(upd).state == "off"

    # Switched to the stock app: it says so before rebooting, then goes offline.
    async_fire_mqtt_message(hass, INFO, _info("0.4.0", next_boot="stock"))
    async_fire_mqtt_message(hass, STATUS, "offline")
    await hass.async_block_till_done()
    assert hass.states.get(boot).state == "nest_app"
    assert hass.states.get(ver).state == "0.4.0"                  # last known, kept
    assert hass.states.get(upd).state == "unavailable"
    assert hass.states.get(stock).state == "unavailable"

    # Offline for another reason: unknown, not a guess.
    async_fire_mqtt_message(hass, INFO, _info("0.4.0"))
    await hass.async_block_till_done()
    assert hass.states.get(boot).state == "unknown"


async def test_no_bundled_build_offers_nothing(hass: HomeAssistant, mqtt_mock) -> None:
    await _setup(hass, None)
    async_fire_mqtt_message(hass, STATUS, "online")
    async_fire_mqtt_message(hass, INFO, _info("0.4.0"))
    await hass.async_block_till_done()
    st = hass.states.get(_eid(hass, "update", "app"))
    assert st.state == "off" and st.attributes["latest_version"] == "0.4.0"
    with pytest.raises(HomeAssistantError, match="No update available"):
        await hass.services.async_call("update", "install", {"entity_id": st.entity_id}, blocking=True)


async def test_buttons(hass: HomeAssistant, mqtt_mock, firmware: Firmware) -> None:
    await _setup(hass, firmware)
    async_fire_mqtt_message(hass, STATUS, "online")
    async_fire_mqtt_message(hass, INFO, _info())
    await hass.async_block_till_done()
    mqtt_mock.async_publish.reset_mock()
    await hass.services.async_call("button", "press", {"entity_id": _eid(hass, "button", "restart")}, blocking=True)
    await hass.services.async_call("button", "press", {"entity_id": _eid(hass, "button", "nest_app")}, blocking=True)
    assert _system_cmds(mqtt_mock) == [{"cmd": "reboot"}, {"cmd": "stock"}]


async def test_install(hass: HomeAssistant, mqtt_mock, firmware: Firmware, hass_client_no_auth) -> None:
    await _setup(hass, firmware)
    upd = _eid(hass, "update", "app")
    async_fire_mqtt_message(hass, STATUS, "online")
    async_fire_mqtt_message(hass, INFO, _info("0.3.9"))
    await hass.async_block_till_done()
    mqtt_mock.async_publish.reset_mock()

    # (No hass.async_block_till_done() while the install runs: it would wait for the install.)
    with (patch("custom_components.nest_ha_hub.update.firmware_base_url", return_value="http://10.0.0.5:8123"),
          patch("custom_components.nest_ha_hub.update.UPDATE_TIMEOUT_S", 10)):
        task = asyncio.create_task(
            hass.services.async_call("update", "install", {"entity_id": upd}, blocking=True))
        await _spin()
    [cmd] = _system_cmds(mqtt_mock)
    assert cmd["cmd"] == "update" and cmd["version"] == "0.4.0"
    assert cmd["sha256"] == firmware.sha256 and cmd["size"] == len(BUILD)
    assert cmd["url"].startswith("http://10.0.0.5:8123/api/nest_ha_hub/firmware/")
    assert hass.states.get(upd).attributes["in_progress"] is True

    # The Nest fetches the build with the token; other tokens get nothing.
    client = await hass_client_no_auth()
    path = cmd["url"].removeprefix("http://10.0.0.5:8123")
    resp = await client.get(path)
    assert resp.status == 200 and await resp.read() == BUILD
    assert (await client.get("/api/nest_ha_hub/firmware/guess")).status == 404

    # Progress, the restart, then the new build reports itself.
    async_fire_mqtt_message(hass, INFO, _info("0.3.9", "downloading", progress=40, target="0.4.0"))
    await _spin()
    assert hass.states.get(upd).attributes["update_percentage"] == 40
    async_fire_mqtt_message(hass, INFO, _info("0.3.9", "restarting", target="0.4.0"))
    async_fire_mqtt_message(hass, STATUS, "offline")
    await _spin()
    assert not task.done()
    async_fire_mqtt_message(hass, STATUS, "online")
    async_fire_mqtt_message(hass, INFO, _info("0.4.0", result="installed 0.4.0"))
    await asyncio.wait_for(task, 5)
    await hass.async_block_till_done()
    st = hass.states.get(upd)
    assert st.state == "off" and st.attributes["in_progress"] is False
    assert st.attributes["last_result"] == "installed 0.4.0"


async def test_install_failure_and_rollback(hass: HomeAssistant, mqtt_mock, firmware: Firmware) -> None:
    await _setup(hass, firmware)
    upd = _eid(hass, "update", "app")
    async_fire_mqtt_message(hass, STATUS, "online")
    async_fire_mqtt_message(hass, INFO, _info("0.3.9"))
    await hass.async_block_till_done()
    # (No hass.async_block_till_done() while the install runs: it would wait for the install.)
    with (patch("custom_components.nest_ha_hub.update.firmware_base_url", return_value="http://10.0.0.5:8123"),
          patch("custom_components.nest_ha_hub.update.UPDATE_TIMEOUT_S", 10)):
        task = asyncio.create_task(
            hass.services.async_call("update", "install", {"entity_id": upd}, blocking=True))
        await _spin()
        # The old build came back: the Nest rolled the update back by itself.
        async_fire_mqtt_message(hass, INFO, _info(
            "0.3.9", "failed", error="rolled back from 0.4.0: it didn't connect to Home Assistant within 120 s"))
        with pytest.raises(HomeAssistantError, match="rolled back from 0.4.0"):
            await asyncio.wait_for(task, 5)
    await hass.async_block_till_done()
    st = hass.states.get(upd)
    assert st.state == "on" and st.attributes["in_progress"] is False
    assert "rolled back" in st.attributes["last_result"]


async def test_install_needs_a_capable_app(hass: HomeAssistant, mqtt_mock, firmware: Firmware) -> None:
    await _setup(hass, firmware)
    entity = hass.data["entity_components"]["update"].get_entity(_eid(hass, "update", "app"))
    with pytest.raises(HomeAssistantError, match="install.sh"):
        await entity.async_install(None, False)                    # no info: pre-0.4.0 app
    async_fire_mqtt_message(hass, STATUS, "online")
    async_fire_mqtt_message(hass, INFO, _info("0.3.9"))
    await hass.async_block_till_done()
    with pytest.raises(HomeAssistantError, match="Only version 0.4.0"):
        await entity.async_install("0.5.0", False)


async def test_one_device_with_the_app(hass: HomeAssistant, mqtt_mock, firmware: Firmware) -> None:
    """The integration's entities join the app's MQTT device; an older duplicate device of
    the integration's own is emptied and removed."""
    from homeassistant.helpers import device_registry as dr

    devs = dr.async_get(hass)
    mqtt_entry = hass.config_entries.async_entries("mqtt")[0]
    app_dev = devs.async_get_or_create(config_entry_id=mqtt_entry.entry_id, identifiers={("mqtt", "nest_ha")},
                                       name="Nest HA Hub (app)")
    entry = MockConfigEntry(domain=DOMAIN, data={"node_id": "nest_ha"}, unique_id="nest_ha", title="Nest HA Hub")
    entry.add_to_hass(hass)
    dup = devs.async_get_or_create(config_entry_id=entry.entry_id, identifiers={(DOMAIN, "nest_ha")}, name="Nest HA Hub")
    stale = er.async_get(hass).async_get_or_create("sensor", DOMAIN, "nest_ha_app_version", config_entry=entry,
                                                   device_id=dup.id)
    assert dup.id != app_dev.id

    await async_setup_component(hass, "http", {})
    with patch("custom_components.nest_ha_hub.update.load_firmware", return_value=firmware):
        assert await hass.config_entries.async_setup(entry.entry_id)
    await hass.async_block_till_done()

    assert devs.async_get(dup.id) is None
    dev = devs.async_get(app_dev.id)
    assert (DOMAIN, "nest_ha") in dev.identifiers and ("mqtt", "nest_ha") in dev.identifiers
    assert entry.entry_id in dev.config_entries and mqtt_entry.entry_id in dev.config_entries
    ours = er.async_entries_for_config_entry(er.async_get(hass), entry.entry_id)
    assert len(ours) == 6 and {e.device_id for e in ours} == {app_dev.id}
    assert er.async_get(hass).async_get(stale.entity_id).device_id == app_dev.id


async def test_device_made_before_the_app_announces(hass: HomeAssistant, mqtt_mock, firmware: Firmware) -> None:
    """No app device yet: the integration makes one the app's discovery will join."""
    from homeassistant.helpers import device_registry as dr

    await _setup(hass, firmware)
    devs = dr.async_get(hass)
    dev = devs.async_get_device(identifiers={(DOMAIN, "nest_ha")})
    assert dev is not None and ("mqtt", "nest_ha") in dev.identifiers
    mqtt_entry = hass.config_entries.async_entries("mqtt")[0]
    assert devs.async_get_or_create(config_entry_id=mqtt_entry.entry_id,
                                    identifiers={("mqtt", "nest_ha")}).id == dev.id
