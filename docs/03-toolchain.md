# Step 4 — Toolchain and the `nest-ha` app

## Toolchain

The Nest's userland is old (2.6-era kernel, 2008-era glibc, ARM EABI soft-float).
NoLongerEvil builds with CodeSourcery **arm-2008q3** `arm-none-linux-gnueabi`, so we use
exactly that, inside Docker (`toolchain/Dockerfile`). Binaries link dynamically against the
device's own glibc, which avoids "kernel too old" / ABI problems that modern toolchains
cause.

Consequences:
- GCC 4.3 → plain C99 (`-std=gnu99`). No C11, no modern C++.
- Keep dependencies minimal; anything extra (e.g. LVGL) is compiled in from source.

```bash
scripts/build-arm.sh          # first run builds the Docker image (~1-2 min)
```

Verified 2026-11-27: the ARM build compiles with no warnings and produces
`ELF 32-bit LSB executable, ARM, EABI5, dynamically linked, /lib/ld-linux.so.3, for GNU/Linux 2.6.14`.
The host build was run in `--backend sim` mode against a Mosquitto test broker: discovery
for all 5 entities, `online`/`offline` availability, state updates and ring events all
published correctly.

Note: the 32-bit 2008 compiler fails with "Value too large for defined data type" when
reading files straight off Docker Desktop's Windows bind mount, so `build-arm.sh` copies
the sources into the container first.

Fallback if the device's glibc ever gets in the way: a static musl build
(`arm-linux-musleabi` from musl.cc). Not set up yet.

## App architecture (`app/src`)

| File | Role |
|---|---|
| `main.c` | args/env config, reconnect loop, publish timer |
| `mqtt.c/.h` | minimal MQTT 3.1.1 client (QoS 0, keepalive, last-will) — no libs |
| `ha.c/.h` | HA MQTT discovery + state/event payloads |
| `sensors.h` | backend interface (sensor readings + input events) |
| `backend_sim.c` | fake sensors/events for PC testing |
| `backend_nest.c` | real device: ring/click via `/dev/input` (generic), backplate/ALS/prox TODO |

### What HA will see (device "Nest")

| Entity | Type | Source |
|---|---|---|
| Temperature | `sensor` (°C) | backplate |
| Humidity | `sensor` (%) | backplate |
| Ambient light | `sensor` (raw visible count, no unit: not lux) | ALS |
| Occupancy | `binary_sensor` | proximity/PIR |
| Ring | `event` (`rotate_cw`, `rotate_ccw`, `click`, `long_press`) | ring + click |

Topics: discovery under `homeassistant/...`, state at `nest_ha/<node_id>/state`,
events at `nest_ha/<node_id>/event`, availability at `nest_ha/<node_id>/status`
(last-will = `offline`). Discovery is re-sent when HA publishes
`homeassistant/status = online`.

## Next pieces (after flashing + exploration)

1. Fill in `backend_nest.c` with real paths from `docs/device-inventory.md`.
2. Decode the backplate UART protocol (observe Nest's app traffic first).
3. Stop Nest's own app at boot and start `nest-ha` instead (init script on a persistent
   partition).
4. UI: LVGL on `/dev/fb0`, drawing the selected HA entity and value; HA → device topics
   for feedback (e.g. `nest_ha/<id>/display`).
