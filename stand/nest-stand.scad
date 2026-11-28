// Nest Gen 2 desk stand + ESP32 sensor base.  Parametric OpenSCAD, all units mm.
// DRAFT: every value marked MEASURE is a guess until Brian measures his unit.
//
// Parts (set PART below, or pass -D 'PART="base"' on the command line):
//   "assembly" - preview of everything
//   "base"     - sensor/electronics box with the tilted display mount (print upright)
//   "lid"      - bottom cover for the electronics bay (print flat)
//
// Layout: the display sits on a round boss (like the stock backplate) on a plate tilted
// back by `tilt`. Below it is a box: rear bay = ESP32 + USB-C power input, front chamber =
// SHT45 (walled off from the ESP32, vented), front wall = LD2410C radar window,
// top front = light sensor hole.

PART = "assembly";

/* [Nest display unit] */
nest_d        = 82;    // MEASURE: outer diameter of the display unit (ring)
nest_depth    = 31;    // MEASURE: front-to-back depth of the display unit
boss_d        = 62;    // MEASURE: diameter of the round recess on the display's back
boss_h        = 6;     // MEASURE: depth of that recess (boss height)
boss_fit      = 0.3;   // clearance per side, tweak for a snug push fit
usb_from_ctr  = 20;    // MEASURE: micro-USB port centre, distance from the back's centre
usb_angle     = 270;   // MEASURE: direction of the port from centre (270 = straight down)
usb_plug_w    = 13;    // micro-USB plug overmould width (+ clearance)
usb_plug_h    = 9;     // micro-USB plug overmould thickness (+ clearance)
tilt          = 15;    // display leans back this many degrees from vertical

/* [Base box] */
box_w   = 96;   // width (left-right)
box_d   = 70;   // depth (front-back)
box_h   = 34;   // height
wall    = 2.4;
floor_t = 2;
sensor_chamber_d = 18;   // depth of the walled-off SHT45 chamber at the front
plate_t = 4;             // thickness of the tilted mount plate
plate_lift = 6;          // gap between box top and the bottom of the display

/* [Components] */
esp_l = 70; esp_w = 28;      // ESP32-S3-DevKitC-1 footprint (Super Mini: 23 x 18)
radar_w = 22; radar_h = 17;  // LD2410C board
radar_window_t = 1.2;        // wall thickness left in front of the radar
usbc_w = 10; usbc_h = 4.5;   // USB-C power input cutout (rear)
lux_hole_d = 4;              // BH1750 / VEML7700 light window (top front)
screw_d = 2.6;               // M3 self-tapping pilot / lid screws

$fn = 72;
eps = 0.01;

// ---------------------------------------------------------------- helpers
module rounded_box(w, d, h, r = 4) {
    hull() for (x = [r, w - r], y = [r, d - r])
        translate([x, y, 0]) cylinder(r = r, h = h);
}

module vent_slots(n, len, w, pitch) {
    for (i = [0 : n - 1]) translate([i * pitch, 0, 0]) cube([w, len, 50], center = true);
}

// ---------------------------------------------------------------- display mount
// Built flat in its own frame (plate in XY, boss up +Z), then tilted into place.
module mount_plate_flat() {
    difference() {
        union() {
            cylinder(d = nest_d - 6, h = plate_t);
            translate([0, 0, plate_t - eps]) cylinder(d = boss_d - 2 * boss_fit, h = boss_h);
        }
        // pocket so the micro-USB plug fits behind the display
        rotate([0, 0, usb_angle]) translate([usb_from_ctr, 0, 0])
            hull() {
                translate([0, 0, -eps]) cube([usb_plug_h, usb_plug_w, 2 * (plate_t + boss_h) + 1], center = true);
                translate([nest_d, 0, -eps]) cube([usb_plug_h, usb_plug_w, 2 * (plate_t + boss_h) + 1], center = true);
            }
        // lighten the boss
        translate([0, 0, plate_t + 1.5]) cylinder(d = boss_d - 2 * boss_fit - 2 * wall, h = boss_h);
    }
}

// Where the plate sits: centred on the box, back edge over the rear half, tilted back.
plate_y = box_d * 0.58;
plate_z = box_h + plate_lift + (nest_d - 6) / 2 * cos(tilt);

module mount_plate_placed() {
    translate([box_w / 2, plate_y, plate_z])
        rotate([90 - tilt, 0, 0]) mount_plate_flat();
}

// solid support joining the tilted plate to the box top
module plate_support() {
    hull() {
        translate([box_w / 2, plate_y, plate_z])
            rotate([90 - tilt, 0, 0]) translate([0, 0, -eps]) cylinder(d = nest_d * 0.55, h = 0.1);
        translate([box_w / 2 - nest_d * 0.3, box_d * 0.45, box_h - eps]) cube([nest_d * 0.6, box_d * 0.4, 0.1]);
    }
}

// ---------------------------------------------------------------- base box
module base() {
    difference() {
        union() {
            rounded_box(box_w, box_d, box_h);
            plate_support();
            mount_plate_placed();
        }
        // hollow from the bottom (lid closes it)
        translate([wall, wall, -eps]) cube([box_w - 2 * wall, box_d - 2 * wall, box_h - floor_t]);
        // USB-C power input, rear wall
        translate([box_w / 2 - usbc_w / 2, box_d - wall - 1, 6]) cube([usbc_w, wall + 2, usbc_h]);
        // cable path from the bay up to the display's micro-USB (through the support)
        translate([box_w / 2, box_d * 0.62, box_h - floor_t - 1])
            rotate([-tilt, 0, 0]) cylinder(d = 7, h = 40);
        // radar window: thin the front wall in front of the radar
        translate([box_w / 2 - radar_w / 2 - 1, radar_window_t, 6])
            cube([radar_w + 2, wall - radar_window_t + eps, radar_h + 2]);
        // SHT45 chamber vents: front-bottom slots and side slots (left side)
        translate([12, 0, 9]) rotate([90, 0, 0]) vent_slots(4, 8, 2, 4);
        translate([0, wall + 3, 10]) rotate([0, 0, 90]) rotate([90, 0, 0]) vent_slots(3, 8, 2, 4);
        // light sensor window, top front-left
        translate([16, wall + sensor_chamber_d / 2, box_h - floor_t - 1]) cylinder(d = lux_hole_d, h = floor_t + 2);
    }
    // internal wall separating the SHT45 chamber from the electronics bay
    translate([wall, wall + sensor_chamber_d, 0]) difference() {
        cube([box_w * 0.42, 1.6, box_h - floor_t]);
        // small wire notch
        translate([box_w * 0.42 - 8, -eps, 0]) cube([5, 2, 4]);
    }
    // ESP32 standoffs / rails along the rear bay
    for (y = [box_d - wall - esp_w - 2, box_d - wall - 2])
        translate([box_w / 2 - esp_l / 2, y - 1, box_h - floor_t - 4]) cube([esp_l, 2, 4]);
    // lid screw bosses in the corners
    for (x = [wall + 4, box_w - wall - 4], y = [wall + 4, box_d - wall - 4])
        translate([x, y, 0]) difference() {
            cylinder(d = 7, h = box_h - floor_t);
            translate([0, 0, -eps]) cylinder(d = screw_d, h = 12);
        }
}

module lid() {
    difference() {
        union() {
            rounded_box(box_w, box_d, 2);
            // lip that drops inside the walls
            translate([wall + 0.3, wall + 0.3, 2 - eps])
                difference() {
                    cube([box_w - 2 * wall - 0.6, box_d - 2 * wall - 0.6, 2]);
                    translate([1.6, 1.6, -eps]) cube([box_w - 2 * wall - 3.8, box_d - 2 * wall - 3.8, 3]);
                }
        }
        for (x = [wall + 4, box_w - wall - 4], y = [wall + 4, box_d - wall - 4])
            translate([x, y, -eps]) { cylinder(d = 3.4, h = 10); cylinder(d = 6, h = 1.2); }
        // keep the sensor chamber ventilated from below
        translate([14, 6, 0]) vent_slots(4, 8, 2, 4);
        // rubber feet recesses
        for (x = [10, box_w - 10], y = [10, box_d - 10]) translate([x, y, -eps]) cylinder(d = 10, h = 0.8);
    }
}

// ---------------------------------------------------------------- display ghost
module nest_ghost() {
    translate([box_w / 2, plate_y, plate_z]) rotate([90 - tilt, 0, 0])
        translate([0, 0, plate_t + boss_h - 1]) color("silver", 0.35) cylinder(d = nest_d, h = nest_depth);
}

if (PART == "base") base();
else if (PART == "lid") lid();
else {
    base();
    translate([0, 0, -12]) lid();
    nest_ghost();
}
