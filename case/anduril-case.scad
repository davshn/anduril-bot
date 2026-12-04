include <params.scad>

part = "assembly";
check_pair = "";
$fn = 48;

ivory = "#f3f2ee";
dark = "#30353a";
fabric = "#8d8a85";
accent = "#4fb6c2";
cream = "#e8e4d8";
black = "#141414";

pocket = glass + [2, 2] * fit;
pocket_r = glass_r + fit;
outer = pocket + [2, 2] * border;
outer_r = pocket_r + border;
body = pocket + [2, 2] * wall;
body_r = pocket_r + wall;
pcb_back = step_pcb[2];
tray_back = pcb_back - dupont_clear - wall;
chamfer_h = border - wall;
wide_w = screw_seat_w - screw_head[1] - 1;

function uv(b) = [-(b[1] + b[4]) / 2, (b[0] + b[3]) / 2];
function wmid(b) = (b[2] + b[5]) / 2;
function scr_pt(p) = screen_c + [p.x, p.y * cos(screen_tilt) - p.z * sin(screen_tilt), p.y * sin(screen_tilt) + p.z * cos(screen_tilt)];

mics = [uv(step_mic_voice), uv(step_mic_second)];
mic_pkg = [step_mic_voice[4] - step_mic_voice[1], step_mic_voice[3] - step_mic_voice[0], step_mic_voice[5] - step_mic_voice[2]];
boot_in = [mic_pkg.x + 2 * mic_boot_clear, mic_pkg.y + 2 * mic_boot_clear, mic_pkg.z + mic_boot_air];
boot_out = [boot_in.x + 2 * mic_boot_wall, boot_in.y + 2 * mic_boot_wall];
boot_h = pcb_back - (joint_w - mic_boot_recess) + mic_boot_squeeze;
plunger_head_len = pocket.y / 2 + step_keys[0][0] - key_gap - plunger_play;
plunger_len = border + plunger_proud;
mic_holes = [for (m = mics) scr_pt([m.x, sign(m.y) * outer.y / 2, mic_channel_w])];
mic_channel_len = [for (m = mics) outer.y / 2 - abs(m.y) + (joint_w - mic_boot_recess - mic_channel_w)];
plenum_c = scr_pt([(floor_window[0] + floor_window[1]) / 2, (floor_window[2] + floor_window[3]) / 2, tray_back - cradle_fit - plenum_depth / 2]);
speaker_pt = speaker_c;

bay = [head_module.x + 2 * head_module_fit, head_module.y + 2 * head_module_fit, head_module.z + head_foam + head_module_fit];
win = [cube.x + 2 * cube_fit, cube.y + 2 * cube_fit];
cav = [cube.x + 2 * (cube_fit + liner_t + liner_fit), cube.y + 2 * (cube_fit + liner_t + liner_fit)];
cav_z0 = bay.z + ceiling_t;
cube_z0 = bay.z;
cav_z1 = cube_z0 + cube.z + cube_fit + liner_t + liner_fit;
top_z = cav_z1 + head_wall;
hx = max(cav.x, bay.x) / 2 + head_wall;
y_front = -max(cav.y, bay.y) / 2 - head_wall;
y_back = cav.y / 2 + head_back_wall;
sock = [0, head_socket_y, -head_jaw];
liner_out = cav.x - 2 * liner_fit;
head_pos = [neck_base.x, neck_base.y, neck_top_z];

assert(plunger_head_len > 1, "no room for the plunger heads");
assert(abs(mic_channel_len[0] - mic_channel_len[1]) < 0.5, "mic channels differ");
for (h = mic_holes) assert(norm(h - speaker_pt) >= 100, "speaker closer than 10 cm to a mic hole");
echo(belly_unit = [outer.x, outer.y, lip - tray_back], mic_channel_len = mic_channel_len,
     speaker_to_mics = [for (h = mic_holes) norm(h - speaker_pt)]);

module wbox(u0, u1, v0, v1, w0, w1) translate([u0, v0, w0]) cube([u1 - u0, v1 - v0, w1 - w0]);
module sbox(b, g = 0) wbox(-b[4] - g, -b[1] + g, b[0] - g, b[3] + g, b[2] - g, b[5] + g);
module rrect(sx, sy, r, h) linear_extrude(h) offset(r = r) square([sx - 2 * r, sy - 2 * r], center = true);
module rslab(sx, sy, r, w0, w1) translate([0, 0, w0]) rrect(sx, sy, r, w1 - w0);
module scr() translate(screen_c) rotate([screen_tilt, 0, 0]) children();
module head_place() translate(head_pos) rotate([-head_tilt, 0, 0]) translate(-sock) children();
module tube(pts, rs) for (i = [0 : len(pts) - 2]) hull() { translate(pts[i]) sphere(rs[i]); translate(pts[i + 1]) sphere(rs[i + 1]); }
module peg_shape(d, h, flat) intersection() { cylinder(d = d, h = h); translate([-d, -(d / 2 - flat), 0]) cube([2 * d, 2 * d, h]); }

module board(g = 0) {
    rslab(glass.x + 2 * g, glass.y + 2 * g, glass_r + g, -step_glass_t - g, g);
    sbox(step_touch, g);
    sbox(step_lcd, g);
    sbox(step_pcb, g);
    for (b = step_usb) sbox(b, g);
    sbox(step_header, g);
    for (b = step_keys) sbox(b, g);
    sbox(step_tf, g);
    sbox(step_mic_voice, g);
    sbox(step_mic_second, g);
    for (b = step_back_parts) sbox(b, g);
    for (s = step_standoffs) translate([-s[1], s[0], standoff_foot]) difference() {
        translate([0, 0, -g]) cylinder(d = standoff_d + 2 * g, h = pcb_back - standoff_foot + 2 * g);
        translate([0, 0, -1]) cylinder(d = standoff_hole - 2 * g, h = 10);
    }
    wbox(-step_header[4] - 0.5 - g, -step_header[1] + 0.5 + g, step_header[0] - 0.5 - g, step_header[3] + 0.5 + g, pcb_back - dupont_len - g, pcb_back + g);
}

module belly_cuts() {
    for (b = step_usb) let(c = uv(b))
        translate([-outer.x / 2 - 1, c.y, wmid(b)]) rotate([0, 90, 0])
            rrect(usb_plug.y + usb_fit, usb_plug.x + usb_fit, 1.5, (outer.x - pocket.x) / 2 + 2);
    for (b = step_keys) let(c = uv(b))
        translate([c.x, -pocket.y / 2 + 0.01, wmid(b)]) rotate([90, 0, 0]) cylinder(d = plunger_hole, h = border + 1);
    wbox(-step_tf[4] - tf_margin, -step_tf[1] + tf_margin, -outer.y / 2 - 1, -pocket.y / 2 + 0.01, step_tf[2] - 0.6, step_tf[5] + 0.6);
}

module bezel() {
    w0 = view + [2, 2] * view_margin;
    difference() {
        rslab(outer.x, outer.y, outer_r, joint_w, lip);
        rslab(pocket.x, pocket.y, pocket_r, joint_w - 1, 0);
        hull() {
            rslab(w0.x, w0.y, 1, -1, 0.01);
            rslab(w0.x + 2 * (lip + 1), w0.y + 2 * (lip + 1), 2 + lip, lip + 1, lip + 1.01);
        }
        belly_cuts();
        for (s = belly_screws) translate([s.x, s.y, joint_w - 0.01]) cylinder(d = screw_pilot, h = screw_depth);
    }
}

module mic_arm(m) {
    s = sign(m.y);
    a0 = m.y - s * (boot_out.y / 2 + 0.6);
    a1 = s * (pocket.y / 2 + 0.01);
    w1 = joint_w - mic_arm_t;
    reach = abs(a1 - a0);
    hull() {
        wbox(m.x - mic_arm_w / 2, m.x + mic_arm_w / 2, min(a0, a1), max(a0, a1), w1, joint_w);
        wbox(m.x - mic_arm_w / 2, m.x + mic_arm_w / 2, min(a1, a1 - s * 0.01), max(a1, a1 - s * 0.01), w1 - reach, w1);
    }
}

module mic_channel(m) {
    s = sign(m.y);
    translate([m.x, m.y, mic_channel_w]) cylinder(d = mic_port_d, h = joint_w - mic_channel_w + 1);
    translate([m.x, m.y, mic_channel_w]) rotate([s > 0 ? -90 : 90, 0, 0]) cylinder(d = mic_port_d, h = outer.y / 2 + 1 - abs(m.y));
    translate([m.x, m.y, mic_channel_w]) sphere(d = mic_port_d);
    wbox(m.x - boot_out.x / 2 - 0.2, m.x + boot_out.x / 2 + 0.2, m.y - boot_out.y / 2 - 0.2, m.y + boot_out.y / 2 + 0.2,
         joint_w - mic_boot_recess, joint_w + 0.1);
}

module tray_shell() {
    difference() {
        union() {
            rslab(outer.x, outer.y, outer_r, band_w, joint_w);
            hull() {
                rslab(outer.x, outer.y, outer_r, band_w - 0.01, band_w);
                rslab(body.x, body.y, body_r, band_w - chamfer_h, band_w - chamfer_h + 0.01);
            }
            rslab(body.x, body.y, body_r, tray_back, band_w - chamfer_h + 0.01);
        }
        rslab(pocket.x, pocket.y, pocket_r, tray_back + wall, joint_w + 1);
        wbox(floor_window[0], floor_window[1], floor_window[2], floor_window[3], tray_back - 1, tray_back + wall + 1);
    }
}

module tray() {
    difference() {
        union() {
            tray_shell();
            for (s = step_standoffs) translate([-s[1], s[0], 0]) {
                translate([0, 0, tray_back + wall - 0.01]) cylinder(d = post_d, h = standoff_foot - post_gap - tray_back - wall + 0.01);
                translate([0, 0, standoff_foot - post_gap - 0.01]) cylinder(d = post_pin[0], h = post_pin[1] + post_gap);
            }
            for (m = mics) mic_arm(m);
        }
        belly_cuts();
        for (m = mics) mic_channel(m);
        for (s = belly_screws) {
            translate([s.x, s.y, screw_seat_w]) cylinder(d = screw_clear, h = joint_w - screw_seat_w + 0.01);
            translate([s.x, s.y, tray_back - 1]) cylinder(d = screw_head[0], h = screw_seat_w - tray_back + 1);
        }
    }
}

module plunger() {
    cylinder(d = plunger_head_d, h = plunger_head_len);
    cylinder(d = plunger_d, h = plunger_head_len + plunger_len);
}

module plungers() for (b = step_keys) let(c = uv(b))
    translate([c.x, step_keys[0][0] - key_gap, wmid(b)]) rotate([90, 0, 0]) plunger();

module mic_boot() difference() {
    translate([-boot_out.x / 2, -boot_out.y / 2, 0]) cube([boot_out.x, boot_out.y, boot_h]);
    translate([-boot_in.x / 2, -boot_in.y / 2, boot_h - boot_in.z]) cube([boot_in.x, boot_in.y, boot_in.z + 1]);
    translate([0, 0, -1]) cylinder(d = mic_port_d, h = boot_h + 1);
}

module mic_boots() for (m = mics) translate([m.x, m.y, pcb_back - boot_h]) mic_boot();

module belly() {
    scr() {
        color(dark) bezel();
        color(dark) tray();
        color(cream) plungers();
        color(black) mic_boots();
        color("#203040") board();
    }
}

module mic_rays() for (m = mics) let(s = sign(m.y))
    scr() translate([m.x, s * outer.y / 2, mic_channel_w]) rotate([-s * 90, 0, 0]) cylinder(d = mic_port_d + 2, h = 25);

neck_pts = [neck_base, [neck_base.x, neck_base.y, neck_top_z]];

module neck_envelope(g) intersection() {
    tube(neck_pts, [for (r = neck_r) r + g]);
    translate([-100, -100, neck_base.z]) cube([200, 300, neck_top_z - neck_base.z]);
}

module neck() color(dark) difference() {
    union() {
        neck_envelope(0);
        translate([neck_base.x, neck_base.y, neck_base.z - peg_len]) peg_shape(peg_od[0], peg_len + 0.01, peg_flat);
        translate([head_pos.x, head_pos.y, neck_top_z - 0.01]) peg_shape(peg_od[1], peg_len + 0.01, peg_flat);
    }
    translate([neck_base.x, neck_base.y, neck_base.z - peg_len - 1]) cylinder(d = neck_bore, h = neck_top_z - neck_base.z + 2 * peg_len + 2);
    translate([neck_base.x, neck_base.y, neck_base.z - neck_lock_depth]) rotate([-90, 0, 0]) cylinder(d = screw_pilot, h = peg_od[0]);
    translate([head_pos.x, head_pos.y, neck_top_z + neck_lock_depth]) rotate([-90, 0, 0]) cylinder(d = screw_pilot, h = peg_od[1]);
}

module ellipse_slab(rx, ry, cy, z, h) translate([0, cy, z]) scale([rx, ry, 1]) cylinder(r = 1, h = h, $fn = 120);

module chest_half() scr() translate([-1000, -1000, rim_w - 2000]) cube(2000);

module pod_core(g = 0) hull() {
    scr() rslab(outer.x + 2 * (chest_grow + g), outer.y + 2 * (chest_grow + g), outer_r + chest_grow + g, tray_back - cradle_fit - 4, rim_w);
    ellipse_slab(pod_base[0] + g, pod_base[1] + g, pod_base[2], 0, 2);
    ellipse_slab(pod_top[0] + g, pod_top[1] + g, pod_top[2], pod_top[3], 2);
}

module cradle() scr() {
    rslab(body.x + 2 * cradle_fit, body.y + 2 * cradle_fit, body_r + cradle_fit, tray_back - cradle_fit, wide_w + 0.01);
    rslab(outer.x + 2 * cradle_fit, outer.y + 2 * cradle_fit, outer_r + cradle_fit, wide_w, 200);
    wbox(floor_window[0], floor_window[1], floor_window[2], floor_window[3], tray_back - cradle_fit - plenum_depth, tray_back);
    for (b = step_usb) let(c = uv(b))
        translate([-200, c.y, wmid(b)]) rotate([0, 90, 0])
            rrect(usb_plug.y + usb_fit + 2 * cradle_fit, usb_plug.x + usb_fit + 2 * cradle_fit, 2, 200 - pocket.x / 2);
}

module band_zone(g, trim = true) intersection() {
    translate([-200, band_y + g, band_z[0] + g]) cube([400, 400, band_z[1] - band_z[0] - 2 * g]);
    if (trim) chest_half();
}

module band_slots() intersection() {
    for (z = [band_z[0] + band_slot[1] : band_slot[1] : band_z[1] - band_slot[1]]) translate([-200, -200, z - band_slot[0] / 2]) cube([400, 400, band_slot[0]]);
    for (a = [band_arc[0] : band_wedge[0] : band_arc[1] - band_wedge[1]])
        translate([band_slot_c.x, band_slot_c.y, -1]) linear_extrude(200)
            polygon([[0, 0], 300 * [cos(a), sin(a)], 300 * [cos(a + band_wedge[1]), sin(a + band_wedge[1])]]);
}

module band() color(fabric) difference() {
    intersection() {
        difference() { pod_core(0); pod_core(-band_t + band_gap); }
        band_zone(band_gap);
    }
    band_slots();
}

module speaker_cut() translate(speaker_c) rotate(speaker_rot)
    translate([-(speaker.x + speaker_fit) / 2, -(speaker.y + speaker_fit) / 2, -speaker_depth]) cube([speaker.x + speaker_fit, speaker.y + speaker_fit, speaker_depth + 20]);

module pod_body() difference() {
    color(ivory) intersection() { pod_core(); chest_half(); }
    color(ivory) union() {
        translate([-500, -500, -1000]) cube(1000);
        cradle();
        intersection() { difference() { pod_core(1); pod_core(-band_t); } band_zone(0, false); }
        speaker_cut();
        hull() {
            translate(speaker_c) rotate(speaker_rot) translate([0, 0, -speaker_depth]) sphere(d = speaker_wire_d);
            translate(plenum_c) sphere(d = speaker_wire_d);
        }
        translate([neck_base.x, neck_base.y, neck_base.z - peg_len - 0.5]) peg_shape(peg_od[0] + 2 * fit, peg_len + 1, peg_flat - fit);
        hull() {
            translate([neck_base.x, neck_base.y, neck_base.z - peg_len]) sphere(d = tunnel_d);
            translate(plenum_c) sphere(d = tunnel_d);
        }
        translate([neck_base.x, neck_base.y, neck_base.z - neck_lock_depth]) rotate([-90, 0, 0]) cylinder(d = screw_clear, h = 150);
        translate([neck_base.x, neck_base.y + neck_lock_seat, neck_base.z - neck_lock_depth]) rotate([-90, 0, 0]) cylinder(d = screw_head[0] + 0.4, h = 150);
        neck_envelope(0.6);
    }
}

H_zt = top_z + shell_up;
H_zb = -head_jaw;
H_yf = y_front - shell_front;

module head_big() intersection() {
    hull() for (sx = [-1, 1], z = [H_zb + shell_r, H_zt - shell_r]) {
        translate([sx * (shell_half_w - shell_r), H_yf + shell_r, z]) sphere(r = shell_r);
        translate([sx * (shell_half_w - shell_r), y_back - shell_r + 1, z]) sphere(r = shell_r);
    }
    translate([-100, y_back - 200, -100]) cube([200, 200, 300]);
}

function view_dir(e) = [0, -cos(e - head_tilt), sin(e - head_tilt)];

module face_rect() translate([-cav.x / 2, -cav.y / 2 - 0.01, cav_z0]) cube([cav.x, 0.01, cav_z1 - cav_z0]);
module probe_rect() translate([-cav.x / 2 + 1, -cav.y / 2 - 0.02, cav_z0 + 1]) cube([cav.x - 2, 0.01, cav_z1 - cav_z0 - 2]);

module view_cut() hull() {
    face_rect();
    for (e = view_elev) translate(view_len * view_dir(e)) face_rect();
}

module view_probe_w() hull() {
    head_place() probe_rect();
    for (e = [view_probe[0], view_probe[1]]) translate(view_probe[2] * [0, -cos(e), sin(e)]) head_place() probe_rect();
}

module head_cuts() {
    translate([-bay.x / 2, -bay.y / 2, 0]) cube([bay.x, bay.y + 40, bay.z]);
    translate([-win.x / 2, -win.y / 2, bay.z - 0.01]) cube([win.x, win.y, ceiling_t + 0.02]);
    translate([-cav.x / 2, -cav.y / 2 - 40, cav_z0]) cube([cav.x, cav.y + 40, cav_z1 - cav_z0]);
    hull() {
        translate([-cav.x / 2, -cav.y / 2 - 0.01, cav_z0]) cube([cav.x, 0.01, cav_z1 - cav_z0]);
        translate([-cav.x / 2 - head_flare, y_front - 8, cav_z0]) cube([cav.x + 2 * head_flare, 0.01, cav_z1 - cav_z0 + 2 * head_flare]);
    }
    view_cut();
    translate([-hx - 1, y_back - door_t, door_z0]) cube([2 * hx + 2, door_t + 10, bay.z + 2 - door_z0]);
    for (sx = [-1, 1]) translate([sx * door_screw_xz.x, y_back - door_t - 6, door_screw_xz.y]) rotate([-90, 0, 0]) cylinder(d = door_screw_pilot, h = 6.1);
    translate(sock) rotate([head_tilt, 0, 0]) {
        translate([0, 0, -0.01]) peg_shape(peg_od[1] + 2 * fit, peg_len + 0.5, peg_flat - fit);
        cylinder(d = head_wire_d, h = head_jaw + 10);
        translate([-100, -100, -200]) cube(200);
        translate([0, 0, neck_lock_depth]) rotate([-90, 0, 0]) cylinder(d = screw_clear, h = 60);
    }
}

module face_ring() color(accent) translate([0, H_yf + 1, (cav_z0 + cav_z1) / 2]) rotate([90, 0, 0]) difference() {
    rrect(cav.x + 14, cav_z1 - cav_z0 + 12, 9, 1.5);
    translate([0, 0, -1]) rrect(cav.x + 8, cav_z1 - cav_z0 + 6, 6, 4);
}

module head_shell() difference() {
    union() { color(ivory) head_big(); face_ring(); }
    color(ivory) head_cuts();
}

module head_door() color(ivory) difference() {
    intersection() {
        head_big();
        translate([-hx - 1, y_back - door_t + fit, door_z0 + fit]) cube([2 * hx + 2, door_t + 1, bay.z + 2 - door_z0 - 2 * fit]);
    }
    translate([-head_usb_open.x / 2, y_back - door_t - 1, bay.z - head_module.z / 2 - head_usb_open.y / 2]) cube([head_usb_open.x, door_t + 2, head_usb_open.y]);
    for (sx = [-1, 1]) translate([sx * door_screw_xz.x, y_back - door_t - 1, door_screw_xz.y]) rotate([-90, 0, 0]) cylinder(d = door_screw_clear, h = door_t + 2);
}

module liner() color(black) difference() {
    translate([-liner_out / 2, -cav.y / 2, cav_z0]) cube([liner_out, cav.y / 2 + liner_out / 2, cav_z1 - liner_fit - cav_z0]);
    translate([-win.x / 2, -cav.y / 2 - 1, cav_z0 - 1]) cube([win.x, cav.y / 2 + 1 + win.y / 2, cube_z0 + cube.z + cube_fit - cav_z0 + 1]);
}

module head_all() head_place() {
    head_shell();
    head_door();
    liner();
    color([0.8, 0.93, 1, 0.35]) translate([-cube.x / 2, -cube.y / 2, cube_z0]) cube(cube);
    color("#101418") translate([-head_module.x / 2, -head_module.y / 2, bay.z - head_module.z]) cube(head_module);
}

module head_world() head_place() { head_shell(); head_door(); }

module assembly() {
    pod_body();
    band();
    belly();
    neck();
    head_all();
}

module print_pose(p) {
    if (p == "body") pod_body();
    else if (p == "band") translate([0, 0, -band_z[0] - band_gap]) band();
    else if (p == "bezel") translate([0, 0, lip]) rotate([180, 0, 0]) bezel();
    else if (p == "tray") translate([0, 0, -tray_back]) tray();
    else if (p == "plunger") plunger();
    else if (p == "mic_boot") mic_boot();
    else if (p == "neck") translate([-neck_base.x, -neck_base.y, -(neck_base.z - peg_len)]) neck();
    else if (p == "head") translate([0, 0, y_back]) rotate([-90, 0, 0]) head_shell();
    else if (p == "head_door") translate([0, 0, y_back]) rotate([-90, 0, 0]) head_door();
    else if (p == "liner") translate([0, 0, liner_out / 2]) rotate([-90, 0, 0]) liner();
}

module check(p) {
    if (p == "bezel_board") intersection() { bezel(); board(-0.02); }
    else if (p == "tray_board") intersection() { tray(); board(-0.02); }
    else if (p == "bezel_tray") intersection() { bezel(); translate([0, 0, -0.02]) tray(); }
    else if (p == "plungers_board") intersection() { plungers(); board(-0.02); }
    else if (p == "plungers_bezel") intersection() { plungers(); bezel(); }
    else if (p == "plungers_tray") intersection() { plungers(); tray(); }
    else if (p == "boots_board") intersection() { mic_boots(); board(-0.02); }
    else if (p == "body_belly") intersection() { pod_body(); scr() { bezel(); tray(); } }
    else if (p == "body_band") intersection() { pod_body(); band(); }
    else if (p == "band_belly") intersection() { band(); scr() { bezel(); tray(); } }
    else if (p == "body_neck") intersection() { pod_body(); translate([0, 0, 0.02]) neck(); }
    else if (p == "neck_belly") intersection() { neck(); scr() { bezel(); tray(); board(-0.02); } }
    else if (p == "neck_head") intersection() { translate([0, 0, -0.02]) neck(); head_world(); }
    else if (p == "head_door") intersection() { head_place() head_shell(); head_place() head_door(); }
    else if (p == "head_liner") intersection() { head_place() head_shell(); head_place() translate([0, 0, 0.02]) liner(); }
    else if (p == "head_belly") intersection() { head_world(); scr() { bezel(); tray(); } }
    else if (p == "head_body") intersection() { head_world(); union() { pod_body(); band(); } }
    else if (p == "mic_paths") intersection() { union() { pod_body(); band(); neck(); head_world(); } mic_rays(); }
    else if (p == "cube_view") intersection() { union() { pod_body(); band(); neck(); head_world(); } view_probe_w(); }
}

if (check_pair != "") check(check_pair);
else if (part == "assembly") assembly();
else if (part == "belly") belly();
else if (part == "head_all") head_all();
else print_pose(part);
