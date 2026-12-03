# Anduril head

Firmware for the ESP32-S3-LCD-1.3-C (ST7789, 240 × 240, under the prism cube). It shows Anduril, Narsil's earth-serpent sister, animated on a pure black background and mirrored for the prism: her face floats up and down, she blinks (every third blink is a double blink), and the two amber gems on her hood pulse. A red alignment square shows in a corner over the animation for the first ten seconds after boot and for ten seconds after each press of the BOOT button, which also brings a dimmed head back to full brightness. Over the UART link she makes the same face the belly shows (happy, sad, angry, surprised, thinking, loving, sleepy or neutral), the belly adds a dot above her while it listens or speaks, and the head dims when the belly goes quiet. The head also sends the belly's room-light commands to the Bluetooth bulbs (see [Room light](#room-light)). While a song Andúril put on the TV plays, the head shows its lyrics instead of her face (see [Lyrics](#lyrics)).

Build, flash, wiring and checks are in the repository [README](../.github/README.md).

## UART link

`link_proto.c` parses the lines of the Narsil bot's guide 10, `$N1,<type>,<fields>*<checksum>\n`, where the checksum is the XOR of the bytes between `$` and `*` in two hexadecimal digits:

| Line                    | Meaning                                                                    |
| ----------------------- | -------------------------------------------------------------------------- |
| `$N1,P,<pose>,<stage>*` | Pose `parada`, `trabajando`, `necesita`, `terminado` or `error`, stage 1-5 |
| `$N1,V,<voice>*`        | `idle`, `listening` (blue dot) or `speaking` (green dot)                   |
| `$N1,E,<emotion>*`      | The emotion the belly shows: 1-15 characters of `a-z`, `0-9` and `_`      |
| `$N1,H*1B`              | Sent by the head once at boot, so the belly answers at once                |
| `$N1,S,on*` / `$N1,S,off*` | The belly lights the head or turns it dark: no backlight and no frames. An older head ignores it |
| `$N1,W*04`              | Sent by the head when its **BOOT** is pressed: the belly lights both screens and starts its idle countdown again |
| `$N1,L,<command>*`      | A room-light command: `on`, `off`, `bri,<0-100>`, `rgb,<rrggbb>` or `white,<0-255>,<0-255>` |
| `$N1,Y,<seq>,<k><n>,<text>*` | Part `k` of the `n` parts (1-4) of lyric view `seq` (`0-9`, `a-z`): up to 50 bytes of UTF-8, commas included. One empty part is the music note |
| `$N1,Y,off*`            | No lyrics: Anduril's face again                                            |
| `$N1,U,<seq>,<k><n>,<text>*` | Part `k` of `n` of the line after the one of lyric view `seq`, with the same rules as `Y`. It shows once all its parts arrived for the view on screen; a view with no `U` has no next line. An older head ignores it |

Lines longer than 64 bytes, with a wrong checksum, another version, or a pose, stage, voice, emotion or light command outside these rules are ignored. A `\r` before the `\n` is accepted. A lyric view shows once all its parts arrived; the belly repeats it every 5 seconds, so a lost part comes again. The head reads the link between animation frames, draws the voice dot on every frame, and dims to 20 % after 15 seconds without a valid line.

The emotion is the one the belly's display shows: the voice server picks it for each answer, and the belly shows it as an emoji. The head maps it onto one of Anduril's eight faces; an emotion it does not know shows the neutral face:

| Face      | Emotions                                                                                  |
| --------- | ----------------------------------------------------------------------------------------- |
| neutral   | `neutral` and any other                                                                   |
| happy     | `happy`, `laughing`, `funny`, `winking`, `cool`, `relaxed`, `confident`, `delicious`, `silly` |
| sad       | `sad`, `crying`                                                                           |
| angry     | `angry`                                                                                   |
| surprised | `surprised`, `shocked`                                                                    |
| thinking  | `thinking`, `confused`                                                                    |
| loving    | `loving`, `kissy`, `embarrassed`                                                          |
| sleepy    | `sleepy`                                                                                  |

The head validates and logs the pose and stage but does not draw them yet. The belly keeps sending them, so a later version can give Anduril one animation per pose without changing the protocol.

The voice dot sits above her head, at the height of the red alignment square, because the bottom rows of the screen fall outside what the cube shows.

The head drives its TX pin only while it sends the hello or a wake, then releases it, so it does not feed an unpowered belly through the wire. It sends a wake only while the belly is talking to it.

The parser runs on the PC too, in `scripts/tests/test_narsil_head_link.py` with the belly's side:

```powershell
docker run --rm -v ${PWD}:/project -w /project espressif/idf:release-v6.1 `
  python3 -m unittest discover -s scripts/tests -p test_narsil_head_link.py -v
```

## Lyrics

When the owner asks Andúril for a song, the server casts it to the TV and hands the belly its time-synced lyrics (for the videos YouTube plays after it, the belly finds them itself); the belly follows the song and sends the head the line being sung (see the [repository README](../.github/README.md#music-mode)). While it does, the head draws no face: `lyrics_view.c` word-wraps the line being sung and the one after it, centers both on black between the voice dot and the bottom rows the cube does not show (rows 34-195), and draws the current line bright (`#FFF1D6`) with the next one dimmed to 45 % below it. Both use the same size: Noto Sans at 30 px if each fits in 2 rows, or else at 20 px in up to 3 rows each, cutting what is left with "...". When the next line comes due, everything slides up over 400 ms with an ease-out: the sung line leaves through the top of the band and fades, the waiting line moves into its place and brightens, and the new next line rises below it. A line that is not the one that was waiting (the first line, or after a seek) replaces the screen without sliding. Between lines, during an ad and before the first line it draws a floating amber music note where the current line goes, and the next line can wait below it. The layout is computed once per view, so each frame only moves it. The voice dot stays, so the owner sees when Andúril listens. The face comes back with `$N1,Y,off`, and also when the belly goes quiet for 15 seconds.

`main/lyrics_font.bin` holds the printable ASCII and Latin-1 glyphs of Noto Sans at 30 and 20 px, 4 bits per pixel, about 48 KB. `tools/make-lyrics-font.py` packs it from the LVGL fonts of the [78/noto-fonts](https://github.com/78/noto-fonts) component the belly already uses, so it needs `managed_components/`, which a belly build fetches. From the repository root:

```powershell
docker run --rm -v ${PWD}:/project -w /project python:3.12-slim python3 head/tools/make-lyrics-font.py
```

Characters outside it, such as emoji, are left out; the server already turns typographic quotes and dashes into ASCII.

## Room light

`fastcon.c` encodes the commands of the FastCon (BRMesh) Bluetooth bulbs, ported from [esphome-fastcon](https://github.com/dennispg/esphome-fastcon): a group command to all bulbs (group 0), sealed with the mesh key and a sequence number that starts at a random value at boot. `light.c` sends each one with NimBLE as a non-connectable legacy advertisement (flags `0x06`, manufacturer data `0xFFF0`, every 20-40 ms for one second) and listens meanwhile for a bulb repeating it, which it logs. A queue of four commands lets the animation and the link go on while it sends. A brightness command goes out as the bare level (1-127) without the on bit, as the BRMesh app sends it: with the on bit the bulbs take it as a plain "on". It also sets the level that `on`, colors and whites carry after it.

The mesh key lives in the head's NVS (namespace `light`). `tools/provision-light-key.ps1` reads it from a file outside the repository and sends `LIGHTKEY <8 hex digits>` on the USB console; the head answers `light key saved` and never prints the key. `LIGHTKEY ?` answers whether one is stored. Without a key, the head logs each light line it ignores. The [repository README](../.github/README.md#room-light) explains how to set it up and the light's limits.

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

- `main/anduril.bin` holds the neutral face, a patch with its eyes closed, a mask for each gem, and for each expression a patch covering only the part that changes plus, if the expression has open eyes, a patch with those eyes closed. Each expression takes about 20 KB to 30 KB; the whole file is about 270 KB, and the head's firmware about 540 KB of its 1.5 MB app partition.
- `main/anduril.c` composes each frame from those layers: it moves the face, pastes the expression's patch, pastes the closed eyes over the open ones during a blink, and lightens the gem pixels. Every face is animated the same way: it floats, its gems pulse, and the faces with open eyes (neutral, sad, angry, surprised, thinking and loving) blink with their own closed eyes. Happy and sleepy already have their eyes closed. It is plain C with no ESP-IDF calls, so the same code runs in host-side tests and previews.
- `main/main.c` sends each frame to the panel over SPI at 20 MHz. A full 240 × 240 frame is 115 KB, so the head draws about 20 frames per second.

## Art and licenses

- The code in this folder is MIT, like the rest of the repository.
- `main/lyrics_font.bin` is drawn from [Noto Sans](https://fonts.google.com/noto/specimen/Noto+Sans), under the [SIL Open Font License 1.1](https://openfontlicense.org), through the Apache-2.0 [78/noto-fonts](https://github.com/78/noto-fonts) component.
- The images in `art/` were generated with Google Gemini. The first version of her face was made using the art of [davshn/narsil-pet](https://github.com/davshn/narsil-pet) as a style reference. The faces in this folder were then made in one Gemini chat from that first face, which is in this folder's git history as `anduril-open.png`:
  - `anduril-happy.png`, `-sad`, `-angry`, `-surprised`, `-thinking`, `-loving` and `-sleepy`: one prompt each, "Edit this image. Change ONLY the facial expression to: …", asking to keep the character, framing, size, position, hood, gems, colors and the pure black background, and to start again from the first face each time.
  - `anduril-neutral.png`: the first face redrawn with the same framing as the expressions, so switching faces does not move her hood.
  - `anduril-blink.png`: an edit of `anduril-neutral.png` that closes only the eyes. `anduril-sad-blink.png`, `-angry-blink`, `-surprised-blink`, `-thinking-blink` and `-loving-blink` are the same edit of each expression, uploaded back to the chat: "Edit THIS attached image (the … face). Close ONLY the eyes, as a mid-blink: …".
  - Gemini returns 2048 × 2048 images; they were scaled to 1024 × 1024. All fourteen line up within a pixel.
- `main/anduril.bin` is generated from those images. The script crops the face, scales it to fit 220 × 200, brightens it (dark browns and greens look dim in the cube), forces the background to pure black, finds the eyes and each expression's patch by comparing each image with the neutral one, and finds the gems by their amber color.

To add or replace a face, edit `anduril-neutral.png` in Gemini the same way, save the result as `art/anduril-<face>.png` at 1024 × 1024, and, if the face has open eyes, close them the same way and save that as `art/anduril-<face>-blink.png`. Then regenerate `anduril.bin`. A new face also needs its name in `FACES` in `tools/make-anduril.py`, in `anduril_face_t` in `main/anduril.h` (same order), and its emotions in `EMOTIONS` in `main/anduril.c`.

To regenerate it, from the repository root:

```powershell
docker run --rm -v ${PWD}:/project -w /project -e HOME=/tmp `
  espressif/idf:release-v6.1 `
  sh -c "pip install --quiet pillow==13.0.0 && python head/tools/make-anduril.py head/art head/main/anduril.bin"
```

## Tests and preview

The animation and lyrics code is tested on the computer, from the repository root. The tests also load the committed `main/anduril.bin` and `main/lyrics_font.bin`, so run them after regenerating either:

```powershell
docker run --rm -v ${PWD}:/project -w /project espressif/idf:release-v6.1 `
  sh -c "gcc -std=c11 -Wall -Wextra -Werror -Ihead/main -o /tmp/t head/tools/test_anduril.c head/main/anduril.c -lm && /tmp/t head/main/anduril.bin"
```

```powershell
docker run --rm -v ${PWD}:/project -w /project espressif/idf:release-v6.1 `
  sh -c "gcc -std=c11 -Wall -Wextra -Werror -Ihead/main -o /tmp/t head/tools/test_lyrics.c head/main/lyrics_view.c head/main/anduril.c -lm && /tmp/t head/main/lyrics_font.bin"
```

To watch the animation without the hardware, render it with the head's own code and turn the frames into a video with ffmpeg. An emotion after the frame rate, such as `13 25 happy`, renders that face:

```powershell
docker run --rm -v ${PWD}:/project -w /project espressif/idf:release-v6.1 `
  sh -c "gcc -std=c11 -Ihead/main -o /tmp/r head/tools/render-anduril.c head/main/anduril.c -lm && /tmp/r head/main/anduril.bin 13 25 > /project/frames.raw"
ffmpeg -f rawvideo -pixel_format rgb565be -video_size 240x240 -framerate 25 -i frames.raw anduril.mp4
```

The video shows the screen as the code draws it, not mirrored and not through the cube.
