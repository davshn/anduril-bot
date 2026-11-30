# anduril-bot

Firmware for the Narsil desk bot, built in the workshop at [narsil.davshn.tech/es/bot](https://narsil.davshn.tech/es/bot). The workshop calls this repository `narsil-bot`; it is named `anduril-bot` so the robot gets a name of its own, distinct from the Narsil assistant on the computer, and "Anduril" will be its wake word in a later milestone. Its head shows Anduril, Narsil's earth-serpent sister.

- **Belly**: Waveshare ESP32-P4-WIFI6-Touch-LCD-4.3. It runs [Xiaozhi](https://github.com/78/xiaozhi-esp32), and this repository is a fork of it: the root of the tree is Xiaozhi.
- **Head**: ESP32-S3-LCD-1.3-C under its prism cube, with its own firmware in [`head/`](../head/).
- **Voice server**: xinnan-tech's xiaozhi-esp32-server on an Oracle Cloud VM, with Claude as the brain, deployed from [`server/`](../server/README.md).

This README lives in `.github/` so that Xiaozhi's own `README.md` stays untouched and merges from upstream stay clean.

## Current milestone: both boards run

- The belly runs Xiaozhi built for the 4.3-inch board in Spanish (`es-ES`, wake word "Hi ESP"), with one fix to boot on ESP-IDF 6 (see [Syncing with Xiaozhi](#syncing-with-xiaozhi)). It joins your Wi-Fi and talks to the bot's own voice server, deployed from [`server/`](../server/README.md).
- The head shows Anduril, Narsil's earth-serpent sister, under the cube: her face animated on black (floating, blinking, glowing gems), mirrored for the prism, with a red alignment square for the first ten seconds and again on each press of its BOOT button.

Three Dupont wires join the two boards, so the head follows the belly: a dot shows under Anduril when the belly listens or speaks, and the head dims when the belly goes quiet (see [Belly to head link](#belly-to-head-link)). Each board still gets its own USB-C data cable.

## What you need on the PC

- [Docker Desktop](https://www.docker.com/products/docker-desktop/), to build. ESP-IDF itself runs in Espressif's image `espressif/idf:release-v6.1`, the `release/v6.1` branch that Xiaozhi requires.
- [esptool](https://github.com/espressif/esptool/releases), to flash from Windows: download `esptool-<version>-windows-amd64.zip` from the latest release and unzip it. Docker on Windows cannot reach USB serial ports, so flashing happens outside the container.

Find each board's COM port in Device Manager: unplug the board, plug it back in, and the port that disappears and comes back is the one. If no port appears, try another cable; charge-only cables have no data lines.

All commands below run in PowerShell from the root of this repository. They call esptool through `$esptool`; set it once per PowerShell window to where you unzipped it, for example:

```powershell
$esptool = "$env:USERPROFILE\Downloads\esptool-v5.7.0-windows-amd64\esptool-windows-amd64\esptool.exe"
```

## Belly

### 1. Check the chip revision

Plug the belly in through its Type-C port marked **USB to UART** (not the OTG one) and run, with your port:

```powershell
& $esptool --port COM5 chip-id
```

esptool prints the chip and its revision, for example `Chip type: ESP32-P4 (revision v1.3)`. That picks the build variant:

| Revision  | Variant                         |
| --------- | ------------------------------- |
| below v3  | `esp32-p4-wifi6-touch-lcd-4.3`  |
| v3.x      | `esp32-p4x-wifi6-touch-lcd-4.3` |

### 2. Build

Replace the `--name` value with your variant. `-c narsil.json` picks the bot's own build variants (see [Syncing with Xiaozhi](#syncing-with-xiaozhi)); without it the belly boots in a loop.

```powershell
docker run --rm -v ${PWD}:/project -w /project -e HOME=/tmp -e IDF_GIT_SAFE_DIR=/project `
  espressif/idf:release-v6.1 `
  python scripts/build.py waveshare/esp32-p4-wifi6-touch-lcd -c narsil.json --name esp32-p4-wifi6-touch-lcd-4.3 --language es-ES
```

The result is `build/merged-binary.bin`. The first build downloads the image and the components; on Windows it takes close to an hour, because Docker reads the mounted folder slowly. After a change of ESP-IDF version, run `idf.py fullclean` in the container before building again.

To build in about 16 minutes instead of close to an hour, copy the repository into the container's own filesystem, build there, and copy only the result back. Every run starts from a clean build, and it leaves no `managed_components` on the PC, so the [wake word script](#wake-word-anduril-test) needs a regular build first:

```powershell
docker run --rm -v ${PWD}:/src -e HOME=/tmp -e IDF_GIT_SAFE_DIR=/project `
  espressif/idf:release-v6.1 `
  sh -c 'mkdir /project && tar -C /src --exclude=./build --exclude=./managed_components -cf - . | tar -C /project -xf - && cd /project && python scripts/build.py waveshare/esp32-p4-wifi6-touch-lcd -c narsil.json --name esp32-p4-wifi6-touch-lcd-4.3 --language es-ES && mkdir -p /src/build && cp build/merged-binary.bin /src/build/'
```

### 3. Flash

```powershell
& $esptool --port COM5 write-flash 0x0 build/merged-binary.bin
```

If the board does not answer, hold **BOOT**, press **RESET**, release **BOOT**, and try again.

### 4. First boot

1. Plug the speaker (8 Ω 2 W, GH1.25 plug) into the belly's speaker connector.
2. On your phone, join the Wi-Fi network `Xiaozhi-` followed by four characters.
3. Open `http://192.168.4.1`, choose your Wi-Fi network, enter its password and save.
4. In the **Advanced** tab, type the OTA URL of the bot's own voice server, set up in [`server/`](../server/README.md): `https://<your domain>/<path secret>/xiaozhi/ota/`. With the field empty, the belly reaches Xiaozhi's official service, shows an activation code for [xiaozhi.me](https://xiaozhi.me) and waits there; the bot does not use a xiaozhi.me account. The OTA URL is saved on the device and never in this repository.
5. With the voice server running, say "Hi ESP": the belly switches to listening and answers.

## Head

### 1. Build

```powershell
docker run --rm -v ${PWD}:/project -w /project/head -e HOME=/tmp -e IDF_GIT_SAFE_DIR=/project `
  espressif/idf:release-v6.1 `
  sh -c "idf.py set-target esp32s3 && idf.py build && idf.py merge-bin"
```

`set-target` is only needed the first time. The result is `head/build/merged-binary.bin`, in a few minutes.

### 2. Flash

```powershell
& $esptool --port COM6 write-flash 0x0 head/build/merged-binary.bin
```

### 3. Check the alignment

Put the cube on the screen, then press the head's **BOOT** button: the red square shows again for ten seconds; press it again whenever you need it. Look at it from the front, at eye level.

1. Turn the cube on the screen until the image looks bright from the front. A dim image means the cube is turned the wrong way: its diagonal face is throwing the reflection to another side. Only check with the cube in the bright position; from any other side, left, right, up and down can be swapped.
2. Anduril floats in the middle with a red square in a corner.
3. The red square must appear in the **top-left** corner as you see it in the cube. In any other corner one or both mirror axes are wrong. Tell us which corner you see and the firmware gets adjusted.
4. Anduril's face is upright and centered, with no glowing rectangle around her and no band of noise at an edge. From the side you see the desk through the cube.
5. After ten seconds the red square goes away. She keeps floating gently up and down, blinks every few seconds, and the gems on her hood pulse. Smooth motion with no tearing band means the frame rate holds.

If the colors look like a negative, or red and blue are swapped, report that too: both are one-line changes in `head/main/main.c`.

## Belly to head link

The belly tells the head what to draw over a serial link (UART1, 115200 baud, 8N1), in short text lines such as `$N1,P,trabajando,1*38`. Both boards need the firmware of this repository built and flashed as above.

### Wiring

Unplug both USB cables first, then connect three female-female Dupont wires between the belly's 40-pin header and the head's pins:

| Wire   | Belly (ESP32-P4) | Head (ESP32-S3) |
| ------ | ---------------- | --------------- |
| Data → | GPIO4 (TX)       | GPIO13 (RX)     |
| Data ← | GPIO5 (RX)       | GPIO14 (TX)     |
| Ground | GND              | GND             |

Never connect the 3V3 pins: each board is powered by its own USB cable. TX goes to RX on the other side.

Keep both boards powered while the wires are in place. The head releases its TX wire after its boot message, but the belly drives its TX wire all the time, and a powered pin wired to an unpowered chip can feed it through its protection diodes.

### What the head shows

The head animates Anduril all the time. The link adds a dot under her and controls the backlight:

| Belly (Xiaozhi state)                              | Pose sent    | Dot   |
| -------------------------------------------------- | ------------ | ----- |
| Booting, checking its server, connecting, updating | `trabajando` | none  |
| Wi-Fi setup mode                                   | `necesita`   | none  |
| Audio test (in Wi-Fi setup mode)                   | `necesita`   | blue  |
| Idle                                               | `parada`     | none  |
| Listening                                          | `parada`     | blue  |
| Speaking                                           | `parada`     | green |
| Fatal error                                        | `error`      | none  |

The belly sends a line whenever this changes and every five seconds anyway. After 15 seconds without a valid line the head dims to 20 %, still animating; a press of the head's **BOOT** button brings it back to full brightness for another 15 seconds. The pose and the stage (always 1 for now) travel on the link and show in the head's log, but the head has one face, so they do not change the picture yet.

### Check it

With both boards wired and powered, on the head's cube:

1. **Link alive.** Press **RESET** on the belly, wait for it to boot, then leave it alone for a minute. The head stays at full brightness: the belly's repeats keep it awake.
2. **Blue dot.** Press **RESET** on the belly and then **BOOT** within a second or two, while it is still booting and before it joins your Wi-Fi: the belly enters Wi-Fi setup. Press **BOOT** again to start the belly's audio test: a blue dot appears under Anduril. Press **BOOT** once more: the dot goes away.
3. **Head reboot.** Start the audio test again (one press of **BOOT**), then unplug the head's USB cable and plug it back. Right after boot, while the red alignment square still shows, the blue dot is back: the head asked the belly for its state. Press **BOOT** to end the test and **RESET** to leave Wi-Fi setup.
4. **Belly unplugged.** Unplug the belly's USB cable. Within 15 seconds the head dims, with Anduril still moving. Plug the belly back: the head returns to full brightness as soon as the belly boots.

The blue dot while you talk and the green dot while Anduril answers need the voice server of [`server/`](../server/README.md).

If the head dims 15 seconds after every boot, swap the two data wires. The belly's log (see [Logs](#logs)) prints `Head link on UART1` at boot and `Head: pose …, voice …` at every change; the head's log prints `belly says stage … pose … voice …`, which also shows the pose changes: booting gives `trabajando`, **BOOT** while it waits for its server gives `parada`, and "Hi ESP" without a server gives a moment of `trabajando`.

## Logs

esptool does not open a serial monitor. Any serial terminal at 115200 baud on the board's COM port shows the boot log, or run ESP-IDF's monitor through the serial bridge that ships next to `esptool.exe`:

```powershell
& (Join-Path (Split-Path $esptool) esp_rfc2217_server.exe) -v -p 4000 COM5
```

and, in another terminal:

```powershell
docker run --rm -it -v ${PWD}:/project -w /project -e HOME=/tmp -e IDF_GIT_SAFE_DIR=/project `
  espressif/idf:release-v6.1 `
  idf.py --port "rfc2217://host.docker.internal:4000?ign_set_control" monitor
```

Leave the monitor with `Ctrl+]`. For the head, share `COM6` instead and use `-w /project/head`.

## Wake word "Anduril" (test)

The app is the same for every wake word: the detector, its phrases and its threshold live in the `assets` partition at `0x800000`. `scripts/narsil_wake_word.py` turns the build's `build/generated_assets.bin` into one image per candidate, so switching candidates only rewrites that partition.

| Image | Model | Phrases |
| ----- | ----- | ------- |
| `build/anduril/anduril-en.bin` | MultiNet7 English | `anduril`, `an do reel`, `ahn doo rill`, `hi ESP` |
| `build/anduril/anduril-cn.bin` | MultiNet7 Chinese | `an du li er`, `an du li` |
| `build/anduril/hiesp.bin` | WakeNet (stock) | Hi ESP |

After a [belly build](#2-build), run the script in the same container. It writes the three images with threshold 0.20:

```powershell
docker run --rm -v ${PWD}:/project -w /project espressif/idf:release-v6.1 `
  python scripts/narsil_wake_word.py
```

A lower threshold hears more and wakes by mistake more; a higher one is stricter. `--threshold` and `--out-dir` write another set, for example at 0.10:

```powershell
docker run --rm -v ${PWD}:/project -w /project espressif/idf:release-v6.1 `
  python scripts/narsil_wake_word.py --threshold 0.10 --out-dir build/anduril/threshold-0.10
```

The script reads the models from `managed_components/espressif__esp-sr/model`, which the build downloads. Pass `--esp-sr-model-path` when they are somewhere else.

### 1. Keep the board off xiaozhi.me

Until the own server is up, the belly would talk to xiaozhi.me. A saved OTA URL that leads nowhere stops that, but an earlier answer from xiaozhi.me may have left its MQTT server in the board's settings. Erase the settings partition (this also forgets the Wi-Fi network):

```powershell
& $esptool --port COM5 erase-region 0x9000 0x4000
```

Then, in the Wi-Fi page of the first boot (`http://192.168.4.1`), pick your network and, under **OTA**, set **Custom OTA URL** to:

```text
http://127.0.0.1/xiaozhi/ota/
```

The board points the version check at itself, so it fails without anything leaving the board. It retries with growing waits; press **BOOT** once on the error screen and the belly goes to standby, the only state that listens for the wake word. Each detection then ends with a server error and returns to standby, which is expected.

### 2. Flash a candidate

```powershell
& $esptool --port COM5 write-flash 0x800000 build/anduril/anduril-en.bin
```

Open the [logs](#logs). At boot they list the model (`Model 0: mn7_en`) and the phrases. Each detection prints:

```text
Custom wake word detected: command_id=1, string=anduril, prob=0.412345
```

`command_id` is the position of the phrase in the image's **Phrases** cell above, starting at 1: in `anduril-en.bin`, 1 is `anduril` and 4 is `hi ESP`.

### 3. Test

1. Say "Andúril" 20 times at 1 m and 20 times at 3 m. Note how many are detected and which `command_id` fires.
2. Talk for 10 minutes as usual, in Spanish, to people and to Claude, with the TV on, and say "Narsil", "anduve" and "Andorra". Note every detection.
3. Repeat with `anduril-cn.bin`, and with a lower threshold if the word is missed or a higher one if it wakes by mistake.

### 4. Go back

- Hi ESP: `& $esptool --port COM5 write-flash 0x800000 build/anduril/hiesp.bin`.
- OTA URL: erase the settings partition again (step 1) and, in the Wi-Fi page, set the own server's OTA URL. A blank field means the default server, xiaozhi.me.

## Syncing with Xiaozhi

Add Xiaozhi as the `upstream` remote once, then merge it whenever you want its changes:

```powershell
git remote add upstream https://github.com/78/xiaozhi-esp32
git fetch upstream
git merge upstream/main
```

Narsil's own changes go in new files or in `head/`, never over an existing board's configuration: Xiaozhi's custom board guide warns that OTA can replace a modified stock board with the official firmware.

The belly builds from `main/boards/waveshare/esp32-p4-wifi6-touch-lcd/narsil.json`, a Narsil-owned copy of the two 4.3-inch variants of that folder's `config.json` that adds `CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM=y`, as Xiaozhi's M5Stack Tab5 already does. Without it, ESP-Hosted cannot allocate its SDIO buffer pool in internal RAM on ESP-IDF 6 and the belly reboots in a loop with `assert failed: sdio_mempool_create`. Being a separate file, it never conflicts with upstream; after a merge, compare it with the 4.3-inch entries in `config.json` and copy over any change.

The belly's side of the head link lives in `main/narsil/`. Three small hooks in Xiaozhi's files turn it on, all behind `CONFIG_NARSIL_HEAD_LINK`, which only `narsil.json` sets: a `Narsil` menu at the end of `main/Kconfig.projbuild`, one `if (CONFIG_NARSIL_HEAD_LINK)` block in `main/CMakeLists.txt`, and the `StartHeadLink()` call in `main/main.cc`. If a merge conflicts there, keep both sides.

## License

MIT, like Xiaozhi (see [`LICENSE`](../LICENSE)). The head's art and where it comes from are described in [`head/README.md`](../head/README.md).
