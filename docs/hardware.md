# Hardware notes — Nest Learning Thermostat Gen 2 (02A)

Legend: **[known]** confirmed from a source, **[belief]** Brian's understanding / common
claim not yet verified on this unit, **[todo]** to measure.

## Facts

- **[known]** TI AM3703 (OMAP3-family, Cortex-A8). NoLongerEvil ships a separate
  `x-load-gen2.bin` for Gen 2 and a shared `u-boot.bin` + `uImage`.
- **[known]** In USB boot mode the SoC enumerates as TI `0451:d00e`; NoLongerEvil's
  `omap_loader` pushes x-loader → U-Boot → kernel over it.
- **[known]** NoLongerEvil's userland toolchain is CodeSourcery `arm-2008q3`
  `arm-none-linux-gnueabi` (ARM EABI, soft-float). Kernel built from
  `gtvhacker_defconfig` (old 2.6.x kernel from Nest's open-source drop).
- **[known]** With `--enable-root-access` the image installs dropbear SSH; root password
  is `nolongerevil` (change it after first login).
- **[known]** Google ended Nest Gen 1/2 cloud support on 2025-10-25.
- **[known, bench test B]** Display `Display-2.8` sw `5.9.4-5`; base `Backplate-2.7` sw
  `4.2.8/3.1`. With no HVAC wires and no USB, the backplate MCU is powered by the display
  unit over the 20-pin connector and talks to it (reports its version). Ambient light
  (visible + IR) and activity/proximity come from the display unit.
- **[known, backplate opened 2026-11-27]** ([photo](photos/backplate-front.jpg)) The
  backplate PCB carries:
  - **ST STM32L151** microcontroller (marked "32L151 VBH6"), the "Backplate-2.7" firmware.
  - **Sensirion SHT20** temperature/humidity sensor (I2C) at U6, on a small tongue at the
    bottom edge, cut away from the rest of the board for thermal isolation. So **temp +
    humidity live in the backplate**, not the display.
  - The **20-pin display connector**: a 2×10 female header, bottom centre.
  - Power-harvesting/regulator parts (inductor, three electrolytic caps), FETs/relay
    drivers for the HVAC terminals, and the 10 spring terminals.
- **[known, iFixit teardown]** Display unit internals
  ([iFixit Gen 2 teardown](https://www.ifixit.com/Teardown/Nest+Learning+Thermostat+2nd+Generation+Teardown/13818)):
  - **SoC:** TI **AM3703** Sitara (Cortex-A8, OMAP3-family). **PMIC/USB:** TI TPS65921B.
  - **RAM:** Samsung K4X51163PK, 512 Mb = **64 MB**. **Flash:** Micron MT29F2G16, 2 Gb = **256 MB NAND**.
    Budget accordingly: LVGL + our app must stay small.
  - **Wi-Fi:** TI **WL1270B**, 802.11 b/g/n, 2.4 GHz only.
  - **802.15.4 radio:** Silicon Labs/Ember **EM357** (Zigbee/Thread-class SoC) with a
    Skyworks 2436L front-end. Nest used it for its own mesh. Possible future use as a
    Zigbee/Thread radio, but it runs its own firmware, so that would be a separate project.
  - **Display:** round 24-bit colour LCD, **320 × 320**, only the visible circle populated.
  - **Ring:** Avago **ADBM-A350** optical finger-navigation sensor that watches the inside of
    the steel ring (like an optical mouse). Expect it to appear as relative motion
    (probably an input device, or I2C/SPI read by Nest's app).
  - **Click:** the whole display assembly presses a ribbon-cable-mounted button on the rear panel.
  - **Motion:** a small board with **two PIR-style motion sensors (long and short range)**,
    150° field of view, behind a Fresnel-lens IR window under the screen. It rests on four
    screw posts that are also its contacts. These match "Activity: Long 1" in Technical Info.
  - **Ambient light:** visible + IR (Technical Info "ALS vis./infra.").
  - **Battery:** Li-ion **3.7 V, 568 mAh (2.1 Wh)**, user-replaceable with the included
    screwdriver, plugged into the board.
  - **Back panel:** micro-USB port (charging, and the OMAP USB boot used for flashing) and the
    proprietary **20-pin connector**, linked to the main board by a ribbon cable. The rear
    panel comes off with a few screws, which gives another way to reach the 20-pin signals
    for mapping.
- **[known, iFixit]** Backplate also has a TI LW051A 8-channel analog mux (wire sensing),
  besides the STM32L151VB and SHT20.
- **[todo]** Outer dimensions (diameter, depth), back recess size and micro-USB position.
  iFixit gives none of these; they're needed for the stand.

## Exploration checklist (after flashing, over SSH)

Run these and paste the output into `docs/device-inventory.md`:

```sh
uname -a; cat /proc/cpuinfo; cat /proc/meminfo | head -3
cat /proc/cmdline
ls -l /dev/tty* /dev/input/ /dev/fb* 2>/dev/null
cat /proc/bus/input/devices
cat /sys/class/graphics/fb0/virtual_size /sys/class/graphics/fb0/bits_per_pixel
ls /sys/bus/i2c/devices/ ; ls /sys/bus/iio/devices/ 2>/dev/null
find /sys -name '*lux*' -o -name '*als*' -o -name '*prox*' 2>/dev/null | head
ps w                       # find Nest's main app and anything holding a ttyO*
ls -l /proc/*/fd 2>/dev/null | grep ttyO
cat /etc/inittab; ls /etc/init.d/
df -h; mount
```

Things to identify:

| Item | How | Result |
|---|---|---|
| Backplate UART device | which `/dev/ttyO*` Nest's app holds open | `/dev/ttyO2` (see device-inventory.md) |
| UART baud/framing | `stty -F /dev/ttyOx -a` while app runs | 115200, raw |
| Ring encoder input | `/proc/bus/input/devices`, then `hexdump /dev/input/eventN` while turning | `event1` avago-adbs-a330, EV_REL (hexdump still todo) |
| Click input | same as above, while pressing | `event2` twl4030_pwrbutton, KEY_POWER (hexdump still todo) |
| Proximity / PIR | input device or sysfs/i2c | not exposed to Linux; likely via backplate UART |
| Ambient light | sysfs/i2c | not exposed to Linux; likely via backplate UART |
| Framebuffer | size, bpp, rotation | 320x320, 32 bpp, virtual 320x640, rotate 0 |
| Nest app startup | init script / inittab entry to disable | `/etc/init.d/nestlabs`, supervised by monit (`/etc/monit.d/nlclient.monitrc`) |
| Free flash / RAM | `df -h`, `free` | / 19 MB free, /media/scratch 88 MB free; 58 MB RAM |
| Battery / charger state | sysfs power_supply | [todo] |
