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
- **No public pinout found** (searched 2026-11-27). We have to map the 20 pins ourselves.
- The display unit contains a Li-ion battery and charger. Some pins very likely carry
  battery/charging power from the base. **Never short or back-feed pins until mapped.**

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

Which ones survive depends on where they live:
- **In the display unit** (proximity/PIR, ambient light, possibly a temperature sensor):
  kept. Our Linux app reads them and publishes over MQTT as planned.
- **In the backplate** (believed: the temp/humidity sensor and its MCU): replacing the
  backplate removes them. Options: (a) the base's SHT4x replaces them (more accurate,
  recommended), or (b) keep Nest's backplate PCB inside the stand and let the ESP32 talk
  to it. (b) means decoding Nest's backplate protocol, the thing option A was meant to
  avoid, so only if we really want its readings.

Bench test C (warming the backplate vs. the display) tells us which is which.

## Starter parts list

| Part | Why | Notes |
|---|---|---|
| ESP32-S3 dev board (e.g. ESP32-S3-DevKitC or a small "Super Mini") | brain, ESPHome | S3 has native USB and plenty of pins; a classic ESP32 also works |
| Sensirion SHT45 (or SHT41) breakout, I2C | temperature + humidity | mount away from the ESP32 and display (self-heating) |
| HLK-LD2410C mmWave radar | real presence (not just motion) | UART; ESPHome has a native `ld2410` component |
| BH1750 or VEML7700 breakout, I2C | ambient light (lux) | optional if the Nest's ALS works well |
| USB-C breakout / 5 V supply + split | single power input | 5 V 2 A is plenty |
| Logic level shifter (TXS0102 / BSS138) | only if Nest serial is 1.8 V | after measuring |
| Cheap USB logic analyzer | pin mapping | one-time tool |
| Optional: IR LED + receiver, piezo buzzer, WS2812 LED ring | extra functions | all native in ESPHome |

Starter ESPHome config: [`esphome/nest-base.yaml`](../esphome/nest-base.yaml).
