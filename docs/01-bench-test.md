# Step 1 — Bench test (before flashing)

**Who:** Brian. **Time:** ~20 minutes. **Risk:** none (no flashing, no HVAC wires).

**Why:** the whole hardware design depends on one question. If the display unit can power
the backplate through its pins when it is fed only by USB, a simple USB stand that holds
the backplate is enough. If not, the backplate needs its own 24 VAC-ish supply (or we
drop it and add our own sensor).

## What you need

- Nest display unit + its backplate, **no wires** in the backplate terminals.
- A micro-USB cable and a decent USB charger (1 A+). A phone charger is fine.
- A phone to take photos of each screen.
- Optional: a second thermometer/hygrometer in the same spot, to compare readings.

## Test A — display unit alone on USB (baseline)

1. With the display **off** the backplate, plug USB into the port on its back.
2. Let it boot (and charge for ~10 minutes if the battery was flat).
3. Note what the main screen shows: is there a temperature number?
4. Open **Settings → Technical Info** (ring to Settings, click, scroll to Technical Info).
   Photograph every page, especially **Power** (battery voltage, input) and any
   sensor/backplate pages.
5. Look for a **humidity** reading (Settings → Equipment or the Technical Info pages).

Record: temperature shown? humidity shown? any "backplate not connected" message?

## Test B — display unit on the backplate, USB only

1. Unplug USB. Press the display unit onto the backplate (no wires in the terminals).
2. Plug USB into the display unit's back port **while it's on the backplate**.
   If the port isn't reachable with it mounted, note that (it affects the stand design)
   and instead charge it fully first, then mount it and run on battery for this test.
3. Let it boot for a few minutes.
4. Repeat steps 3–5 from Test A and photograph the same screens.
5. Note any error, e.g. "No power to Rh/Rc wire", "Wiring error", or "Battery low".
6. Breathe gently on the unit (or hold a warm hand near the backplate for 30 s) and see
   whether temperature/humidity values move within a minute or two.
7. Leave it for ~1 hour and check the battery level didn't drop while on USB.

## Test C — optional, tells us where the sensors are

With it running on the backplate (Test B), warm only the **backplate** area (hand on the
wall-plate edge) versus only the **display** face, and note which one moves the reading.

## What to send back

Copy this table into a reply (or attach the photos):

| Question | Test A (alone) | Test B (on backplate) |
|---|---|---|
| Temperature shown? |  |  |
| Humidity shown? |  |  |
| Errors / warnings |  |  |
| Reading moves with breath/warmth? |  |  |
| USB port reachable when mounted? | n/a |  |
| Battery after 1 h on USB |  |  |
| Software version (Technical Info) |  |  |

## How the result changes the plan

- **Backplate works on USB, sensors read:** build a USB-powered stand that holds the
  backplate; our app reads the backplate over UART. Best case.
- **Display alone shows temperature/humidity too:** the sensors (or a second set) are in
  the display unit; the backplate may be optional.
- **Backplate dead / "no power" without HVAC wires:** options are (a) feed the backplate a
  small 24 VAC transformer across Rh–C, (b) skip the backplate and add our own I2C/USB
  sensor, or (c) look at what the backplate MCU needs to wake up. We'll pick after seeing
  the data.

Also check now: is there a **2.4 GHz WPA2** Wi-Fi network the Nest can join? It's needed
for step 3.

## Results

- **2026-11-27, Test A (display alone on USB):** screen only shows "please attach the
  display to its base". No temperature, no menus. Stock software refuses to run without a
  base, so Test A can't show whether the display has its own temp sensor. Not a blocker
  for the custom app. PC sees it as Nest Labs `2464:0002` (mass storage), serial `02AA…`.
