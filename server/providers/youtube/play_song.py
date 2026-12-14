import asyncio
import difflib
import json
import re
import time
import unicodedata

import httpx

from config.logger import setup_logging
from core.providers.tools.device_mcp.mcp_handler import call_mcp_tool
from plugins_func.functions.search_youtube import ENDPOINT as SEARCH_ENDPOINT
from plugins_func.functions.search_youtube import describe_error, parse_results
from plugins_func.register import Action, ActionResponse, ToolType, register_function

TAG = __name__
logger = setup_logging()

VIDEOS_ENDPOINT = "https://www.googleapis.com/youtube/v3/videos"
LRCLIB_URL = "https://lrclib.net"
USER_AGENT = "anduril-bot (https://github.com/davshn/anduril-bot)"
MUSIC_CATEGORY = "10"
CANDIDATES = 5
YOUTUBE_TIMEOUT = 8.0
LRCLIB_TIMEOUT = 5.0
LRCLIB_BUDGET = 8.0
PLAY_TIMEOUT = 25
LYRICS_TIMEOUT = 5
MATCH_SECONDS = 2.0
LOOSE_MATCH_SECONDS = 4.0
FIRST_LINE_SPREAD_MS = 1500
MAX_LINES = 400
MAX_LINE_BYTES = 120
MAX_PAYLOAD_BYTES = 16 * 1024
REPEAT_SECONDS = 15.0
SUGGESTIONS = 2
FUZZY_MIN_LENGTH = 5
FUZZY_RATIO = 0.8
GUARD_ATTRIBUTE = "_play_song_guard"

PLAY_SONG_FUNCTION_DESC = {
    "type": "function",
    "function": {
        "name": "play_song",
        "description": (
            "Play a song or music on the owner's TV through YouTube and show its time-synced "
            "lyrics on Anduril's head. Use it for \"pon <canción>\", \"pon música de <artista>\" "
            "and any request for a song; use search_youtube for other videos. Give artist and "
            "track when you know them. Returns what is playing and whether lyrics were found; "
            "it never returns the lyrics. Once a song plays, the conversation ends after your "
            "answer, so do not ask anything. Turn the lyrics off with self_tv_lyrics action off, "
            "stop the music with self_tv_control action stop_youtube."
        ),
        "parameters": {
            "type": "object",
            "properties": {
                "query": {
                    "type": "string",
                    "description": "The song or artist, in the owner's words.",
                },
                "artist": {"type": "string", "description": "The artist, when you know it."},
                "track": {"type": "string", "description": "The song title, when you know it."},
                "lyrics": {
                    "type": "boolean",
                    "description": "false when the owner asks for the music without lyrics.",
                },
            },
            "required": ["query"],
        },
    },
}

NOISE_WORDS = (
    "official",
    "oficial",
    "video",
    "vídeo",
    "videoclip",
    "audio",
    "lyric",
    "lyrics",
    "letra",
    "visualizer",
    "visualiser",
    "remaster",
    "remastered",
    "4k",
    "hd",
    "hq",
    "mv",
    "m/v",
    "feat",
    "ft",
    "with",
    "con",
)
BRACKETS = re.compile(r"[\(\[\{【]([^\)\]\}】]*)[\)\]\}】]")
FEATURING = re.compile(r"\s+(?:feat\.?|ft\.?|featuring|with)\s+.*$", re.IGNORECASE)
SEPARATOR = re.compile(r"\s+[-–—~|]\s+")
CHANNEL_NOISE = re.compile(r"(?:\s*-\s*topic|vevo|\s+official|\s+oficial|\s+music)$", re.IGNORECASE)
CAMEL_BOUNDARY = re.compile(r"(?<=[a-z])(?=[A-Z])")
LRC_TAG =re.compile(r"\[(\d{1,3}):(\d{1,2})(?:[.:](\d{1,3}))?\]")
LRC_OFFSET = re.compile(r"^\[offset:\s*([+-]?\d+)\s*\]\s*$", re.IGNORECASE)
ISO_DURATION = re.compile(r"^P(?:(\d+)D)?T?(?:(\d+)H)?(?:(\d+)M)?(?:(\d+(?:\.\d+)?)S)?$")
STOP_WORDS = frozenset(
    "a al and de del el en la las lo los of para the un una unos unas y pon ponme play musica music cancion song "
    "official oficial video videos videoclip audio lyric lyrics letra".split()
)
TYPOGRAPHY = str.maketrans({"’": "'", "‘": "'", "´": "'", "“": '"', "”": '"', "–": "-", "—": "-", "…": "..."})


def _is_noise(segment):
    words = re.findall(r"[\w/]+", segment.lower())
    return bool(words) and any(word in NOISE_WORDS for word in words)


def _tidy(text):
    text = re.sub(r"#\S+", "", text)
    text = re.sub(r"\s+", " ", text).strip(" -–—|~:\"'")
    return text.strip()


def clean_title(title, channel=""):
    """Artist and track from a YouTube title such as "Artist - Song (Official Video) [4K]"."""
    text = BRACKETS.sub(lambda m: " " if _is_noise(m.group(1)) else m.group(0), title or "")
    parts = SEPARATOR.split(text, maxsplit=1)
    if len(parts) == 2 and _tidy(parts[0]) and _tidy(parts[1]):
        artist, track = parts
        track = SEPARATOR.split(track)[0]
    else:
        artist, track = CHANNEL_NOISE.sub("", channel or "").strip(), text
    artist = _tidy(FEATURING.sub("", _tidy(artist)))
    track = _tidy(FEATURING.sub("", _tidy(track)))
    return artist, track


def parse_iso_duration(value):
    match = ISO_DURATION.match(value or "")
    if not match or not any(match.groups()):
        return None
    days, hours, minutes, seconds = match.groups()
    return int(days or 0) * 86400 + int(hours or 0) * 3600 + int(minutes or 0) * 60 + float(seconds or 0)


def parse_lrc(text):
    """Timed lines of an LRC text as (milliseconds, text), sorted; [offset:] applied."""
    offset = 0
    lines = []
    for raw in (text or "").splitlines():
        offset_match = LRC_OFFSET.match(raw.strip())
        if offset_match:
            offset = int(offset_match.group(1))
            continue
        stamps = []
        rest = raw.strip()
        while True:
            match = LRC_TAG.match(rest)
            if not match:
                break
            minutes, seconds, fraction = match.groups()
            fraction_ms = int((fraction or "0").ljust(3, "0")[:3])
            stamps.append((int(minutes) * 60 + int(seconds)) * 1000 + fraction_ms)
            rest = rest[match.end() :].strip()
        lines.extend((stamp, rest) for stamp in stamps)
    lines = [(max(0, stamp - offset), line) for stamp, line in lines]
    return sorted(lines, key=lambda item: item[0])


def clean_line(text):
    text = unicodedata.normalize("NFC", text.translate(TYPOGRAPHY))
    text = "".join(c if c.isprintable() else " " for c in text)
    text = re.sub(r"\s+", " ", text).strip()
    encoded = text.encode("utf-8")
    if len(encoded) > MAX_LINE_BYTES:
        text = encoded[:MAX_LINE_BYTES].decode("utf-8", "ignore").rstrip()
    return text


def compact_lyrics(lines):
    """The belly's format: one "<ms>\\t<text>" per line; an empty text clears the head."""
    out = []
    size = 0
    previous = None
    for stamp, text in lines[:MAX_LINES]:
        row = f"{stamp}\t{clean_line(text)}\n"
        if row.split("\t", 1)[1] == previous:
            continue
        if size + len(row.encode("utf-8")) > MAX_PAYLOAD_BYTES:
            break
        out.append(row)
        size += len(row.encode("utf-8"))
        previous = row.split("\t", 1)[1]
    return "".join(out)


def first_line_ms(entry):
    """When the first sung line of an entry starts, or None without one."""
    return next((stamp for stamp, text in parse_lrc(entry.get("lrc")) if text.strip()), None)


def pick_version(entries):
    """Among versions of the same length, the one whose first sung line starts when most of
    them agree (within FIRST_LINE_SPREAD_MS); a tie keeps their order."""
    starts = [first_line_ms(entry) for entry in entries]

    def agreeing(i):
        if starts[i] is None:
            return 0
        return sum(1 for start in starts if start is not None and abs(start - starts[i]) <= FIRST_LINE_SPREAD_MS)

    return entries[max(range(len(entries)), key=lambda i: (agreeing(i), -i))]


def words(text):
    folded = unicodedata.normalize("NFKD", text or "").casefold()
    return re.findall(r"\w+", "".join(c for c in folded if not unicodedata.combining(c)))


def significant(text):
    found = words(text)
    return [w for w in found if w not in STOP_WORDS] or found


def word_found(word, found):
    """True when `word` is in `found`, or, for a word of FUZZY_MIN_LENGTH letters or more, when a
    word there differs from it only as speech recognition tends to ("amerikana", "americana")."""
    if word in found:
        return True
    if len(word) < FUZZY_MIN_LENGTH:
        return False
    return any(
        len(other) >= FUZZY_MIN_LENGTH and difflib.SequenceMatcher(None, word, other).ratio() >= FUZZY_RATIO
        for other in found
    )


def all_found(needed, found, fuzzy):
    if not fuzzy:
        return set(needed) <= found
    return all(word_found(word, found) for word in needed)


def eligible(videos, entries, query, artist, track):
    """Videos worth playing: those whose title and channel hold every significant word of the
    asked song, each allowing for a misheard letter or two, or every word of the asked artist,
    exactly, or whose length matches a lyrics entry with the asked track name. The artist stays
    exact so a channel with a similar word never passes for another artist."""
    by_artist = bool(artist) and not track
    needed = significant(artist if by_artist else track or query)
    wanted_artist = set(significant(artist)) if artist else None
    out = []
    for video in videos:
        channel = CAMEL_BOUNDARY.sub(" ", CHANNEL_NOISE.sub("", video["channel"] or ""))
        found = set(words(f"{video['title']} {channel}"))
        if all_found(needed, found, not by_artist) or (wanted_artist and all_found(wanted_artist, found, False)):
            out.append(video)
        elif not by_artist and video.get("duration") is not None and any(
            significant(e.get("track")) == needed and abs(e["duration"] - video["duration"]) <= LOOSE_MATCH_SECONDS
            for e in entries
        ):
            out.append(video)
    return out


def choose(videos, entries):
    """The first video, in search order, with synced lyrics within MATCH_SECONDS of its length.

    Without one, the first video with lyrics within LOOSE_MATCH_SECONDS; without that, the
    first video and no lyrics. Several entries of that length pick one with pick_version."""
    for limit in (MATCH_SECONDS, LOOSE_MATCH_SECONDS):
        for video in videos:
            if video.get("duration") is None:
                continue
            near = [e for e in entries if abs(e["duration"] - video["duration"]) <= limit]
            if near:
                return video, pick_version(near)
    return (videos[0] if videos else None), None


def _synced(items):
    entries = []
    for item in items if isinstance(items, list) else [items]:
        if isinstance(item, dict) and item.get("syncedLyrics") and isinstance(item.get("duration"), (int, float)):
            entries.append({"id": item.get("id"), "track": item.get("trackName"), "duration": float(item["duration"]), "lrc": item["syncedLyrics"]})
    return entries


async def find_videos(client, api_key, query):
    headers = {"X-Goog-Api-Key": api_key, "Accept": "application/json"}
    params = {
        "part": "snippet",
        "type": "video",
        "q": query,
        "maxResults": CANDIDATES,
        "videoCategoryId": MUSIC_CATEGORY,
        "relevanceLanguage": "es",
    }
    response = await client.get(SEARCH_ENDPOINT, params=params, headers=headers)
    data = response.json()
    if response.status_code != 200:
        return None, describe_error(response.status_code, data)
    videos = parse_results(data)
    if not videos:
        return [], None
    details = await client.get(
        VIDEOS_ENDPOINT,
        params={"part": "contentDetails", "id": ",".join(v["id"] for v in videos)},
        headers=headers,
    )
    durations = {}
    if details.status_code == 200:
        for item in details.json().get("items", []):
            durations[item.get("id")] = parse_iso_duration(item.get("contentDetails", {}).get("duration"))
    for video in videos:
        video["duration"] = durations.get(video["id"])
    return videos, None


async def find_lyrics(client, artist, track, duration):
    headers = {"User-Agent": USER_AGENT, "Accept": "application/json"}
    entries = []
    requests = []
    if artist and track and duration:
        requests.append(("/api/get", {"artist_name": artist, "track_name": track, "duration": round(duration)}))
    if track:
        params = {"track_name": track}
        if artist:
            params["artist_name"] = artist
        requests.append(("/api/search", params))
    requests.append(("/api/search", {"q": f"{artist} {track}".strip()}))
    deadline = time.monotonic() + LRCLIB_BUDGET
    for path, params in requests:
        left = deadline - time.monotonic()
        if left <= 0:
            break
        try:
            response = await client.get(
                LRCLIB_URL + path, params=params, headers=headers, timeout=min(LRCLIB_TIMEOUT, left)
            )
            data = response.json() if response.status_code == 200 else None
        except (httpx.HTTPError, ValueError) as error:
            logger.bind(tag=TAG).error(f"LRCLIB failed: {type(error).__name__}")
            continue
        found = _synced(data)
        entries.extend(e for e in found if e["id"] not in {x["id"] for x in entries})
        if duration and any(abs(e["duration"] - duration) <= MATCH_SECONDS for e in entries):
            break
    return entries


async def _device(conn, tool, arguments, timeout):
    client = getattr(conn, "mcp_client", None)
    if not client or not client.has_tool(tool):
        return None
    return await call_mcp_tool(conn, client, tool, json.dumps(arguments, ensure_ascii=False), timeout=timeout)


def _answer(text):
    return ActionResponse(Action.REQLLM, text, None)


async def _lyrics(client_factory, videos, artist, track, lyrics):
    """Synced lyrics entries for the first video, by the asked artist and track or its title."""
    if not lyrics:
        return []
    guess_artist, guess_track = clean_title(videos[0]["title"], videos[0]["channel"])
    try:
        async with client_factory(timeout=httpx.Timeout(LRCLIB_TIMEOUT, connect=3.0)) as client:
            return await find_lyrics(client, artist or guess_artist, track or guess_track, videos[0].get("duration"))
    except (httpx.HTTPError, ValueError) as error:
        logger.bind(tag=TAG).error(f"LRCLIB failed: {type(error).__name__}")
        return []


async def play(conn, config, query, artist="", track="", lyrics=True, client_factory=httpx.AsyncClient):
    api_key = str(config.get("api_key") or "").strip()
    if not api_key:
        return _answer("No YouTube API key is set on the server (plugins.search_youtube.api_key).")
    query = (query or "").strip()
    artist = (artist or "").strip()
    track = (track or "").strip()
    if not (query or track):
        return _answer("Say which song to play.")
    started = time.monotonic()
    first_search = f"{artist} {track}".strip() if track else query
    attempts = [(first_search, artist, track)]
    if track and query and words(query) != words(first_search):
        # The model's artist and track can be wrong where the owner's own words are not.
        attempts.append((query, "", ""))
    suggestions = None
    videos, entries, playable = [], [], []
    for number, (search_text, wanted_artist, wanted_track) in enumerate(attempts):
        try:
            async with client_factory(timeout=httpx.Timeout(YOUTUBE_TIMEOUT, connect=4.0)) as client:
                videos, error = await find_videos(client, api_key, search_text)
        except (httpx.HTTPError, ValueError) as failure:
            logger.bind(tag=TAG).error(f"Song search failed: {type(failure).__name__}")
            if number == 0:
                return _answer("YouTube did not answer; try again in a moment.")
            break
        if error:
            if number == 0:
                return _answer(error)
            break
        if not videos:
            continue
        if suggestions is None:
            suggestions = [video["title"] for video in videos[:SUGGESTIONS]]
        entries = await _lyrics(client_factory, videos, wanted_artist, wanted_track, lyrics)
        playable = eligible(videos, entries, query, wanted_artist, wanted_track)
        if playable:
            break
    if suggestions is None:
        return _answer(f"No song found on YouTube for \"{query or track}\".")
    if not playable:
        logger.bind(tag=TAG).info(
            f"Song: {len(videos)} video(s), {len(entries)} synced lyric(s), not found after "
            f"{len(attempts)} search(es), {round((time.monotonic() - started) * 1000)} ms"
        )
        return _answer(
            json.dumps({"found": False, "asked": query or track, "suggestions": suggestions}, ensure_ascii=False)
        )
    video, entry = choose(playable, entries)
    payload = compact_lyrics(parse_lrc(entry["lrc"])) if entry else ""
    lyrics_state = "synced" if payload else ("none" if lyrics else "off")
    logger.bind(tag=TAG).info(
        f"Song: {len(videos)} video(s), {len(entries)} synced lyric(s), lyrics {lyrics_state}, "
        f"{round((time.monotonic() - started) * 1000)} ms"
    )

    note = ""
    try:
        loaded = await _device(
            conn,
            "self_tv_lyrics",
            {"action": "load", "video_id": video["id"], "lines": payload} if payload else {"action": "off"},
            LYRICS_TIMEOUT,
        )
        if loaded is None and payload:
            note = "The belly's firmware cannot show lyrics yet."
    except Exception as error:
        logger.bind(tag=TAG).error(f"Loading lyrics failed: {type(error).__name__}")
        note = "The head could not get the lyrics."
    try:
        played = await _device(
            conn, "self_tv_control", {"action": "play_youtube", "value": video["id"]}, PLAY_TIMEOUT
        )
    except Exception as error:
        logger.bind(tag=TAG).error(f"Playing the song failed: {type(error).__name__}")
        return _answer("The TV did not start the song; try again in a moment.")
    if played is None:
        return _answer("The belly cannot cast to the TV (no self.tv.control tool).")

    answer = {
        "playing": video["title"],
        "channel": video["channel"],
        "video_id": video["id"],
        "tv": played,
        "lyrics": lyrics_state if not note else "none",
    }
    if note:
        answer["note"] = note
    return _answer(json.dumps(answer, ensure_ascii=False))


def is_playing(response):
    """True when the belly accepted the cast: the answer names what is playing."""
    try:
        answer = json.loads(response.result)
    except (TypeError, ValueError):
        return False
    return isinstance(answer, dict) and "playing" in answer


@register_function("play_song", PLAY_SONG_FUNCTION_DESC, ToolType.SYSTEM_CTL)
async def play_song(conn, query=None, artist="", track="", lyrics=True):
    config = conn.config.get("plugins", {}).get("search_youtube", {}) or {}
    if isinstance(lyrics, str):
        lyrics = lyrics.strip().lower() not in ("false", "0", "no")
    guard = getattr(conn, GUARD_ATTRIBUTE, None)
    if guard is None:
        guard = {"lock": asyncio.Lock(), "key": None, "at": 0.0, "answer": None}
        setattr(conn, GUARD_ATTRIBUTE, guard)
    key = (tuple(words(query)), tuple(words(artist)), tuple(words(track)), bool(lyrics))
    waited = guard["lock"].locked()
    async with guard["lock"]:
        recent = guard["answer"] is not None and time.monotonic() - guard["at"] <= REPEAT_SECONDS
        if recent and (waited or guard["key"] == key):
            response = guard["answer"]
        else:
            response = await play(conn, config, query, artist, track, bool(lyrics))
            if str(response.result).startswith("{"):
                guard.update(key=key, at=time.monotonic(), answer=response)
            else:
                guard.update(key=None, answer=None)
        if is_playing(response):
            conn.close_after_chat = True
        return response
