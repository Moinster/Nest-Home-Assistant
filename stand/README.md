# Nest desk stand + ESP32 sensor base

`nest-stand.scad` is a parametric OpenSCAD model (draft). The display sits on a round
boss, like the stock backplate, on a plate tilted back 15°. Below it is a box:

- **Rear bay:** ESP32-S3 dev board on rails, USB-C power input in the back wall, and a
  cable channel up to the display's micro-USB.
- **Front chamber:** SHT45, walled off from the ESP32 and vented through the front, side
  and lid, as Nest did with the SHT20.
- **Front wall:** thinned to 1.2 mm in front of the LD2410C radar. The radar sees
  through plastic.
- **Top front:** a small window for the light sensor.

`nest-stand-base.stl` and `nest-stand-lid.stl` are renders of the **default (guessed)
dimensions**. Don't print them for fit yet.

## Measurements needed (ruler is fine)

| Parameter | What to measure |
|---|---|
| `nest_d` | outer diameter of the display unit (the ring) |
| `nest_depth` | front-to-back depth of the display unit |
| `boss_d`, `boss_h` | diameter and depth of the round recess on the display's back, where it seats on the backplate |
| `usb_from_ctr`, `usb_angle` | where the micro-USB port is on the back: distance from centre and direction (a photo of the back next to a ruler is enough) |

A photo of the display's back with a ruler beside it covers most of these.

## Rendering

Install OpenSCAD (free), open the file, set `PART` to `"base"` or `"lid"`, then
Render (F6) and Export STL. Or headless, with Docker:

```bash
docker run --rm -v "$PWD:/w" -w /w openscad/openscad openscad -D 'PART="base"' -o nest-stand-base.stl nest-stand.scad
```

Print the base upright (the tilted plate needs supports under its lower edge) and the lid flat.
