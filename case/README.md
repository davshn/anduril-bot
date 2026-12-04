# Anduril Pod case

A small rounded "smart speaker" robot. The belly (Waveshare ESP32-P4-WIFI6-Touch-LCD-4.3, landscape) is the chest. The head (Waveshare ESP32-S3-LCD-1.3 under the holographic cube) sits on a short neck. Everything is parametric OpenSCAD: `params.scad` holds the measurements, `anduril-case.scad` the parts, and `export.sh` the export and the checks.

![front](previews/front-3q.png)

## Build the files

Docker only, with the OpenSCAD image pinned by digest:

```sh
IMG=openscad/openscad@sha256:70cd2a005061cea386e027816068662007551d374c51abc1bb9feec992819867
docker run --rm -v "$PWD:/case:ro" -v "$PWD/out:/out" -v "$PWD/previews:/prev" \
  -e OUT=/out -e PREVIEWS_OUT=/prev -w /case $IMG sh export.sh
```

On Git Bash for Windows, prefix the command with `MSYS_NO_PATHCONV=1`.

`export.sh` writes an STL and a 3MF for each part to `out/`, already in print orientation. It fails if any of these happen:
- a part does not fit a 220 × 220 × 250 mm bed with 5 mm margin, or does not sit flat at z = 0;
- a render, export or preview fails;
- any check below finds something;
- the speaker is closer than 100 mm to a mic hole (a model assert).

Checks:

| Check | Pairs |
|---|---|
| Interference between parts | bezel/board, tray/board, bezel/tray, plungers/board, plungers/bezel, plungers/tray, mic boots/board, body/belly, body/band, band/belly, body/neck, neck/belly, neck/head, head/door, head/liner, head/belly, head/body |
| `mic_paths` | a 4 mm, 25 mm-long path in front of each mic hole is free of every other part |
| `cube_view` | the cube can be seen from straight ahead and from 50° above horizontal, 60 mm out from its front face, with nothing in the way |

Designed contacts are checked with a 0.02 mm offset, so touching faces pass and overlaps fail. `PREVIEWS=0` skips the PNGs.

## Parts

| Part | Qty | Material | Print orientation | Supports |
|---|---|---|---|---|
| `body` | 1 | PLA, white | base down | yes: the cradle's upper wall and the speaker pocket |
| `band` | 1 | PETG, grey (it flexes to clip on) | bottom edge down | no |
| `bezel` | 1 | PLA, dark | front face down | no |
| `tray` | 1 | PLA, dark | back face down | no |
| `neck` | 1 | PLA, dark | bottom peg down | no |
| `head` | 1 | PLA, white (the face ring can be painted teal) | back face down | no |
| `head_door` | 1 | PLA, white | outer face down | no |
| `liner` | 1 | PLA, matte black | back face down | no |
| `plunger` | 3 | PLA | head down | no |
| `mic_boot` | 2 | TPU 95A | open side down | no |

0.2 mm layers and 3 walls are enough.

## Hardware

- 4 × M3 × 12 self-tapping screws: tray into bezel.
- 1 × M3 × 12 self-tapping screw: neck lock, from the counterbore in the back of the body.
- 1 × M3 × 16 self-tapping screw: head lock, from the back of the head.
- 2 × M2 × 6 self-tapping screws: head door.
- 2 mm foam pad under the S3 module.
- Speaker: the 25 × 25 mm unit already in the robot.
- Putty or hot glue to seal the speaker wire tunnel.
- Optional: acoustic mesh over the two mic holes.

## Assembly

1. Push the two TPU mic boots over the two MEMS mics on the back of the P4 board.
2. Drop the plungers into the bezel's key holes, heads inward. Lay the board face down in the bezel.
3. Put the tray on. Its pins enter the board's standoffs and its arms press the boots. Fix it with the 4 M3 × 12 screws through the tray's corner ledge.
4. Feed the 3 UART wires (TX, RX, GND) up the neck tunnel, and the speaker wire through its own tunnel, into the plenum under the cradle. Glue the speaker into its pocket on the back right, facing out. Seal the speaker tunnel.
5. Set the belly in the chest cradle, USB-C on the left. The cable leaves to the left in front of the chest, where the body is cut away.
6. Clip the band over the back of the body. It springs into its recess and covers the speaker.
7. Push the neck into the body's socket. Fix it with the M3 × 12 screw from the back counterbore.
8. Fit the liner into the head. Slide the S3 module in from the back on its foam, screen up, USB-C toward the back. Put the cube through the ceiling window onto the screen. Close the door with the 2 M2 screws. The head's USB-C cable leaves through the door's opening.
9. Put the head on the neck and fix it with the M3 × 16 screw from the back of the head.

To flash the head, remove the head lock screw and lift the head off. The USB-C port faces the back opening. If the module has a BOOT button, it sits under the door.

## Acoustics

- **Mic channels:** each mic has its own sealed channel. A TPU boot covers the package, then a 2 mm bore runs out of the tray band's top and bottom edges. The two channels are about 15 mm long and match within 0.5 mm, so the two-mic pair stays balanced. The model asserts this.
- **Why the edges:** the channels exit through the edges, not the front, because a 20 to 24 mm front channel would resonate near 3.5 to 4.3 kHz, inside the speech band.
- **Chest plane:** the body is cut flat along the plane of the belly's rim. The belly's band, and both mic exits on it, stand clear in front of that plane, and `mic_paths` checks that nothing blocks them.
- **Speaker:** it faces back and to the right, behind the band's slots, 108 mm and 122 mm from the two mic holes. It shares no air with the mic channels.
- **Voice mic:** it is firmware slot s0, the bottom corner on the USB edge, found by tap test. The Waveshare STEP labels it MIC2.

## Where the numbers come from

| Values | Source |
|---|---|
| `glass`, `view`, `step_*`, standoff positions and sizes | Waveshare mechanical files for the P4 4.3" board (STEP, DXF and PDF dated 2026-04-11) |
| `cube` 25.4 × 25.4 × 25.5 | cube drawing |
| `head_module` 26.25 × 29.22 × 12 | Waveshare outline plus the owner's measurement (≈25 mm square, ≈12 mm thick) |
| `speaker` 25 × 25 | owner's measurement |
| Mic slot mapping | tap test with the MicLevel build |
| `speaker_depth` 12 | assumption |
| `usb_plug` 12.5 × 7 + 1 fit | assumption for a common USB-C overmold |
| `dupont_len`, `dupont_clear` | assumption for standard Dupont housings |
| `head_module_fit` 1.5, `head_foam` 2 | generous fit for the module's unknown tolerance |
| Shape values (`pod_*`, `chest_grow`, `band_*`, `shell_*`, `screen_tilt` 60°, `head_tilt` 18°, `view_*`) | design choices |

## Not yet checked on hardware

The case has been checked only in CAD: every part fits the bed and sits flat, and every check above passes. Before trusting it, print and check:

- the speaker depth, and whether the speaker sounds clear through the band slots;
- the S3 module's real size, and where its screen sits on it;
- the USB-C plug overmolds of the two cables in use;
- that the plungers press the side keys without sticking;
- that the TPU boots seal on the mics, by recording through each channel;
- that the band clips on and stays without cracking;
- that the belly stays seated in the 60° cradle by its own weight when the touch screen is pressed;
- the neck and head lock screw lengths.
