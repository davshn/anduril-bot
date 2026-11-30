# Anduril head

Firmware for the ESP32-S3-LCD-1.3-C (ST7789, 240 × 240, under the prism cube). It shows Anduril, Narsil's earth-serpent sister, animated on a pure black background and mirrored for the prism: her face floats up and down, she blinks (every third blink is a double blink), and the two amber gems on her hood pulse. A red alignment square shows in a corner over the animation for the first ten seconds after boot and for ten seconds after each press of the BOOT button, which also brings a dimmed head back to full brightness. Over the UART link the belly adds a dot under her while it listens or speaks, and the head dims when the belly goes quiet.

Build, flash, wiring and checks are in the repository [README](../.github/README.md).

## UART link

`link_proto.c` parses the lines of the Narsil bot's guide 10, `$N1,<type>,<fields>*<checksum>\n`, where the checksum is the XOR of the bytes between `$` and `*` in two hexadecimal digits:

| Line                    | Meaning                                                                    |
| ----------------------- | -------------------------------------------------------------------------- |
| `$N1,P,<pose>,<stage>*` | Pose `parada`, `trabajando`, `necesita`, `terminado` or `error`, stage 1-5 |
| `$N1,V,<voice>*`        | `idle`, `listening` (blue dot) or `speaking` (green dot)                   |
| `$N1,H*1B`              | Sent by the head once at boot, so the belly answers at once                |

Lines longer than 64 bytes, with a wrong checksum, another version, or a pose, stage or voice outside these lists are ignored. A `\r` before the `\n` is accepted. The head reads the link between animation frames, draws the voice dot on every frame, and dims to 20 % after 15 seconds without a valid line.

The head has one face, Anduril, so it validates and logs the pose and stage but does not draw them yet. The belly keeps sending them, so a later version can give Anduril one animation per pose without changing the protocol.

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
| BOOT key  | 0    |

## How the animation works

The prism cube reflects the screen, and black reflects nothing, so black is transparent and the face seems to float inside the cube. There is no real depth: it is one flat picture. Motion and light sell the effect instead.

- `main/anduril.bin` holds three layers: the face, a patch with the eyes closed, and a mask for each gem.
- `main/anduril.c` composes each frame from those layers: it moves the face, pastes the closed eyes over the open ones during a blink, and lightens the gem pixels. It is plain C with no ESP-IDF calls, so the same code runs in host-side tests and previews.
- `main/main.c` sends each frame to the panel over SPI at 20 MHz. A full 240 × 240 frame is 115 KB, so the head draws about 20 frames per second.

## Art and licenses

- The code in this folder is MIT, like the rest of the repository.
- `art/anduril-open.png` and `art/anduril-blink.png` were generated with Google Gemini, using the art of [davshn/narsil-pet](https://github.com/davshn/narsil-pet) as a style reference. The blink version was made by editing the open one, so both line up pixel for pixel except for the eyes.
- `main/anduril.bin` is generated from those two images. The script crops the face, scales it to fit 220 × 200, brightens it (dark browns and greens look dim in the cube), forces the background to pure black, finds the eyes by comparing both images, and finds the gems by their amber color.

To regenerate it, from the repository root:

```powershell
docker run --rm -v ${PWD}:/project -w /project -e HOME=/tmp `
  espressif/idf:release-v6.1 `
  sh -c "pip install --quiet pillow==13.0.0 && python head/tools/make-anduril.py head/art/anduril-open.png head/art/anduril-blink.png head/main/anduril.bin"
```

## Tests and preview

The animation code is tested on the computer, from the repository root. The tests also load the committed `main/anduril.bin`, so run them after regenerating it:

```powershell
docker run --rm -v ${PWD}:/project -w /project espressif/idf:release-v6.1 `
  sh -c "gcc -std=c11 -Wall -Wextra -Werror -Ihead/main -o /tmp/t head/tools/test_anduril.c head/main/anduril.c -lm && /tmp/t head/main/anduril.bin"
```

To watch the animation without the hardware, render it with the head's own code and turn the frames into a video with ffmpeg:

```powershell
docker run --rm -v ${PWD}:/project -w /project espressif/idf:release-v6.1 `
  sh -c "gcc -std=c11 -Ihead/main -o /tmp/r head/tools/render-anduril.c head/main/anduril.c -lm && /tmp/r head/main/anduril.bin 13 25 > /project/frames.raw"
ffmpeg -f rawvideo -pixel_format rgb565be -video_size 240x240 -framerate 25 -i frames.raw anduril.mp4
```

The video shows the screen as the code draws it, not mirrored and not through the cube.
