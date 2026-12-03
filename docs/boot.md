# nest-ha at boot (in place of the Nest's own app)

So far nest-ha ran in test sessions: stop the Nest's app (`nlclient`), run ours for a
while, reboot to get the Nest's back. This makes nest-ha the app the Nest boots into,
with a way back at every step.

## How it works

The stock boot (`/etc/init.d/rcS`) starts `monit`, and monit starts `nlclient` from its
rule `/etc/monit.d/nlclient.monitrc`. That rule also says "after 5 restarts run
`client_recovery`", and `client_recovery` can **factory-reset** the Nest.

The install adds **one line** to `rcS`, just before the Nest app's start step
(`${INITDIR}/nestlabs start`):

```sh
[ -f /media/data/nest-ha/nest-ha-boot ] && sh /media/data/nest-ha/nest-ha-boot hook # nest-ha
```

`/media/data` is mounted **noexec**, so the script runs through `sh`. At each nest-ha boot
the hook copies the app to `/media/scratch/nest-ha/`, which allows exec, and checks the copy
against its md5. The copy runs from there; the original stays in `/media/data`. On a stock
boot nlclient clears `/media/scratch` as usual.

At every boot, `nest-ha-boot hook` decides:

| Situation | This boot |
|---|---|
| `/media/data/nest-ha/boot-stock` exists (Settings › Nest app, uninstall, or by hand) | stock Nest app |
| `stock-once` exists (left by the fallback below) | stock Nest app, once |
| **the ring is clicked 3 times** while the boot screen asks (see below) | stock Nest app, once |
| nest-ha didn't stay up 2 minutes on the last 3 boots | stock Nest app, and `boot-stock` is set |
| otherwise | **nest-ha** |

For nest-ha, the hook **bind-mounts** two files. Nothing on the root file system is
changed by this, and the mounts are gone at the next boot:
- **Our monit rule** (`nest-ha.monitrc`) over `nlclient.monitrc`.
- **A stand-in** (`nestlabs-stub`) over `/etc/init.d/nestlabs`. The stock `rcS` calls
  `nestlabs start` before monit runs, and that would start nlclient directly. (The first
  install had the hook after that step, and nlclient started too.) The stand-in's
  `start` does nothing, and its `stop`/`kill` stop nest-ha, e.g. at shutdown.

Monit then:

- starts nest-ha instead of nlclient. nlclient never runs, so its factory-reset rule never applies.
- if nest-ha stops 3 times within ~100 s, runs `nest-ha-boot fallback`. That reboots once into the stock app (`stock-once`), with no factory reset.

The hardware watchdog is fed by `watchdogd`, which runs on every boot and doesn't depend on
nlclient. The rest of the Nest's services still run as usual: Wi-Fi, ssh, NoLongerEvil's
API server.

On stock boots nothing changes at all: nlclient runs with its own monit rule, exactly as
before the install.

## Install / update / undo (from the PC)

The scripts use the `nest` ssh alias (key login; they never ask for a password). The
MQTT settings come from `.env`.

```bash
scripts/build-arm.sh
scripts/install.sh --dry-run     # prints exactly what it will change, changes nothing
scripts/install.sh               # install, or update the app (safe to run again)
scripts/install.sh --reboot      # ... and reboot into nest-ha

scripts/uninstall.sh --dry-run
scripts/uninstall.sh             # restore rcS (identical to the backup), set boot-stock
scripts/uninstall.sh --purge     # ... and delete /media/data/nest-ha
```

What install puts on the Nest:

| Path | What |
|---|---|
| `/media/data/nest-ha/nest-ha` | the app |
| `/media/data/nest-ha/nest-ha-boot` | the boot script (`device/nest-ha-boot`) |
| `/media/data/nest-ha/nest-ha.monitrc` | the monit rule (`device/nest-ha.monitrc`) |
| `/media/data/nest-ha/nestlabs-stub` | the stand-in for `/etc/init.d/nestlabs` (`device/nestlabs-stub`) |
| `/media/data/nest-ha/nest-ha.env` | MQTT broker address, user, password (mode 600) |
| `/media/data/nest-ha/backup/rcS.orig` | the original `/etc/init.d/rcS` (first install only) |
| `/media/scratch/nest-ha/nest-ha` | the run copy, made at each nest-ha boot (not by install) |
| `/etc/init.d/rcS` | the one line above |

Every copy is checked (md5) before anything is switched over. The new `rcS` is checked
with `sh -n` before it replaces the old one.

Later updates of the app can come from Home Assistant instead (the integration's update
entity, with automatic rollback): see [updates.md](updates.md).

## Getting back to the Nest's own app

- **Switch to Nest app** button in Home Assistant (does the same as the next item).
- **Settings › Nest app** on the Nest: click, then click again to confirm. It sets `boot-stock` and reboots. nest-ha stays installed, and `scripts/install.sh` switches it back on.
- **Click the ring 3 times at boot:** the stock app for that boot. About 25 s after the
  Nest powers on, the screen shows "Click the ring 3 times for the Nest app" with three
  dots and a 5 s countdown. Click (press and let go) three times; each click fills a
  dot and beeps. The screen then says "Starting the Nest app...". This works even if
  nest-ha itself shows nothing. **Don't hold the ring down:** the click is the power
  button, and holding it for several seconds turns the Nest off. Every boot is 5 s
  longer because of this window.
- **Over ssh:** `touch /media/data/nest-ha/boot-stock; reboot` (stock from then on), or `scripts/uninstall.sh`.
- **On its own:** if nest-ha keeps crashing, the next boot is stock. If it fails on 3 boots in a row, stock stays until you install again.

## What you lose while nest-ha runs

nlclient doesn't run, so:

- **The NoLongerEvil connection.** NoLongerEvil's climate entity for this Nest in HA goes unavailable, and the Nest no longer reports to the NoLongerEvil server. (NoLongerEvil's local API server still runs, but has nothing new to report.)
- **The Nest as a thermostat.** Its own HVAC control, schedules, learning and Away are gone. In this setup nothing is wired to the HVAC terminals, and the house HVAC is controlled through HA (the Thermostat screen) instead.
- **The Nest's own screens and setup menus.**
- **Housekeeping nlclient did at start:** clearing `/media/scratch` and backplate firmware updates.

Battery charging is done by the backplate itself, and nest-ha keeps the backplate link up.

## Before it can be called done

- **Soak test:** our longest run without nlclient was 15 minutes. The first installed boot should run for hours. We need to check that nothing else on the Nest (its software heartbeat `nlheartbeatd`, monit's memory rule at 41 MB) reboots it.
- **Recovery paths:** check each one on the device: 3 clicks in the boot window, Settings › Nest app, and uninstall.

Tests: `scripts/test-boot.sh` runs install, the boot hook and uninstall on a fake Nest (Alpine
container): idempotent install, exact rcS restore, every fallback.
