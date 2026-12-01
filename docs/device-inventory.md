# Device inventory: Nest Gen 2 display ("Nest HA Hub")

Real serial/MAC/IP values are kept in the untracked `docs/device-inventory.local.md`.

Captured 2026-11-29 ~18:15 EST over SSH (`root@<NEST_IP>`), read-only, uptime ~21 min.
Firmware: NoLongerEvil on stock Nest **5.9.4-5 (Display-2.8)**. Nothing on the device was
changed except appending one public key to root's `authorized_keys`.

## How to connect

The Nest runs an old Dropbear that only offers `hmac-sha1`/`hmac-md5` MACs and `ssh-rsa`
keys, so modern OpenSSH refuses it by default. On Brian's PC, `~/.ssh/config` has:

```
Host nest
    HostName <NEST_IP>
    User root
    IdentityFile ~/.ssh/nest_rsa
    IdentitiesOnly yes
    MACs +hmac-sha1
    HostKeyAlgorithms +ssh-rsa,ssh-dss
    PubkeyAcceptedAlgorithms +ssh-rsa
    KexAlgorithms +diffie-hellman-group14-sha1,diffie-hellman-group1-sha1
```

Then `ssh nest`. The Wi-Fi dozes, so the first connect can time out; wake the screen and retry.
Tip for scripts: pipe a script with LF line endings, no BOM, to `ssh nest "sh -s"`. That avoids
PowerShell quoting.

## Summary table (answers to the hardware.md checklist)

| Item | Result |
|---|---|
| SoC / board | TI **OMAP3630** ES1.2, ARMv7 Cortex-A8 (NEON, VFPv3) @ 300 MHz; board "Nest J49 / Nest Display PVT rev 8" |
| Kernel | Linux **2.6.37** PREEMPT (built 2019-09-12), BusyBox **1.19.3**, gcc 4.8.2 |
| RAM | 58 MB usable (64 MB, 2 MB reserved for VRAM); ~5 MB free + 28 MB cache with Nest app running; no swap |
| Flash | 256 MB Micron NAND, JFFS2. Root = `mtd7` "root0" (46 MB, 19 MB free); A/B slots boot0/root0 and boot1/root1 |
| Backplate UART | **`/dev/ttyO2`** (OMAP UART3 @ 0x49020000, IRQ 74), held open by `nlclient` (fd 60). **115200 baud**, raw mode |
| Ring encoder | `/dev/input/event1`, **avago-adbs-a330** (optical sensor on i2c-2 @ 0x57), `EV_REL` (1 axis) |
| Click | `/dev/input/event2`, **twl4030_pwrbutton** (i2c-1 @ 0x49), `EV_KEY`, key bit 116 = `KEY_POWER` |
| Beeper | `/dev/input/event0`, pwm-beeper (`EV_SND`) |
| Proximity / PIR | **Not exposed to Linux** (no input device, sysfs, iio or i2c driver). Probably reported by the backplate MCU over ttyO2 *(to confirm in 4b)* |
| Ambient light | **Not exposed to Linux** either. Same assumption as above |
| Backlight | `/sys/class/backlight/3-0036/` (LM3530 on i2c-3 @ 0x36): `brightness` 0–120, currently 108 (kernel arg `brightness=108`) |
| Framebuffer | `/dev/fb0` omapfb, **320×320, 32 bpp**, stride 1280, virtual 320×640 (double-buffered, pan 0,320), rotate 0. LCD: Tianma TM025ZDZ01 (2.5"), DPI ~7.2 MHz pixel clock |
| Nest app | `/nestlabs/sbin/nlclient -config /nestlabs/etc/client.config -config /nestlabs/etc/product.config`, started by `/etc/init.d/nestlabs` and **supervised by monit** (`/etc/monit.d/nlclient.monitrc`) |
| Free flash / RAM | `/` 19 MB free; `/media/scratch` 88 MB free; `/tmp` tmpfs ~28 MB; RAM see above |
| Temp/humidity | No sensor driver on the display. HA reports 70.8 °F / 70 %, so it comes via the backplate (SHT20 behind the STM32, as expected) |
| Wi-Fi | TI **wl12xx** (WL1271-class, SDIO), `wlan0`, AP <ROUTER_BSSID>, link ~60/70, about -48 to -50 dBm on the device (HA showed -71 earlier) |
| 802.15.4 | `wpan0` via `wpantund` + `spi-server` on `/dev/spidev2.0` (EM357 "diamond-zigbee" radio) |

## Processes (relevant ones)

| PID | Command | Notes |
|---|---|---|
| 1 | busybox `init` | `/etc/inittab` runs only `/etc/init.d/rcS`; there is no getty |
| 214 | `/nestlabs/sbin/watchdogd -v --syslog --priority=lowest` | feeds `/dev/watchdog` (OMAP WDT, 60 s). **Don't kill it**, or the device reboots |
| 227/260/277/296 | `nlmetricsd`, `nlheartbeatd --syslog`, `nlsleepd`, `nlshutdownd` | heartbeat expects `com.nestlabs.nlclient` on D-Bus; `nlshutdownd` watches VBUS |
| 243 | `dbus-daemon --system` | monit *reboots* if it dies |
| 336/373 | `wpa_supplicant`, `connmand -W nl80211` | networking; connmand also serves DNS on 127.0.0.1:53 |
| 397/437 | `wpantund`, `spi-server … /dev/spidev2.0` | Thread/Zigbee radio |
| 508 | `monit -p /var/run/monit.pid` | 5 s cycle, HTTP on 127.0.0.1:2812 |
| 511 | `/bin/dropbear` | SSH :22 |
| 529 | `/bin/httpd -f -v -p 8080 -h /var/www` | NoLongerEvil local API (`/cgi-bin/api/settings`, `/cgi-bin/update`, version 0.0.1) |
| 1265 | `/nestlabs/sbin/nlclient …` | the Nest app: owns fb0, ttyO2, event1, event2, twl4030 `vbus` |

Listening ports: 22 (dropbear), 8080 (httpd), plus localhost-only 53 (connmand) and 2812 (monit).

## How the Nest app starts (and what it would take to replace it)

1. `/etc/inittab`: `::sysinit:/etc/init.d/rcS`
2. `rcS` runs, in order: announce, start, hwclock, sysctl, udev, mountfs, timezone, hostname,
   syslog, **watchdog**, nlmetrics, orderly_reboot, dbus, heartbeat, nlsleep, nlshutdown,
   networking, sshd, **nestlabs**, **monit**, `/bin/dropbear`, **nleapi** (NoLongerEvil httpd).
3. `/etc/init.d/nestlabs start` hands off to monit; monit's `monit_start` runs
   `start-stop-daemon -b -p <pidfile> -a /nestlabs/sbin/nlclient -- <configs>`.
4. `/etc/monit.d/nlclient.monitrc` restarts nlclient if it dies or uses >28 MB. After
   5 restarts in 100 cycles it runs `/nestlabs/sbin/client_recovery` (*not yet read; check what
   it does before ever stopping nlclient*).
5. `nlheartbeatd` also tracks nlclient over D-Bus (`required? Y … stop? Y`), so stopping
   nlclient may also trip the heartbeat/watchdog path.

Consequence for our app: a plain `kill` of nlclient gets undone by monit within ~5 s. To take
over fb0/ttyO2 we'd need `monit unmonitor nlclient` (or edit `nlclient.monitrc`), and we'd have
to understand `client_recovery` and `nlheartbeat.plist` first. That decision belongs to step 4b.
The log shows a monit "restart on user request" of nlclient at 22:55 UTC, so restarting it via
monit works cleanly.

## Power and battery

- There is no `/sys/class/power_supply`. Battery and VBUS come from the TWL4030 PMIC:
  - `/sys/class/hwmon/hwmon0/device/` (twl4030_madc_hwmon): `in8_vbus`=4625–4652 (mV),
    `in12_main_battery_voltage`=93…1178 (raw, inconsistent), `in10_battery_charger_current`=0,
    `in1_battery_temp`/`in0_battery_type`=1275 (looks like unconnected/raw).
  - `/sys/devices/platform/omap/omap_i2c.1/i2c-1/1-0048/twl4030_usb/vbus` = **`on`**
    (nlclient and nlshutdownd both hold it open).
  - `/sys/devices/platform/diamond-battery/disconnect/value` = 0;
    `/sys/devices/platform/diamond-backplate/{detect#,reset}/value` = 0.
- nlclient's own battery reading (in `/media/log/nlclient`, sent to the server every 2 s):
  `battery_level` **3.83–3.92 V**, with state flags `dba|psa|bpd|wre`.
- Home Assistant `sensor.nest_<NEST_SERIAL>_battery`: 49 % at 18:12, **74 % at 18:15**.
  The percentage is voltage-derived and jumpy. VBUS=on with ~4.6 V suggests USB power was
  connected at capture time (so it may be charging, not draining). *Worth confirming
  what was plugged in.*

## Storage layout

| mtd | name | size | mounted |
|---|---|---|---|
| 1–5 | ipl, spl0/1, env0/1 | bootloaders + U-Boot env | – |
| 6/7 | boot0 / root0 | 8 MB / 46 MB | root0 = `/` (jffs2, rw) |
| 8/9 | boot1 / root1 | 8 MB / 46 MB | inactive A/B slot |
| 10 | system-config | 4 MB | `/media/system-config` (Wi-Fi NVS calibration, ssh, monit) |
| 11 | user-config | 8 MB | `/media/user-config` (settings.config, connman, localtime) |
| 12 | data | 20 MB | `/media/data` (schedule/learning *.recovery, json) |
| 13 | log | 20 MB | `/media/log` = `/var/log` (`messages`, `nlclient`, `nlevent`) |
| 14 | scratch | 92 MB | `/media/scratch`, 88 MB free. **Wiped at every boot** (`cleanup_scratch` in `/etc/init.d/nestlabs` when nlclient starts), so use it only for temporary files. Keep our binary and config elsewhere (e.g. `/media/data`, 19 MB free) |

`/dev/loop0` → `/media/dropbox` (vfat, USB mass-storage gadget backing). The kernel logs
frequent `BCH decoding failed` (NAND ECC). It's common on these units but worth keeping an eye
on; `/nestlabs/sbin/nand_ecc_check` exists.

## Cloud / server link

- `client.config` points nlclient at the local NoLongerEvil server `http://<NLE_SERVER_IP>:9543/entry`.
- In the current log: `/entry`, `/nest/transport/v7/put` and `/v7/device/device.<NEST_SERIAL>`
  return 200, but `/nest/transport/ping` returns **400 `{"error": "Serial required"}`**
  (7× in a few minutes). nlclient then suspends the URL for ~25 s and logs "CZ URL not ready",
  which blocks sleep. That may contribute to battery drain and to HA's `climate` entity
  showing `unknown`. *Flag for the server side.*

## Other observations

- `/etc/monit.d/httpd.monitrc` matches `/usr/sbin/httpd`, but the running binary is `/bin/httpd`.
  Monit probably never sees it as running and will "restart" it up to 5 times before
  unmonitoring. Harmless but noisy.
- Toolchain target confirmed: armv7l, kernel 2.6.37 → our static ARM build must not need
  newer syscalls (no `epoll_create1`/`pipe2`-only paths, old glibc/musl targeting 2.6.x).
  32-bit fb at 320×320 suits LVGL `LV_COLOR_DEPTH 32`.
- Useful tools on the device: `i2cdetect/i2cget/i2cdump`, `stty`, `microcom`, `hexdump`, `iw`,
  `stm32flash` (backplate MCU flasher), `nlbpupdater` (backplate firmware updater). **Avoid
  running either flasher.**
- Hostname `j49`; MAC <NEST_MAC>; serial <NEST_SERIAL>.

## Next steps (4b)

1. Ring/click: `hexdump /dev/input/event1` and `event2` while turning/pressing (read-only;
   evdev allows multiple readers alongside nlclient).
2. Backplate protocol: nlclient owns ttyO2. Passive sniffing needs either strace (not on the
   device), or the published Nest backplate protocol research, or briefly unmonitoring nlclient
   and opening ttyO2 ourselves. Decide with Brian first.
3. Read `/nestlabs/sbin/client_recovery` and `/etc/nestlabs/nlheartbeat.plist` before ever
   stopping nlclient.
