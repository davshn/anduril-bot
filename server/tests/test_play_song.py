import asyncio
import importlib.util
import json
import sys
import types
import unittest
from pathlib import Path

PROVIDERS = Path(__file__).resolve().parents[1] / "providers" / "youtube"
API_KEY = "AIza-EXAMPLE-not-a-real-key"

# Made-up lyrics: never real song text in tests or fixtures.
FAKE_LRC = "\n".join(
    [
        "[ar: Banda Inventada]",
        "[ti: Canción de Prueba]",
        "[00:01.50]",
        "[00:02.00]Primera línea de prueba",
        "[00:05.25][01:05.25]Coro que se repite, ñandú",
        "[00:09.123]Tercera línea “con comillas” – y guion…",
        "[00:12]",
    ]
)

SEARCH = {
    "items": [
        {
            "id": {"kind": "youtube#video", "videoId": "vidLongIntro"},
            "snippet": {"title": "Banda Inventada - Canción de Prueba (Official Video) [4K]", "channelTitle": "BandaInventadaVEVO", "channelId": "UCa"},
        },
        {
            "id": {"kind": "youtube#video", "videoId": "vidAudio001"},
            "snippet": {"title": "Canción de Prueba", "channelTitle": "Banda Inventada - Topic", "channelId": "UCb"},
        },
    ]
}
DETAILS = {
    "items": [
        {"id": "vidLongIntro", "contentDetails": {"duration": "PT4M41S"}},
        {"id": "vidAudio001", "contentDetails": {"duration": "PT3M49S"}},
    ]
}


def lrclib_entry(entry_id, duration, synced=FAKE_LRC):
    return {"id": entry_id, "trackName": "Canción de Prueba", "artistName": "Banda Inventada", "duration": duration, "syncedLyrics": synced, "plainLyrics": "x"}


class FakeLogger:
    def __init__(self):
        self.records = []

    def bind(self, **_):
        return self

    def info(self, message):
        self.records.append(("info", message))

    def error(self, message):
        self.records.append(("error", message))


class HTTPError(Exception):
    pass


class Timeout:
    def __init__(self, timeout, connect=None):
        self.timeout = timeout
        self.connect = connect


class FakeResponse:
    def __init__(self, status_code, payload):
        self.status_code = status_code
        self._payload = payload

    def json(self):
        if isinstance(self._payload, Exception):
            raise self._payload
        return self._payload


class FakeClient:
    calls = []
    routes = {}

    def __init__(self, timeout=None):
        self.timeout = timeout

    async def __aenter__(self):
        return self

    async def __aexit__(self, *_):
        return False

    async def get(self, url, params=None, headers=None, timeout=None):
        FakeClient.calls.append({"url": url, "params": params or {}, "headers": headers or {}, "timeout": timeout})
        route = FakeClient.routes.get(url)
        if route is None:
            return FakeResponse(404, {})
        if isinstance(route, Exception):
            raise route
        return route(params or {}) if callable(route) else route


class Action:
    REQLLM = "REQLLM"


class ActionResponse:
    def __init__(self, action, result=None, response=None):
        self.action = action
        self.result = result
        self.response = response


class FakeMcpClient:
    def __init__(self, tools):
        self.tools = set(tools)

    def has_tool(self, name):
        return name in self.tools


DEVICE_CALLS = []
DEVICE_ERRORS = {}
DEVICE_DELAY = [0.0]


async def fake_call_mcp_tool(conn, client, tool, args, timeout=30):
    DEVICE_CALLS.append((tool, json.loads(args), timeout))
    if DEVICE_DELAY[0]:
        await asyncio.sleep(DEVICE_DELAY[0])
    if tool in DEVICE_ERRORS:
        raise DEVICE_ERRORS[tool]
    return "true"


LOGGER = FakeLogger()
REGISTERED = {}


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


def load_plugin():
    httpx = types.ModuleType("httpx")
    httpx.AsyncClient = FakeClient
    httpx.HTTPError = HTTPError
    httpx.Timeout = Timeout
    logger_module = types.ModuleType("config.logger")
    logger_module.setup_logging = lambda: LOGGER
    register = types.ModuleType("plugins_func.register")
    register.Action = Action
    register.ActionResponse = ActionResponse
    register.ToolType = types.SimpleNamespace(SYSTEM_CTL="SYSTEM_CTL")

    def register_function(name, desc, kind):
        def decorator(func):
            REGISTERED[name] = (desc, kind, func)
            return func

        return decorator

    register.register_function = register_function
    mcp_handler = types.ModuleType("core.providers.tools.device_mcp.mcp_handler")
    mcp_handler.call_mcp_tool = fake_call_mcp_tool
    for name in ("config", "plugins_func", "plugins_func.functions", "core", "core.providers", "core.providers.tools", "core.providers.tools.device_mcp"):
        sys.modules.setdefault(name, types.ModuleType(name))
    sys.modules["httpx"] = httpx
    sys.modules["config.logger"] = logger_module
    sys.modules["plugins_func.register"] = register
    sys.modules["core.providers.tools.device_mcp.mcp_handler"] = mcp_handler
    load("plugins_func.functions.search_youtube", PROVIDERS / "search_youtube.py")
    return load("play_song_plugin", PROVIDERS / "play_song.py")


plugin = load_plugin()
YOUTUBE_SEARCH = "https://www.googleapis.com/youtube/v3/search"
YOUTUBE_VIDEOS = "https://www.googleapis.com/youtube/v3/videos"
LRCLIB_GET = "https://lrclib.net/api/get"
LRCLIB_SEARCH = "https://lrclib.net/api/search"


def conn(tools=("self_tv_lyrics", "self_tv_control"), config=None):
    return types.SimpleNamespace(
        config={"plugins": {"search_youtube": {"api_key": API_KEY} if config is None else config}},
        mcp_client=FakeMcpClient(tools),
        close_after_chat=False,
    )


def run(connection=None, query="pon canción de prueba", **kwargs):
    return asyncio.run(plugin.play_song(connection or conn(), query=query, **kwargs))


def calls_to(url):
    return [c for c in FakeClient.calls if c["url"] == url]


class CleanTitleTest(unittest.TestCase):
    def test_artist_dash_track_with_noise(self):
        cases = {
            ("Banda Inventada - Canción de Prueba (Official Video) [4K]", "X"): ("Banda Inventada", "Canción de Prueba"),
            ("Banda Inventada – Otra Canción (Video Oficial)", "X"): ("Banda Inventada", "Otra Canción"),
            ("Banda Inventada - Tema ft. Otro Artista (Lyric Video)", "X"): ("Banda Inventada", "Tema"),
            ("Banda Inventada feat. Otro - Tema (Audio)", "X"): ("Banda Inventada", "Tema"),
            ("Banda Inventada - Tema (Remix) | Estreno 2026 #musica", "X"): ("Banda Inventada", "Tema (Remix)"),
            ("Banda Inventada - Tema (feat. Otro) 【MV】", "X"): ("Banda Inventada", "Tema"),
        }
        for (title, channel), expected in cases.items():
            with self.subTest(title=title):
                self.assertEqual(plugin.clean_title(title, channel), expected)

    def test_title_without_artist_uses_the_channel(self):
        self.assertEqual(plugin.clean_title("Canción de Prueba", "Banda Inventada - Topic"), ("Banda Inventada", "Canción de Prueba"))
        self.assertEqual(plugin.clean_title("Canción de Prueba (Audio Oficial)", "BandaInventadaVEVO"), ("BandaInventada", "Canción de Prueba"))
        self.assertEqual(plugin.clean_title("", ""), ("", ""))


class LrcTest(unittest.TestCase):
    def test_parses_tags_fractions_repeats_and_blank_lines(self):
        self.assertEqual(
            plugin.parse_lrc(FAKE_LRC),
            [
                (1500, ""),
                (2000, "Primera línea de prueba"),
                (5250, "Coro que se repite, ñandú"),
                (9123, "Tercera línea “con comillas” – y guion…"),
                (12000, ""),
                (65250, "Coro que se repite, ñandú"),
            ],
        )

    def test_offset_moves_lines_earlier_and_never_below_zero(self):
        self.assertEqual(plugin.parse_lrc("[offset:+500]\n[00:00.20]a\n[00:03.00]b"), [(0, "a"), (2500, "b")])
        self.assertEqual(plugin.parse_lrc("[offset:-250]\n[00:01.00]a"), [(1250, "a")])

    def test_ignores_text_without_time_tags(self):
        self.assertEqual(plugin.parse_lrc("sin tiempo\n[length: 03:00]\n[xx:yy]nada"), [])

    def test_iso_durations(self):
        self.assertEqual(plugin.parse_iso_duration("PT4M41S"), 281)
        self.assertEqual(plugin.parse_iso_duration("PT1H2M3S"), 3723)
        self.assertEqual(plugin.parse_iso_duration("PT59S"), 59)
        self.assertIsNone(plugin.parse_iso_duration("P"))
        self.assertIsNone(plugin.parse_iso_duration(None))


class CompactTest(unittest.TestCase):
    def test_format_typography_and_repeats(self):
        lines = [(0, "a\tb\x07c"), (100, "Tercera “con comillas” – y guion…"), (200, "x"), (300, "x"), (400, "")]
        self.assertEqual(plugin.compact_lyrics(lines), '0\ta b c\n100\tTercera "con comillas" - y guion...\n200\tx\n400\t\n')

    def test_long_lines_are_cut_on_a_character_boundary(self):
        text = "ñ" * 100
        row = plugin.compact_lyrics([(0, text)])
        line = row.split("\t", 1)[1].rstrip("\n")
        self.assertLessEqual(len(line.encode("utf-8")), plugin.MAX_LINE_BYTES)
        self.assertEqual(line, "ñ" * (plugin.MAX_LINE_BYTES // 2))

    def test_payload_and_line_count_are_bounded(self):
        many = [(i * 10, f"línea {i}") for i in range(1000)]
        rows = plugin.compact_lyrics(many).splitlines()
        self.assertEqual(len(rows), plugin.MAX_LINES)
        big = [(i, f"{i:04d}" + "x" * 100) for i in range(1000)]
        self.assertLessEqual(len(plugin.compact_lyrics(big).encode("utf-8")), plugin.MAX_PAYLOAD_BYTES)


class ChooseTest(unittest.TestCase):
    videos = [{"id": "a", "duration": 281.0}, {"id": "b", "duration": 229.0}]

    def test_prefers_the_video_whose_length_matches_the_lyrics(self):
        video, entry = plugin.choose(self.videos, [{"duration": 228.5}])
        self.assertEqual((video["id"], entry["duration"]), ("b", 228.5))
        video, entry = plugin.choose(self.videos, [{"duration": 228.5}, {"duration": 282.0}])
        self.assertEqual((video["id"], entry["duration"]), ("a", 282.0))

    def test_same_length_versions_follow_the_largest_group_of_first_line_times(self):
        def entry(entry_id, first_s, duration=282.0):
            minutes, seconds = divmod(first_s, 60)
            lrc = f"[00:00.50]\n[{int(minutes):02d}:{seconds:05.2f}]Primera línea inventada\n[59:00.00]Otra"
            return {"id": entry_id, "duration": duration, "lrc": lrc}

        entries = [entry(1, 73.4), entry(2, 139.5), entry(3, 228.8), entry(4, 139.6), entry(5, 140.4)]
        video, chosen = plugin.choose(self.videos, entries)
        self.assertEqual((video["id"], chosen["id"]), ("a", 2))
        video, chosen = plugin.choose(self.videos, [entry(1, 73.4), entry(2, 139.5)])
        self.assertEqual(chosen["id"], 1)
        video, chosen = plugin.choose(self.videos, [entry(9, 10.0, 228.5), entry(1, 73.4), entry(2, 139.5), entry(4, 139.6)])
        self.assertEqual((video["id"], chosen["id"]), ("a", 2))

    def test_loose_match_then_no_lyrics(self):
        video, entry = plugin.choose(self.videos, [{"duration": 232.5}])
        self.assertEqual((video["id"], entry["duration"]), ("b", 232.5))
        video, entry = plugin.choose(self.videos, [{"duration": 200.0}])
        self.assertEqual((video["id"], entry), ("a", None))
        self.assertEqual(plugin.choose([], []), (None, None))


class SharedCasesTest(unittest.TestCase):
    """The belly's track lookup (scripts/tests/test_narsil_track_lookup.py) runs the same file."""

    cases = json.loads((Path(__file__).with_name("lyrics_cases.json")).read_text(encoding="utf-8"))

    def test_title_cleanup(self):
        for case in self.cases["clean_title"]:
            with self.subTest(title=case["title"]):
                self.assertEqual(
                    plugin.clean_title(case["title"], case["channel"]), (case["artist"], case["track"])
                )

    def test_lrc_parsing(self):
        for case in self.cases["parse_lrc"]:
            with self.subTest(lrc=case["lrc"]):
                self.assertEqual([list(line) for line in plugin.parse_lrc(case["lrc"])], case["lines"])

    def test_compact_payload(self):
        for case in self.cases["compact"]:
            with self.subTest(lines=case["lines"]):
                self.assertEqual(plugin.compact_lyrics([tuple(line) for line in case["lines"]]), case["payload"])

    def test_entry_choice(self):
        for case in self.cases["choose"]:
            with self.subTest(entries=[e["id"] for e in case["entries"]], duration=case["duration"]):
                _, entry = plugin.choose([{"id": "v", "duration": case["duration"]}], case["entries"])
                self.assertEqual(entry["id"] if entry else None, case["chosen"])


class PlaySongTest(unittest.TestCase):
    def setUp(self):
        LOGGER.records.clear()
        DEVICE_CALLS.clear()
        DEVICE_ERRORS.clear()
        FakeClient.calls = []
        FakeClient.routes = {
            YOUTUBE_SEARCH: FakeResponse(200, SEARCH),
            YOUTUBE_VIDEOS: FakeResponse(200, DETAILS),
            LRCLIB_GET: FakeResponse(404, {"code": 404}),
            LRCLIB_SEARCH: FakeResponse(200, [lrclib_entry(7, 229.0)]),
        }

    def test_registers_a_server_function(self):
        desc, kind, _ = REGISTERED["play_song"]
        self.assertEqual(kind, "SYSTEM_CTL")
        self.assertEqual(desc["function"]["name"], "play_song")
        self.assertEqual(desc["function"]["parameters"]["required"], ["query"])
        self.assertIn("never returns the lyrics", desc["function"]["description"])

    def test_plays_the_matching_video_and_loads_its_lyrics_first(self):
        result = run(artist="Banda Inventada", track="Canción de Prueba")
        search = calls_to(YOUTUBE_SEARCH)[0]
        self.assertEqual(search["params"]["q"], "Banda Inventada Canción de Prueba")
        self.assertEqual(search["params"]["videoCategoryId"], "10")
        self.assertEqual(search["headers"]["X-Goog-Api-Key"], API_KEY)
        self.assertEqual(calls_to(YOUTUBE_VIDEOS)[0]["params"]["id"], "vidLongIntro,vidAudio001")
        get = calls_to(LRCLIB_GET)[0]
        self.assertEqual(get["params"], {"artist_name": "Banda Inventada", "track_name": "Canción de Prueba", "duration": 281})
        self.assertIn("anduril-bot", get["headers"]["User-Agent"])
        self.assertEqual([c[0] for c in DEVICE_CALLS], ["self_tv_lyrics", "self_tv_control"])
        lyrics_call = DEVICE_CALLS[0][1]
        self.assertEqual(lyrics_call["action"], "load")
        self.assertEqual(lyrics_call["video_id"], "vidAudio001")
        self.assertTrue(lyrics_call["lines"].startswith("1500\t\n2000\tPrimera línea de prueba\n"))
        self.assertEqual(DEVICE_CALLS[1][1], {"action": "play_youtube", "value": "vidAudio001"})
        answer = json.loads(result.result)
        self.assertEqual((answer["video_id"], answer["lyrics"]), ("vidAudio001", "synced"))
        self.assertNotIn("Primera", result.result)

    def test_get_without_synced_lyrics_falls_back_to_search(self):
        FakeClient.routes[LRCLIB_GET] = FakeResponse(200, lrclib_entry(1, 281.0, synced=None))
        FakeClient.routes[LRCLIB_SEARCH] = FakeResponse(200, [lrclib_entry(2, 280.4)])
        answer = json.loads(run().result)
        self.assertEqual((answer["video_id"], answer["lyrics"]), ("vidLongIntro", "synced"))
        self.assertEqual(calls_to(LRCLIB_GET)[0]["params"]["track_name"], "Canción de Prueba")
        self.assertEqual(len(calls_to(LRCLIB_SEARCH)), 1)

    def test_no_synced_lyrics_plays_and_turns_the_head_lyrics_off(self):
        FakeClient.routes[LRCLIB_SEARCH] = FakeResponse(200, [])
        answer = json.loads(run().result)
        self.assertEqual((answer["video_id"], answer["lyrics"]), ("vidLongIntro", "none"))
        self.assertEqual(DEVICE_CALLS[0][1], {"action": "off"})
        self.assertEqual(len(calls_to(LRCLIB_SEARCH)), 2)

    def test_without_lyrics_skips_lrclib(self):
        answer = json.loads(run(lyrics="false").result)
        self.assertEqual(answer["lyrics"], "off")
        self.assertEqual([c for c in FakeClient.calls if "lrclib" in c["url"]], [])
        self.assertEqual(DEVICE_CALLS[0][1], {"action": "off"})

    def test_lrclib_failure_still_plays(self):
        FakeClient.routes[LRCLIB_GET] = HTTPError("down")
        FakeClient.routes[LRCLIB_SEARCH] = HTTPError("down")
        answer = json.loads(run(artist="Banda Inventada", track="Canción de Prueba").result)
        self.assertEqual(answer["lyrics"], "none")
        self.assertEqual(DEVICE_CALLS[-1][0], "self_tv_control")

    def test_each_lrclib_request_waits_only_for_the_budget_left(self):
        clock = [1000.0]
        real_time = plugin.time

        def slow_get(params):
            clock[0] += 6.0
            return FakeResponse(404, {"code": 404})

        FakeClient.routes[LRCLIB_GET] = slow_get
        FakeClient.routes[LRCLIB_SEARCH] = FakeResponse(200, [])
        plugin.time = types.SimpleNamespace(monotonic=lambda: clock[0])
        try:
            run(artist="Banda Inventada", track="Canción de Prueba")
        finally:
            plugin.time = real_time
        lrclib = [c for c in FakeClient.calls if "lrclib" in c["url"]]
        self.assertEqual(lrclib[0]["timeout"], plugin.LRCLIB_TIMEOUT)
        self.assertEqual([c["timeout"] for c in lrclib[1:]], [plugin.LRCLIB_BUDGET - 6.0] * (len(lrclib) - 1))
        self.assertGreater(len(lrclib), 1)

    def test_old_belly_without_the_lyrics_tool_still_plays(self):
        answer = json.loads(run(conn(tools=("self_tv_control",))).result)
        self.assertEqual(answer["lyrics"], "none")
        self.assertIn("cannot show lyrics", answer["note"])
        self.assertEqual([c[0] for c in DEVICE_CALLS], ["self_tv_control"])

    def test_tv_failures_are_explained(self):
        DEVICE_ERRORS["self_tv_control"] = TimeoutError("late")
        self.assertIn("did not start the song", run().result)
        DEVICE_ERRORS.clear()
        self.assertIn("no self.tv.control", run(conn(tools=())).result)

    def test_missing_key_query_or_results(self):
        self.assertIn("No YouTube API key", run(conn(config={})).result)
        self.assertEqual(run(query="  ").result, "Say which song to play.")
        self.assertEqual(FakeClient.calls, [])
        FakeClient.routes[YOUTUBE_SEARCH] = FakeResponse(200, {"items": []})
        self.assertEqual(run(query="nada").result, 'No song found on YouTube for "nada".')
        FakeClient.routes[YOUTUBE_SEARCH] = FakeResponse(403, {"error": {"errors": [{"reason": "quotaExceeded"}]}})
        self.assertIn("quota is used up", run().result)
        self.assertEqual(DEVICE_CALLS, [])

    def test_logs_never_carry_the_query_title_or_lyrics(self):
        run(artist="Banda Inventada", track="Canción de Prueba")
        text = " ".join(message for _, message in LOGGER.records)
        for secret in (API_KEY, "Banda", "Canción", "Primera", "vidAudio001"):
            self.assertNotIn(secret, text)
        self.assertIn("lyrics synced", text)


def casts():
    return [c for c in DEVICE_CALLS if c[0] == "self_tv_control"]


def videos_route(*items):
    search = {
        "items": [
            {
                "id": {"kind": "youtube#video", "videoId": video_id},
                "snippet": {"title": title, "channelTitle": channel, "channelId": "UCx"},
            }
            for video_id, title, channel, _ in items
        ]
    }
    details = {"items": [{"id": video_id, "contentDetails": {"duration": f"PT{seconds}S"}} for video_id, _, _, seconds in items]}
    FakeClient.routes[YOUTUBE_SEARCH] = FakeResponse(200, search)
    FakeClient.routes[YOUTUBE_VIDEOS] = FakeResponse(200, details)


class RoutedTest(unittest.TestCase):
    def setUp(self):
        LOGGER.records.clear()
        DEVICE_CALLS.clear()
        DEVICE_ERRORS.clear()
        DEVICE_DELAY[0] = 0.0
        FakeClient.calls = []
        FakeClient.routes = {
            YOUTUBE_SEARCH: FakeResponse(200, SEARCH),
            YOUTUBE_VIDEOS: FakeResponse(200, DETAILS),
            LRCLIB_GET: FakeResponse(404, {"code": 404}),
            LRCLIB_SEARCH: FakeResponse(200, [lrclib_entry(7, 229.0)]),
        }


class DuplicateGuardTest(RoutedTest):
    def test_two_calls_at_once_cast_once_and_share_the_answer(self):
        DEVICE_DELAY[0] = 0.05
        connection = conn()

        async def both():
            return await asyncio.gather(
                plugin.play_song(connection, query="pon canción de prueba"),
                plugin.play_song(connection, query="Pon Cancion de Prueba"),
            )

        first, second = asyncio.run(both())
        self.assertEqual(len(casts()), 1)
        self.assertEqual(first.result, second.result)
        self.assertEqual(len(calls_to(YOUTUBE_SEARCH)), 1)

    def test_a_call_arriving_while_one_runs_is_not_cast_again_even_with_other_words(self):
        DEVICE_DELAY[0] = 0.05
        connection = conn()

        async def both():
            return await asyncio.gather(
                plugin.play_song(connection, query="pon canción de prueba"),
                plugin.play_song(connection, query="canción de prueba", artist="Banda", track="Prueba"),
            )

        first, second = asyncio.run(both())
        self.assertEqual(len(casts()), 1)
        self.assertEqual(first.result, second.result)

    def test_the_same_request_within_fifteen_seconds_is_not_cast_again(self):
        connection = conn()
        first = run(connection)
        second = run(connection, query="PON CANCION DE PRUEBA")
        self.assertEqual(len(casts()), 1)
        self.assertEqual(first.result, second.result)

    def test_the_same_request_after_fifteen_seconds_plays_again(self):
        clock = [1000.0]
        real_time = plugin.time
        plugin.time = types.SimpleNamespace(monotonic=lambda: clock[0])
        try:
            connection = conn()
            run(connection)
            clock[0] += 14.0
            run(connection)
            self.assertEqual(len(casts()), 1)
            clock[0] += 2.0
            run(connection)
        finally:
            plugin.time = real_time
        self.assertEqual(len(casts()), 2)

    def test_a_different_request_after_the_first_plays_normally(self):
        connection = conn()
        run(connection)
        run(connection, query="banda inventada")
        self.assertEqual(len(casts()), 2)

    def test_another_connection_is_not_blocked(self):
        run(conn())
        run(conn())
        self.assertEqual(len(casts()), 2)


class ConversationCloseTest(RoutedTest):
    def assert_closes(self, connection, closes):
        self.assertIs(connection.close_after_chat, closes)

    def test_a_song_the_belly_accepts_ends_the_conversation_after_the_answer(self):
        connection = conn()
        answer = json.loads(run(connection).result)
        self.assertEqual(answer["video_id"], "vidAudio001")
        self.assert_closes(connection, True)

    def test_a_song_without_lyrics_or_with_lyrics_off_also_ends_it(self):
        FakeClient.routes[LRCLIB_SEARCH] = FakeResponse(200, [])
        connection = conn()
        self.assertEqual(json.loads(run(connection).result)["lyrics"], "none")
        self.assert_closes(connection, True)
        connection = conn()
        self.assertEqual(json.loads(run(connection, query="banda inventada", lyrics=False).result)["lyrics"], "off")
        self.assert_closes(connection, True)

    def test_a_head_that_cannot_take_the_lyrics_still_ends_it_once_the_song_plays(self):
        DEVICE_ERRORS["self_tv_lyrics"] = TimeoutError("late")
        connection = conn()
        self.assertIn("could not get the lyrics", run(connection).result)
        self.assert_closes(connection, True)

    def test_a_song_not_found_keeps_listening(self):
        connection = conn()
        self.assertEqual(json.loads(run(connection, query="Pandorid").result)["found"], False)
        self.assert_closes(connection, False)

    def test_youtube_problems_keep_listening(self):
        connection = conn(config={})
        self.assertIn("No YouTube API key", run(connection).result)
        self.assert_closes(connection, False)
        FakeClient.routes[YOUTUBE_SEARCH] = FakeResponse(403, {"error": {"errors": [{"reason": "quotaExceeded"}]}})
        connection = conn()
        self.assertIn("quota is used up", run(connection).result)
        self.assert_closes(connection, False)
        FakeClient.routes[YOUTUBE_SEARCH] = HTTPError("down")
        connection = conn()
        self.assertIn("YouTube did not answer", run(connection).result)
        self.assert_closes(connection, False)

    def test_a_belly_that_refuses_the_cast_keeps_listening(self):
        DEVICE_ERRORS["self_tv_control"] = RuntimeError("The TV is not set up yet: use self.tv.setup first.")
        connection = conn()
        self.assertIn("did not start the song", run(connection).result)
        self.assert_closes(connection, False)
        DEVICE_ERRORS.clear()
        connection = conn(tools=("self_tv_lyrics",))
        self.assertIn("no self.tv.control", run(connection).result)
        self.assert_closes(connection, False)

    def test_a_goodbye_already_asked_for_is_never_cancelled(self):
        connection = conn()
        connection.close_after_chat = True
        run(connection, query="Pandorid")
        self.assert_closes(connection, True)

    def test_a_repeated_request_still_ends_the_conversation(self):
        connection = conn()
        run(connection)
        connection.close_after_chat = False
        run(connection, query="PON CANCION DE PRUEBA")
        self.assertEqual(len(casts()), 1)
        self.assert_closes(connection, True)


class RelevanceTest(RoutedTest):
    def test_a_misheard_name_plays_nothing_and_offers_two_titles(self):
        answer = json.loads(run(query="Pandorid").result)
        self.assertEqual(answer["found"], False)
        self.assertEqual(answer["asked"], "Pandorid")
        self.assertEqual(
            answer["suggestions"],
            ["Banda Inventada - Canción de Prueba (Official Video) [4K]", "Canción de Prueba"],
        )
        self.assertEqual(DEVICE_CALLS, [])

    def test_the_exact_song_plays(self):
        answer = json.loads(run(artist="Banda Inventada", track="Canción de Prueba").result)
        self.assertEqual(answer["video_id"], "vidAudio001")
        self.assertNotIn("found", answer)

    def test_accents_case_punctuation_and_stop_words_are_ignored(self):
        videos_route(("vidKraken01", "Kraken - América (Official Video)", "Canal Inventado", 200))
        for query in ("america", "AMÉRICA!", "la américa"):
            DEVICE_CALLS.clear()
            answer = json.loads(run(conn(), query=query).result)
            self.assertEqual(answer["video_id"], "vidKraken01", query)

    def test_every_remaining_word_of_the_track_must_appear(self):
        videos_route(("vidKraken01", "Kraken - América", "Canal Inventado", 200))
        answer = json.loads(run(query="x", track="América Latina").result)
        self.assertEqual(answer["found"], False)
        self.assertEqual(casts(), [])

    def test_an_artist_only_request_plays_a_video_by_that_artist(self):
        answer = json.loads(run(query="pon música de Banda Inventada", artist="Banda Inventada").result)
        self.assertEqual(answer["video_id"], "vidAudio001")

    def test_an_artist_only_request_refuses_a_video_by_another_artist(self):
        answer = json.loads(run(query="pon música de Otro Grupo", artist="Otro Grupo").result)
        self.assertEqual(answer["found"], False)
        self.assertEqual(answer["asked"], "pon música de Otro Grupo")
        self.assertEqual(DEVICE_CALLS, [])

    def test_a_video_is_also_relevant_when_lrclib_matched_it_by_length_with_the_same_track_name(self):
        videos_route(("vidOther001", "Un título distinto", "Canal Inventado", 229))
        FakeClient.routes[LRCLIB_SEARCH] = FakeResponse(200, [dict(lrclib_entry(7, 229.0), trackName="Nombre Inventado")])
        answer = json.loads(run(query="nombre inventado").result)
        self.assertEqual((answer["video_id"], answer["lyrics"]), ("vidOther001", "synced"))

    def test_a_length_match_with_another_track_name_does_not_make_a_video_relevant(self):
        videos_route(("vidOther001", "Un título distinto", "Canal Inventado", 229))
        answer = json.loads(run(query="nombre inventado").result)
        self.assertEqual(answer["found"], False)
        self.assertEqual(casts(), [])

    def test_among_relevant_videos_the_length_match_still_wins(self):
        FakeClient.routes[LRCLIB_SEARCH] = FakeResponse(200, [dict(lrclib_entry(7, 229.0), trackName="Otro Nombre")])
        videos_route(
            ("vidIrrelevant", "Otra cosa", "Canal Inventado", 229),
            ("vidLong00001", "Banda Inventada - Prueba (Video)", "Canal Inventado", 281),
            ("vidShort0001", "Prueba (Audio)", "Canal Inventado", 229),
        )
        answer = json.loads(run(query="prueba").result)
        self.assertEqual(answer["video_id"], "vidShort0001")

    def test_the_right_artist_plays_even_when_the_track_name_is_in_another_language(self):
        videos_route(("vidBeatles01", "The Inventados - Let It Be", "Canal Inventado", 200))
        answer = json.loads(run(query="Los Inventados Déjalo ser", artist="Los Inventados", track="Déjalo ser").result)
        self.assertEqual(answer["video_id"], "vidBeatles01")

    def test_a_track_by_another_artist_still_does_not_play(self):
        videos_route(("vidOther001", "Otro Grupo - Tema Distinto", "Canal Inventado", 200))
        answer = json.loads(run(query="Los Inventados Déjalo ser", artist="Los Inventados", track="Déjalo ser").result)
        self.assertEqual(answer["found"], False)
        self.assertEqual(casts(), [])

    def test_a_vevo_channel_with_the_artist_glued_together_matches_the_artist(self):
        videos_route(("vidVevo00001", "Canción Inventada (Official Video)", "BandaInventadaVEVO", 200))
        answer = json.loads(run(query="Banda Inventada", artist="Banda Inventada").result)
        self.assertEqual(answer["video_id"], "vidVevo00001")

    def test_a_topic_channel_is_cleaned_before_matching(self):
        videos_route(("vidTopic0001", "Canción Inventada", "Banda Inventada - Topic", 200))
        answer = json.loads(run(query="Banda Inventada", artist="Banda Inventada").result)
        self.assertEqual(answer["video_id"], "vidTopic0001")

    def test_a_misheard_name_without_an_artist_is_still_not_found(self):
        videos_route(("vidVevo00001", "Canción Inventada (Official Video)", "BandaInventadaVEVO", 200))
        answer = json.loads(run(query="Pandorid").result)
        self.assertEqual(answer["found"], False)
        self.assertEqual(answer["suggestions"], ["Canción Inventada (Official Video)"])
        self.assertEqual(DEVICE_CALLS, [])

    def test_a_long_word_misheard_by_a_letter_or_two_still_matches(self):
        videos_route(("vidSoda00001", "Grupo Inventado - Persiana Americana", "Canal Prueba", 200))
        for query, track in (("persiana amerikana", ""), ("pon persiana amerikana", "Persiana Amerikana")):
            DEVICE_CALLS.clear()
            answer = json.loads(run(conn(), query=query, artist="Grupo Inventado" if track else "", track=track).result)
            self.assertEqual(answer["video_id"], "vidSoda00001", query)

    def test_an_artist_alone_must_still_match_exactly(self):
        videos_route(("vidOther001", "Tema Distinto", "Canal Inventado", 200))
        answer = json.loads(run(query="pon música de Los Inventados", artist="Los Inventados").result)
        self.assertEqual(answer["found"], False)
        self.assertEqual(casts(), [])

    def test_a_short_word_must_still_match_exactly(self):
        videos_route(("vidAmor00001", "Kraken - Amor", "Canal Inventado", 200))
        answer = json.loads(run(query="amar").result)
        self.assertEqual(answer["found"], False)
        self.assertEqual(casts(), [])

    def test_a_different_long_word_is_not_taken_for_a_misheard_one(self):
        videos_route(("vidOther001", "Grupo Inventado - Ventana Americana", "Canal Inventado", 200))
        answer = json.loads(run(query="persiana americana").result)
        self.assertEqual(answer["found"], False)
        self.assertEqual(casts(), [])

    def test_when_artist_and_track_find_nothing_the_owner_words_are_searched_once_more(self):
        results = {
            "Grupo Inventado Nombre Equivocado": [("vidWrong0001", "Otro Grupo - Otra Cosa", "Canal Prueba")],
            "pon la de la ventana del grupo inventado": [("vidRight0001", "Grupo Inventado - La Ventana", "Canal Prueba")],
        }

        def search(params):
            items = [
                {"id": {"kind": "youtube#video", "videoId": vid}, "snippet": {"title": title, "channelTitle": channel, "channelId": "UCx"}}
                for vid, title, channel in results.get(params["q"], [])
            ]
            return FakeResponse(200, {"items": items})

        FakeClient.routes[YOUTUBE_SEARCH] = search
        FakeClient.routes[YOUTUBE_VIDEOS] = FakeResponse(
            200, {"items": [{"id": v, "contentDetails": {"duration": "PT200S"}} for v in ("vidWrong0001", "vidRight0001")]}
        )

        answer = json.loads(
            run(query="pon la de la ventana del grupo inventado", artist="Grupo Inventado", track="Nombre Equivocado").result
        )

        self.assertEqual(answer["video_id"], "vidRight0001")
        self.assertEqual(
            [c["params"]["q"] for c in calls_to(YOUTUBE_SEARCH)],
            ["Grupo Inventado Nombre Equivocado", "pon la de la ventana del grupo inventado"],
        )

    def test_the_second_search_still_needs_the_owner_words_and_offers_the_first_titles(self):
        videos_route(("vidOther001", "Otro Grupo - Tema Distinto", "Canal Inventado", 200))
        answer = json.loads(run(query="pon déjalo ser", artist="Los Inventados", track="Déjalo ser").result)
        self.assertEqual(answer["found"], False)
        self.assertEqual(answer["suggestions"], ["Otro Grupo - Tema Distinto"])
        self.assertEqual(len(calls_to(YOUTUBE_SEARCH)), 2)
        self.assertEqual(casts(), [])

    def test_a_request_without_a_track_is_searched_only_once(self):
        answer = json.loads(run(query="Pandorid").result)
        self.assertEqual(answer["found"], False)
        self.assertEqual(len(calls_to(YOUTUBE_SEARCH)), 1)

    def test_not_found_logs_only_counts(self):
        run(query="Pandorid")
        text = " ".join(message for _, message in LOGGER.records)
        for secret in ("Pandorid", "Banda", "Prueba"):
            self.assertNotIn(secret, text)
        self.assertIn("not found", text)


if __name__ == "__main__":
    unittest.main()
