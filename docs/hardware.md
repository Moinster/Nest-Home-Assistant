# Hardware notes — Nest Learning Thermostat Gen 2 (02A)

Legend: **[known]** confirmed from a source, **[belief]** Brian's understanding / common
claim not yet verified on this unit, **[todo]** to measure.

## Facts

- **[known]** TI OMAP3-family ARM SoC (Cortex-A8). NoLongerEvil ships a separate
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
- **[belief]** Display unit has: round LCD, rotary ring (optical/magnetic encoder), click
  switch, proximity/motion sensors, ambient light sensor, 2.4 GHz Wi-Fi, Li-ion battery,
  micro-USB port on the back.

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
| Backplate UART device | which `/dev/ttyO*` Nest's app holds open | [todo] |
| UART baud/framing | `stty -F /dev/ttyOx -a` while app runs | [todo] |
| Ring encoder input | `/proc/bus/input/devices`, then `hexdump /dev/input/eventN` while turning | [todo] |
| Click input | same as above, while pressing | [todo] |
| Proximity / PIR | input device or sysfs/i2c | [todo] |
| Ambient light | sysfs/i2c | [todo] |
| Framebuffer | size, bpp, rotation | [todo] |
| Nest app startup | init script / inittab entry to disable | [todo] |
| Free flash / RAM | `df -h`, `free` | [todo] |
| Battery / charger state | sysfs power_supply | [todo] |
