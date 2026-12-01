# Backplate ↔ display serial protocol (Nest Gen 2)

Status 2026-12-01: **confirmed byte by byte.** We took a 4-minute raw capture on 24 V AC
power (see "Capture 2026-12-01" below): 633 frames (567 backplate→display, 66 display→backplate), **all CRCs valid**, and every sensor
field matches the value `nlclient` logged for the same frame. Device: display on
Backplate-2.7, backplate firmware "TFE (BP_D2)" 4.2.8, bootloader (BSL) 3.1. Serial numbers
are redacted. The startup/identify exchange (00ff, 008f, 009x) wasn't in this capture;
its IDs come from the 2026-11-29 log and published research.

Decoder: [`scripts/decode-bp-trace.py`](../scripts/decode-bp-trace.py).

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
| 000b | MSG_BP_STATUS | 16 B; exact field order in "Confirmed payload layouts" | ✔ log `state 0, flags 06, vi 0V, vo 0.038V; px0 03, vb 3.756V; sw 00/00, p2 00; voc 0V; pins 00, wires 00` |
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

## Confirmed payload layouts (capture 2026-12-01)

All values are little-endian. "✔ log" means the same numbers appear in nlclient's decoded log line.

| ID | Payload | Example frame (after `d5 [d5] aa 96`) | Decoded |
|---|---|---|---|
| 0002 TEMP | `i16 temp_c×100, u16 rh×10` | `02 00 04 00 e4 08 b2 01 f3 06` | 22.76 °C, 43.4 % ✔ log `temp message 2276 434` |
| 000a ALS (1/s) | `u16 ir, u16 visible` | `0a 00 04 00 e7 00 24 00 38 88` | IR 231, visible 36 |
| 0007 NEAR_PIR (1/s) | `u16` | `07 00 02 00 44 00 21 e4` | 68 (rises when a hand is near) |
| 0005 PIR | `u16 a, u16 b` | `05 00 04 00 80 01 00 00 17 a4` | ✔ log `publishing pir msg true (0x0180 0x0000)` |
| 000c SENSOR (30 s) | `u16 pir, u16 px1, u16 px1_div, u16 px2, u16 px2_div, u16 als_ir, u16 als_vis` | `76 1f 75 1e 1b 00 00 00 00 00 03 01 23 00` | ✔ log `pir 8054; px1 7797/27, px2 0/0; alv 35, alir 259` |
| 000b BP_STATUS (30 s) | `u8 state, u8 flags, u8 px0, u8 sw_a, u8 sw_b, u8 p2, u16 voc, u16 vi (10 mV), u16 vo (mV), u16 vb (mV), u8 pins, u8 wires` (16 B) | `01 56 0f 00 00 00 00 00 15 0c 91 12 e0 0e 14 14` | ✔ log `state 1, flags 56, vi 30.93V, vo 4.753V; px0 0f, vb 3.808V; sw 00/00, p2 00; voc 0V; pins 14, wires 14` |
| 0022 TEMP_BUF | same as 0002 | `e4 08 b2 01` | 22.76 °C / 43.4 % |
| 0023 TEMP2_BUF | `3 × u16` (°C×100?) | `66 0a 9e 09 93 09` | 26.62 / 24.62 / 24.51: probably raw/source temperatures before compensation *(unconfirmed)* |
| 002b PWR_BUF | `u16 vi (10 mV), u16 vb (mV), u16, u16` | `30 0c e4 0e 78 00 00 00` | 31.20 V, 3.812 V, 120, 0 |
| 0027 PIR_BUF | 8 B | `5e 02 3c 00 c3 fd e1 03` | not decoded |
| 0038 (new, not in published notes) | 35 B, mostly zero | `01 00 00 00 00 02 00 …` | sent each buffer cycle; meaning unknown |
| 002f END_BUF | `u16 count` | `02 00` | display answers 00a3 |

Display → backplate, as seen in the capture:

| ID | Payload | When |
|---|---|---|
| 0083 | — (`d5 aa 96 83 00 00 00 e4 46`) | every 30 s |
| 00a2 | — (`d5 aa 96 a2 00 00 00 1e 07`) | every 30 s, right after a 0002 |
| 00a3 | — | after each 002f |
| 00b1 | — | 35×, in bursts between 13:59:44 and 14:01:16 while Brian was handling the Nest. Probably UI/interaction related (published notes: "temperature lock", on button press); *unconfirmed* |
| 00c2, 00b5, 00b3, 00b9, 00ba, 00a4, 00a1 | `00 00 00 80 00 80`, `0f 00`, `ff ff ff ff`, `00 00 ff ff`, 6×00, mask `0x07e7`, `700 s` | one burst at 14:03:19, when nlclient went to sleep: wake temps, near-PIR threshold 15, humidity/ALS thresholds, vergence, wake mask, quiet 700 s |

Wiring as seen at 24 V: `pins 14, wires 14` = bits 2 and 4 set (the two connected terminals,
Rh/Rc and C, **bit-to-terminal mapping unconfirmed**). `*sense` channels 8–10 read ~0x0680–0x069a.

### Capture 2026-12-01 (summary)

- `strace -f -p <nlclient> -e trace=read,write -e read=59 -e write=59 -x -s 2048 -tt`,
  13:59:20–14:03:20 EST, static strace 4.10 (andrew-d/static-binaries, sha256
  `4bada11d…1cf0`) in `/media/scratch/tools/`. nlclient kept running (same PID), with no
  watchdog or monit action.
- nlclient reads the port in pieces: `d5`, `d5`, `aa`, `96` one byte at a time, then the
  4-byte type/len, then payload+CRC in one read. It writes each frame with a single `write()`.
- Counts BP→D: ALS 239, NEAR_PIR 239, PIR 30, TEMP 8, BP_STATUS 8, SENSOR 8, TEMP_BUF 8,
  TEMP2_BUF 8, 0038 8, END_BUF 8, PWR_BUF 2, PIR_BUF 1. D→BP: 00b1 35, 0083 8, 00a2 8,
  00a3 8, and one each of 00a1/00a4/00b3/00b5/00b9/00ba/00c2. **0 CRC errors.**
- **No 0082 (relay) frames.** Switch state stayed `00/00`.
- The raw trace isn't committed: it also contains nlclient's log text with device identifiers.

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

*(superseded by the 24 V section below)*

- `vi 0V`, `wires 00`, all `*sense` channels `0000`: **the backplate sees no 24 V AC
  and no wires.** The Nest runs on its battery: `vb` 3.756 → 3.716 V over 30 s at
  01:18 UTC, and USB VBUS is off.
- Published notes say Wi-Fi drops below ~3.7 V. That fits the Nest going offline earlier
  this evening while on backplate + battery.

## Power on 24 V AC (2026-12-01)

`state 1, flags 56, vi ≈ 30–32 V, vo 4.75 V, pins/wires 0x14`. The backplate powers the
display (USB VBUS off), and the battery charges slowly (3.806 → 3.813 V in 2.5 min).

## Next steps

1. ~~Implement `backend_nest.c`~~ **Done (step 4c):** `app/src/bp_proto.c` (framing, CRC,
   decoding, and a hard refusal to encode 0082/0091–0093) plus the link logic in
   `app/src/backend_nest.c` (reset → wire-table echo → 0083 + identify; 0083 + 00a2 every
   30 s; 00a3 after each 002f; reset after 90 s of silence). Tested on the PC with
   `scripts/test.sh`: protocol unit tests against the capture fixtures in
   `app/tests/fixtures/`, and a pseudo-terminal "fake backplate" replaying the capture.
   `--backplate /dev/ttyO2` enables it; it refuses to open the port while nlclient runs.
2. Optional second capture across a backplate reset (re-seat the display) to record the
   identify exchange and the 0004/0009 wire tables byte by byte.
3. Taking over ttyO2 needs nlclient stopped/unmonitored. That's a separate decision
   (monit, heartbeat and the watchdog all watch nlclient; see device-inventory.md).

## Sources

- Our device: `/media/log/nlclient` (the `bckpla` thread), strings from `/nestlabs/sbin/nlclient`,
  `/etc/nestlabs/bpupdater.config`, `/proc/tty/driver/OMAP-SERIAL`.
- Exploitee.rs wiki, "Nest Hacking" → backplate interface (reverse engineered from
  BSL-2.1 / TFE_BP_D2-4.0.21; CC BY-NC-SA 4.0): https://wiki.exploitee.rs/index.php/Nest_Hacking
- wian007/nest-v2-firmware (GPL-3.0; own Gen 2 firmware, has a backplate protocol doc and
  an nlclient MITM tool; its README warns the battery can drain on a backplate):
  https://github.com/wian007/nest-v2-firmware
