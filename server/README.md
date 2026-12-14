# Anduril's voice server on Oracle Cloud

The belly records, compresses and plays; the listening, thinking and speaking happen on a server. This folder runs [xinnan-tech/xiaozhi-esp32-server](https://github.com/xinnan-tech/xiaozhi-esp32-server) in its minimal mode on an Oracle Cloud Always Free VM, so the belly answers with your PC off.

| Step               | Provider                                  | Account you need                                |
| ------------------ | ----------------------------------------- | ----------------------------------------------- |
| Speech recognition | `GroqASR` (`whisper-large-v3-turbo`, Spanish), through `providers/groq/groq.py` | Groq, free tier                                 |
| Language model     | Claude Haiku 5.5, through `providers/claude/claude.py` | Claude Console organization, linked to the Max plan's API credits |
| Speech synthesis   | Fish Audio `s3-pro-free`, through `providers/fishaudio/fishaudio.py` | Fish Audio, API key                 |

Nothing in this folder holds a secret. Keys, the path secret and the server's signing key live only on the VM, in `server.env` and `data/.config.yaml`, which `.gitignore` keeps out of the repository.

## How it is protected

The server's README says it has not passed a network security assessment, and its authentication alone does not keep strangers out: with `server.auth.enabled: true`, the WebSocket requires a signed token, but the image's OTA endpoint hands that token to anyone who asks for it (`core/api/ota_handler.py`). So the server never faces the internet directly, and the `Dockerfile` adds a device list on top.

- **One open port.** Caddy is the only container that publishes a port, 443. The voice server publishes none; Caddy reaches it on the Compose network.
- **A path secret.** Caddy answers only under `https://<domain>/<path secret>/`, strips the secret, and forwards `/xiaozhi/ota/` and `/xiaozhi/v1/` to the server. Every other path gets 404. The secret lives in the belly's NVS (inside the OTA URL you type in the portal) and on the VM.
- **Tokens.** `server.auth` stays on with a fixed `auth_key`, so every WebSocket needs the token the OTA answer gave the belly. `allowed_devices` is empty: a device listed there skips the token check, and the default list holds a made-up MAC that anyone could claim. Tokens last a year (`expire_seconds`); the belly gets a new one each time it boots.
- **A device list.** The path secret travels in every URL, so it is not the only key. `server.auth.devices` maps each belly's `device-id` (its MAC) to its `client-id`, a random UUID the belly keeps in its NVS and sends as a header, never in a URL. The OTA endpoint answers 404 to any other pair, so it gives it no token, and the WebSocket refuses it even with a token that is still valid. With an empty list, nobody gets in. A listed device holds at most two connections: a third closes the oldest. See [List the belly](#list-the-belly). A server set up before this lets nobody in until you list the belly: pull, `docker compose up -d --build`, then follow that step.
- **No text without a voice.** A device can send a sentence as text instead of audio (`listen` with `state: detect`). The server takes that text only when it is one of its `wakeup_words` or an alarm, which the belly marks with `"source": "alarm"` (older firmware starts the text with `Alarma:`); any other text is dropped and logged as `Text without audio dropped`.
- **Alarms are the belly's, and limited.** Only that message starts an alarm turn: a sentence you say aloud loses a leading "Alarma:" before Claude reads it, so nobody near the microphone can skip Claude's questions with it. Once an alarm fires, Claude does not get `nod_ask`, `notes_append` or `self_alarm_set` for the rest of that conversation, and a call to one of them is refused. Rebuild the server before you flash a belly that marks its alarms: an older server drops them.
- **Tool results are data.** What a tool returns can hold text written by anyone: a page Nod read, a note, a video title. Every result Claude reads starts with a line saying it is data and not the owner speaking, and the prompt forbids calling `nod_ask`, `notes_append` or `self_alarm_set` because a tool result says so. This lowers the risk of an instruction hidden in that text; it does not remove it, so connect to Nod only the apps the voice needs.
- **Only the belly's own tools.** A device can announce tools. The server lists only those named `self.*`, so a device cannot replace a server tool such as `notes_read`, and it cuts their descriptions at 2,000 characters. Others are logged as `Device tool refused`.
- **Containers.** No container can gain privileges (`no-new-privileges`). The voice server keeps two capabilities, to write the files in `data/` and `notes/` that your user owns, and Caddy keeps one, to listen on port 443. The server image is pinned by digest and its Debian packages are upgraded at build time; to move to a new image version, change the tag and the digest together.
- **TLS.** Caddy gets a Let's Encrypt certificate through the TLS-ALPN challenge on port 443, so port 80 stays closed. The belly validates it with ESP-IDF's certificate bundle; Xiaozhi's firmware accepts `https://` OTA URLs and `wss://` WebSocket URLs (`main/ota.cc`, `docs/ota.md`).
- **Firewall.** Oracle's security list allows only TCP 22 and 443. On the VM, Oracle's Ubuntu images ship iptables rules that reject inbound traffic other than SSH (`sudo iptables -L INPUT` shows them); Docker publishes 443 through its own chains, so that list needs no new rule. Keep SSH on keys only: `sudo sshd -T | grep passwordauthentication` must print `no`.

- **Logs.** Treat `docker compose logs` as secret. The voice server logs every connection's headers, with the token and the `client-id` replaced by `***`, but it logs the `client-id` of a device it refuses, so you can list it; and Caddy's error log can show a request's path, secret included, for example when the server is restarting. Caddy keeps no access log. Both containers rotate their logs at 10 MB, three files each.

If the path secret leaks, change it in `server.env` and in `server.websocket`, restart, and type the new OTA URL on the belly. A new `auth_key` invalidates every token at once.

## What leaves the VM

| What                                | Goes to                       |
| ----------------------------------- | ----------------------------- |
| Your voice, as audio                | Groq (`api.groq.com`)         |
| What you said, as text, and history | Anthropic (`api.anthropic.com`) |
| Anduril's answers, as text          | Fish Audio (`api.fish.audio`) |
| The words of a YouTube search       | Google (`www.googleapis.com`), only with a YouTube key |
| The artist and title of a song you ask for | LRCLIB (`lrclib.net`), for its lyrics |
| Your profile, and the notes she searches or reads | Anthropic (`api.anthropic.com`), in the prompt and the tools' answers |
| The notes folder, both ways | Your private GitHub repository, only with the [notes](#memory) set up |

The audio between the belly and the VM now crosses the internet, inside TLS.

One thing does not leave, on purpose. The server's prompt template asks for the device's city and weather; to fill them, it would send the belly's public IP (your home's, which Caddy forwards) to `whois.pconline.com.cn` and the city to QWeather. On a LAN the IP is private and the lookup is skipped; behind Caddy it is not. So the `Dockerfile` builds `narsil-prompt.txt`, the image's own `agent-base-prompt.txt` without those two lines and the rules that refer to them, and `prompt_template` selects it. The build fails if a newer image changes those lines. Groq's [data page](https://console.groq.com/docs/your-data) says it "does not retain customer data for inference requests" by default, and keeps logs for "up to 30 days" only for reliability and abuse monitoring.

## The accounts

### Oracle Cloud

- **Shape.** `VM.Standard.A1.Flex` (Arm), 2 OCPUs and 12 GB, Ubuntu 24.04 (aarch64). Oracle's [Always Free resources](https://docs.oracle.com/en-us/iaas/Content/FreeTier/freetier_topic-Always_Free_Resources.htm) page gives "the first 1,500 OCPU hours and 9,000 GB hours per month for free", "equivalent to 2 OCPUs and 12 GB of memory", plus 200 GB of boot and block volume and 10 TB of outbound data a month. The server's images are built for `linux/arm64`.
- **Home region.** Always Free instances exist only in your home region, which you pick at sign-up. If it answers "out of host capacity", the same page calls it "a temporary lack of Always Free shapes": try another availability domain or try later.
- **Idle reclamation.** The same page says idle Always Free instances "may be reclaimed": during 7 days, 95th-percentile CPU under 20 %, network under 20 % and memory under 20 %. A voice server for one bot is idle like that. The owner chose to upgrade the account to Pay As You Go, which keeps Always Free resources free; set a budget alert so anything above the free limits is noticed.
- **Card.** Oracle's [Free Tier page](https://docs.oracle.com/en-us/iaas/Content/FreeTier/freetier.htm): "most users need a mobile phone number and a credit card", and "Your credit card will not be charged unless you upgrade your account."

### Groq, for speech recognition

`GroqASR` sends each sentence you say to Groq's OpenAI-compatible endpoint, `https://api.groq.com/openai/v1/audio/transcriptions`, with `whisper-large-v3-turbo`, a multilingual model.

- Groq's [rate limits page](https://console.groq.com/docs/rate-limits) shows 20 requests a minute, 2,000 a day and 7,200 audio seconds an hour for `whisper-large-v3-turbo`, far more than one bot uses; your organization's exact free-plan values are at [console.groq.com/settings/limits](https://console.groq.com/settings/limits).
- Groq's [billing FAQ](https://console.groq.com/docs/billing-faqs) asks for a payment method only "to upgrade from the Free tier to the Developer tier".
- On the paid tier it costs $0.04 per hour of audio, with a minimum of 10 seconds per request ([speech-to-text docs](https://console.groq.com/docs/speech-to-text)).

Create the key at [console.groq.com/keys](https://console.groq.com/keys) and put it in `ASR.GroqASR.api_key`.

The server's own `GroqASR` (`core/providers/asr/openai.py` in the image) sends only the model, so Whisper guesses the language of every sentence. Groq's [speech-to-text docs](https://console.groq.com/docs/speech-to-text) say that "supplying the input language in ISO-639-1 format will improve accuracy and latency". So `providers/groq/groq.py`, mounted into the image as the `groq` ASR type, extends that provider to send `language` too, and the example config sets `type: groq` and `language: es`. Without `language`, it sends none, like the original.

To check which language the server sends, without printing the rest of the log (it holds the belly's token):

```sh
docker compose logs xiaozhi-esp32-server 2>&1 | grep -F "ASR language"
```

It prints `ASR language: es`, or `ASR language: auto` when `language` is not set. No line means `type: groq` is missing and the original provider is running.

The original provider also waits for Groq's answer on the server's only event loop, with no time limit, so while it waits the server answers nothing else: no WebSocket messages from the belly, no OTA requests. A request that hangs would freeze the server for good. The `groq` type sends the request from a worker thread and gives up when connecting, or waiting for any data from Groq, takes more than 15 seconds; then it logs `Speech recognition failed` and the sentence counts as silence. Groq's docs give `whisper-large-v3-turbo` a real-time speed factor of 216, so a 30-second sentence takes well under a second, and 15 seconds leaves room for a slow moment at Groq. To change it, add `timeout: <seconds>` under `ASR.GroqASR` in `data/.config.yaml`.

The Claude API cannot do this step: Anthropic's [models overview](https://platform.claude.com/docs/en/about-claude/models/overview) lists "text and image input, text output" for all current models, and no audio input.

### Without any speech account: Vosk on the VM

`VoskASR` recognizes speech on the VM itself, so your voice never leaves it. The server's image already includes `vosk`. [Vosk's model list](https://alphacephei.com/vosk/models) has two Spanish models (Apache 2.0):

| Model                     | Size  | Word error rate (cv / mtedx / mls) | Memory                                 |
| ------------------------- | ----- | ---------------------------------- | -------------------------------------- |
| `vosk-model-small-es-0.42` | 39 MB | 16.02 / 16.72 / 11.21              | About 300 MB, per Vosk's general note  |
| `vosk-model-es-0.42`       | 1.4 GB | 7.50 / 10.05 / 5.84               | Big models "require up to 16Gb"        |

The small model fits easily (the whole server measured about 250 MB with it loaded, on a PC) and misses about one word in six; Whisper on Groq is more accurate. The big model may not fit beside the server in 12 GB. Vosk's output has no punctuation. To switch:

```sh
cd ~/anduril-bot/server
curl -fLO https://alphacephei.com/vosk/models/vosk-model-small-es-0.42.zip
unzip vosk-model-small-es-0.42.zip -d models/vosk && rm vosk-model-small-es-0.42.zip
```

Then set `selected_module.ASR: VoskASR` in `data/.config.yaml` (its `model_path` is already there) and run `docker compose restart xiaozhi-esp32-server`.

### Anthropic, for Claude

The provider calls the Claude API with an API key from a [Claude Console](https://platform.claude.com/) organization. A Claude subscription is not an API key, but a Max plan comes with API credits: Anthropic's [Monthly API credits for Max, Ultra, and Team plans](https://support.claude.com/en/articles/17154008-monthly-api-credits-for-max-ultra-and-team-plans) gives Max "$100" a month for "any available Claude model on the Claude Platform", after "seven days on the plan". They do not roll over, and "usage is never charged to your Claude plan".

1. On claude.ai, open **Settings → Billing**, and in the **API credits** section select **Link organization**. Pick an organization or create one, review the terms, and link it.
2. In the Claude Console, in that organization, create a key at [Settings → API keys](https://platform.claude.com/settings/keys), named for where it lives, such as `anduril-bot-oracle`.
3. Put the key in `LLM.ClaudeLLM.api_key`.

Do not buy credits or turn on auto-reload in that organization. Then the month's $100 is a hard cap: once it is spent, "API requests stop until your next monthly credits arrive", and Anduril answers with the server's error phrase until the next billing cycle.

The model is `claude-haiku-5-5` with `effort: medium`, Haiku 5.5's default. `effort` sets how much work Claude puts into each answer; at `low` she often missed what the owner meant in a conversation and in songs or alarms, so `medium` trades a little speed for that. `effort` sits in `output_config`; Haiku 4.5 rejects it, Haiku 5.5 takes `low` to `max`. At $0.10 per million input tokens and $0.50 per million output tokens, a turn costs a small fraction of a cent, so $100 a month is far more than a desk bot spends. Claude Opus 5.5 (`claude-opus-5-5`, $4 and $20) is the workshop's choice in guide 5 and the one-line alternative: set `model_name: claude-opus-5-5`, `fallbacks: default`, which lets the API retry a refused answer on another model in the same call (beta `server-side-fallback-2026-07-01`), and delete the `thinking` line, because Opus 5.5 rejects `thinking: disabled`. Haiku has no server-side fallback, so it keeps `fallbacks: none`.

`thinking: disabled` turns off Claude's hidden reasoning. Haiku 5.5 accepts it at `effort: high` or below, and it matters for the belly's tools: the API asks for every reasoning block to be sent back unchanged with the tool results, and only while everything sent before it is unchanged, but the server rewrites the history between calls (the time in the prompt, its own example turns). Without reasoning there is nothing to send back, so the light tools never hit that error. It also makes her start speaking sooner. Check Anthropic's [pricing page](https://platform.claude.com/docs/en/about-claude/pricing) before relying on these prices.

### Fish Audio, for the voice

`providers/fishaudio/fishaudio.py` sends each sentence of Anduril's answer to Fish Audio's cloud, `https://api.fish.audio/v1/tts`, and gets WAV audio back. The server's own `fishspeech` provider speaks the same protocol but never sends the `model` header, which is where Fish picks the model; this provider sends it, so the model is one line of config. Compose mounts the file into the image as a new TTS type, `fishaudio`, beside the server's own.

1. Create an API key in your Fish Audio account and put it in `TTS.FishAudio.api_key`. Fish bills the API separately from its app plans, with pay-as-you-go credit.
2. Pick a voice in Fish Audio's voice library, or clone your own, and put its id (a 32-character hex string) in `TTS.FishAudio.reference_id`.

`model: s3-pro-free` costs nothing under fair-use limits. To pay for `s3-pro`, the model Fish recommends, set `model: s3-pro`; its [pricing](https://docs.fish.audio/developer-guide/models-pricing/pricing-and-rate-limits) is $15 per million UTF-8 bytes of text, a few dollars a month for short answers. `language: es-MX` only changes how Fish reads numbers and symbols aloud, for example `$300` as pesos. If Fish answers with an error, the server retries the sentence up to five times and logs `Fish Audio TTS failed: HTTP <code>`.

On a VM set up before this provider, `data/.config.yaml` has no `FishAudio` block: copy it from `config.example.yaml` and set `selected_module.TTS: FishAudio`. `EdgeTTS` stays configured, so `selected_module.TTS: EdgeTTS` brings back the free Microsoft voice that needs no account.

## Deploy

You need a domain or subdomain you control, here the made-up `voice.example.com`.

1. **Create the VM.** In the Oracle console, create an instance with the `VM.Standard.A1.Flex` shape, 2 OCPUs and 12 GB, the Canonical Ubuntu 24.04 aarch64 image, a public IPv4 address, and your SSH public key.
2. **Open 443.** In the VM's subnet, open its security list and add an ingress rule: source `0.0.0.0/0`, TCP, destination port 443. Leave the existing rule for port 22.
3. **Point the domain.** At your DNS provider, add an `A` record from `voice.example.com` to the VM's public IP. Wait until `nslookup voice.example.com` returns it.
4. **Copy this folder and prepare the VM.**

   ```powershell
   ssh ubuntu@<vm-ip> "git clone https://github.com/davshn/anduril-bot.git"
   ssh ubuntu@<vm-ip> "sh anduril-bot/server/setup-vm.sh"
   ```

   The script installs Docker from Docker's own repository and creates `server.env` and `data/.config.yaml` from the examples, with mode 600, a fresh path secret in both and a fresh `auth_key`. It never overwrites them, and it stops if a `CHANGE-ME` placeholder is left. Log out and back in once, so your user can run `docker`.

5. **Fill in the rest on the VM.** With `nano`, in `~/anduril-bot/server`:
   - `server.env`: your domain as `BOT_DOMAIN`, and an email for Let's Encrypt as `ACME_EMAIL`.
   - `data/.config.yaml`: your domain in `server.websocket` (in place of `voice.example.com`), your `timezone_offset`, the Groq key, the Anthropic key, and the Fish Audio key and voice id. Outside UTC−5, also change `TZ` in `docker-compose.yml` (see [The time Claude sees](#the-time-claude-sees)).

6. **Start it.**

   ```sh
   cd ~/anduril-bot/server
   docker compose up -d --build
   docker compose logs -f
   ```

   Caddy reports `certificate obtained successfully`, and the server reports `初始化组件: llm成功 ClaudeLLM` ("component initialized: llm succeeded").

7. **Point the belly at it.** `grep BOT_PATH_SECRET server.env` prints the path secret; the OTA URL is `https://voice.example.com/<path secret>/xiaozhi/ota/`. A browser gets 404 there, as on every other path: the endpoint answers only a listed belly. If the belly already has your Wi-Fi, press its BOOT button while it is still starting up to enter Wi-Fi setup. Join `Xiaozhi-XXXX`, open `http://192.168.4.1`, and in the **Advanced** tab type the OTA URL. Save; the belly restarts.
8. <a id="list-the-belly"></a>**List the belly.** The server refuses it the first time and logs the pair it sent:

   ```sh
   docker compose logs xiaozhi-esp32-server 2>&1 | grep -F "device not listed"
   ```

   Check that the `device-id` is your belly's MAC, then put the pair in `data/.config.yaml` under `server.auth.devices`, in place of the empty `{}`, and restart with `docker compose up -d`. Restart the belly too.

   ```yaml
   server:
     auth:
       devices:
         "aa:bb:cc:dd:ee:ff": 00000000-0000-0000-0000-000000000000
   ```

   The `client-id` is now a key: anyone with it, the MAC and the path secret can talk as you. Erasing the belly's NVS makes a new one, which you list the same way.
9. **Talk.** Say "Hi ESP" and ask "¿quién eres?". `docker compose logs -f xiaozhi-esp32-server` shows the belly connecting, the recognized text, and the answer.

### Ending a conversation

After each answer Anduril keeps listening until one of these happens:

- **You say goodbye.** "Chao", "chau", "adiós", "hasta luego", "nos vemos", "deja de escuchar" or "salir", said alone, end the conversation at once. The server compares the whole sentence with `exit_commands` after removing punctuation and spaces, so "chao, Anduril" is not a goodbye. The comparison is exact: capitals, accents and the Spanish "¡" count, so `exit_commands` lists each phrase as the recognizer may write it, without spaces (`hastaluego`).
- **You press BOOT.** While she listens, one press ends the conversation. While she speaks, the first press interrupts her and a second one ends it.
- **Nobody speaks for 45 seconds.** `close_connection_no_voice_time` counts from the last time the server heard your voice, so the time she spends thinking and answering counts too. When it runs out she says goodbye, as `end_prompt` asks, and the conversation ends.
- **She puts on a song.** Once the belly accepts the song's cast, she confirms what is playing in one short sentence and the conversation ends, as after a goodbye, so the microphone cannot take the music for your voice. The song and its lyrics go on. See [Songs with lyrics](#songs-with-lyrics).
- **She carries out a command.** When one of the belly's tools changes something and the belly answers without an error, she confirms it in one short sentence and the conversation ends the same way: the light (`self_light_set`, steps such as "sube el brillo" included), every `self_tv_control` action (power, volume, mute, apps, inputs, a video, stop, next and previous), the lyrics off or following (`self_tv_lyrics` `off` and `follow`), forgetting the TV (`self_tv_setup` `forget`), setting or cancelling an alarm (`self_alarm_set`, `self_alarm_cancel`), and the belly's own speaker volume, screen brightness and theme. Reads and questions keep her listening: the light's, the TV's and the belly's status, the list of alarms, GitHub, a YouTube search, a photo or a web search, and listing or pairing the TV, which needs your answer or the TV's remote. A command the belly refuses keeps her listening so you can try again, and so does a turn where one command works and another fails. A goodbye said before the commands is never cancelled; in the rare turn where a command works, then a goodbye or a song comes, then another command fails, she keeps listening until the 45 seconds run out. Like songs, TV commands end the conversation once the belly queues them, before the TV answers, so a TV that is off still ends it; call her again.

Then the belly goes back to waiting for the wake word.

With tools on (next section), the server also gives Claude its built-in `handle_exit_intent` tool, so a longer goodbye such as "chao, Anduril, gracias" can end the conversation too, when Claude reads it as one.

The belly's tools run in upstream's device tool executor (`core/providers/tools/device_mcp/mcp_executor.py`), outside this repository. The Dockerfile copies `providers/chat_end/chat_end.py` next to it and wraps the executor's `execute`, so each result passes through `after_device_tool`, which sets `close_after_chat` as `handle_exit_intent` does. The image build fails if upstream changes that file so the wrap no longer fits. The prompt tells Claude to confirm a command in one short sentence and ask nothing.

### The belly's tools, such as the room light

The belly offers tools to the model over MCP: its volume and screen brightness and, on Anduril's build, the room light (see [Room light](../.github/README.md#room-light)). The server passes them to Claude only with `selected_module.Intent: function_call`. With `nointent` Claude never sees them.

- `providers/claude/claude.py` turns the server's OpenAI-style tool list into Claude's `tools`, sends tool calls and their results back as `tool_use` and `tool_result` blocks, and streams the tool arguments as Claude writes them. The server's own `direct_answer` tool, which it adds to every turn, then reaches the voice as it is written.
- `Intent.function_call.functions` loads one extra server plugin, this folder's `search_youtube` (see [YouTube search](#youtube-search)). The server always adds `handle_exit_intent` and `get_lunar`. Its default list would add the weather, news and web search, which send your location and questions to third-party services.
- `tool_call_timeout` (top level, 30 s by default) is how long the server waits for a tool's answer.
- A tool that fails goes back to Claude, which tells you in Spanish. Upstream would speak the failure's text as it is, often a Chinese sentence such as `工具 self_tv_control 不存在` (that tool does not exist yet). The Dockerfile copies `providers/tool_errors/tool_errors.py` next to upstream's tool handler and wraps `handle_llm_function_call`, so an `ERROR` or `NOTFOUND` becomes a tool result for Claude, with known Chinese messages explained in English. It also makes upstream read a belly error from the result's `content` text, where the belly puts it, so Claude hears the belly's own reason, such as "Esa hora ya pasó hoy.". The image build fails if upstream changes those lines.

The server also adds a few example turns in Chinese to show Claude how to use `direct_answer`; Anduril's prompt keeps her answers in Spanish.

The image's prompt template tells Claude to call a tool only when the request "clearly matches" it and names Home Assistant tools for devices, which this server does not have. With it, Claude answered "configura la luz" by asking which lights instead of using the belly's tools. So the `Dockerfile` also rewrites that template's tool rules in `narsil-prompt.txt`: the room light maps to `self_light_*`, the TV to `self_tv_*`, there is exactly one of each, "configura" the TV means its setup tool with action `list`, and the light needs no setup. A pull and `docker compose up -d --build` apply it; `data/.config.yaml` does not change.

To turn the tools on in a server set up before them, add to `data/.config.yaml`:

```yaml
selected_module:
  Intent: function_call

Intent:
  function_call:
    type: function_call
    functions:
      - search_youtube
```

and `thinking: disabled` under `LLM.ClaudeLLM`. `selected_module` already exists in that file: change its `Intent` line instead of adding a second block. Then pull and restart, as in [Updating](#updating).

To follow a tool from the belly to Claude and back, without the lines that carry tokens:

```sh
docker compose logs xiaozhi-esp32-server 2>&1 | grep -E "intent成功|客户端设备支持的工具数量|当前支持的函数列表|Claude tools|Claude calls|发送客户端mcp工具调用请求|LLM 处理出错|工具调用超时或异常"
```

| Line | Meaning |
| --- | --- |
| `初始化组件: intent成功 function_call` | At start: tools are on. `nointent` means the `Intent` change is missing. |
| `客户端设备支持的工具数量: N` | The belly connected and sent N tools (one line per page of its list). |
| `当前支持的函数列表: [...]` | Every tool the server can use for this belly; it must name `self_light_set`, `self_light_get_status`, `self_tv_control`… |
| `Claude tools (N): …` | One line per question: the tools sent to Claude with it. |
| `Claude calls self_light_set` | Claude chose a tool. |
| `发送客户端mcp工具调用请求: self.light.set，参数: {…}` | The server passed the call to the belly ("sending the client's MCP tool call"). |
| `LLM 处理出错` / `工具调用超时或异常` | The request to Claude failed, or the belly did not answer a tool call in time. |

### YouTube search

"Pon en la tele un video de …" needs two tools: the server's `search_youtube`, in `providers/youtube/search_youtube.py` and mounted into the image as a server plugin, searches the official [YouTube Data API v3](https://developers.google.com/youtube/v3/docs/search/list) and gives Claude the top five videos (id, title, channel); then the belly's `self.tv.control` with action `play_youtube` casts the chosen id to the TV's YouTube app (see [YouTube videos](../.github/README.md#youtube-videos)). Without a key the search answers that none is set, and everything else works as before.

The key needs a Google account and no card:

1. Open the [Google Cloud console](https://console.cloud.google.com/) and create a project, for example `anduril-youtube`.
2. In **APIs & Services → Library**, find **YouTube Data API v3** and select **Enable**.
3. In **APIs & Services → Credentials**, select **Create credentials → API key**.
4. Edit the new key. Under **API restrictions**, choose **Restrict key** and tick only **YouTube Data API v3**. Under **Application restrictions**, choose **IP addresses** and add the VM's public IP. Save.

Put the key on the VM, in `~/anduril-bot/server/data/.config.yaml`, never in the repository:

```yaml
plugins:
  search_youtube:
    api_key: <your key>
```

If the file already has a `plugins:` block, add `search_youtube` under it instead of a second block. A server set up before this also needs `search_youtube` in its function list, as in the block above. Then pull and rebuild, as in [Updating](#updating): the new plugin comes with the pull, and `docker compose up -d --build` mounts it.

The plugin sends the key in the `X-Goog-Api-Key` header, so it never appears in a URL or a log line, and logs only how many videos it found. `max_results` (5, at most 10) and `timeout` (10 seconds) under `plugins.search_youtube` change its defaults.

- **Quota.** A project gets 10,000 units a day and each search costs 100, so about 100 searches a day; "el siguiente" uses the results Claude already has and costs nothing. When it runs out, Anduril says so until the quota resets at midnight Pacific time.
- **No account.** The key reads public YouTube data only: Anduril cannot see your playlists, Watch later, history or subscriptions.
- **The TV decides the rest.** The video opens like a link sent from LG's phone app; if the TV asks who is watching or whether to play it, answer with the remote.

To see whether searches work, without the lines that carry tokens:

```sh
docker compose logs xiaozhi-esp32-server 2>&1 | grep -F "YouTube search"
```

It prints `YouTube search: 5 result(s)` for each search, or `YouTube search failed: HTTP 403` and the reason Anduril gives aloud.

### Songs with lyrics

"Pon Despacito", "pon música de Carlos Vives": Claude calls this folder's `play_song` plugin (`providers/youtube/play_song.py`, mounted like `search_youtube` and using its key). It needs the same YouTube key and the belly's `self.tv.lyrics` tool (see [Music mode](../.github/README.md#music-mode)).

1. It searches YouTube's Music category for the song (artist and title when Claude knows them) and asks YouTube for the length of the top five videos.
2. It turns the first title into artist and song ("Artist - Song (Official Video) [4K]" gives "Artist" and "Song"; a title without a dash takes the artist from the channel, without "VEVO" or "- Topic") and asks [LRCLIB](https://lrclib.net), a free lyrics database with no key, for time-synced lyrics: first the exact song and length, then a search.
3. It plays a video only if its title or channel holds the song's name, or the artist when Claude gave one (so a Spanish title for an English song still plays the right artist), or if its length matches a synced version of the lyrics whose track name is the asked one. Accents, case, punctuation and words like "de", "la", "official" or "video" are ignored, and channels such as "TaylorSwiftVEVO" or "Artist - Topic" are read as the artist's name. A word of five letters or more also matches one that differs from it by a letter or two, as speech recognition tends to ("amerikana" matches "americana", 80 % alike or more); shorter words must match exactly, so "amar" never plays "Amor", and so must the artist's name, so a channel with a similar word never passes for another artist. A request with only a name, like "música para estudiar", still needs that name in the title or channel. Among those, it plays the first whose length is within 2 seconds of a synced version of the lyrics, or within 4 seconds if none is; otherwise the first one, without lyrics. A music video with a long intro has a different length from the song, so this keeps the lyrics in step. Among versions of that length it takes the one whose first sung line starts within 1.5 seconds of the most others, since a version that starts its lines late is usually the odd one out.
4. When Claude gave a song title and no video fits, it searches once more with your own words, the `query` Claude passes, and steps 2 and 3 run again on those results, now needing the significant words you said. Claude's artist or title can be wrong where your words are not.
5. It sends the lyrics to the belly, which keeps them in memory only, then asks the belly to cast the video.

When no video fits (a misheard name), nothing plays and Claude gets `{"found": false, "asked": ..., "suggestions": [two top titles]}`; the prompt tells it to say the song was not found, mention the suggestions and ask what you meant, never to play something else. A second `play_song` that arrives while one is running, or within 15 seconds with the same request (the model has called it twice within a second), waits and returns the first answer without searching or casting again; each connection has its own guard. "Pon la letra de lo que está sonando" calls `self_tv_lyrics` with action `follow`, so the belly finds the lyrics of the video already playing (see [Music mode](../.github/README.md#music-mode)). Claude may call `play_song` only once per turn: when it answers lyrics `"none"`, it says the song has no lyrics and keeps it playing instead of trying another version. When the belly accepts the cast, `play_song` sets the connection's `close_after_chat`, the flag the built-in `handle_exit_intent` sets for a goodbye, so the server closes the conversation right after her spoken answer; the prompt tells Claude to confirm in one short sentence and ask nothing. A song not found, a missing key, a YouTube error or the belly refusing the cast (the TV not set up, pairing or busy) keeps her listening, and she says what went wrong. The belly accepts the cast before the TV plays it, so a TV that is off or a YouTube screen that dropped its link still ends the conversation: she says the song is playing and nothing plays; call her again. The Dockerfile's prompt carries these rules and its build fails if they are missing.

Claude gets back only what is playing and whether lyrics were found, never the lyrics themselves. Without synced lyrics, the head shows Anduril's face and she says there are none; plain lyrics are never shown, because nothing can keep them in step with the song. The plugin logs only counts and times, for example `Song: 5 video(s), 3 synced lyric(s), lyrics synced, 1450 ms`. For the videos YouTube plays after the song, the belly asks LRCLIB itself with the same rules; the server is not involved (see [Music mode](../.github/README.md#music-mode)).

A server set up before this needs `play_song` under `Intent.function_call.functions`, below `search_youtube`. A song costs 101 quota units (a search and a length lookup), so about 99 songs a day; one found only on the second search costs 202.

### Alarms

The alarms live on the belly, not here (see [Alarms](../.github/README.md#alarms)): the server cannot reach the belly between conversations, and the light and the TV are on the home network. The belly offers `self.alarm.set`, `self.alarm.list` and `self.alarm.cancel` like its other tools, and the `Dockerfile`'s prompt maps "pon una alarma", "despiértame a las 7…" and "a las 6 prende la luz" to `self_alarm_set`, with the time as the owner said it, never one Claude works out.

When an alarm rings, the belly opens a conversation and sends `{"type": "listen", "state": "detect", "text": "<request>", "source": "alarm"}`, the message a wake word sends plus its source; the server writes `Alarma: ` before the request. It sends it once the server has read the belly's tools on that connection (upstream answers `initialize`, waits a second, then reads them page by page), or after 8 seconds, so Claude can call `self_tv_control` from the first sentence; sent earlier, those tools did not exist yet. Text that is not one of the server's `wakeup_words` goes to `startToChat` as the owner's sentence (`core/handle/textHandler/listenMessageHandler.py` in the image), so Claude answers it with the usual tools: `play_song`, `self_tv_control`, `self_light_set`. The prompt tells Claude that a sentence starting with "Alarma:" comes from the belly, to carry it out at once, greet the owner as fits the prompt's current time and ask nothing (a song `play_song` does not find is retried once with its closest suggestion); when the alarm is set, Claude writes the request with names spelled right, not as speech recognition heard them, and when you did not say what the alarm should do (a sentence cut in two, such as "pon una alarma en 5 minutos"), it asks first. The belly refuses a request that is only "Alarma" or its time, and the refusal keeps the conversation open for your answer. After the command, `chat_end` closes the conversation as usual. Nothing else changes on the server, and `data/.config.yaml` needs nothing new: pull and `docker compose up -d --build`.

To see alarms in the server's log, without the lines that carry tokens:

```sh
docker compose logs xiaozhi-esp32-server 2>&1 | grep -E "Claude calls self_alarm|Alarma:"
```

`Claude calls self_alarm_set` is an alarm being set; `大模型收到用户消息: Alarma: …` ("the model received the user's message") is one ringing.

### Memory

A conversation ends when you say goodbye, after 45 seconds of silence or after a command, and the server forgets it. Three memories carry what matters to the next one:

- **The conversation before, for a few minutes.** When a conversation closes, its last 12 lines, yours and hers, are kept for 20 minutes, so "mejor a las 8" right after setting an alarm, or "súbele" after a song, still makes sense when you call her again. The next conversation reads them in the `<memory>` section, under a heading that says they are history and not new requests, and the prompt tells Claude to read them, with the earlier turns of the conversation, to work out what "esa", "la otra" or "cámbiala" means; to change an alarm it lists the alarms, cancels the old one and sets the new one. A short conversation in between, such as calling her and saying nothing, adds its lines instead of replacing the ones before; after 20 minutes without a conversation they are left out. A line the belly sent when an alarm rang is kept as `Alarma que sonó: …`, so it is never read as you asking for it again. Each line is cut at 300 characters. They live on the VM only, in `data/.narsil-recent.json` (mode 600), one entry per device; Claude reads them as part of the prompt. `recent_minutes` and `recent_lines` under `Memory.NarsilProfile` change the window and the number of lines; `recent_minutes: 0` turns it off. A server set up before this keeps the defaults without them.

- **A short profile of you.** When a conversation closes, Claude rewrites a profile of at most 1,500 characters, in Spanish: who you are, your preferences, one line per active project, what is pending. It skips commands already carried out and never keeps passwords or card numbers. The next conversation reads it in the prompt's `<memory>` section. It lives on the VM only, in `data/.narsil-memory.json` (mode 600), one entry per device; delete that file to make her forget. Each save first copies the file to `data/.narsil-memory.json.1`, and a rewrite that drops more than half of a profile of 200 characters or more is refused (`Profile memory kept: the new one lost more than half of it`), so one conversation cannot wipe it. To shorten it on purpose, edit the file. This is the `mem_profile` provider (`providers/memory/mem_profile.py`), a Spanish rewrite of the image's `mem_local_short`. It costs one more Claude call per conversation.
- **Your notes, in Obsidian.** Anduril keeps one note per project or topic in the `Anduril` folder of an [Obsidian](https://obsidian.md) vault that is also a private GitHub repository. She calls `notes_search` and `notes_read` before answering about one of your projects, and `notes_append` when you say "recuerda que…" or tell her lasting news about a project. `notes_append` only adds a dated line, `- 2026-12-10: …`, or creates the note; it never changes or deletes what is written, so you can edit those notes freely. She sees only `.md` files inside that folder: she skips hidden folders such as `.obsidian` and never follows a link out of it. A line holds up to 500 characters, a note up to 200 KB, and she reads the start and the newest lines of a long note. Each search or read adds about a second before she answers.

The notes reach the VM through `notes-sync` (`notes-sync.sh`), a small container of its own that runs only with the `notes` Compose profile. Every 2 minutes it commits what Anduril wrote, rebases it on your changes from GitHub and pushes. If Git cannot merge your changes and hers, every note you both changed keeps your version and hers is saved next to it as `<note> (conflicto Anduril <date> <time>).md`; her other notes stay as she left them, and a note you deleted stays deleted. While she writes a note the sync waits, and she waits for the sync, through a lock in the repository's `.git` folder, so no line she reported as saved is lost. It reaches GitHub with a deploy key that opens only that repository and that the voice server never sees, and it trusts only GitHub's published host keys (`notes-sync.known_hosts`). Without the repository, the notes tools answer that the notes are not set up, and the profile still works.

To set it up:

1. **Create the repository.** On GitHub, create an empty private repository, here `anduril-notes`.
2. **Make it your vault.** Install Obsidian, which is free, and Git for Windows. Clone the repository, for example into `Documents\anduril-notes`, and in Obsidian choose **Open folder as vault**. In **Settings → Community plugins**, turn them on, then browse for **Git**, install and enable it. In its settings, turn on automatic commit-and-sync every few minutes and pull on startup, so your edits reach GitHub and hers reach you.
3. **Give the VM a deploy key.** On the VM:

   ```sh
   cd ~/anduril-bot/server
   ssh-keygen -t ed25519 -N "" -C anduril-notes -f notes-key
   chmod 600 notes-key
   cat notes-key.pub
   ```

   In the repository's **Settings → Deploy keys**, add that public key and tick **Allow write access**. `notes-key` is a secret: it stays on the VM and is never committed (`.gitignore`).
4. **Point Compose at it.** In `~/anduril-bot/server`, create `.env` with your repository's SSH address and the profile, then an empty `notes` folder:

   ```sh
   printf 'NOTES_REPO=git@github.com:<you>/anduril-notes.git\nCOMPOSE_PROFILES=notes\n' > .env
   mkdir -p notes
   ```

5. **Copy the settings.** Into `data/.config.yaml`, copy from `config.example.yaml`: `Memory: NarsilProfile` under `selected_module`, the `Memory` block, `notes` under `plugins`, and `notes_search`, `notes_read` and `notes_append` under `Intent.function_call.functions`.
6. **Start it.** `docker compose up -d --build`. `docker compose logs notes-sync` says `cloned the notes repository`, and `docker compose logs xiaozhi-esp32-server | grep -F "Profile memory saved"` shows the profile's size after a conversation, never its text.

Then try "Andúril, recuerda que mi robot usa un ESP32-P4": a few minutes later Obsidian shows the line in a note in the `Anduril` folder.

### The time Claude sees

Two clocks come from the VM, and both must be in your time zone:

- **The belly's clock.** At boot the OTA answer gives the belly the VM's UTC time plus `server.timezone_offset` (hours), and the belly shows and uses that local time; it has no time zone of its own.
- **The time in Claude's prompt.** The server fills the prompt's time and date with the container's local time (`core/utils/current_time.py` in the image). A container is in UTC unless told otherwise, so without `TZ` Claude believed it was 5 hours later than it was in Colombia.

So `docker-compose.yml` sets `TZ: "<-05>5"` for the voice server: a fixed UTC−5 offset written as POSIX asks (the name in angle brackets, then the hours *west* of UTC), which needs no time-zone database in the image. It must say the same as `timezone_offset: -5`; `server/tests/test_time_zone.py` checks both. For another place, change both: UTC+1 is `timezone_offset: 1` and `TZ: "<+01>-1"`. The server's log timestamps follow `TZ` too.

### Updating

```sh
cd ~/anduril-bot && git pull
cd server && docker compose up -d --build
```

Your `server.env` and `data/` are not tracked, so a pull leaves them alone, and a new setting in `config.example.yaml` reaches the VM only when you add it to `data/.config.yaml` yourself. For example, a server set up before Spanish was pinned needs `type: groq` and `language: es` under `ASR.GroqASR`, a server set up with `effort: low` keeps it until you change it to `effort: medium` under `LLM.ClaudeLLM`, and a server set up before Anduril had her own prompt still speaks as Narsil: copy `prompt`, `end_prompt`, `close_connection_no_voice_time` and `exit_commands` from `config.example.yaml` into `data/.config.yaml`, since `setup-vm.sh` never overwrites it, and run `docker compose restart xiaozhi-esp32-server`. Before moving to a newer server image in the `Dockerfile`, read its `config.yaml` for new settings, as the server's deployment guide asks.

## Nod beside the bot

[Nod](https://nod.n8n.io/) can run on the same VM, behind this Caddy, on its own subdomain. Nod's own HTTPS profile would publish ports 80 and 443, which Caddy already holds, so it stays off and Caddy forwards to Nod instead.

1. **DNS.** Point an A record, such as `nod.example.com`, at the VM's public IP. Caddy gets its certificate through the same TLS-ALPN challenge, on port 443.
2. **Nod.** Follow Nod's [self-host guide](https://nod.n8n.io/docs/deploy/self-host/) from source with the Compose project named `nod`, so its server container is `nod-server-1` and its network `nod_outbound`, and with `NOD_PUBLIC_URL=https://nod.example.com` in its `.env`:

   ```sh
   git clone --depth 1 https://github.com/n8n-io/nod.git ~/nod
   cd ~/nod/deployment/self-host
   COMPOSE_PROJECT_NAME=nod sh setup.sh
   ```

   Its `NOD_AUTH_TOKEN`, in that `.env`, is the only key to the web app, and it opens everything Nod can reach: keep it in a password manager. Leave `NOD_BIND_ADDRESS` on loopback.
3. **Caddy.** Add `NOD_DOMAIN=nod.example.com` to `server.env`, then load the override that joins Caddy to Nod's network and mounts `sites/nod.caddy`:

   ```sh
   cd ~/anduril-bot/server
   echo "COMPOSE_FILE=docker-compose.yml:docker-compose.nod.yml" >> .env
   docker compose up -d
   ```

   Without the override, the `import` at the end of the `Caddyfile` matches no file and Caddy serves only the bot. Start Nod before the override: Compose refuses to start Caddy while `nod_outbound` does not exist.

Nod's containers cap their own memory at about 7 GB together. To keep the voice server first in line for the two OCPUs without capping Nod, give Nod's `server`, `browser` and `workspace` services `cpu_shares: 512` in a Compose file passed after its own; the bot keeps Docker's default of 1024, so the shares matter only while both are busy.

### Ask Nod from the bot

The bot hands Nod what needs the web, the owner's connected apps or a longer task ("investiga…", "averigua…", "revisa mi correo…") without the owner naming Nod. It also hands Nod the owner's to-dos ("anota una tarea…", "agrega a la lista de la casa…", "marca como hecha…"): Nod keeps them in Anduril, the owner's own or in a shared list, through the Obsidian vault. `nod_ask` sends the request to a bot of its own in Nod, so voice requests stay out of the owner's main chat, and waits about `wait_seconds` (10 by default, 25 at most) for the answer. When Nod needs longer, or its answer cannot be read, the bot says it is on it and follows Nod in the background instead of sending the request twice:

- While the conversation is open, it keeps the conversation alive for up to `follow_seconds` (180 by default) and tells the answer as soon as it arrives, after the bot stops speaking. The device shows that turn as a message starting with `[Aviso de Nod]`.
- If the conversation has ended, it keeps following for up to `pending_seconds` (900 by default) and saves the answer in `data/.nod-pending.json`; the profile memory hands it to the bot at the start of the next conversation on the device that asked, once, as Nod's answer rather than an order from the owner.
- `nod_last_reply` still reads Nod's latest answer on request.

When Nod waits for an approval or a choice, the bot tells the owner to answer it in the Nod app. The follow-up starts the turn through the voice server's own `startToChat`, which is internal to the server image, so check it after updating that image too. The tools use the HTTP API of Nod's own web app, which Nod does not document as public, so check them after updating Nod.

The override above also joins the voice server to `nod_outbound`, where only Nod's server and Caddy sit, so the bot reaches `http://nod-server-1:4310` without leaving the VM. Nod accepts only the `Host` of its `NOD_PUBLIC_URL`, which the `host` setting sends.

1. Create the bot in Nod once, with the token from Nod's `.env`, and note the `id` it answers:

   ```sh
   TOKEN=$(sed -n 's/^NOD_AUTH_TOKEN=//p' ~/nod/deployment/self-host/.env)
   curl -s -X POST https://nod.example.com/api/bots \
     -H "Authorization: Bearer $TOKEN" -H "Content-Type: application/json" \
     -d '{"name":"Anduril"}'
   ```

2. Fill in `plugins.nod` in `data/.config.yaml`, keep that file readable only by its owner (`chmod 600`), and add `nod_ask` and `nod_last_reply` to `Intent.function_call.functions`:

   ```yaml
   plugins:
     nod:
       url: http://nod-server-1:4310
       host: nod.example.com
       token: <NOD_AUTH_TOKEN>
       bot_id: <the bot's id>
       wait_seconds: 10
       follow_seconds: 180
       pending_seconds: 900
   ```

3. Restart the voice server: `docker compose up -d --force-recreate xiaozhi-esp32-server`.

Without a token or a bot, both tools answer that Nod is not set up. The token opens everything Nod can reach, and the bot never logs it or the questions.

## Test locally

On a PC with Docker, Caddy's internal certificate authority stands in for Let's Encrypt:

```powershell
cd server
Copy-Item server.env.example server.env
New-Item -ItemType Directory -Force data, models/vosk | Out-Null
Copy-Item config.example.yaml data/.config.yaml
Add-Content server.env "CADDY_TLS=internal"
(Get-Content server.env) -replace "voice.example.com", "localhost" | Set-Content server.env
$env:HTTPS_PORT = "8443"
docker compose up -d --build
curl.exe -k -X POST -H "device-id: aa:bb:cc:dd:ee:ff" -H "client-id: local-test" https://localhost:8443/CHANGE-ME-run-openssl-rand-hex-24/xiaozhi/ota/
```

It answers 404 and the server logs `OTA refused, device not listed`, because the example config lists no device. List that pair under `server.auth.devices` in `data/.config.yaml`, run `docker compose restart xiaozhi-esp32-server`, and the same request answers with the `wss://` address and a token. The server starts without real keys; only a conversation needs them. `docker compose down` stops it.

## Host tests

The Claude, Groq and Fish Audio providers' request logic, including Claude's tool calls, the YouTube search (its request, recorded-format answers and errors), the device list, the text guard and the device tool filter, the data mark on tool results, the owner's profile and notes tools, the notes sync (against local Git repositories, where Git and a POSIX shell exist), and the exit phrases, silence timeout and tool settings in `config.example.yaml`, have unit tests that need no SDK, no server image and no key:

```sh
python -m unittest discover -s server/tests -v
```

## Home automation

The room light is controlled from the belly, on the home network, as one of its tools: the VM never reaches into your home. The server's `mcp_endpoint` setting and Home Assistant plugin are not set up here; a Home Assistant instance at home would need its own way to be reached from the VM, such as an outbound tunnel.
