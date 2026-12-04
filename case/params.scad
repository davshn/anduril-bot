fit = 0.3;
bed = [220, 220, 250];
bed_margin = 5;

glass = [114.4, 66.8];
glass_r = 2.5;
view = [94.4, 56.96];
view_margin = 1.0;

step_glass_t = 0.6;
step_touch = [-30.83, -48.95, -1.50, 30.83, 53.80, -0.60];
step_lcd = [-30.23, -48.99, -5.55, 30.23, 54.40, -1.50];
step_pcb = [-30.01, -49.01, -7.15, 30.00, 53.50, -5.55];
step_usb = [[-13.39, 47.24, -10.40, -3.81, 54.95, -6.24], [3.81, 47.24, -10.40, 13.39, 54.95, -6.24]];
step_header = [22.47, -30.82, -12.35, 29.08, 20.48, -7.25];
step_keys = [
    [-30.40, -11.63, -9.04, -26.10, -6.98, -6.74],
    [-30.40, -19.98, -9.04, -26.10, -15.33, -6.74],
    [-30.40, -28.33, -9.04, -26.10, -23.68, -6.74]
];
step_tf = [-30.21, -4.86, -9.00, -15.21, 11.24, -6.55];
step_mic_voice = [-29.26, 40.97, -8.14, -25.76, 43.62, -7.15];
step_mic_second = [25.59, 40.97, -8.14, 29.09, 43.62, -7.15];
step_back_parts = [
    [-28.94, 28.36, -11.50, -24.14, 34.12, -7.15],
    [23.45, 21.77, -11.05, 29.05, 28.77, -7.15],
    [-9.30, 8.35, -10.30, 9.30, 13.75, -7.15],
    [23.80, -38.93, -10.29, 28.85, -34.57, -7.15],
    [-8.90, -16.91, -9.67, 8.50, 4.49, -7.17],
    [-21.05, -48.81, -9.61, -7.85, -32.21, -7.13],
    [-5.56, -26.51, -9.17, 5.55, -20.71, -7.15],
    [-21.83, 13.25, -9.30, -19.23, 18.38, -7.19],
    [13.28, 4.48, -9.15, 17.69, 8.48, -7.18],
    [-18.26, 14.83, -9.15, -14.25, 19.23, -7.18],
    [15.76, 34.31, -9.96, 22.56, 41.62, -7.05],
    [-1.22, -2.58, -9.30, 6.99, 2.83, -7.15]
];
step_standoffs = [[25.00, -43.75], [-25.00, -43.76], [24.99, 48.25], [-25.01, 48.24]];
standoff_d = 5.5;
standoff_hole = 2.0;
standoff_foot = -11.18;
dupont_len = 22.5;

border = 7;
lip = 1.2;
wall = 2.4;
joint_w = -9.0;
band_w = -14.0;
rim_w = -15.5;
dupont_clear = 25;
usb_plug = [12.5, 7.0];
usb_fit = 1.0;
plunger_d = 3.0;
plunger_hole = 3.4;
plunger_head_d = 5.0;
plunger_proud = 1.2;
plunger_play = 0.1;
key_gap = 0.3;
tf_margin = 1.0;
mic_port_d = 2.0;
mic_channel_w = -11.2;
mic_arm_w = 5.0;
mic_arm_t = 4.4;
mic_boot_wall = 0.7;
mic_boot_clear = 0.1;
mic_boot_air = 0.15;
mic_boot_recess = 0.5;
mic_boot_squeeze = 0.3;
post_d = 6.0;
post_gap = 0.2;
post_pin = [1.8, 2.0];
screw_pilot = 2.5;
screw_clear = 3.4;
screw_head = [6.2, 3.0];
screw_seat_w = -15.0;
screw_depth = 6.0;
belly_screws = [[33, 38.4], [-33, 38.4], [33, -38.4], [-33, -38.4]];
floor_window = [-25, 38, 15, 32];
cradle_fit = 0.5;
plenum_depth = 6;

screen_tilt = 60;
screen_c = [0, 0, 66];

chest_grow = 8;
pod_base = [74, 60, 30];
pod_top = [50, 38, 55, 118];

band_t = 2.0;
band_z = [6, 72];
band_y = 18;
band_gap = 0.2;
band_slot = [1.6, 4];
band_wedge = [12, 9];
band_arc = [6, 174];
band_slot_c = [0, 35];

speaker = [25, 25];
speaker_depth = 12;
speaker_fit = 0.6;
speaker_c = [41.5, 76.5, 44];
speaker_rot = [-90, 0, -35];
speaker_wire_d = 4;

neck_base = [0, 58, 116];
neck_top_z = 122;
neck_r = [13, 12];
neck_bore = 10;
peg_od = [16, 14];
peg_len = 12;
peg_flat = 1.5;
neck_lock_depth = 6;
neck_lock_seat = 14;
tunnel_d = 10;

head_tilt = 18;
head_module = [26.25, 29.22, 12.0];
head_module_fit = 1.5;
head_foam = 2.0;
cube = [25.4, 25.4, 25.5];
cube_fit = 0.3;
liner_t = 1.2;
liner_fit = 0.3;
ceiling_t = 1.6;
head_wall = 3.0;
head_back_wall = 5.0;
head_jaw = 18;
head_socket_y = 3;
head_flare = 6;
head_wire_d = 8;
head_usb_open = [15, 10];
shell_half_w = 32;
shell_r = 15;
shell_front = 6;
shell_up = 8;
view_elev = [-5, 55];
view_len = 90;
view_probe = [0, 50, 60];
door_t = 2.5;
door_z0 = -8;
door_screw_xz = [8, -5];
door_screw_pilot = 1.6;
door_screw_clear = 2.2;
