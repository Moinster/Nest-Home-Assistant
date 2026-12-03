# Updating the Nest app from Home Assistant

From version 0.4.0, the Nest HA Hub integration can install new builds of the Nest's app
(`nest-ha`) itself: no PC, no ssh. It also adds a few entities to the Nest's device:

| Entity | What it does |
|---|---|
| **App** (update) | The app version the Nest runs, and the version that comes with this integration. **Install** puts that version on the Nest. Shows download progress. |
| **Restart** (button) | Reboots the Nest, like Settings › Restart. |
| **Switch to Nest app** (button) | Like Settings › Nest app: the Nest boots its own app from then on, until nest-ha is installed again from the PC. |
| **App version** (diagnostic) | The last version the Nest reported. |
| **Boot mode** (diagnostic) | *Nest HA* while the app is online; *Nest app* after a switch to the Nest's own app; unknown while the Nest is offline for another reason. |
| **Last boot** (diagnostic) | When the Nest last started. |

The buttons and the update need the app to be online. HA asks for no confirmation on
button entities. If a dashboard shows them, add `confirmation:` to that card's
`tap_action`.

## The first install is still from the PC

A Nest running nest-ha 0.3.x or older doesn't understand update commands. HA then says
"Install it once from the PC". Install 0.4.0 or newer the usual way
([boot.md](boot.md)):

```bash
scripts/install.sh --release latest --reboot    # or build your own: scripts/build-arm.sh, then without --release
```

After that, HA does the updates. No ssh keys and no passwords are involved: the Nest
fetches the build from Home Assistant over HTTP with a one-time link.

## Where the build comes from: releases

Each release is a git tag `vX.Y.Z`. The tag must match the `version` in
`custom_components/nest_ha_hub/manifest.json` and `NEST_HA_VERSION` in
`app/src/version.h`. Pushing the tag runs `.github/workflows/release.yml`, which:

1. runs the app's unit tests and builds the ARM binary with the Nest's toolchain (the
   same Docker image as `scripts/build-arm.sh`);
2. runs `scripts/package-release.sh`, which checks the versions match, puts the binary
   and `firmware.json` (version, sha256, size) into the integration's `firmware/` folder,
   and zips the integration as `nest_ha_hub.zip`;
3. publishes a GitHub release with that zip, plus the bare binary and its sha256.

HACS installs `nest_ha_hub.zip` (`hacs.json` has `zip_release`), so HACS lists versions
instead of `main`, and each integration version carries the matching Nest app. The binary
isn't committed to git: a plain checkout of `main` has no `firmware/`, and then the update
entity offers nothing.

To make a release: bump both version numbers in a PR, merge it, then tag `main`:

```bash
git tag v0.4.0 && git push origin v0.4.0
```

## What happens on Install

```
HA                                     Nest (nest-ha)                     nest-ha-boot
 │ system/cmd {"cmd":"update",            │
 │   version, url, sha256, size} ───────► │ download to /media/data/nest-ha/nest-ha.dl
 │ ◄── system/info: downloading 0..100 % ─│  (a little per loop: screen and MQTT keep running)
 │ GET /api/nest_ha_hub/firmware/<token> ◄│
 │                                        │ check size + sha256
 │                                        │ run a copy with --version: must say "nest-ha <version>"
 │                                        │ nest-ha → nest-ha.prev, nest-ha.dl → nest-ha
 │                                        │ write update-pending
 │ ◄── system/info: restarting ───────────│ exit                          monit: nest-ha-boot start
 │                                        │                                   update-trying + timer
 │                     (new build starts, connects to MQTT)
 │ ◄── system/info: version, "installed" ─│ remove update-pending/-trying (confirmed)
```

- **Only monit starts the app.** After staging, the app just exits and monit (5 s cycle)
  runs `nest-ha-boot start`. Through 0.4.1 the app ran `nest-ha-boot restart` instead,
  which raced with monit: both started a copy, the second start took the first one's
  `update-trying` for a crash and rolled back, and two copies ran side by side. Now
  `nest-ha-boot` takes a lock, finds running copies by scanning `/proc`, and `stop` stops
  them all, and the app itself refuses to run twice (`flock` on `/var/run/nest-ha.lock`).
  These fixes reach the Nest with an install from the PC: an update from HA replaces only
  the app, and 0.4.1 and older still restart the racy way.
- **Topics.** `nest_ha/<node>/system/cmd` (HA → Nest, never retained, and the Nest ignores
  retained commands) and `nest_ha/<node>/system/info` (Nest → HA, retained).
- **The download link** is `http://<HA's LAN IP>:<port>/api/nest_ha_hub/firmware/<token>`.
  It works without an HA login because the Nest has none. The token is random, made for
  this one update, and expires after 15 minutes. The Nest can't do https. If HA serves
  https only (an `ssl_certificate` in the `http:` config), updates from HA don't work and
  the update says so: use the PC install. If HA's address doesn't resolve on the Nest,
  it tries its MQTT broker's address, which is usually HA itself.
- **Space.** The download needs room for one more copy of the app (about 0.7 MB) on
  `/media/data`. The previous build stays as `nest-ha.prev`.
- **Nothing on `/` changes.** The boot script, monit rule and `rcS` hook are not updated
  this way, only the app. Changes to those still need `scripts/install.sh`.

## Rollback

The new build has to prove itself by connecting to MQTT. Until it does, `update-pending`
stays, and `nest-ha-boot` puts the previous build back when:

- the new build doesn't connect within **120 s** (a timer started with it), or
- the app is started again while the update is still unconfirmed: the new build crashed
  (monit restarted it) or the Nest rebooted.

The reason goes into `/media/data/nest-ha/update-result`. The old build reports it, and
HA shows the install as failed with that text (the update entity's `last_result`
attribute). If the download or a check fails, nothing is replaced. Either way the Nest
keeps running the build it had.

The usual boot safety nets still apply on top ([boot.md](boot.md)): 3 clicks at boot for
the stock app, and a fallback to the stock app if nest-ha keeps dying.

## Files on the Nest

| Path | What |
|---|---|
| `/media/data/nest-ha/nest-ha.dl` | download in progress (removed on failure) |
| `/media/data/nest-ha/nest-ha.prev` | the build before the last update |
| `/media/data/nest-ha/update-pending` | version of an update that hasn't connected yet |
| `/media/data/nest-ha/update-trying` | set by its first start; a second start means it failed |
| `/media/data/nest-ha/update-result` | why the last update was rolled back (read once) |
| `/media/scratch/nest-ha/nest-ha.check` | the `--version` check copy (removed after the check) |

`sh /media/data/nest-ha/nest-ha-boot status` shows the update markers along with the
boot flags.

## Tests

- `scripts/test.sh`: `app/tests/test_update.c` covers sha256 test vectors, command
  checks, downloads from a local HTTP server (good, corrupt, short, 404, wrong version,
  large in pieces) and the staging files.
- `scripts/test-boot.sh`: start/restart, confirm, rollback after a crash, and rollback
  by the timer, on the fake Nest.
- `scripts/test-integration.sh`: `tests_ha/test_system.py` covers the entities, the
  buttons' commands, the install over MQTT and the download view, failure, and rollback.
