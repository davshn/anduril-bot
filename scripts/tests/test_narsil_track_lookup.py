"""Run the Anduril belly's track lookup on the host: how it finds the lyrics of the video YouTube
plays next. It cleans a YouTube title into artist and track, reads LRCLIB's answers, chooses a
version of the song and turns its LRC into lyric lines.

server/tests/lyrics_cases.json holds made-up cases that the server's play_song tests run as well,
so the two implementations cannot drift apart. The tests need a C++ compiler and cJSON (the
system's, or ESP-IDF's downloaded component compiled here) and are skipped without them.
"""

import json
import os
import re
import shlex
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CASES = ROOT / "server" / "tests" / "lyrics_cases.json"

DRIVER = r'''
#include <cJSON.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "narsil/lyrics.h"
#include "narsil/track_lookup.h"

using namespace track;

static std::string Text(const cJSON* item, const char* key) {
    const cJSON* value = cJSON_GetObjectItemCaseSensitive(item, key);
    return cJSON_IsString(value) ? value->valuestring : "";
}

static cJSON* Pair(int64_t ms, const std::string& text) {
    cJSON* pair = cJSON_CreateArray();
    cJSON_AddItemToArray(pair, cJSON_CreateNumber(static_cast<double>(ms)));
    cJSON_AddItemToArray(pair, cJSON_CreateString(text.c_str()));
    return pair;
}

static int RunCases(const char* path) {
    std::ifstream file(path, std::ios::binary);
    std::stringstream content;
    content << file.rdbuf();
    std::string source = content.str();
    cJSON* root = cJSON_ParseWithLength(source.data(), source.size());
    if (root == nullptr) {
        std::printf("cases file does not parse\n");
        return 1;
    }
    cJSON* out = cJSON_CreateObject();
    const cJSON* item = nullptr;

    cJSON* titles = cJSON_AddArrayToObject(out, "clean_title");
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(root, "clean_title")) {
        Query query = CleanTitle(Text(item, "title"), Text(item, "channel"));
        cJSON* pair = cJSON_CreateArray();
        cJSON_AddItemToArray(pair, cJSON_CreateString(query.artist.c_str()));
        cJSON_AddItemToArray(pair, cJSON_CreateString(query.track.c_str()));
        cJSON_AddItemToArray(titles, pair);
    }

    cJSON* parsed = cJSON_AddArrayToObject(out, "parse_lrc");
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(root, "parse_lrc")) {
        cJSON* lines = cJSON_CreateArray();
        for (const RawLine& line : ParseLrc(Text(item, "lrc"))) {
            cJSON_AddItemToArray(lines, Pair(line.ms, line.text));
        }
        cJSON_AddItemToArray(parsed, lines);
    }

    cJSON* compacted = cJSON_AddArrayToObject(out, "compact");
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(root, "compact")) {
        std::vector<RawLine> raw;
        const cJSON* row = nullptr;
        cJSON_ArrayForEach(row, cJSON_GetObjectItemCaseSensitive(item, "lines")) {
            raw.push_back(RawLine{static_cast<int64_t>(cJSON_GetArrayItem(row, 0)->valuedouble),
                                  cJSON_GetArrayItem(row, 1)->valuestring});
        }
        std::string payload;
        for (const lyrics::Line& line : Compact(raw)) {
            payload += std::to_string(line.ms) + "\t" + line.text + "\n";
        }
        // The belly's own parser must accept what the lookup produces.
        if (!lyrics::Parse(payload)) {
            payload = "REJECTED BY lyrics::Parse";
        }
        cJSON_AddItemToArray(compacted, cJSON_CreateString(payload.c_str()));
    }

    cJSON* chosen = cJSON_AddArrayToObject(out, "choose");
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(root, "choose")) {
        std::vector<Entry> entries;
        const cJSON* entry = nullptr;
        cJSON_ArrayForEach(entry, cJSON_GetObjectItemCaseSensitive(item, "entries")) {
            entries.push_back(Entry{
                static_cast<int64_t>(cJSON_GetObjectItemCaseSensitive(entry, "id")->valuedouble),
                cJSON_GetObjectItemCaseSensitive(entry, "duration")->valuedouble,
                Text(entry, "lrc")});
        }
        auto index =
            ChooseEntry(entries, cJSON_GetObjectItemCaseSensitive(item, "duration")->valuedouble);
        cJSON_AddItemToArray(chosen, index ? cJSON_CreateNumber(static_cast<double>(entries[*index].id))
                                           : cJSON_CreateNull());
    }

    char* printed = cJSON_PrintUnformatted(out);
    std::printf("%s\n", printed);
    cJSON_free(printed);
    cJSON_Delete(out);
    cJSON_Delete(root);
    return 0;
}

static void Print(const char* name, const std::string& value) {
    std::printf("%s=%s\n", name, value.c_str());
}

static std::string Entries(const std::vector<Entry>& entries) {
    std::string out = std::to_string(entries.size());
    for (const Entry& entry : entries) {
        char duration[32];
        std::snprintf(duration, sizeof(duration), "%g", entry.duration);
        out += ";" + std::to_string(entry.id) + ":" + duration + ":" + entry.lrc;
    }
    return out;
}

static std::string Oembed(const char* json) {
    auto title = ParseOembed(json);
    return title ? title->title + "|" + title->channel : "none";
}

static std::string MoveName(Move move) {
    return move == Move::kNewVideo ? "new" : move == Move::kMaybeClosed ? "maybe_closed" : "none";
}

static std::string Bool(bool value) {
    return value ? "1" : "0";
}

static int RunExtra() {
    Print("encode", UrlEncode("Banda Inventada & Co's (\xC3\xB1)/\xC3\xA9~_-.0Az"));
    Print("oembed_url", OembedUrl("AAAAAAAAAAA"));
    Print("get_url", LrclibGetUrl("Banda Inventada", "Canci\xC3\xB3n de Prueba", 281.5));
    Print("get_url_even_down", LrclibGetUrl("A", "B", 280.5));
    Print("get_url_round", LrclibGetUrl("A", "B", 713.6));
    Print("search_url", LrclibSearchUrl("Banda", "Tema & Co"));
    Print("search_url_no_artist", LrclibSearchUrl("", "Tema"));

    Print("oembed", Oembed(R"({"title":"Banda - Tema","author_name":"Canal X","thumbnail_url":"u","html":"<i>"})"));
    Print("oembed_no_author", Oembed(R"({"title":"Tema"})"));
    Print("oembed_no_title", Oembed(R"({"author_name":"Canal"})"));
    Print("oembed_title_number", Oembed(R"({"title":5})"));
    Print("oembed_garbage", Oembed("<html>no</html>"));
    Print("oembed_empty", Oembed(""));

    const char* get = R"({"id":7,"trackName":"x","duration":281.0,"instrumental":false,)"
                      R"("plainLyrics":"a","syncedLyrics":"[00:01.00]a"})";
    Print("entries_get", Entries(ParseEntries(get)));
    Print("entries_get_filtered_out", Entries(ParseEntries(get, 290.0)));
    Print("entries_get_filtered_in", Entries(ParseEntries(get, 285.0)));
    Print("entries_get_filtered_just_out", Entries(ParseEntries(get, 285.0 + 1e-6)));
    Print("entries_no_synced", Entries(ParseEntries(R"({"id":7,"duration":281,"syncedLyrics":null})")));
    Print("entries_empty_synced", Entries(ParseEntries(R"({"id":7,"duration":281,"syncedLyrics":""})")));
    Print("entries_no_duration", Entries(ParseEntries(R"({"id":7,"syncedLyrics":"[00:01.00]a"})")));
    Print("entries_no_id", Entries(ParseEntries(R"({"duration":3,"syncedLyrics":"[00:01.00]a"})")));
    Print("entries_404", Entries(ParseEntries(R"({"code":404,"name":"NotFound","message":"x"})")));
    const char* search =
        R"( [ {"id":1,"duration":10.5,"syncedLyrics":"[00:01.00]llave } y \"comillas\" ] [ {"},)"
        R"( {"id":2,"duration":11,"syncedLyrics":null,"extra":{"a":{"b":[1,{"c":2}]}}},)"
        R"( {"id":3,"duration":12,"syncedLyrics":"[00:02.00]b\n[00:03.00]c\\"} ,{"id":4,"duration":13,"syncedLyrics":"d"} ] )";
    Print("entries_search", Entries(ParseEntries(search)));
    Print("entries_search_near_16", Entries(ParseEntries(search, 16.5)));
    Print("entries_empty_array", Entries(ParseEntries("[]")));
    Print("entries_not_json", Entries(ParseEntries("<html>")));
    Print("entries_empty", Entries(ParseEntries("")));
    Print("entries_truncated", Entries(ParseEntries(R"([{"id":1,"duration":1,"syncedLyrics":"a"},{"id":2,"dur)")));
    Print("entries_not_objects", Entries(ParseEntries("[1,2]")));
    Print("entries_unclosed_string", Entries(ParseEntries(R"([{"id":1,"duration":1,"syncedLyrics":"a)")));

    std::vector<Entry> merged = {Entry{1, 10, "a"}, Entry{2, 11, "b"}};
    MergeEntries(merged, {Entry{2, 11, "other"}, Entry{3, 12, "c"}, Entry{-1, 5, "d"}, Entry{-1, 6, "e"}});
    Print("merge", Entries(merged));
    Print("has_match_edge", HasMatch({Entry{1, 284.0, "a"}}, 282.0) ? "1" : "0");
    Print("has_match_far", HasMatch({Entry{1, 284.1, "a"}}, 282.0) ? "1" : "0");
    Print("has_match_none", HasMatch({}, 282.0) ? "1" : "0");

    // Bounds of the lyric lines.
    std::vector<RawLine> many;
    for (int i = 0; i < 1000; i++) {
        many.push_back(RawLine{i * 10, "l" + std::to_string(i)});
    }
    Print("compact_line_cap", std::to_string(Compact(many).size()));
    std::vector<RawLine> big;
    for (int i = 0; i < 1000; i++) {
        char number[16];
        std::snprintf(number, sizeof(number), "%04d", i);
        big.push_back(RawLine{i, std::string(number) + std::string(100, 'x')});
    }
    size_t bytes = 0;
    auto bounded = Compact(big);
    for (const lyrics::Line& line : bounded) {
        bytes += std::to_string(line.ms).size() + 1 + line.text.size() + 1;
    }
    Print("compact_payload_cap", std::string(bytes <= lyrics::kMaxPayload ? "within" : "over") + ":" +
                                     (bounded.size() > 100 && bounded.size() < 400 ? "partial" : "bad"));
    Print("compact_too_late", std::to_string(LinesFromLrc("[999:00.00]x\n[00:01.00]y").size()));
    Print("compact_latest", std::to_string(LinesFromLrc("[180:00.00]x\n[00:01.00]y").size()));
    Print("lines_from_lrc", std::to_string(LinesFromLrc("[ar:x]\n[00:01.00]a\n[00:02.00]a\n[00:03.00]b").size()));
    Print("lines_from_nothing", std::to_string(LinesFromLrc("").size()));
    std::string many_stamps;
    for (int i = 0; i < 40; i++) {
        many_stamps += "[00:" + std::string(i < 10 ? "0" : "") + std::to_string(i) + ".00]";
    }
    Print("parse_lrc_stamp_cap", std::to_string(ParseLrc(many_stamps + "x").size()));
    std::string many_rows;
    for (int i = 0; i < 2000; i++) {
        many_rows += "[00:01.00]x\n";
    }
    Print("parse_lrc_line_cap", std::to_string(ParseLrc(many_rows).size()));
    Print("first_line", FirstLineMs("[00:00.50]\n[00:09.00]   \n[01:00.00]x").value_or(-1) == 60000 ? "60000" : "wrong");
    Print("first_line_none", FirstLineMs("[00:01.00]\n").has_value() ? "some" : "none");
    Print("clean_line_control", CleanLine("a\x01" "b\x7f" "c"));
    Print("clean_line_invalid_utf8", CleanLine("a\xff" "b").size() == 5 ? "replaced" : "kept");

    // Which events start a new video, end the following or change nothing.
    const Source kPlaylist = Source::kPlaylist, kNow = Source::kNowPlaying;
    Print("move_playlist_new", MoveName(ClassifyMove(kPlaylist, "BBBBBBBBBBB", "AAAAAAAAAAA", false, -1, false)));
    Print("move_playlist_same", MoveName(ClassifyMove(kPlaylist, "AAAAAAAAAAA", "AAAAAAAAAAA", false, -1, false)));
    Print("move_playlist_no_id", MoveName(ClassifyMove(kPlaylist, "", "AAAAAAAAAAA", false, -1, false)));
    Print("move_playlist_waiting_for_the_song", MoveName(ClassifyMove(kPlaylist, "BBBBBBBBBBB", "AAAAAAAAAAA", false, -1, true)));
    Print("move_now_new_start", MoveName(ClassifyMove(kNow, "BBBBBBBBBBB", "AAAAAAAAAAA", false, 0.4, false)));
    Print("move_now_new_no_time", MoveName(ClassifyMove(kNow, "BBBBBBBBBBB", "AAAAAAAAAAA", false, -1, false)));
    Print("move_now_late_report", MoveName(ClassifyMove(kNow, "BBBBBBBBBBB", "AAAAAAAAAAA", false, 90, false)));
    Print("move_now_answer_far_in", MoveName(ClassifyMove(kNow, "BBBBBBBBBBB", "AAAAAAAAAAA", true, 90, false)));
    Print("move_now_answer_waiting", MoveName(ClassifyMove(kNow, "BBBBBBBBBBB", "AAAAAAAAAAA", true, 90, true)));
    Print("move_now_same", MoveName(ClassifyMove(kNow, "AAAAAAAAAAA", "AAAAAAAAAAA", true, 0, false)));
    Print("move_now_closed", MoveName(ClassifyMove(kNow, "", "AAAAAAAAAAA", false, -1, false)));
    Print("move_now_closed_answer", MoveName(ClassifyMove(kNow, "", "AAAAAAAAAAA", true, -1, false)));
    Print("move_now_empty_before_start", MoveName(ClassifyMove(kNow, "", "AAAAAAAAAAA", true, -1, true)));
    Print("move_playlist_empty_never_closes", MoveName(ClassifyMove(kPlaylist, "", "AAAAAAAAAAA", true, -1, false)));
    // Following with nothing armed (the follow action): the first answer is a new video.
    Print("move_follow_only_first_answer", MoveName(ClassifyMove(kNow, "BBBBBBBBBBB", "", true, 90, false)));
    Print("move_follow_only_nothing_playing", MoveName(ClassifyMove(kNow, "", "", true, -1, false)));

    // The DIAL state that decides whether a nowPlaying with no video means YouTube closed.
    Print("app_open_running", Bool(AppOpen("running", true)));
    Print("app_open_hidden", Bool(AppOpen("hidden", true)));
    Print("app_open_no_state", Bool(AppOpen("", true)));
    Print("app_open_stopped", Bool(AppOpen("stopped", true)));
    Print("app_open_no_screen", Bool(AppOpen("running", false)));
    // One DIAL check per "video seen -> no video": not again while the empty answers go on.
    Print("closed_check_first_empty", Bool(ClosedCheckDue(false)));
    Print("closed_check_after_open", Bool(ClosedCheckDue(true)));

    // When a failed request means the Lounge session must be joined again.
    std::string events;
    for (int status : {-1, 0, 200, 204, 400, 401, 403, 404, 410, 429, 500, 503}) {
        events += std::to_string(status) + ":" + Bool(EventsSessionLost(status)) + " ";
    }
    Print("events_session_lost", events);
    std::string asks;
    for (int status : {-1, 200, 400, 401, 404, 410, 500}) {
        asks += std::to_string(status) + ":" + Bool(AskSessionLost(status)) + " ";
    }
    Print("ask_session_lost", asks);
    std::string delays;
    int total = 0;
    for (int attempt = -1; attempt < 8; attempt++) {
        delays += std::to_string(RejoinDelayMs(attempt)) + " ";
        total += RejoinDelayMs(attempt) > 0 ? RejoinDelayMs(attempt) : 0;
    }
    Print("rejoin_delays", delays);
    Print("rejoin_total_ms", std::to_string(total));
    // A cast sent setPlaylist as message 0; a session opened only to follow starts at 0.
    Print("first_ofs", "cast:" + std::to_string(FirstCommandOfs(true)) +
                           " follow:" + std::to_string(FirstCommandOfs(false)));
    std::string screens;
    for (const char* name : {"nowPlaying", "onStateChange", "noop", "loungeScreenDisconnected",
                             "loungeStatus", ""}) {
        screens += std::string(name) + ":" + Bool(ShowsScreen(name)) + " ";
    }
    Print("shows_screen", screens);
    // Twelve rejoins per song, then none until the next song.
    RejoinBudget song;
    std::string per_song;
    for (int i = 0; i < 13; i++) {
        per_song += Bool(song.Take(i * 1000));
    }
    song.NewSong();
    per_song += " " + Bool(song.Take(13000));
    Print("rejoin_budget_song", per_song);
    // Thirty rejoins in any hour across songs, then one more only once the oldest is an hour old.
    RejoinBudget hour;
    std::string per_hour;
    for (int i = 0; i < 31; i++) {
        if (i % 10 == 0) {
            hour.NewSong();
        }
        per_hour += Bool(hour.Take(i * 1000));
    }
    per_hour += " ";
    for (int64_t at : {3599999, 3600000, 3600000}) {
        per_hour += Bool(hour.Take(at));
    }
    Print("rejoin_budget_hour", per_hour);
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 3 && std::strcmp(argv[1], "cases") == 0) {
        return RunCases(argv[2]);
    }
    return RunExtra();
}
'''

EXPECTED = {
    "encode": "Banda%20Inventada%20%26%20Co%27s%20%28%C3%B1%29%2F%C3%A9~_-.0Az",
    "oembed_url": "https://www.youtube.com/oembed?url=https%3A%2F%2Fwww.youtube.com%2Fwatch%3Fv%3DAAAAAAAAAAA&format=json",
    "get_url": "https://lrclib.net/api/get?artist_name=Banda%20Inventada&track_name=Canci%C3%B3n%20de%20Prueba&duration=282",
    "get_url_even_down": "https://lrclib.net/api/get?artist_name=A&track_name=B&duration=280",
    "get_url_round": "https://lrclib.net/api/get?artist_name=A&track_name=B&duration=714",
    "search_url": "https://lrclib.net/api/search?track_name=Tema%20%26%20Co&artist_name=Banda",
    "search_url_no_artist": "https://lrclib.net/api/search?track_name=Tema",
    "oembed": "Banda - Tema|Canal X",
    "oembed_no_author": "Tema|",
    "oembed_no_title": "none",
    "oembed_title_number": "none",
    "oembed_garbage": "none",
    "oembed_empty": "none",
    "entries_get": "1;7:281:[00:01.00]a",
    "entries_get_filtered_out": "0",
    "entries_get_filtered_in": "1;7:281:[00:01.00]a",
    "entries_get_filtered_just_out": "0",
    "entries_no_synced": "0",
    "entries_empty_synced": "0",
    "entries_no_duration": "0",
    "entries_no_id": "1;-1:3:[00:01.00]a",
    "entries_404": "0",
    "entries_search": '3;1:10.5:[00:01.00]llave } y "comillas" ] [ {;3:12:[00:02.00]b\n[00:03.00]c\\;4:13:d',
    "entries_search_near_16": "1;4:13:d",
    "entries_empty_array": "0",
    "entries_not_json": "0",
    "entries_empty": "0",
    "entries_truncated": "0",
    "entries_not_objects": "0",
    "entries_unclosed_string": "0",
    "merge": "4;1:10:a;2:11:b;3:12:c;-1:5:d",
    "has_match_edge": "1",
    "has_match_far": "0",
    "has_match_none": "0",
    "compact_line_cap": "400",
    "compact_payload_cap": "within:partial",
    "compact_too_late": "0",
    "compact_latest": "2",
    "lines_from_lrc": "2",
    "lines_from_nothing": "0",
    "parse_lrc_stamp_cap": "16",
    "parse_lrc_line_cap": "1600",
    "first_line": "60000",
    "first_line_none": "none",
    "clean_line_control": "a b c",
    "clean_line_invalid_utf8": "replaced",
    "move_playlist_new": "new",
    "move_playlist_same": "none",
    "move_playlist_no_id": "none",
    "move_playlist_waiting_for_the_song": "none",
    "move_now_new_start": "new",
    "move_now_new_no_time": "new",
    "move_now_late_report": "none",
    "move_now_answer_far_in": "new",
    "move_now_answer_waiting": "none",
    "move_now_same": "none",
    "move_now_closed": "maybe_closed",
    "move_now_closed_answer": "maybe_closed",
    "move_now_empty_before_start": "none",
    "move_playlist_empty_never_closes": "none",
    "move_follow_only_first_answer": "new",
    "move_follow_only_nothing_playing": "maybe_closed",
    "app_open_running": "1",
    "app_open_hidden": "1",
    "app_open_no_state": "1",
    "app_open_stopped": "0",
    "app_open_no_screen": "0",
    "closed_check_first_empty": "1",
    "closed_check_after_open": "0",
    "events_session_lost": "-1:1 0:0 200:0 204:0 400:1 401:1 403:0 404:1 410:1 429:0 500:0 503:0 ",
    "ask_session_lost": "-1:0 200:0 400:1 401:1 404:0 410:0 500:0 ",
    "rejoin_delays": "-1 2000 4000 8000 16000 30000 30000 -1 -1 ",
    "rejoin_total_ms": "90000",
    "first_ofs": "cast:1 follow:0",
    "shows_screen": "nowPlaying:1 onStateChange:1 noop:0 loungeScreenDisconnected:0 loungeStatus:0 :0 ",
    "rejoin_budget_song": "1" * 12 + "0 1",
    "rejoin_budget_hour": "1" * 30 + "0 010",
}


class TrackLookupTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = shlex.split(os.environ.get("CXX", "c++"))
        if not compiler or shutil.which(compiler[0]) is None:
            raise unittest.SkipTest("requires a host C++ compiler")
        cls.directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.directory.cleanup)
        build = Path(cls.directory.name)

        cjson_flags = shlex.split(os.environ.get("MCP_CJSON_CFLAGS", "-I/usr/include/cjson"))
        cjson_libs = shlex.split(os.environ.get("MCP_CJSON_LIBS", "-lcjson"))
        (build / "probe.cc").write_text(
            "#include <cJSON.h>\nint main() { cJSON_Delete(cJSON_CreateObject()); }", encoding="utf-8"
        )
        probe = subprocess.run(
            compiler + ["-std=c++23", *cjson_flags, str(build / "probe.cc"), *cjson_libs,
                        "-o", str(build / "probe")],
            capture_output=True, text=True,
        )
        if probe.returncode:
            # ESP-IDF's downloaded component is another real cJSON source; nothing is fetched.
            cjson = ROOT / "managed_components" / "espressif__cjson" / "cJSON"
            cc = shlex.split(os.environ.get("CC", "cc"))
            if cjson.joinpath("cJSON.c").is_file() and cc and shutil.which(cc[0]):
                cjson_flags = [f"-I{cjson}"]
                subprocess.run(
                    cc + ["-std=c99", *cjson_flags, "-c", str(cjson / "cJSON.c"),
                          "-o", str(build / "cjson.o")],
                    check=True, capture_output=True, text=True,
                )
                cjson_libs = [str(build / "cjson.o"), "-lm"]
            elif os.environ.get("NARSIL_REQUIRE_HOST_CJSON") == "1":
                # CI sets this so the tests fail instead of silently skipping.
                raise AssertionError("host cJSON is required: " + probe.stderr)
            else:
                raise unittest.SkipTest("requires cJSON development files: " + probe.stderr)

        (build / "driver.cc").write_text(DRIVER, encoding="utf-8")
        subprocess.run(
            compiler + ["-std=c++23", "-Wall", "-Wextra", "-Werror", *cjson_flags,
                        f"-I{ROOT / 'main'}", str(build / "driver.cc"),
                        str(ROOT / "main" / "narsil" / "track_lookup.cc"),
                        str(ROOT / "main" / "narsil" / "lyrics.cc"),
                        "-o", str(build / "driver"), *cjson_libs],
            check=True,
        )
        cls.binary = build / "driver"
        shared = subprocess.run([str(cls.binary), "cases", str(CASES)], check=True,
                                capture_output=True, encoding="utf-8")
        cls.shared = json.loads(shared.stdout)
        extra = subprocess.run([str(cls.binary)], check=True, capture_output=True, encoding="utf-8")
        cls.extra_text = extra.stdout

    @classmethod
    def cases(cls, name):
        return json.loads(CASES.read_text(encoding="utf-8"))[name]

    def test_titles_are_cleaned_like_the_server_does(self):
        cases = self.cases("clean_title")
        self.assertEqual(len(self.shared["clean_title"]), len(cases))
        for case, got in zip(cases, self.shared["clean_title"]):
            with self.subTest(title=case["title"]):
                self.assertEqual(got, [case["artist"], case["track"]])

    def test_lrc_is_parsed_like_the_server_does(self):
        cases = self.cases("parse_lrc")
        self.assertEqual(len(self.shared["parse_lrc"]), len(cases))
        for case, got in zip(cases, self.shared["parse_lrc"]):
            with self.subTest(lrc=case["lrc"]):
                self.assertEqual(got, case["lines"])

    def test_lyric_lines_are_compacted_like_the_server_does(self):
        cases = self.cases("compact")
        self.assertEqual(len(self.shared["compact"]), len(cases))
        for case, got in zip(cases, self.shared["compact"]):
            with self.subTest(lines=case["lines"]):
                self.assertEqual(got, case["payload"])

    def test_the_version_is_chosen_like_the_server_does(self):
        cases = self.cases("choose")
        self.assertEqual(len(self.shared["choose"]), len(cases))
        for case, got in zip(cases, self.shared["choose"]):
            with self.subTest(entries=[e["id"] for e in case["entries"]], duration=case["duration"]):
                self.assertEqual(got, case["chosen"])

    def test_urls_replies_bounds_and_following_moves(self):
        got = {}
        last = None
        for line in self.extra_text.splitlines():
            # A value may carry newlines of its own: only a known "name=" starts an entry.
            name, _, value = line.partition("=")
            if name in EXPECTED:
                got[name] = value
                last = name
            elif last is not None:
                got[last] += "\n" + line
        for name, expected in EXPECTED.items():
            with self.subTest(name=name):
                self.assertEqual(got.get(name), expected)

    def test_the_lookup_logs_only_counts_and_states(self):
        source = (ROOT / "main" / "narsil" / "webos_tv.cc").read_text(encoding="utf-8")
        lookup = source[source.index("std::vector<lyrics::Line> FindLyrics("):source.index("void MusicLookupTask(void* arg) {")]
        logs = re.findall(r"ESP_LOG[IWE]\(TAG,[^;]*;", lookup, flags=re.DOTALL)
        self.assertGreaterEqual(len(logs), 6)
        for log in logs:
            with self.subTest(log=log):
                # No string argument can carry a title, an artist, a lyric or an id.
                self.assertNotIn("%s", log)
                self.assertNotRegex(re.sub(r"\"[^\"]*\"", "", log), r"title|query|artist|lrc|video_id|url|body")

    def test_the_rejoin_logs_carry_free_internal_ram_and_no_ids(self):
        source = (ROOT / "main" / "narsil" / "webos_tv.cc").read_text(encoding="utf-8")
        self.assertIn("heap_caps_get_free_size(MALLOC_CAP_INTERNAL)", source)
        failures = ('"YouTube events: HTTP %d', '"YouTube getNowPlaying failed', '"YouTube rejoin failed',
                    '"YouTube events lost', '"YouTube session lost')
        for marker in failures:
            with self.subTest(log=marker):
                log = re.search(r"ESP_LOGW\(TAG,\s*" + re.escape(marker) + r"[^;]*;", source, flags=re.DOTALL)
                self.assertIsNotNone(log)
                self.assertIn("free internal RAM", log.group(0))
        music = source[source.index("void EndLyricsLost("):source.index("void StopMusic() {")]
        for log in re.findall(r"ESP_LOG[IWE]\(TAG,[^;]*;", music, flags=re.DOTALL):
            with self.subTest(log=log):
                # Only counts, HTTP codes, states and the step errors, which carry no id or token.
                self.assertNotRegex(re.sub(r"\"[^\"]*\"", "", log),
                                    r"\btoken\b|\bbind\b|\bsession\b|\bvideo_id\b|\burl\b|\bbody\b|\bscreen\.c_str")

    def test_a_video_cast_twice_in_ten_seconds_is_not_cast_again(self):
        source = (ROOT / "main" / "narsil" / "webos_tv.cc").read_text(encoding="utf-8")
        self.assertIn("constexpr int64_t kRecastGuardMs = 10000;", source)
        play = source[source.index("void PlayYouTube("):source.index("// Stops the video on the TV's YouTube app")]
        # The guard comes before any request, and only a cast YouTube accepted starts it.
        self.assertLess(play.index("kRecastGuardMs"), play.index("OpenLounge("))
        self.assertLess(play.index("YouTube refused the video"), play.index("last_cast_id = command.value;"))
        # A hit still joins the session and starts the music, so lyrics armed meanwhile follow.
        hit = play[:play.index("std::string token;\n    lounge::BindSession session;\n    if (!OpenLounge(true")]
        self.assertIn("OpenLounge(false", hit)
        self.assertIn("StartMusic(command.value", hit)
        self.assertNotIn("setPlaylist", hit)

    def test_the_follow_tool_only_queues_and_a_stop_cancels_it(self):
        source = (ROOT / "main" / "narsil" / "webos_tv.cc").read_text(encoding="utf-8").replace("\r\n", "\n")
        tool = source[source.index("ToolResult FollowTool() {"):source.index("ToolResult LyricsTool(")]
        self.assertNotIn("vTaskDelay", tool)
        self.assertIn("Enqueue(Job{JobKind::kMusicFollow", tool)
        start = source[source.index("void StartFollowOnly("):source.index("void RunMusicFollow(")]
        self.assertLess(start.index("music.generation != requested"), start.index("StopTasksLocked();"))

    def test_a_rejoin_fails_at_once_while_the_network_is_down(self):
        source = (ROOT / "main" / "narsil" / "webos_tv.cc").read_text(encoding="utf-8").replace("\r\n", "\n")
        wait = source[source.index("Rejoin WaitForRejoin("):source.index("bool RejoinLounge(")]
        self.assertIn("NarsilNetworkReady()", wait)
        rejoin = source[source.index("bool RejoinLounge("):source.index("void MusicPollTask(")]
        self.assertLess(rejoin.index("NarsilNetworkReady()"), rejoin.index("Enqueue(Job{JobKind::kMusicRejoin"))


    def test_new_sessions_start_at_ofs_0_and_rejoins_are_bounded(self):
        source = (ROOT / "main" / "narsil" / "webos_tv.cc").read_text(encoding="utf-8").replace("\r\n", "\n")

        def body(signature):
            # The definition, after any forward declaration.
            start = source.rindex(signature)
            return source[start:source.index("\n}\n", start)]

        self.assertIn("music.ofs = track::FirstCommandOfs(cast);", body("void StartMusic("))
        # Only the session that sent setPlaylist counts as a cast; a recast joins a new one.
        play = body("void PlayYouTube(")
        guard = play[:play.index("if (!OpenLounge(true")]
        self.assertIn("StartMusic(command.value, token, session, false);", guard)
        self.assertNotIn("StartMusic(command.value, token, session, true);", guard)
        self.assertLess(play.index("YouTube refused the video"),
                        play.index("StartMusic(command.value, token, session, true);"))
        for signature in ("void RunMusicRejoin(", "void StartFollowOnly("):
            with self.subTest(function=signature):
                self.assertIn("music.ofs = track::FirstCommandOfs(false);", body(signature))
        self.assertNotIn("music.ofs = 1;", source)
        for signature in ("void StartMusic(", "void StartFollowOnly("):
            with self.subTest(function=signature):
                self.assertIn("music.rejoin_budget.NewSong();", body(signature))
                self.assertIn("music.healthy = false;", body(signature))
        # Only a session that showed the screen resets the backoff; an events 200 alone does not.
        self.assertNotRegex(body("void MusicPollTask("), r"\n\s+rejoins = 0;")
        self.assertIn("track::ShowsScreen(event.name)", body("void ApplyEventLocked("))
        rejoin = body("bool RejoinLounge(")
        self.assertIn("if (music.healthy)", rejoin)
        self.assertLess(rejoin.index("rejoin_budget.Take("), rejoin.index("Enqueue(Job{JobKind::kMusicRejoin"))
        # A used-up budget ends the lyrics instead of trying again.
        limit = rejoin[rejoin.index("if (!allowed)"):rejoin.index("Enqueue(Job{JobKind::kMusicRejoin")]
        self.assertLess(limit.index("EndLyricsLost(generation);"), limit.index("return false;"))
        self.assertIn("music.healthy = false;", rejoin)


if __name__ == "__main__":
    unittest.main()
