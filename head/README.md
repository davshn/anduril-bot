# Narsil head

Firmware for the ESP32-S3-LCD-1.3-C (ST7789, 240 × 240, under the prism cube). At boot it shows a red alignment square for three seconds, then Narsil (stage 1, pose `parada`) on a pure black background, mirrored for the prism. From then on it draws what the belly sends over the UART link.

Build, flash, wiring and checks are in the repository [README](../.github/README.md).

## UART link

`link_proto.c` parses the lines of the Narsil bot's guide 10, `$N1,<type>,<fields>*<checksum>\n`, where the checksum is the XOR of the bytes between `$` and `*` in two hexadecimal digits:

| Line                    | Meaning                                                                    |
| ----------------------- | -------------------------------------------------------------------------- |
| `$N1,P,<pose>,<stage>*` | Pose `parada`, `trabajando`, `necesita`, `terminado` or `error`, stage 1-5 |
| `$N1,V,<voice>*`        | `idle`, `listening` (blue dot) or `speaking` (green dot)                   |
| `$N1,H*1B`              | Sent by the head once at boot, so the belly answers at once                |

Lines longer than 64 bytes, with a wrong checksum, another version, or a pose, stage or voice outside these lists are ignored. A `\r` before the `\n` is accepted. The head redraws only when the pose, stage or voice changes, and dims to 20 % after 15 seconds without a valid line.

The head drives its TX pin only while it sends the hello, then releases it, so it does not feed an unpowered belly through the wire.

The parser runs on the PC too, in `scripts/tests/test_narsil_head_link.py` with the belly's side:

```powershell
docker run --rm -v ${PWD}:/project -w /project espressif/idf:release-v6.1 `
  python3 -m unittest discover -s scripts/tests -p test_narsil_head_link.py -v
```

## Pins

From Waveshare's schematic `ESP32S3_1.3inch.pdf`:

| Signal    | GPIO |
| --------- | ---- |
| SPI CLK   | 40   |
| SPI MOSI  | 41   |
| CS        | 39   |
| DC        | 38   |
| Reset     | 42   |
| Backlight | 20   |
| UART1 RX  | 13   |
| UART1 TX  | 14   |

## Art and licenses

- The code in this folder is MIT, like the rest of the repository.
- `main/faces.bin` is generated from the `-oscuro` art of [davshn/narsil-pet](https://github.com/davshn/narsil-pet) and keeps its license, GPL-3.0-or-later. It holds 25 LVGL 9 binary images (`RGB565_SWAPPED`, flattened on black): stages 1 to 5, and within each stage the poses `parada`, `trabajando`, `necesita`, `terminado`, `error`.

To regenerate it, from the repository root, with a clone of narsil-pet next to this repository and LVGL's `LVGLImage.py` (the belly build downloads it into `managed_components/lvgl__lvgl/scripts/`):

```powershell
docker run --rm -v ${PWD}:/project -v ${PWD}/../narsil-pet:/pet -w /project -e HOME=/tmp `
  espressif/idf:release-v6.1 `
  sh head/tools/make-faces.sh /pet managed_components/lvgl__lvgl/scripts/LVGLImage.py
```
