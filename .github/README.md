# Anduril

<p align="center">
  <img src="../concepts/anduril/anduril-head-animation.gif" width="200" alt="Anduril floating, blinking, with her hood gems pulsing">
</p>

> **Narsil Workshop · [narsil.davshn.tech/en/bot](https://narsil.davshn.tech/en/bot)**
>
> A free workshop, in English, Spanish, Italian, French, and Brazilian Portuguese, that teaches step by step how to build this desk bot: an ESP32-P4 touch screen in the belly and a holographic ESP32-S3 head, talking through Xiaozhi and Claude on your own server. No sign-up, no analytics, and it never asks for tokens or keys. The workshop calls this repository `narsil-bot`.

Anduril is a chibi earth serpent who lives on your desk: a king cobra of wood and moss, with a leafy hood, big amber eyes, and two faceted amber gems where other cobras have eye spots. You talk to her and she answers out loud, with Claude as her brain. Her face floats inside a glass prism cube above her body, as if she were a hologram, and her body is a touch screen that will show what [Narsil](https://github.com/davshn/narsil-pet), her sea-serpent sister on your computer, is doing.

Her name comes from *The Lord of the Rings*: Andúril is Narsil reforged, the broken sword made whole again. Narsil lives in the Claude Code prompt; Anduril is Narsil forged into a body of earth and amber.

It is **open source** firmware, released under the [MIT](#license) license, and a fork of [Xiaozhi](https://github.com/78/xiaozhi-esp32): the root of this tree is Xiaozhi, and Anduril's own parts live beside it.

> **Language note:** Anduril listens and speaks in Spanish, and the poses she receives from the belly keep their Spanish names (`parada`, `trabajando`, `necesita`…). This README shows them as they appear in the code, with their English meaning next to them.

## Contents

- [What Anduril does](#what-anduril-does)
- [How she looks](#how-she-looks)
- [What you need](#what-you-need)
- [Installation](#installation)
  - [1. Choose her voice server](#1-choose-her-voice-server)
  - [2. The belly](#2-the-belly)
  - [3. The head](#3-the-head)
  - [4. Join belly and head](#4-join-belly-and-head)
- [Room light](#room-light)
- [TV](#tv)
- [Music mode](#music-mode)
- [Alarms](#alarms)
- [Home screen](#home-screen)
- [Screens off](#screens-off)
- [GitHub tab](#github-tab)
- [Calendar tab](#calendar-tab)
- [Logs](#logs)
- [Wake word "Anduril" (test)](#wake-word-anduril-test)
- [Syncing with Xiaozhi](#syncing-with-xiaozhi)
- [Development](#development)
- [Other Narsil projects](#other-narsil-projects)
- [License](#license)

## What Anduril does

Anduril is two boards joined by three wires. The **belly** does everything that touches the network and holds every secret; the **head** only draws what the belly tells it.

| Part | Board | Job |
| --- | --- | --- |
| **Belly** | Waveshare ESP32-P4-WIFI6-Touch-LCD-4.3 | Listens, talks to the voice server, plays the answer, and tells the head what to show. Runs Xiaozhi. |
| **Head** | ESP32-S3-LCD-1.3-C under its prism cube | Draws Anduril's face, mirrored for the prism. Its own firmware lives in [`head/`](../head/README.md). |
| **Voice server** | Your own VM, or Xiaozhi's official service | Turns your voice into text, asks the brain, and speaks the answer back. See [Choose her voice server](#1-choose-her-voice-server). |

### What she does today

- **She talks.** Say the wake word, "Hi ESP", and ask her anything in Spanish. She answers the wake word at once with a short "¿Sí?" in her own voice, stored on the belly: see [Her answer to the wake word](#her-answer-to-the-wake-word). On your own server, Claude answers and an Edge voice (`es-MX-DaliaNeural`) says it.
- **She has a face.** Under the cube, Anduril floats gently up and down, blinks every few seconds (every third blink is a double one), and the gems on her hood pulse with amber light.
- **Her face follows her body.** She makes the same face the belly shows: happy, sad, angry, surprised, thinking, loving, sleepy or calm. A blue dot shows above her while she listens and a green one while she speaks. When the belly goes quiet, the head dims to 20 % and keeps animating; it lights up again as soon as the belly is back.
- **She runs the room light.** "Apaga la luz", "pon la luz roja", "baja el brillo": the belly tells the head, and the head sends the command to your Bluetooth bulbs. See [Room light](#room-light).
- **Her belly is a remote.** The belly's home screen has the room light, the TV's power and volume, and YouTube's previous and next on the TV, under the last line of what you said to each other. See [Home screen](#home-screen).
- **She shows your pull requests.** The belly's second tab is GitHub, with your open pull requests and their CI. From the touchscreen you can open one, see its checks and comments, and merge it after a confirmation. By voice, "¿cómo van mis PRs?" gets a summary. See [GitHub tab](#github-tab).
- **She keeps your calendar.** The belly's third tab is the month, with Colombia's holidays and up to three of your Google calendars in their colors; touch a day to see its events. By voice, "¿qué tengo mañana?" or "¿el lunes es festivo?" gets the answer. See [Calendar tab](#calendar-tab).
- **She runs the TV.** "Apaga el televisor", "sube el volumen", "abre YouTube", "pon el HDMI 2": the belly talks to your LG webOS TV on the home network. See [TV](#tv).
- **She plays songs with their lyrics.** "Pon Despacito": the song plays on the TV and the head shows the line being sung instead of her face. See [Music mode](#music-mode).
- **She keeps alarms.** "Despiértame a las 7 con música de Carlos Vives", "a las 6 prende la luz", "en 20 minutos apaga la tele": at that time on the belly's own clock she does it, with the same tools as when you ask. See [Alarms](#alarms).
- **She stops listening once she has done what you asked.** After she runs the light, the TV, its volume, the lyrics, a song or an alarm, she confirms it in one short sentence and goes back to waiting for her name, as after a goodbye. If the command fails she keeps listening so you can try again, and questions such as "¿cómo está la luz?" or "¿cómo van mis PRs?" keep the conversation open. On your own server; see [Ending a conversation](../server/README.md#ending-a-conversation).
- **Her screens rest.** After 15 minutes without use both screens turn off; her name or a touch lights them again. See [Screens off](#screens-off).

### What she will do

Each item is a guide of the [workshop's bot path](https://narsil.davshn.tech/en/bot). They are not built in this repository yet.

| Feature | What it adds |
| --- | --- |
| **Her own name** | "Anduril" as the wake word, instead of "Hi ESP". The candidates are being tested: see [Wake word "Anduril"](#wake-word-anduril-test). |
| **Narsil's alerts** | The belly follows the same ntfy topic as Narsil's phone alerts, so you see when a Claude Code conversation finishes, needs you, or fails. |
| **Your pull requests** | The belly lists the GitHub pull requests waiting for your review, with a read-only token. |
| **Her own screen** | A belly screen of her own: a status strip, the alerts, the pull requests, and a settings screen. |
| **One pose per state** | A face for each pose the belly already sends: **parada** (idle), **trabajando** (working), **necesita** (needs you), **terminado** (done), and **error**. |

Other devices at home, through the server's MCP endpoint or its Home Assistant plugin, would be a milestone of their own.

## How she looks

The prism reflects the screen, and black reflects nothing, so black is transparent and her face seems to float inside the cube. The art is brightened on purpose: dark browns and greens look dim through the glass.

| Moment | Under the cube |
| --- | :---: |
| **Awake**: floating, her gems pulsing | <img src="../head/art/anduril-neutral.png" width="140" alt="Anduril with her eyes open"> |
| **Blink**: every few seconds | <img src="../head/art/anduril-blink.png" width="140" alt="Anduril blinking"> |
| **Happy**, **sad**, **angry**, **surprised** | <img src="../head/art/anduril-happy.png" width="70" alt="Anduril happy"> <img src="../head/art/anduril-sad.png" width="70" alt="Anduril sad"> <img src="../head/art/anduril-angry.png" width="70" alt="Anduril angry"> <img src="../head/art/anduril-surprised.png" width="70" alt="Anduril surprised"> |
| **Thinking**, **loving**, **sleepy** | <img src="../head/art/anduril-thinking.png" width="70" alt="Anduril thinking"> <img src="../head/art/anduril-loving.png" width="70" alt="Anduril in love"> <img src="../head/art/anduril-sleepy.png" width="70" alt="Anduril sleepy"> |
| **Listening** | Her face, with a blue dot above her |
| **Speaking** | Her face, with a green dot above her |
| **Belly quiet** | Her face at 20 % brightness, still moving |
| **Alignment** | A red square in a corner, for ten seconds after boot and after each press of the head's **BOOT** button |

The video in [`concepts/anduril/`](../concepts/anduril/) shows the animation as the head draws it. The concept sheets beside it show how her design was chosen.

## What you need

### The parts

- 1 × Waveshare ESP32-P4-WIFI6-Touch-LCD-4.3 (the belly).
- 1 × ESP32-S3-LCD-1.3-C, with its case and prism cube (the head).
- 3 × male-male Dupont wires. Both boards have female socket headers, so female-female wires do not plug in; they work only with male header pins as adapters.
- 1 × speaker with a GH1.25 2-pin plug, 8 Ω 2 W. The microphones are already on the belly.
- 2 × USB-C **data** cables, one per board. Charge-only cables have no data lines.

### On the PC

- [Docker Desktop](https://www.docker.com/products/docker-desktop/), to build. ESP-IDF itself runs in Espressif's image `espressif/idf:release-v6.1`, the `release/v6.1` branch that Xiaozhi requires.
- [esptool](https://github.com/espressif/esptool/releases), to flash from Windows: download `esptool-<version>-windows-amd64.zip` from the latest release and unzip it. Docker on Windows cannot reach USB serial ports, so flashing happens outside the container.

Find each board's COM port in Device Manager: unplug the board, plug it back in, and the port that disappears and comes back is the one. If no port appears, try another cable.

All commands below run in PowerShell from the root of this repository. They call esptool through `$esptool`; set it once per PowerShell window to where you unzipped it, for example:

```powershell
$esptool = "$env:USERPROFILE\Downloads\esptool-v5.7.0-windows-amd64\esptool-windows-amd64\esptool.exe"
```

## Installation

Four steps: pick where her voice is processed, flash the belly, flash the head, and wire them together. The belly and the head work on their own, so you can stop after any step and check it.

### 1. Choose her voice server

The belly records, compresses, and plays; listening, thinking, and speaking happen on a server. The only difference between the two choices is the **OTA URL** you type on the belly at its first boot.

| | Your own server (recommended) | Xiaozhi's official service |
| --- | --- | --- |
| **Brain** | Claude (`claude-haiku-5-5`) | The models xiaozhi.me offers, such as Qwen |
| **Where it runs** | An Oracle Cloud Always Free VM, behind Caddy and TLS | xiaozhi.me's servers |
| **Accounts** | Oracle Cloud, Groq (speech recognition, free tier), and a Claude Console organization | A xiaozhi.me account |
| **Personality** | The prompt in `data/.config.yaml`, in Spanish | The role you set up in the xiaozhi.me console |
| **What leaves your home** | Audio to Groq (or nothing, with Vosk on the VM), text to Anthropic, answers to Microsoft's Edge voice | Your audio and your conversation, to xiaozhi.me |
| **Cost** | Free tiers, and the monthly API credits of a Claude Max plan | Free for personal use, as Xiaozhi's README says |
| **OTA URL on the belly** | `https://<your domain>/<path secret>/xiaozhi/ota/` | Leave the field empty |
| **Setup time** | About an hour | A few minutes |

#### Your own server

Everything is in [`server/`](../server/README.md): the accounts, how the server is protected, what leaves the VM, and the deploy. In short:

1. Create the VM, open port 443, and point a domain at it.
2. Clone this repository on the VM and run `server/setup-vm.sh`. It installs Docker and creates the config files with a fresh path secret and token key.
3. Fill in your domain, the Groq key, and the Anthropic key, and start it with `docker compose up -d --build`.
4. Open `https://<your domain>/<path secret>/xiaozhi/ota/` in a browser: it answers that the OTA interface is working. That is the URL the belly needs.

The path secret lives only in the belly and on the VM, never in this repository.

#### Xiaozhi's official service

Nothing to deploy. Leave the OTA URL empty at the belly's first boot; the belly reaches xiaozhi.me, shows an activation code on its screen, and waits. Sign in at [xiaozhi.me](https://xiaozhi.me), open the console, add a device, and type the code. There you pick the model and write her role; Claude and this repository's server settings do not apply.

You can switch later: open the belly's Wi-Fi setup again and change the OTA URL. Going from xiaozhi.me to your own server also needs the settings partition erased, as in [Keep the board off xiaozhi.me](#1-keep-the-board-off-xiaozhime).

### 2. The belly

#### Check the chip revision

Plug the belly in through its Type-C port marked **USB to UART** (not the OTG one) and run, with your port:

```powershell
& $esptool --port COM5 chip-id
```

esptool prints the chip and its revision, for example `Chip type: ESP32-P4 (revision v1.3)`. That picks the build variant:

| Revision  | Variant                         |
| --------- | ------------------------------- |
| below v3  | `esp32-p4-wifi6-touch-lcd-4.3`  |
| v3.x      | `esp32-p4x-wifi6-touch-lcd-4.3` |

The `esp32-p4-wifi6-touch-lcd-4.3` variant uses the whole 32 MB flash of the board (see [Memory layout](#memory-layout)). Check that yours has it:

```powershell
& $esptool --port COM5 flash-id
```

It must print `Detected flash size: 32MB`.

#### Build the belly

Replace the `--name` value with your variant. `-c narsil.json` picks the bot's own build variants (see [Syncing with Xiaozhi](#syncing-with-xiaozhi)); without it the belly boots in a loop.

```powershell
docker run --rm -v ${PWD}:/project -w /project -e HOME=/tmp -e IDF_GIT_SAFE_DIR=/project `
  espressif/idf:release-v6.1 `
  python scripts/build.py waveshare/esp32-p4-wifi6-touch-lcd -c narsil.json --name esp32-p4-wifi6-touch-lcd-4.3 --language es-ES
```

The result is `build/merged-binary.bin`. The first build downloads the image and the components; on Windows it takes close to an hour, because Docker reads the mounted folder slowly. After a change of ESP-IDF version, run `idf.py fullclean` in the container before building again.

To build in about 16 minutes instead, copy the repository into the container's own filesystem, build there, and copy only the result back. Every run starts from a clean build, and it leaves no `managed_components` on the PC, so the [wake word script](#wake-word-anduril-test) needs a regular build first:

```powershell
docker run --rm -v ${PWD}:/src -e HOME=/tmp -e IDF_GIT_SAFE_DIR=/project `
  espressif/idf:release-v6.1 `
  sh -c 'mkdir /project && tar -C /src --exclude=./build --exclude=./managed_components -cf - . | tar -C /project -xf - && cd /project && python scripts/build.py waveshare/esp32-p4-wifi6-touch-lcd -c narsil.json --name esp32-p4-wifi6-touch-lcd-4.3 --language es-ES && mkdir -p /src/build && cp build/merged-binary.bin build/xiaozhi.bin /src/build/'
```

#### Flash the belly

```powershell
& $esptool --port COM5 write-flash 0x0 build/merged-binary.bin
```

This writes everything: it erases the Wi-Fi, the OTA URL and the TV pairing, and rewrites the assets with the stock wake word. To update only the firmware of a belly that already runs, keeping all of that, write the app alone (`build/xiaozhi.bin`, also in the `narsil-belly_…` CI artifact):

```powershell
& $esptool --port COM5 write-flash 0x20000 build/xiaozhi.bin
& $esptool --port COM5 erase-region 0xd000 0x2000
```

The first command writes the app slot `ota_0`. The second clears `otadata`, which only records which of the two app slots started last, so the belly starts from `ota_0` even after an update over the air. NVS (`0x9000`) and the assets (`0x1000000`) stay as they were. Both layouts below put `ota_0` at `0x20000`.

If the board does not answer, hold **BOOT**, press **RESET**, release **BOOT**, and try again.

#### Memory layout

The `esp32-p4-wifi6-touch-lcd-4.3` variant splits the 32 MB flash with its own table, [`partitions_anduril_32m.csv`](../main/boards/waveshare/esp32-p4-wifi6-touch-lcd/partitions_anduril_32m.csv), instead of Xiaozhi's 16 MB one:

| Partition | Offset | Size | Before |
| --- | --- | --- | --- |
| `ota_0`, `ota_1` (the firmware, twice for updates) | `0x20000`, `0x810000` | 7.9 MB each | 3.9 MB each |
| `assets` (wake word, fonts, emoji, future screen art) | `0x1000000` | 16 MB | 8 MB at `0x800000` |

With the room light and the TV, the firmware takes 3.7 MB: the old slot would have about 240 KB left, the new one has 4.2 MB, room for the belly's screen and what comes after. The `p4x` variant keeps the 16 MB table.

A belly flashed before this layout needs one full erase and flash, because an update over the air cannot change the partition table:

```powershell
& $esptool --port COM5 erase-flash
& $esptool --port COM5 write-flash 0x0 build/merged-binary.bin
```

The erase clears everything the belly saved, so do the [first boot](#first-boot) again: Wi-Fi, the OTA URL in the **Advanced** tab, and then the [TV](#tv) setup. Updates over the air work as before after that, with the larger slots.

#### First boot

1. Plug the speaker into the belly's speaker connector.
2. On your phone, join the Wi-Fi network `Xiaozhi-` followed by four characters.
3. Open `http://192.168.4.1`, choose your Wi-Fi network, enter its password, and save.
4. In the **Advanced** tab, set the OTA URL of the server you chose in [step 1](#1-choose-her-voice-server): your own server's URL, or nothing for xiaozhi.me. It is saved on the device and never in this repository.
5. On xiaozhi.me, bind the activation code the belly shows. On your own server there is no code: the belly goes straight to idle.
6. Say "Hi ESP": the belly switches to listening and answers.

### 3. The head

#### Build the head

```powershell
docker run --rm -v ${PWD}:/project -w /project/head -e HOME=/tmp -e IDF_GIT_SAFE_DIR=/project `
  espressif/idf:release-v6.1 `
  sh -c "idf.py set-target esp32s3 && idf.py build && idf.py merge-bin"
```

`set-target` is only needed the first time. The result is `head/build/merged-binary.bin`, in a few minutes.

#### Flash the head

```powershell
& $esptool --port COM6 write-flash 0x0 head/build/merged-binary.bin
```

This erases the [light's key](#give-the-head-the-lights-key-once). To update a head that already runs, keeping the key, write the app alone (`head/build/narsil-head.bin`, also in the `narsil-head_…` CI artifact):

```powershell
& $esptool --port COM6 write-flash 0x10000 head/build/narsil-head.bin
```

#### Check the alignment

Put the cube on the screen, then press the head's **BOOT** button: the red square shows again for ten seconds; press it again whenever you need it. Look at it from the front, at eye level.

1. Turn the cube on the screen until the image looks bright from the front. A dim image means the cube is turned the wrong way: its diagonal face is throwing the reflection to another side. Only check with the cube in the bright position; from any other side, left, right, up, and down can be swapped.
2. Anduril floats in the middle with a red square in a corner.
3. The red square must appear in the **top-left** corner as you see it in the cube. In any other corner one or both mirror axes are wrong. Tell us which corner you see and the firmware gets adjusted.
4. Her face is upright and centered, with no glowing rectangle around her and no band of noise at an edge. From the side you see the desk through the cube.
5. After ten seconds the red square goes away. She keeps floating, blinks every few seconds, and her gems pulse. Smooth motion with no tearing band means the frame rate holds.

If the colors look like a negative, or red and blue are swapped, report that too: both are one-line changes in `head/main/main.c`.

### 4. Join belly and head

The belly tells the head what to draw over a serial link (UART1, 115200 baud, 8N1), in short text lines such as `$N1,P,trabajando,1*38`. Both boards need the firmware of this repository, built and flashed as above.

#### Wiring

Unplug both USB cables first. Both boards have female socket headers, so use three male-male Dupont wires (or female-female wires with male header pins as adapters) between the belly's 40-pin header and the head's pins:

| Wire   | Belly (ESP32-P4) | Head (ESP32-S3) |
| ------ | ---------------- | --------------- |
| Data → | GPIO4 (TX)       | GPIO13 (RX)     |
| Data ← | GPIO5 (RX)       | GPIO14 (TX)     |
| Ground | GND              | GND             |

Never connect the 3V3 pins: each board is powered by its own USB cable. TX goes to RX on the other side.

Where the pins are:

- **Belly:** the 40-pin header has two rows. Start at the end with the 3V3 and 5V pins and count columns. GPIO4 is in the 7th column, on the inner row (the one farther from the board edge). GND is right below it, on the edge row. GPIO5 is on the edge row too, one column closer to the 3V3/5V end, diagonal to GPIO4. The header shares the Raspberry Pi layout only for power and ground; the GPIO numbers are the ESP32-P4's own, so go by the labels printed on the board.
- **Head:** GPIO13 and GPIO14 are the last two pins of the side strip that runs from GPIO7 to GPIO14. GND is on the other strip, directly above 5V.

Keep both boards powered while the wires are in place. The head releases its TX wire after its boot message, but the belly drives its TX wire all the time, and a powered pin wired to an unpowered chip can feed it through its protection diodes.

#### What the head shows

The head animates Anduril all the time. The link picks her face, adds a dot above her, and controls the backlight:

| Belly (Xiaozhi state)                              | Pose sent                  | Dot   |
| -------------------------------------------------- | -------------------------- | ----- |
| Booting, checking its server, connecting, updating | `trabajando` (working)     | none  |
| Wi-Fi setup mode                                   | `necesita` (needs you)     | none  |
| Audio test (in Wi-Fi setup mode)                   | `necesita` (needs you)     | blue  |
| Idle                                               | `parada` (idle)            | none  |
| Listening                                          | `parada` (idle)            | blue  |
| Speaking                                           | `parada` (idle)            | green |
| Fatal error                                        | `error`                    | none  |

The belly sends a line whenever this changes and every five seconds anyway. After 15 seconds without a valid line the head dims to 20 %, still animating; a press of the head's **BOOT** button brings it back to full brightness for another 15 seconds. The pose and the stage (always 1 for now) travel on the link and show in the head's log, but they do not change the picture yet.

The belly also sends the emotion its own screen shows, which the voice server picks for each answer, and the head shows Anduril's matching face. The mapping from emotions to faces is in the [head's README](../head/README.md#uart-link).

While a song she put on plays, the head shows its lyrics instead of her face (see [Music mode](#music-mode)).

#### Check it

With both boards wired and powered, on the head's cube:

1. **Link alive.** Press **RESET** on the belly, wait for it to boot, then leave it alone for a minute. The head stays at full brightness: the belly's repeats keep it awake.
2. **Blue dot.** Press **RESET** on the belly and then **BOOT** within a second or two, while it is still booting and before it joins your Wi-Fi: the belly enters Wi-Fi setup. Press **BOOT** again to start the belly's audio test: a blue dot appears above Anduril. Press **BOOT** once more: the dot goes away.
3. **Head reboot.** Start the audio test again (one press of **BOOT**), then unplug the head's USB cable and plug it back. Right after boot, while the red alignment square still shows, the blue dot is back: the head asked the belly for its state. Press **BOOT** to end the test and **RESET** to leave Wi-Fi setup.
4. **Belly unplugged.** Unplug the belly's USB cable. Within 15 seconds the head dims, with Anduril still moving. Plug the belly back: the head returns to full brightness as soon as the belly boots.

The blue dot while you talk and the green dot while she answers need a voice server from [step 1](#1-choose-her-voice-server). So do her faces: tell her a joke or some sad news, and when the belly's emoji changes, Anduril's face in the cube changes with it. When she goes back to listening or idle, both return to the calm face.

If the head dims 15 seconds after every boot, swap the two data wires. The belly's log (see [Logs](#logs)) prints `Head link on UART1` at boot and `Head: pose …, voice …, emotion …` at every change; the head's log prints `belly says stage … pose … voice … emotion …`, which also shows the pose changes: booting gives `trabajando`, **BOOT** while it waits for its server gives `parada`, and "Hi ESP" without a server gives a moment of `trabajando`.

## Room light

Anduril turns the room's light on and off and changes its color and brightness. The light is five FastCon (BRMesh) Bluetooth bulbs, the kind the BRMesh app and a Magic Home "Gateway" control. The bulbs listen for short Bluetooth advertisements, so they need no pairing and no network: the belly sends each command to the head over the [head link](#4-join-belly-and-head), and the head's ESP32-S3, which has its own Bluetooth, sends it to all five bulbs at once. No cloud account, no gateway and no app are involved.

It needs your own voice server from [step 1](#1-choose-her-voice-server), with its tools on (`Intent: function_call`, see [the server's README](../server/README.md#the-bellys-tools-such-as-the-room-light)), and the head joined to the belly.

### Give the head the light's key once

The bulbs only obey commands sealed with the mesh key of your BRMesh network, four bytes the app chose when you set the bulbs up. The key is a secret: anyone near your home who has it can control the bulbs. **It never goes into this repository, a commit, an issue or a log.** Keep it in a file of your own, outside the repository:

1. Put the key, as 8 hexadecimal digits on one line, in `%USERPROFILE%\.anduril-secrets\fastcon-key.txt`.
2. With the head running this firmware and connected to the PC, run:

   ```powershell
   .\head\tools\provision-light-key.ps1 -Port COM6
   ```

   It prints `The head saved the light key.` The head keeps the key in its NVS and never prints it.

The head keeps the key across restarts and [app-only updates](#flash-the-head). A full flash of `merged-binary.bin` at `0x0` or an erase clears it: run the script again after one. Until the head has a key, its log prints `no light key: ignoring …` for each command.

### Use it

- "Enciende la luz" / "apaga la luz".
- "Pon la luz roja", "ponla verde menta": more than sixty Spanish color names, from rojo, verde and azul to granate, coral, dorado, verde menta, azul marino, lavanda and rosa chicle, plus blanco, blanco cálido and blanco frío. For a color without a name in the list, Claude sends its `#RRGGBB` code. A color keeps the brightness.
- If something fails, such as an unknown color, the belly answers in Spanish, so she can say it as it is.
- "Pon el brillo al 30 %", "baja el brillo", "sube el brillo". Without a number, the brightness moves about 25 points from the last level she sent and stays between 1 % and 100 %: at the minimum, "baja el brillo" keeps it at 1 % instead of refusing.
- "¿Cómo está la luz?": she says what she sent last.

### Limits

- **The bulbs' protocol is weak.** FastCon seals a command with the four-byte key repeated over it and has no protection against replays, so someone within Bluetooth range who records one command can work out the key and control the bulbs. That is the bulbs' own protocol and the firmware cannot fix it; what is at risk is the light, nothing else.
- **Nothing confirms the result.** The bulbs do not answer the sender. She answers briefly ("Listo") without repeating that every time; if the head is unplugged or off, the command is lost and nothing tells the belly.
- **The head must be on and joined to the belly.** The light is controlled from the head, at home; the voice server is in the cloud.
- **All bulbs together.** Every command goes to the whole group, the way the app's "all" switch does. Single bulbs, scenes and effects are not offered.
- **"¿Cómo está la luz?" is a memory, not a reading.** The bulbs do not report their state, so the belly remembers its last command since it started. Changes made with the app or a wall switch are not seen.
- **The head forgets the brightness when it restarts.** Until the next brightness command, "enciende la luz" and colors go to full brightness, even if "¿cómo está la luz?" still says the old one.

The belly's log (see [Logs](#logs)) prints `Room light through the head` at boot, `Tool self.light.…` each time Claude uses a light tool, and `Head: light N1,L,…` for each line it sends. The head's log prints `light key loaded` at boot and `sent <command> to all bulbs (seq NN): a bulb echoed it` after each command. The bulbs repeat each command they accept to each other; "no echo heard" means none of them was heard repeating it, which usually means the key is wrong or the bulbs are out of reach.

### Head link light lines

The belly sends the light as one more line type of the [head link](../head/README.md#uart-link), `$N1,L,<command>*XX`:

| Line                          | Meaning                                                   |
| ----------------------------- | --------------------------------------------------------- |
| `$N1,L,on*XX`                 | On, at the last brightness                                |
| `$N1,L,off*XX`                | Off                                                       |
| `$N1,L,bri,<0-100>*XX`        | Brightness in percent; 0 turns the light off              |
| `$N1,L,rgb,<rrggbb>*XX`       | A color, in hexadecimal, at the last brightness           |
| `$N1,L,white,<0-255>,<0-255>*XX` | Warm and cool white channels, at the last brightness   |

## TV

Anduril controls an LG TV with webOS: she turns it off and on, sets the volume, mutes it, opens apps and switches inputs. The belly talks to the TV on your home network with the same local protocol as LG's phone app and Home Assistant's [webOS integration](https://www.home-assistant.io/integrations/webostv) (the [aiowebostv](https://github.com/home-assistant-libs/aiowebostv) library). No LG account and no cloud are involved, except YouTube's own servers when she casts a video (see [YouTube videos](#youtube-videos)). Like the light, it needs your own voice server with its tools on.

### Pair it once

1. Turn the TV on.
2. Say "Hi ESP" and then "configura el televisor". Anduril finds the LG TVs on your network and pairs with yours.
3. The TV shows a request to allow a new device. Accept it with the remote within a minute.

The belly saves the pairing key, the TV's network address for waking it, and a fingerprint of the TV's certificate. It survives restarts and changes of the TV's IP address. "Olvida el televisor" clears it.

To let Anduril turn the TV **on**, enable **Turn on via Wi-Fi** once in the TV's settings. The menu changes between models; on recent ones it is usually under **General → Devices**. Without it she can still turn it off and control it while it is on.

### Use it

- "Apaga el televisor" / "prende el televisor".
- "Sube el volumen", "baja el volumen", "pon el volumen en 15", "silencia el televisor".
- "Abre YouTube", "pon Netflix": any app installed on the TV, by its name.
- "Pon el HDMI 2", or the name you gave the input on the TV ("pon la PlayStation").
- "¿Qué está viendo la tele?": power, volume and the open app.

### YouTube videos

With a YouTube API key on your voice server (see [YouTube search](../server/README.md#youtube-search)), Anduril plays specific videos on the TV:

- "Pon en la tele un video de recetas de arepas": she searches YouTube and plays the first result.
- "El siguiente": the next result of that search, without searching again.
- "Pon el último de ese canal" / "pon otro de ese canal": a new search in the channel of the video that is playing.

The server searches with the official YouTube Data API and tells Claude the top five results (title, channel). The belly then casts the chosen video the way a phone's cast button does. She has no access to your YouTube account: no playlists, no Watch later, no history, no subscriptions. If the TV asks "Who's watching?", answer with the remote.

How the belly casts:

1. It asks the TV's DIAL server (port 36866) for the YouTube app. While the app runs, the answer names its screen. If YouTube is closed, the belly starts it through DIAL (or over the paired connection if DIAL refuses) and waits up to 10 seconds for the screen.
2. It sends that screen to YouTube's Lounge API (`www.youtube.com/api/lounge`) and gets a lounge token for it.
3. It opens a remote-control session as "Andúril" and asks the screen to play the video.

The TV's own launch request with a video id opens YouTube but does not play the video on this TV, which is why the belly casts instead. The Lounge API is the one the YouTube apps use to cast, but Google does not document it, so a change on Google's side can break it. The belly's log prints one line per step with the time since the request, for example `YouTube setPlaylist HTTP 200 (2310 ms)`. It never logs the screen id or the token: anyone with the screen id can send videos to your TV's YouTube app.

### Limits

- **Only while the belly is on and on the same network as the TV.**
- **Turning on depends on the TV.** Wake-on-LAN over Wi-Fi works only with "Turn on via Wi-Fi" enabled, and a TV that has been off for many hours in deep standby may not hear it; then use the remote.
- **She confirms the order, not the result.** Commands run in the background; "¿qué está viendo la tele?" tells you whether the TV answered.
- **A TV in standby counts as off.** Many TVs keep their network on in standby and take the belly's connection without answering it. The belly then reports the TV as off or unreachable and logs `the TV did not answer: it is off or still starting`, not a pairing problem; only a TV that answers no asks you to pair it again.
- **The connection is encrypted and pinned.** The TV uses a self-signed certificate. The belly saves its fingerprint at pairing and refuses any other certificate later, without weakening the check of your voice server's certificate. After a TV update that changes the certificate, pair it again. A TV without the encrypted port is not paired: the pairing key would cross your network in the clear. A TV paired that way by older firmware keeps working until you pair it again.
- **The home network must allow it.** The belly finds the TV with SSDP (UDP 1900), controls it on TCP 3001 (or 3000), and wakes it with a broadcast to UDP 9.

The belly's log prints `WebOsTv: TV …` at boot, `… LG webOS TV(s) on the network` after each search, `Waiting for the owner to accept on the TV` while pairing, and any error the TV returns.

## Music mode

Ask Anduril for a song and she plays it on the TV through YouTube while the head shows its lyrics in time with the song, the line being sung on top and the next one waiting below. When the song ends and YouTube plays another video, she looks up its lyrics too. She knows which song it is because she put it on herself, or because YouTube tells her which video plays next: nothing listens to the music.

- "Pon Despacito", "pon La Bicicleta de Shakira": that song.
- "Pon música de Carlos Vives": a song by that artist.
- "Pon la letra de lo que está sonando": with YouTube already open on the TV, she looks up the lyrics of the video that is playing and of the ones after it.
- "Quita la letra": the song goes on and Anduril's face comes back, also for the videos after it.
- "Para la música": the video stops and Anduril's face comes back.
- "Pasa a la siguiente canción", "pon la anterior": YouTube's own next and previous on the TV, like the buttons on the [home screen](#home-screen). They never search; "el siguiente" after a video search is still the next result of that search.

It needs everything [YouTube videos](#youtube-videos) needs, plus the server's `play_song` plugin (see [Songs with lyrics](../server/README.md#songs-with-lyrics)) and both boards updated. The server finds the song on YouTube and its time-synced lyrics on [LRCLIB](https://lrclib.net), picks the video whose length matches the lyrics, gives the lyrics to the belly, and the belly casts the video. While it plays, the belly keeps the remote-control session it cast with: YouTube tells it when the video plays, pauses, jumps, buffers, shows an ad or changes, and the belly asks where the song is every five seconds. It sends the head the line being sung, 0.4 seconds early so you read it as it is sung, and the line after it. A pause under 1.5 seconds between two lines keeps the last line on screen instead of flashing the note.

When YouTube moves to another video (its autoplay, a video you pick with the remote or from the phone), the belly looks up its lyrics by itself, the way the server does: it asks YouTube's [oEmbed](https://oembed.com) page for the video's title and channel, turns them into artist and song, and asks LRCLIB for the version whose length matches the video's. It keeps following video after video until YouTube closes, "quita la letra", "para la música" or another song she puts on.

The remote-control session can drop (a Wi-Fi hiccup, or YouTube expiring it). When it does, the belly joins the TV's YouTube again by itself, without ever opening the app, and keeps the lyrics: the head shows the note meanwhile, and once back the belly asks where the video is, so the lines catch up and a video that changed meanwhile gets its own lyrics. It tries after 2, 4, 8, 16, 30 and 30 seconds, about two minutes in all, then gives up and the head shows Anduril again; if the TV says YouTube is no longer open, it stops at once. When YouTube reports no video at all (it also does between two videos), the head shows the note while the belly asks the TV whether the app closed: if it did, the lyrics end; if not, she keeps following.

What the head shows:

| On the TV                                             | Head                                       |
| ----------------------------------------------------- | ------------------------------------------ |
| YouTube is still opening the song                     | Anduril                                    |
| Before the first line, between lines, during an ad    | A floating music note, the next line below |
| A line is sung                                        | That line, without Anduril, the next one dimmed below |
| The next line comes due                               | Both slide up; the new next line rises below |
| Paused                                                | The same lines, still                      |
| Another video starts                                  | The note while she looks up its lyrics, then its lines, or Anduril if it has none |
| The connection to YouTube dropped                     | The note while she rejoins, then the lines again |
| The last video ends, YouTube closes                   | Anduril again                              |

Once the song starts, she confirms it in one short sentence and stops listening, as after a goodbye, so the microphone cannot take the music for your voice. The song and its lyrics go on. To change or stop the music, say "Anduril" again; the blue and green dots show while she listens and speaks, and the lyrics stay. If the song is not found, or the belly cannot send it to the TV (not set up, pairing, busy), she keeps listening and says what went wrong. Lines too long for two rows of large letters show in smaller ones.

### Limits

- **Only the song you asked for.** If no video on YouTube is the song or artist she heard, nothing plays: she says she did not find it, names what YouTube offered, and asks what you meant. Asking twice in a row, or Claude calling twice, plays it once. A song without lyrics keeps playing: she says so and does not look for another version.
- **A TV that is off still ends the conversation.** The belly hands the song to the TV and the conversation ends at once; if the TV is off or its YouTube screen dropped the link, nothing plays even though she said it would. Call her again.
- **Only songs with time-synced lyrics on LRCLIB.** Without them the song plays anyway and the head keeps Anduril's face; for a song she put on, she also tells you there are none. Plain lyrics are never shown, because nothing keeps them in step.
- **The video must be the song.** The server prefers the video whose length matches the lyrics, but a music video with a long intro or a different cut can still drift; the official audio usually matches. For the videos after it, the belly cannot choose the video: YouTube did. If no version of the lyrics is within 4 seconds of the video's length, the head keeps Anduril's face.
- **The next video's title must name the song.** The belly reads "Artist - Song (Official Video)" or a channel named after the artist; a title such as "Live at Wembley 1986" finds nothing.
- **YouTube must tell the video's length.** The belly waits up to 10 seconds for it after a new video starts; without it, that video plays without lyrics.
- **"Pon la letra de lo que está sonando" needs YouTube open on the TV.** She does not open it herself: with the app closed the head keeps Anduril's face. While YouTube shows its home screen with no video, the head shows her face too, and the lyrics start with the next video. The lyrics found this way are as good as those for the videos after a song: they depend on the video's title naming the song.
- **A long outage ends the lyrics.** The belly rejoins for about two minutes after the connection drops; if the TV or the network is still gone by then, the head shows Anduril again, and "Pon la letra de lo que está sonando" brings the lyrics back. She rejoins at most 12 times per song and 30 times an hour, and the wait between tries starts over only once YouTube shows the video again, so a TV that keeps refusing is never flooded with requests.
- **Asking for the same video twice casts it once.** A second request for the video she cast in the last 10 seconds is answered as done, so the song does not restart.
- **Ads were not tested.** The owner's account has YouTube Premium. With an ad the head should show the note and pick the song up where it was; ads are not counted as part of the song.
- **"Para la música" is not tested on the TV yet.** It asks YouTube to stop the video through the same remote-control session.
- **The lyrics stay private and out of the repository.** The server and the belly keep them in memory for that song only, and neither logs them or tells Claude what they say. Following the next videos, the belly sends YouTube's oEmbed page the video's id and LRCLIB the artist, song and length, over HTTPS; it logs only HTTP codes and counts, never a title or an artist.
- **Google's remote-control API is undocumented**, as for [YouTube videos](#youtube-videos): a change on Google's side can break the sync.

The belly's log prints `Lyrics armed: N lines` when the server sends them, `Following the song for its lyrics` after the cast, `Head: lyrics line` or `note` as the view changes (never the text), and `Song over: the head shows Anduril again` at the end. For the videos after it, it prints `YouTube moved to another video: looking for its lyrics`, the `Lyrics lookup:` steps with their HTTP codes and counts, and `Lyrics lookup done: N line(s)`. The head's log prints `belly says lyrics on`, `between lines` or `off`.

## Alarms

An alarm is something you would ask her, saved for later: at its time, the belly starts a conversation by itself with your words as the first sentence, and she carries them out as if you had just said them.

### Use it

- **Set one.** "Pon una alarma a las 7 que prenda la tele y ponga música de Carlos Vives", "despiértame a las 6 y media con la luz", "en 20 minutos apaga la tele", "todos los días de lunes a viernes a las 6 prende la luz". She answers when it will ring by the belly's clock, for example "Alarma 1: mañana a las 07:00 (en 8 h 12 min)", and the conversation ends, as after any command. If you do not say what she should do ("pon una alarma en 5 minutos"), she asks first; the belly refuses an alarm whose request is only "Alarma" or its time.
- **Repeat.** Once (the default), every day, Monday to Friday, or on weekends.
- **List them.** "¿Qué alarmas tengo?" She says the belly's time first, then each alarm.
- **Cancel.** "Cancela la alarma de las 7" or "cancela todas las alarmas". On the belly, the bell in the top strip shows the next alarm; tap it and choose **Cancelar alarma**. Alarms are set by voice only.

When one rings, the belly sends the server your words marked as an alarm, and she does it with the usual tools: the light, the TV, a song with its lyrics. An alarm cannot ask Nod, write a note or set another alarm, and saying "Alarma:" aloud does not start one. Update your server before you flash this firmware: an older server drops the alarm. She says what she did in one short sentence and stops listening. An alarm that uses the TV first turns the TV on (Wake-on-LAN, as "Encender" does) and waits up to a minute for it to answer, so a song has a TV to play on.

### The time she uses

Alarms never use the time Claude believes it is. Claude passes what you said (the hour and minutes, "de la mañana" or "de la tarde" if you said it, a day such as "mañana" or "el sábado", or "en 20 minutos"), and the belly works out the moment with its own clock: "a las 7" said at 08:00 is 19:00 today, said at 20:00 it is 07:00 tomorrow.

The belly's clock is the one in the top strip. At boot the voice server's OTA answer gives it the UTC time plus the server's `timezone_offset` (-5 for Colombia), and the belly keeps that local time; it has no time zone of its own. "¿Qué alarmas tengo?" starts with "Son las …", read from that clock, so you can compare it with your phone. Your own server also gives Claude's prompt the same local time; see [The time Claude sees](../server/README.md#the-time-claude-sees).

### Limits

- **Eight alarms**, each with a request of up to 160 characters. They are kept in the belly's NVS, so they survive a restart; a restart of the server or its VM does not touch them.
- **The belly must be on.** If it was off or had no clock yet at an alarm's time, the alarm still rings up to 10 minutes late, and is skipped after that (a repeating alarm then waits for its next day).
- **The server must answer.** She needs the voice server to carry out the request. If the belly cannot start a conversation, it tries three times, 30 seconds apart, then shows the alarm on the screen with a sound. If you are talking to her when it rings, it waits for the conversation to end, up to five minutes.
- **Her own words.** At alarm time Claude reads your request again, so "pon algo tranquilo" may pick a different song than it would now. When she sets the alarm she writes names as they are spelled, not as the microphone heard them ("Su Da Estéreo" is saved as "Soda Stereo"), and at alarm time she never asks: if a song is not found, she plays the closest one.

The belly's log prints `Alarms: Alarm 1 fires: …`, `Text invoke waits for the tool list` while the server reads her tools, `Text invoke: …`, and `Alarm 1 skipped: … s late` for one it missed. `CONFIG_NARSIL_ALARMS` turns alarms on; the bell in the strip needs `CONFIG_NARSIL_GITHUB` too.

## Home screen

The belly's screen is in landscape (800 × 480), with a rail on its left: Anduril's face on top, then the home, GitHub and calendar tabs, and at the bottom a microphone that turns teal while she listens and amber while she speaks. The tabs use the dark forest palette of the owner's anduril-proxy app, with the amber of Anduril's gems for the light. Her face lives on the head now, so the belly no longer shows it.

Home is a touch remote, in large rounded cards:

- **A strip on top** with the last line of the conversation ("Tú: …" or "Anduril: …") and her state (listening, speaking, idle). When you say "Andúril", the screen comes back home. When there is an alarm, an amber bell shows when the next one fires; see [Alarms](#alarms).
- **Luz del cuarto:** a switch to turn it on and off, an arc to drag for the brightness (sent when you lift your finger), − and + in steps of 25 like "baja el brillo", and six colors: blanco cálido, blanco frío (the bulbs' own white channels), rojo, verde, azul and aguamarina. It shows the last command sent, as "¿cómo está la luz?" does: the bulbs never report back, and a change made with the bulbs' own app does not show.
- **Televisor:** Encender (Wake-on-LAN) and Apagar, the volume with − and + in steps of 5, and mute (lit while the TV is muted). The volume and power are what the belly last read from the TV; it reads them again when you come back home, at most every 30 seconds, and after each volume command.
- **YouTube en la TV:** previous and next on the TV's YouTube. They use the remote-control session the lyrics already follow; with none, the first tap joins the open YouTube app once, like "pon la letra de lo que está sonando", so the head also starts showing the lyrics. They never open the app, and a tap that fails is not retried.

Every control calls the same code as its voice tool (`self.light.set`, `self.tv.control`), and the line under its card says how it went: amber "Enviando...", teal "Hecho", or coral "No se pudo:" with the reason, which fades after four seconds. TV buttons wait for the TV to answer, and are greyed out meanwhile.

The cards' text uses the built-in Noto Sans 20 rather than the theme's 30 px font, the big numbers LVGL's built-in Montserrat 48, and the −, + and volume buttons LVGL's symbols in Montserrat 24; `CONFIG_NARSIL_GITHUB` selects both Montserrat sizes. The home, microphone, previous and next icons are drawn by `scripts/narsil_tab_icons.py` along with the tab icons.

## Screens off

After 15 minutes without use the belly turns its backlight off and LVGL stops redrawing; the head goes dark too and stops drawing frames. Wi-Fi, the wake word and the touch keep working.

- **Use** is a touch on the belly, a conversation (connecting, listening or speaking, from the wake word or the belly's **BOOT**), sound the belly is still playing, or a firmware update. Each one starts the 15 minutes again.
- **Lights both screens:** the wake word, a touch on the belly, the belly's **BOOT**, a spoken notification from the server, or the head's **BOOT**. The touch that lights the screen presses nothing: a clear layer takes it until the finger lifts, so the light or TV button under it does not fire.
- **Lyrics** keep the head lit while a song plays on the TV; the belly turns off on its own schedule. When the lyrics end with the belly off, the head goes dark too.
- **Not use:** the GitHub tab refreshing, a new emotion, the TV's or the light's state.

The belly sends the head `$N1,S,off` or `$N1,S,on` on the head link; the head's **BOOT** sends back `$N1,W` (see the [head's README](../head/README.md#uart-link)). If the belly goes quiet while the head is dark, the head comes back dimmed to 20 %, as it does whenever the belly is gone.

`CONFIG_NARSIL_SCREEN_SLEEP` turns this on and `CONFIG_NARSIL_SCREEN_SLEEP_MINUTES` (15) sets the time. The Wi-Fi setup page's sleep group, when set, wins: "dim" there is the minutes before the screens turn off, and the power-off step does nothing on this board. The belly's log prints `ScreenSleep: Screens off` and `Screens on`; the head's prints `belly says screens off` and `belly says screens on`.

## GitHub tab

The GitHub tab lists, on the left, the open pull requests in all the repositories you own, yours and other people's (such as Dependabot's), newest first, each with a dot for its CI: teal when it passed, red when it failed, amber while it runs, grey without CI or when GitHub does not say.

- Tap a pull request to see, on the right, its checks, its last comments and reviews, and whether it can be merged. **Merge** appears when GitHub says it has no conflicts; **Aprobar** and **Pedir cambios** appear only on pull requests that someone else opened, because GitHub does not let an author review their own.
- Every action asks first ("¿Hacer merge de #19 en anduril-bot? CI en verde."). Nothing is merged or reviewed by voice. A merge only goes through if the branch still ends at the commit you were looking at, and branch protection still applies: when either blocks a merge, the screen shows GitHub's reason.
- "¿Cómo van mis PRs?" or "¿pasó el CI?" gets a spoken summary from the `self.github.get_status` tool, which only reads.
- When you say "Andúril", the screen goes back home, where the strip shows the conversation.
- The rotation is LVGL's software rotation (`CONFIG_NARSIL_BELLY_LANDSCAPE`); if the screen shows upside down for the way the belly stands, choose the 270° rotation (`CONFIG_NARSIL_BELLY_ROTATION_270`). Touch follows it.
- The tab icons are generated into `main/narsil/belly_tab_icons.c` by `scripts/narsil_tab_icons.py` (its docstring has the command) from `head/art/anduril-neutral.png` and the Octicons GitHub mark in `main/narsil/icons/`.

The belly asks GitHub every minute while the tab is open and every five minutes otherwise, with one GraphQL request each time, far below GitHub's limit of 5,000 an hour.

### Give the belly a GitHub token once

1. On GitHub, open **Settings → Developer settings → Personal access tokens → Fine-grained tokens → Generate new token**.
2. Resource owner: your account. Repository access: **All repositories**, or the ones you want on the screen. Expiration: as long as you like; the robot stays at home.
3. Repository permissions: **Pull requests: Read and write** and **Contents: Read and write** (merge and reviews need them), **Commit statuses: Read** and **Actions: Read**. Metadata is read-only and added by GitHub. Fine-grained tokens have no **Checks** permission (GitHub gives it only to GitHub Apps), so the tab reads the CI from your GitHub Actions workflow runs and commit statuses instead.
4. Save the token in `%USERPROFILE%\.anduril-secrets\github-token.txt`, outside this repository. **It never goes into the repository, a commit, an issue or a log.**
5. With the belly connected to the PC, run:

   ```powershell
   .\scripts\provision-github-token.ps1 -Port COM5
   ```

   It prints `The belly answered: github token saved.` The belly keeps the token in its NVS and never prints it. `-Erase` removes it.

The token survives restarts and [app-only updates](#flash-the-belly). A full flash of `merged-binary.bin` at `0x0` or an erase clears it: run the script again after one. Without a token, the tab says so.

### Limits

- **Up to 20 pull requests, five comments and 20 checks** per pull request; long titles and comments are cut.
- **CI from GitHub Actions and commit statuses only.** Checks that another app reports (not Actions, not a commit status) cannot be read with a fine-grained token: when GitHub gives no CI state at all, the dot is grey and the detail says "CI sin datos".
- **Text uses the screen's font**, which may lack some characters, such as emoji, in titles.
- **The token is stored without encryption** in the belly's flash. Anyone with the belly and a USB cable could read it; revoke it on GitHub if the belly is lost.

The belly's log prints `GitHub token loaded` at boot, `N open pull request(s)` after each refresh, `Merged #N en owner/repo` after a merge, and a short reason when GitHub refuses something. It never prints the token.

## Calendar tab

The calendar tab shows the month in six weeks, with Colombia's public holidays in red, today ringed in green, and a dot in its calendar's color under each day that has something in one of up to three of your Google calendars.

- Touch a day to see, on the right, its holidays ("Festivo: …") and its events, each with a bar of its calendar's color, its time ("Todo el día", "09:00 - 10:00", "desde 22:00") and its title. Under them, a calendar that could not be downloaded shows why, and the legend names each color.
- The arrows change month; touching a day of the month before or after moves there too. The ↻ button downloads again, at most once a minute.
- Holidays are computed on the belly, with no service: the fixed dates, the Ley Emiliani dates moved to the next Monday, and the dates that follow Easter.
- "¿Qué tengo hoy?", "¿tengo algo el viernes?" or "¿el 8 de diciembre es festivo?" get a spoken answer from the `self.calendar.get_day` tool, which only reads. Say the day as you would: the belly works out the date on its own clock, as it does for [alarms](#alarms), so Claude never guesses it. A weekday that does not match its date ("el martes 14" when the 14th is a Monday) makes her ask again.
- Nothing is created or changed in Google Calendar.

The belly downloads each calendar for the month on screen when you change month, when you open the tab and the last download is over five minutes old, and every 30 minutes while the tab is open. For the voice it also keeps the days from yesterday to a month ahead, downloaded once its clock is set, every hour, after midnight, and five minutes after a failed download.

### Give the belly your calendars once

1. In Google Calendar on the web, open **Settings**, choose the calendar under **Settings for my calendars**, then **Integrate calendar**, and copy its **Secret address in iCal format**. Whoever has that address can read the calendar: **it never goes into the repository, a commit, an issue or a log.** If it leaks, **Reset** next to it makes a new one.
2. Save up to three in `%USERPROFILE%\.anduril-secrets\calendars.json`, outside this repository, each with a name of up to 32 bytes and a color:

   ```json
   [
     { "name": "Personal", "color": "#3F7FBF", "url": "https://calendar.google.com/calendar/ical/.../basic.ics" },
     { "name": "Trabajo", "color": "#E91E63", "url": "https://calendar.google.com/calendar/ical/.../basic.ics" }
   ]
   ```

3. With the belly connected to the PC, run:

   ```powershell
   .\scripts\provision-calendars.ps1 -Port COM5
   ```

   It prints `The belly answered: calendar 1 saved.` for each one, and `calendar 3 erased` for an unused slot. The belly keeps them in its NVS and never prints an address. `-List` shows the stored names and colors; `-Erase` removes all three. Run it again after changing the file.

The calendars survive restarts and [app-only updates](#flash-the-belly). A full flash of `merged-binary.bin` at `0x0` or an erase clears them: run the script again after one. Without calendars, the tab shows only the holidays and says how to add them.

### Limits

- **Up to 200 events per calendar** in each downloaded window; a busier calendar loses its later events there.
- **A calendar's file can be up to 16 MB.** Google sends a calendar's whole history every time, so a large one takes a few seconds per download.
- **Colombia only.** The holidays are Colombia's, and the belly's clock keeps UTC−5, which Colombia uses all year.
- **The voice knows your events from yesterday to about a month ahead**, and in the month on screen; other days get their holidays only. When a calendar could not be downloaded, she says she does not have that day's events rather than calling the day free.
- **Some calendars hide both addresses.** A work or school account can turn off the secret address, and its **Public address in iCal format** answers 404 unless the calendar is made public. The log then shows `Calendar N:` with the 404 and the tab marks that calendar as failed; the others keep working.
- **Text uses the screen's font**, which may lack some characters, such as emoji, in titles.
- **The addresses are stored without encryption** in the belly's flash. Anyone with the belly and a USB cable could read them; reset them in Google Calendar if the belly is lost.

The belly's log prints `Calendar: N calendars configured` at boot, `2026-12: N events` after each download of the month, `Upcoming days: N events` after each download for the voice, and `Calendar N:` with a short reason when one fails. It never prints an address. `CONFIG_NARSIL_CALENDAR` turns the tab and the tool on; it needs `CONFIG_NARSIL_GITHUB`, which owns the rail and the USB console.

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

The app is the same for every wake word: the detector, its phrases, and its threshold live in the `assets` partition, at `0x1000000` on the `esp32-p4-wifi6-touch-lcd-4.3` variant and at `0x800000` on the `p4x` one (see [Memory layout](#memory-layout)). `scripts/narsil_wake_word.py` turns the build's `build/generated_assets.bin` into one image per candidate, so switching candidates only rewrites that partition.

| Image | Model | Phrases | Decoys |
| ----- | ----- | ------- | ------ |
| `build/anduril/anduril-en.bin` | MultiNet7 English | `anduril`, `an do reel`, `ahn doo rill` | `nar sil`, `an do bay`, `an dora`, `android`, `and then`, `hello` |
| `build/anduril/anduril-cn.bin` | MultiNet7 Chinese | `an du li er`, `an du li` | `na er xi er`, `an du bei`, `an duo la`, `an zhuo`, `ni hao`, `hao de` |
| `build/anduril/hiesp.bin` | WakeNet (stock) | Hi ESP | |

MultiNet hands every sound it hears to the closest phrase it knows. With only the Anduril phrases to choose from, words that sound a little like it ("Narsil", "anduve", "Andorra") wake her. The decoys are those words: MultiNet gives them their sounds and they wake nothing.

Both belly variants also set `CONFIG_NARSIL_WAKE_PAUSE`: the belly takes the wake word only if the speech around it has gone on for no more than 3 seconds since the last pause of 0.6 seconds. Say "Anduril" after a moment of silence, alone or followed by the request ("Anduril, pon música"). A TV, or "Anduril" in the middle of a sentence, talks on without a pause and is ignored. The AFE's voice detection measures the speech after echo cancellation, so "Anduril" said over her own voice still wakes her when the echo is cancelled well. `CONFIG_NARSIL_WAKE_PAUSE_MS` and `CONFIG_NARSIL_WAKE_PAUSE_MAX_SPEECH_MS` change the two lengths.

After a [belly build](#build-the-belly), run the script in the same container. It writes the three images with threshold 0.10, the value measured on the belly at 36 dB of microphone gain:

```powershell
docker run --rm -v ${PWD}:/project -w /project espressif/idf:release-v6.1 `
  python scripts/narsil_wake_word.py
```

A lower threshold hears more and wakes by mistake more; a higher one is stricter. `--threshold` and `--out-dir` write another set, for example at 0.20:

```powershell
docker run --rm -v ${PWD}:/project -w /project espressif/idf:release-v6.1 `
  python scripts/narsil_wake_word.py --threshold 0.20 --out-dir build/anduril/threshold-0.20
```

A rebuilt image is not byte-identical to the one on the board: the speech models and the emoji order can differ. To change only the threshold, read the board's partition and patch that copy. The patched image differs from the copy in the threshold and the header checksum, and the copy stays as the way back:

```powershell
& $esptool --port COM5 read-flash 0x1000000 0x520591 build/anduril/assets-board.bin
docker run --rm -v ${PWD}:/project -w /project espressif/idf:release-v6.1 `
  python scripts/narsil_wake_word.py --patch build/anduril/assets-board.bin --threshold 0.10
& $esptool --port COM5 write-flash 0x1000000 build/anduril/assets-board-threshold-0.10.bin
```

`0x520591` is the size of the `anduril-cn` image: the first 12 bytes of the partition hold the entry count, a checksum and the payload length, and the image is 12 bytes plus that length.

The script reads the models from `managed_components/espressif__esp-sr/model`, which the build downloads. Pass `--esp-sr-model-path` when they are somewhere else.

### 1. Keep the board off xiaozhi.me

Without a working server, the belly would talk to xiaozhi.me. A saved OTA URL that leads nowhere stops that, but an earlier answer from xiaozhi.me may have left its MQTT server in the board's settings. Erase the settings partition (this also forgets the Wi-Fi network):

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
& $esptool --port COM5 write-flash 0x1000000 build/anduril/anduril-en.bin
```

On the `p4x` variant, write it at `0x800000` instead.

Open the [logs](#logs). At boot they list the model (`Model 0: mn7_en`) and the phrases. Each detection prints:

```text
Custom wake word detected: command_id=1, string=anduril, prob=0.412345
```

`command_id` is the position of the phrase in the image's **Phrases** cell above, starting at 1, followed by the **Decoys**: in `anduril-en.bin`, 1 is `anduril` and 4 is the decoy `nar sil`. A decoy's detection wakes nothing. When the pause check ignores a detection, the log adds:

```text
Wake word Anduril ignored: 4320 ms of speech without a pause
```

and a detection it takes prints `Wake word Anduril after 960 ms of speech`.

### 3. Test

1. Say "Andúril" 20 times at 1 m and 20 times at 3 m. Note how many are detected and which `command_id` fires.
2. Talk for 10 minutes as usual, in Spanish, to people and to Claude, with the TV on, and say "Narsil", "anduve", and "Andorra". Note every detection, and which ones the pause check ignored. If a decoy takes real "Anduril"s in step 1, remove it from `CANDIDATES` in the script and rebuild.
3. Repeat with `anduril-cn.bin`, and with a lower threshold if the word is missed or a higher one if it wakes by mistake.

### 4. Go back

- Hi ESP: `& $esptool --port COM5 write-flash 0x1000000 build/anduril/hiesp.bin` (`0x800000` on the `p4x` variant).
- OTA URL: erase the settings partition again (step 1) and, in the Wi-Fi page, set your voice server's OTA URL. A blank field means the default server, xiaozhi.me.

### Her answer to the wake word

When the belly hears the wake word, it answers by itself with one of three short replies recorded in Anduril's voice, picked at random: "¿Sí?", "Dime." or "Sssí, aquí estoy." It plays the reply at once, while it connects to the server, and records from the moment the reply ends: what you say while it connects is kept and sent as soon as the server listens, so you do not have to wait for the screen or repeat yourself. The reply itself is never sent. The wake word does not go to the server, so you do not wait for Claude and Fish Audio to answer it. A wake word said while she speaks or listens gets the usual short beep instead: the microphone is already open then, and a spoken reply would reach the recognizer, which once heard it as "Adiós" and ended the conversation.

The replies are Ogg Opus files in `main/narsil/sounds/` (16 kHz, mono), built into the firmware by `CONFIG_NARSIL_WAKE_REPLY`, which both belly variants turn on. Without it the belly sends the wake word to the server, as upstream Xiaozhi does. To change a reply, generate it with the same Fish Audio voice as the server (`reference_id` in its `data/.config.yaml`), trim the silence, convert it, keep the file name and rebuild:

```sh
ffmpeg -i reply.wav -af "silenceremove=start_periods=1:start_threshold=-50dB,areverse,silenceremove=start_periods=1:start_threshold=-50dB,areverse,apad=pad_dur=0.08" -ac 1 -ar 16000 -c:a libopus -b:a 24k -frame_duration 60 -application voip -map_metadata -1 main/narsil/sounds/wake_si.ogg
```

A reply must stay under 1.5 seconds: `scripts/tests/test_narsil_wake_reply.py` checks each file.

### Speaker volume

"Pon el volumen al máximo" sets the belly's volume to 100, which it keeps across restarts; the log prints `Audio codec started, output volume N` at boot. The volume scale runs from −50 dB at 0 to 0 dB at 100, so the stock 70 is 15 dB below the top.

The small speaker was still quiet at 100, so both belly variants also set `CONFIG_NARSIL_BELLY_SPEAKER_BOOST_12`: 12 dB of extra digital gain in the ES8311 DAC at every volume, the most the option offers. The loudest peaks of the voice clip above it. The menu also offers 6 and 9 dB, quieter and cleaner; `CONFIG_NARSIL_BELLY_SPEAKER_BOOST_0` goes back to the board's stock gain.

## Syncing with Xiaozhi

This README lives in `.github/` so that Xiaozhi's own `README.md` stays untouched and merges from upstream stay clean.

Add Xiaozhi as the `upstream` remote once, then merge it whenever you want its changes:

```powershell
git remote add upstream https://github.com/78/xiaozhi-esp32
git fetch upstream
git merge upstream/main
```

Anduril's own changes go in new files or in `head/`, never over an existing board's configuration: Xiaozhi's custom board guide warns that OTA can replace a modified stock board with the official firmware.

The belly builds from `main/boards/waveshare/esp32-p4-wifi6-touch-lcd/narsil.json`, an Anduril-owned copy of the two 4.3-inch variants of that folder's `config.json` that adds `CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM=y`, as Xiaozhi's M5Stack Tab5 already does. Without it, ESP-Hosted cannot allocate its SDIO buffer pool in internal RAM on ESP-IDF 6 and the belly reboots in a loop with `assert failed: sdio_mempool_create`. Being a separate file, it never conflicts with upstream; after a merge, compare it with the 4.3-inch entries in `config.json` and copy over any change.

The belly's side of the head link lives in `main/narsil/`. Three small hooks in Xiaozhi's files turn it on, all behind `CONFIG_NARSIL_HEAD_LINK`, which only `narsil.json` sets: a `Narsil` menu at the end of `main/Kconfig.projbuild`, one `if (CONFIG_NARSIL_HEAD_LINK)` block in `main/CMakeLists.txt`, and the `StartHeadLink()` call in `main/main.cc`. If a merge conflicts there, keep both sides.

## Development

Anduril is open source and contributions are welcome: open an issue or a pull request on [GitHub](https://github.com/davshn/anduril-bot).

The host tests run on the PC, with no board:

```powershell
# Build scripts, the wake word script, both sides of the head link, and the room light's lines and FastCon encoder
docker run --rm -v ${PWD}:/project -w /project espressif/idf:release-v6.1 `
  python3 -m unittest discover -s scripts/tests -v

# The voice server's Claude provider
python -m unittest discover -s server/tests -v
```

The head's animation tests, its art pipeline, and a way to render the animation to a video without the hardware are in [`head/README.md`](../head/README.md).

- `head/`: the head's firmware. `main/anduril.c` composes each frame from the layers in `main/anduril.bin`; `main/link_proto.c` parses the belly's lines and `main/head_link.c` reads them from UART1; `main/main.c` drives the panel; `main/fastcon.c` encodes the bulbs' frames and `main/light.c` sends them over Bluetooth; `main/lyrics_view.c` draws the lyrics with the font in `main/lyrics_font.bin`, which `tools/make-lyrics-font.py` packs.
- `head/art/` and `head/tools/make-anduril.py`: Anduril's two drawings and the script that turns them into `anduril.bin`.
- `main/narsil/`: the belly's side of the head link, the room light (`light_protocol.cc` turns a request into head link lines; `head_light.cc` offers the MCP tools), and the TV (`webos_tv.cc`), with YouTube casting in `youtube_lounge.cc` and the song's lyrics timeline in `lyrics.cc`, and the alarms (`alarm_schedule.cc` resolves times on the belly's clock and keeps the list; `alarms.cc` offers the MCP tools and fires them; `alarm_chip.cc` is the bell in the strip).
- `main/boards/waveshare/esp32-p4-wifi6-touch-lcd/narsil.json`: the belly's build variants.
- `scripts/narsil_wake_word.py`: the "Anduril" wake word images.
- `server/`: the voice server's deploy, its Claude provider, and its tests.
- `concepts/anduril/`: the concept sheets and the original art of her design.

Everything else is Xiaozhi; see its [README](../README.md) and [`AGENTS.md`](../AGENTS.md) before changing shared code.

## Other Narsil projects

Anduril is the desk-bot member of a small family. Each one works on its own.

- **[Narsil](https://github.com/davshn/narsil-pet)**: her sea-serpent sister, a Claude Code mod that lives above the prompt and shows what Claude is doing, with voice, tips, and usage limits.
- **[Narsil Check](https://github.com/davshn/narsil-check)**: a side pane that checks the project you are working on.
- **[Narsil Skin](https://github.com/davshn/narsil-skin)**: color themes and animated wallpapers for the Claude desktop app.
- **[Narsil for Android](https://github.com/davshn/narsil-android)**: `claude.ai` and Narsil's phone alerts in one app.

## License

MIT, like Xiaozhi (see [`LICENSE`](../LICENSE)). In short: you can use, change, and share it freely, as long as the copyright notice goes with it. It comes with no warranty.

Anduril's art was generated with Google Gemini, using Narsil's art as a style reference; where each image comes from is described in [`head/README.md`](../head/README.md).

The GitHub mark on the belly's GitHub tab comes from [Octicons](https://github.com/primer/octicons) (MIT, Copyright GitHub Inc.); its license is in [`main/narsil/icons/LICENSE-octicons`](../main/narsil/icons/LICENSE-octicons).
