# Backplate ↔ display serial protocol (Nest Gen 2)

Status 2026-11-29: **framing and message IDs are known** from published research and
confirmed against what our device's `nlclient` logs. Raw-byte capture is still to do
(see "Next steps"). Device: display on Backplate-2.7, backplate firmware "TFE (BP_D2)"
4.2.8, bootloader (BSL) 3.1. Serial numbers are redacted.

## Link

- `/dev/ttyO2` (OMAP UART3), **115200 8N1, raw, no flow control**
  (`/etc/nestlabs/bpupdater.config`: `backplateserialdevice=/dev/ttyO2`, `backplateflowcontrol=0`).
- The display sends a serial BREAK before resetting the backplate (`brk:15` in
  `/proc/tty/driver/OMAP-SERIAL`; the backplate also prints `BRK`).
- Backplate presence: GPIO "Backplate Detect" (pin 65), exposed as
  `/sys/devices/platform/diamond-backplate/detect#/value`. Reset line:
  `/sys/devices/platform/diamond-backplate/reset/value`.

## Frame format

```
preamble   type (u16 LE)   len (u16 LE)   payload (len bytes)   crc (u16 LE)
d5 aa 96   tt tt           ll ll          ...                    cc cc
```

- **Display → backplate** frames start with `d5 aa 96`. **Backplate → display** frames start
  with `d5 d5 aa 96` (an extra `d5`).
  - Our log confirms this. Once the reader got misaligned it took the `d5 d5` as a CRC:
    `crc (d5d5) in msg does not match computed crc (5183). type: 0004, len: 000d`.
- **CRC = CRC-16/XMODEM** (poly 0x1021, init 0, no reflection, no final XOR) over
  `type + len + payload` (preamble excluded), stored little-endian.
  - Check: the published "relay W1 off" frame is `d5aa96 8200 0200 0000 08b2`.
    CRC-XMODEM(`82 00 02 00 00 00`) = 0xB208, which is `08 b2` on the wire. ✔ (computed here).
- `nlclient` enforces a max length and logs `length bigger than max of %d`.

## Message types

Names are the `MSG_*` symbols found in our `nlclient` binary. IDs, directions and payloads
come from the published research (see Sources), and **✔** marks what our device's own log confirms.

### Backplate → display

| ID | Name (nlclient) | Payload | Notes / our evidence |
|---|---|---|---|
| 0001 | (text) | ASCII | Reset banner, e.g. `4.2.8 2019-04-03 17:36:54 G` / `… K`, and `BRK` ✔ |
| 0002 | MSG_TEMP | u16 temp (0.01 °C), u16 RH (0.1 %) | ✔ log `temp message 2498 557` = **24.98 °C, 55.7 %RH**. Arrives every ~30 s |
| 0004 | MSG_WIRES | 13 × u8 (0/1 per terminal) | "wire connected to something" ✔ `type 0004 len 000d`, `wire state: 00 … (13)` |
| 0009 | MSG_PINS | per-terminal u8 | "wire physically inserted" ✔ `pin state: 0 … (15)` |
| 0005 | MSG_PIR | u32 | PIR |
| 0006 | MSG_ACK_SWITCH | u8 switch, u8 state | relay ACK |
| 0007 | MSG_NEAR_PIR | u16 | ~1/s ✔ `publishing near pir msg 36, threshold 15` |
| 0008 | MSG_PROX | — | proximity |
| 000a | MSG_ALS | 2 × u16 | ambient light (visible, IR) |
| 000b | MSG_BP_STATUS | u8 state, u8 flags, u8 px0, u16 sw, u8 p2, u16 voc, u16 vi (cV), u16 vo (mV), u16 vb (mV), u8 pins, u8 wires | ✔ log `state 0, flags 06, vi 0V, vo 0.038V; px0 03, vb 3.756V; sw 00/00, p2 00; voc 0V; pins 00, wires 00` |
| 000c | MSG_SENSOR | pir, px1, px1 div, px2, px2 div, alir, alv | ✔ log `pir 8453; px1 7935/138, px2 0/0; alv 68, alir 1337` |
| 0010 / 0018 / 0019 | MSG_FW_ID … | id / version / build ASCII | ✔ `Mono version 4.2.8`, TFE (BP_D2) build info |
| 001b / 001c / 001d | MSG_BSL_ID … | BSL version / info / id | ✔ `BSL version 3.1` |
| 001e | (hw version) | ASCII | ✔ `BP model: Backplate-2.7` |
| 001f | (serial) | ASCII hex | ✔ backplate serial (redacted) |
| 0011 | MSG_UPDATE_ACK | — | firmware-upload ACK |
| 0013 / 0014 | MSG_WAKEUP / MSG_WAKEUP_VEC | u16 wake bits | bits: 0001 timer, 0002 buffers full, 0004 temp, 0008 PIR, 0010 prox, 0020 humidity, 0040 near-PIR, 0080 ALS, 0100 vbat |
| 0022/0023/0025/0027/0029/002b | MSG_TEMP_BUF, MSG_TEMP2/3, MSG_NEAR_PIR_BUF, MSG_PIR_BUF, MSG_ALS_BUF, MSG_PWR_BUF | buffered samples | sent in reply to 00a2 |
| 002f | MSG_END_BUF | u16 | ✔ `end of buffers ACK`; display must answer 00a3 |

### Display → backplate

| ID | Meaning | Payload |
|---|---|---|
| 00ff | reset (preceded by BREAK) | — ✔ `sending reset, waiting for wire state response` |
| 008f | wire ACK: echo of the 0004 payload | 13 bytes ✔ `sending wire ACK` |
| 0083 | start periodic reports (resent ~30 s) | — |
| 0090 / 0098 / 0099 | get firmware id / version / build | — |
| 009b / 009c / 009d | get BSL version / info / id | — |
| 009e / 009f | get hardware version / serial | — |
| 00a1 | quiet (sleep) | u16 max sleep seconds ✔ `sending quiet message (max_sleep_seconds: %u)` |
| 00a2 | request buffers (~30 s) | — |
| 00a3 | ACK end-of-buffers | — |
| 00a4 | set wakeup mask | u16 ✔ `sending set wakeup mask %04x` |
| 00b3/00b5/00b7/00b8/00b9 | humidity / near-PIR / PIR / prox / ALS thresholds | — |
| 0091/0092/0093 | firmware update begin/data/end | **never send** |
| **0082** | **relay (FET) switch** | u8 wire, u8 state. Wires: W1=00, Y1=01, G=02, OB=03, W2=04, Y2=07, *=0b |

⚠ **0082 switches real HVAC terminals.** Our app must never send it unless we deliberately
add HVAC control. It must never send 0091–0093 (backplate reflash) either.

## Startup sequence (what nlclient does, and what our app must reproduce)

1. Open ttyO2 115200 8N1 raw, flush, send BREAK, send **00ff** reset.
2. Receive 0001 banner, then **0004** wires + **0009** pins.
3. Send **008f** (echo the 0004 payload), then **0083** (periodic reports).
4. Identify: 0090→0010, 0098→0018, 0099→0019, (009b/c/d), 009f→001f, 009e→001e.
   nlclient then compares firmware descriptions to decide whether to reflash; we skip that.
5. Steady state: every ~30 s send 0083 + 00a2. Collect 0002 temperature/humidity,
   000b status, 000c sensor block, buffered 002x, then **002f**, and answer **00a3**.

This matches the order in our log at 01:17:50–01:17:58 UTC: attach → reset → banner → BRK →
wire/pin state → wire ACK → Mono/BSL versions → serial → model → power-steal mode →
first temp/sensor/end-of-buffers.

## Power observations (2026-11-29, backplate attached, no 24 V yet)

- `vi 0V`, `wires 00`, all `*sense` channels `0000`: **the backplate sees no 24 V AC
  and no wires.** The Nest runs on its battery: `vb` 3.756 → 3.716 V over 30 s at
  01:18 UTC, and USB VBUS is off.
- Published notes say Wi-Fi drops below ~3.7 V. That fits the Nest going offline earlier
  this evening while on backplate + battery.

## Next steps

1. **Power:** connect the 24 V AC transformer (Rh/Rc + C), then expect `vi` > 0 and wire bits for Rh/C.
2. **Raw capture (read-only):** `strace -p <nlclient> -e trace=read,write -x -s 512` on
   the ttyO2 fd, using a static ARM strace copied to `/media/scratch`. The device has no
   strace. Capture ~5 min while turning the ring and waving a hand, then confirm the
   payload layouts above byte by byte (especially 000b and 000c field order and the
   0002 RH units).
3. Implement `backend_nest.c`: frame parser + CRC-XMODEM, the startup sequence above,
   and read-only sensor messages (no 0082).
4. Taking over ttyO2 needs nlclient stopped/unmonitored. That's a separate decision
   (monit, heartbeat and the watchdog all watch nlclient; see device-inventory.md).

## Sources

- Our device: `/media/log/nlclient` (the `bckpla` thread), strings from `/nestlabs/sbin/nlclient`,
  `/etc/nestlabs/bpupdater.config`, `/proc/tty/driver/OMAP-SERIAL`.
- Exploitee.rs wiki, "Nest Hacking" → backplate interface (reverse engineered from
  BSL-2.1 / TFE_BP_D2-4.0.21; CC BY-NC-SA 4.0): https://wiki.exploitee.rs/index.php/Nest_Hacking
- wian007/nest-v2-firmware (GPL-3.0; own Gen 2 firmware, has a backplate protocol doc and
  an nlclient MITM tool; its README warns the battery can drain on a backplate):
  https://github.com/wian007/nest-v2-firmware
