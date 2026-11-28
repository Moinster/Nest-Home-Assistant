# ESP32 "smart base" (replaces the Nest backplate)

Decided 2026-11-27 (option A). The Nest display unit keeps running Linux + our `nest-ha`
app as the screen, ring and click. A new base with an ESP32 replaces Nest's backplate:

- holds the display unit on its 20-pin connector
- powers everything from one USB supply
- carries extra sensors and runs ESPHome straight into Home Assistant
- talks to the display unit over the connector's serial link using **our own protocol**
  (once Nest's app is replaced, nothing else needs that link)
- optional: acts as the display unit's network link over serial, so the Nest's old 2.4 GHz
  WPA2 Wi-Fi doesn't matter

## What we know about the connector

- Display ↔ base is a **proprietary 20-pin connector**; the base also has 10 spring
  terminals for HVAC wires (Rh, Rc, C, W1, W2/AUX, Y1, Y2, G, O/B, star)
  ([iFixit teardown](https://www.ifixit.com/Teardown/Nest+Learning+Thermostat+2nd+Generation+Teardown/13818),
  [Google support](https://support.google.com/googlehome/answer/9246551?hl=en)).
- The Gen 2 backplate has its own electronics (MCU, power harvesting, relays), not just
  pass-through wiring.
- Backplate opened 2026-11-27: STM32L151 MCU, Sensirion SHT20 temp/humidity sensor, 2×10
  female header for the display (see [hardware.md](hardware.md)). The display unit powers
  this board through the connector when there are no HVAC wires (bench test B).
- **No public pinout found** (searched 2026-11-27). We have to map the 20 pins ourselves.
- The display unit contains a Li-ion battery and charger. Some pins very likely carry
  battery/charging power from the base. **Never short or back-feed pins until mapped.**

## Power options considered (2026-11-27)

1. **Stock backplate + 24 V AC transformer on Rh/C.** Works as Nest designed, but needs a
   second 5 V supply for the ESP32, and getting the SHT20 into our app means decoding
   Nest's STM32 protocol. The ESP32 can't feed the terminals (they expect 24 V AC).
2. **USB-powered display + ESP32 base with its own sensors (recommended).** One 5 V
   supply split to both. Display and ESP32 both talk to HA over Wi-Fi, so no wire between
   them is needed at first. The 20-pin connector becomes an optional later upgrade
   (single cable, serial instead of Wi-Fi).

**24 V DC instead of AC?** Not recommended. Nest specifies 24 V AC on R–C, and the backplate
senses AC on each terminal (analog mux), so DC may cause wiring errors or odd power-stealing
behaviour. To run the stock backplate standalone, use a plug-in 24 V AC transformer
(≥20 VA) on Rh (or Rc) + C.

**Measuring header pitch without calipers:** ruler along one row of 10 pins, first to last
pin centre: ~11.4 mm → 1.27 mm pitch, ~18 mm → 2.0 mm, ~23 mm → 2.54 mm.

## USB supply (decided: option 2)

One 5 V supply feeds both. Budget: ESP32-S3 + LD2410C + sensors ≈ 0.3–0.5 A peak; the Nest
display charging ≈ 0.5–1 A. A **5 V / 2.4 A or better** supply is plenty.

- **Simplest:** any decent 2-port USB-A wall charger (5 V, ≥2.4 A total) with two short
  cables: USB-A → **micro-USB (data-capable not required)** for the Nest, USB-A → USB-C for
  the ESP32. Two cables run into the stand.
- **Single cable (cleaner):** a USB-C wall charger (any phone charger; it supplies 5 V by
  default without PD negotiation) into a **USB-C breakout/panel socket** in the stand.
  Inside, 5 V and GND go to the ESP32's 5V pin and to a short **micro-USB pigtail** for the
  Nest. Use a breakout that has the 5.1 kΩ CC resistors, or many chargers won't turn on.

Avoid cheap no-name chargers: noisy 5 V upsets the radar and the SHT45 readings.

## Power plan

**Phase 1 (safe, use now):** don't power anything through the 20-pin connector.
- Display unit: its own rear **micro-USB** port (known 5 V input, already how we flash it).
- ESP32 + sensors: the same 5 V USB supply (a split cable or a small USB hub/board in the
  base), into the ESP32 dev board's 5V/USB input.
- The two only share **ground**, plus later the serial TX/RX lines once identified.

**Phase 2 (after mapping):** if the connector has a clean power-in pin that the display
unit accepts (what the backplate normally supplies), feed it from the base so only one
cable runs to the stand. Only after we know its voltage, current and direction.

## Mapping the 20 pins (Brian, with a multimeter)

Tools: multimeter, fine probe tips (or a pin + clip), phone for photos, and ideally a
cheap **USB logic analyzer** (8-channel "Saleae-clone", ~$10–15, works with free PulseView)
for the serial step.

Ground rules: probe **one pin at a time**, never bridge two pins, never put voltage on a
pin. Number the pins on a photo first and use that numbering for everything.

1. **Photograph** both sides: the display unit's connector and the backplate's mating
   connector, close up and in focus. Number pins 1–20 on the photo.
2. **Find ground:** display unit unpowered (USB unplugged). Continuity mode between the
   micro-USB connector's metal shell and each pin. Mark every pin that beeps as GND.
3. **Voltages on the display unit (alone, on USB):** plug USB in, wait for it to boot.
   Black probe on a GND pin, red probe on each other pin in turn; record DC volts.
   Expect a mix of ~0 V, ~1.8 V or ~3.3 V (logic/serial idle-high), and possibly ~3.7–4.2 V
   (battery) or ~5 V (USB/charging rail).
4. **Voltages on the backplate side (optional):** only if the backplate is powered in a
   normal install; skip otherwise. Don't wire 24 VAC yourself for this.
5. **Serial lines (logic analyzer):** with the display unit **on** the original backplate
   and booted (bench test B setup), clip analyzer ground to GND and channels onto the pins
   that idled at 1.8/3.3 V. Record ~30 s, then let PulseView's UART decoder guess the baud.
   The pin that toggles first after boot is likely display→base TX.

Fill in this table and commit it as `docs/connector-pinout.md`:

| Pin | Continuity to GND? | Volts (display alone, USB) | Activity on analyzer | Guess |
|---|---|---|---|---|
| 1 |  |  |  |  |
| … |  |  |  |  |
| 20 |  |  |  |  |

**Logic levels matter:** the ESP32 is 3.3 V. If the Nest's serial lines idle at 1.8 V,
we'll need a level shifter (e.g. a TXS0102 / BSS138 board) between them.

## Using the Nest's own sensors too

Confirmed: temp + humidity are the backplate's **SHT20**; ambient light and
activity/proximity are in the display unit.
- **In the display unit** (proximity/PIR, ambient light, possibly a temperature sensor):
  kept. Our Linux app reads them and publishes over MQTT as planned.
- **In the backplate (the SHT20):** replacing the backplate removes it. Options:
  (a) **SHT45 on the ESP32 base (recommended).** Same Sensirion family, same I2C bus style,
  newer and more accurate, and on a cheap breakout. (b) Reuse the SHT20 itself on the
  ESP32's I2C bus. It works electrically (3.3 V I2C), but it's a tiny DFN chip that would
  have to be desoldered or tapped off the old board. Not worth it. (c) Keep Nest's backplate
  PCB in the stand and have the ESP32 talk to its STM32. That means decoding Nest's
  protocol, which option A avoids.
- **Design lesson from Nest:** they put the SHT20 on a cut-out tongue at the board edge,
  away from the regulator and MCU. Our base should do the same: SHT45 at the bottom edge,
  away from the ESP32, with its own vent slots.

## Next: map the connector from the backplate side

The backplate is open, which makes mapping easier than probing the display:
1. Photograph the **back** of the backplate PCB (the side facing the wall).
2. With the board unpowered, use continuity mode from each of the 20 header pins to:
   ground (big copper / the negative leg of an electrolytic cap), the STM32's pins, the
   SHT20's pins and the regulator output. A pin that reaches the STM32's UART pins is the
   serial link; a pin that reaches the regulator's input or output is power.
3. Then measure voltages on the **display side** (step 3 below) to confirm direction and
   levels.

## Starter parts list

| Part | Why | Notes |
|---|---|---|
| ESP32-S3 dev board (e.g. ESP32-S3-DevKitC or a small "Super Mini") | brain, ESPHome | S3 has native USB and plenty of pins; a classic ESP32 also works |
| Sensirion SHT45 (or SHT41) breakout, I2C | temperature + humidity (replaces the backplate's SHT20) | mount at the base's bottom edge, away from the ESP32 (self-heating) |
| 2×10 header matching the backplate's | mates with the display unit | measure pitch (likely 2.0 mm or 1.27 mm) with calipers |
| HLK-LD2410C mmWave radar | real presence (not just motion) | UART; ESPHome has a native `ld2410` component |
| BH1750 or VEML7700 breakout, I2C | ambient light (lux) | optional if the Nest's ALS works well |
| USB-C breakout / 5 V supply + split | single power input | 5 V 2 A is plenty |
| Logic level shifter (TXS0102 / BSS138) | only if Nest serial is 1.8 V | after measuring |
| Cheap USB logic analyzer | pin mapping | one-time tool |
| Optional: IR LED + receiver, piezo buzzer, WS2812 LED ring | extra functions | all native in ESPHome |

Starter ESPHome config: [`esphome/nest-base.yaml`](../esphome/nest-base.yaml).
