"""Run the lyrics timeline of the Anduril belly on the host, through YouTube Lounge events shaped
like the ones an LG TV sent in a recorded session. The lyrics are made up."""

import os
import re
import shlex
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

SONG = "AAAAAAAAAAA"
OTHER = "BBBBBBBBBBB"

LYRICS = (
    "12000\tPrimera línea inventada\n"
    "15500\tSegunda línea con ñandú\n"
    "19000\t\n"
    "21000\tTercera línea de prueba\n"
)

PAYLOADS = {
    "song": LYRICS,
    "empty": "",
    "short_gap": "12000\tUna inventada\n15500\t\n16600\tDos inventada\n",
    "no_final_newline": "1000\tUna\n2000\tDos",
    "backwards": "2000\tUna\n1000\tDos\n",
    "same_time": "1000\tUna\n1000\tDos\n",
    "not_a_number": "1a00\tUna\n",
    "no_time": "\tUna\n",
    "no_tab": "1000 Una\n",
    "blank_row": "1000\tUna\n\n2000\tDos\n",
    "control": "1000\tUna\x01línea\n",
    "bad_utf8": b"1000\tUna \xff\n",
    "overlong_utf8": b"1000\tUna \xc0\xaf\n",
    "surrogate": b"1000\tUna \xed\xa0\x80\n",
    "cut_utf8": b"1000\tUna \xc3\n",
    "longest_text": "1000\t" + "a" * 120 + "\n",
    "too_long_text": "1000\t" + "a" * 121 + "\n",
    "most_lines": "".join(f"{i}\tl\n" for i in range(400)),
    "too_many_lines": "".join(f"{i}\tl\n" for i in range(401)),
    "latest_time": "10800000\tFin\n",
    "too_late": "10800001\tFin\n",
    "too_many_digits": "000000001\tUna\n",
}

DRIVER = r'''
#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include "narsil/lyrics.h"

using namespace lyrics;

static std::string Read(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

static std::string Id(const std::string& word) { return word == "-" ? "" : word; }

int main(int argc, char** argv)
{
    if (argc != 2) {
        return 2;
    }
    std::string dir = argv[1];
    Session session;
    std::string command;
    while (std::cin >> command) {
        if (command == "parse") {
            std::string name;
            std::cin >> name;
            auto lines = Parse(Read(dir + "/" + name));
            if (!lines) {
                std::printf("none\n");
            } else {
                std::printf("%zu", lines->size());
                if (!lines->empty()) {
                    std::printf(" %u|%s", lines->back().ms, lines->back().text.c_str());
                }
                std::printf("\n");
            }
        } else if (command == "load") {
            std::string id, name;
            long long now;
            std::cin >> id >> name >> now;
            session.Load(id, *Parse(Read(dir + "/" + name)), now);
        } else if (command == "playlist") {
            std::string id;
            std::cin >> id;
            session.OnPlaylist(Id(id));
        } else if (command == "now") {
            std::string id;
            int state;
            double current;
            long long now;
            std::cin >> id >> state >> current >> now;
            session.OnNowPlaying(Id(id), state, current, now);
        } else if (command == "polled") {
            std::string id;
            int state;
            double current;
            long long asked, now;
            std::cin >> id >> state >> current >> asked >> now;
            session.OnPolledNowPlaying(Id(id), state, current, asked, now);
        } else if (command == "state") {
            int state;
            double current;
            long long now;
            std::cin >> state >> current >> now;
            session.OnState(state, current, now);
        } else if (command == "ad") {
            int playing;
            long long now;
            std::cin >> playing >> now;
            session.OnAd(playing != 0, now);
        } else if (command == "expire") {
            long long now;
            std::cin >> now;
            std::printf("%d\n", session.ExpireIfNotStarted(now) ? 1 : 0);
        } else if (command == "off") {
            session.Off();
        } else if (command == "position") {
            long long now;
            std::cin >> now;
            auto position = session.Position(now);
            if (position) {
                std::printf("%lld\n", static_cast<long long>(*position));
            } else {
                std::printf("none\n");
            }
        } else if (command == "show") {
            long long now;
            std::cin >> now;
            Shown shown = session.Show(now);
            if (shown.view == View::kFace) {
                std::printf("face\n");
            } else if (shown.view == View::kNote) {
                std::printf("note\n");
            } else {
                std::printf("line:%s\n", shown.text.c_str());
            }
        } else if (command == "next") {
            long long now;
            std::cin >> now;
            std::printf("next:%s\n", session.Show(now).next.c_str());
        } else if (command == "index") {
            long long position;
            std::cin >> position;
            std::printf("%d\n", IndexAt(*Parse(Read(dir + "/song")), position));
        } else {
            std::fprintf(stderr, "unknown command %s\n", command.c_str());
            return 1;
        }
    }
    return 0;
}
'''

LINE_1 = "line:Primera línea inventada"
LINE_2 = "line:Segunda línea con ñandú"
LINE_3 = "line:Tercera línea de prueba"


class LyricsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = shlex.split(os.environ.get("CXX", "c++"))
        if not compiler or shutil.which(compiler[0]) is None:
            raise unittest.SkipTest("requires a host C++ compiler")
        cls.directory = tempfile.TemporaryDirectory()
        base = Path(cls.directory.name)
        for name, text in PAYLOADS.items():
            (base / name).write_bytes(text if isinstance(text, bytes) else text.encode("utf-8"))
        driver = base / "driver.cc"
        driver.write_text(DRIVER, encoding="utf-8")
        cls.binary = base / "driver"
        subprocess.run(
            [
                *compiler,
                "-std=c++17",
                "-Wall",
                "-Wextra",
                "-Werror",
                f"-I{ROOT / 'main'}",
                str(driver),
                str(ROOT / "main" / "narsil" / "lyrics.cc"),
                "-o",
                str(cls.binary),
            ],
            check=True,
        )

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def run_script(self, script):
        output = subprocess.run(
            [str(self.binary), self.directory.name],
            input=script.encode("utf-8"),
            check=True,
            capture_output=True,
        ).stdout
        return output.decode("utf-8").splitlines()

    def started(self, extra):
        """The song armed at 0 and started the way the TV starts it: playlistModified, nowPlaying
        while buffering, then playing from 0 at 1000 ms."""
        return self.run_script(
            f"load {SONG} song 0\n"
            f"playlist {SONG}\n"
            f"now {SONG} 3 0 500\n"
            "state 1 0 1000\n" + extra
        )

    def test_parse_accepts_the_server_lines(self):
        self.assertEqual(
            self.run_script("parse song\nparse empty\nparse no_final_newline\nparse same_time\n"),
            ["4 21000|Tercera línea de prueba", "0", "2 2000|Dos", "2 1000|Dos"],
        )

    def test_parse_accepts_the_limits(self):
        self.assertEqual(
            self.run_script("parse longest_text\nparse most_lines\nparse latest_time\n"),
            ["1 1000|" + "a" * 120, "400 399|l", "1 10800000|Fin"],
        )

    def test_parse_rejects_broken_payloads(self):
        names = (
            "backwards",
            "not_a_number",
            "no_time",
            "no_tab",
            "blank_row",
            "control",
            "bad_utf8",
            "overlong_utf8",
            "surrogate",
            "cut_utf8",
            "too_long_text",
            "too_many_lines",
            "too_late",
            "too_many_digits",
        )
        results = self.run_script("".join(f"parse {name}\n" for name in names))
        self.assertEqual(dict(zip(names, results)), {name: "none" for name in names})

    def test_index_of_the_line_being_sung(self):
        self.assertEqual(
            self.run_script("index -1\nindex 11999\nindex 12000\nindex 15499\nindex 15500\nindex 999999\n"),
            ["-1", "-1", "0", "0", "1", "3"],
        )

    def test_face_until_the_song_itself_starts(self):
        self.assertEqual(
            self.run_script(
                f"load {SONG} song 0\nshow 0\n"
                f"now {OTHER} 1 109 100\nshow 100\n"
                f"playlist {SONG}\nshow 200\n"
                f"now {SONG} 3 0 500\nshow 500\nposition 500\n"
            ),
            ["face", "face", "face", "note", "0"],
        )

    def test_lines_follow_the_song_a_little_ahead(self):
        self.assertEqual(
            self.started("show 1000\nshow 12599\nshow 12600\nshow 16200\nshow 20000\nshow 21700\n"),
            ["note", "note", LINE_1, LINE_2, "note", LINE_3],
        )

    def test_the_next_line_waits_below(self):
        self.assertEqual(
            self.started("next 1000\nnext 12600\nnext 20000\nnext 21700\nad 1 22000\nnext 22000\n"),
            [
                "next:Primera línea inventada",
                "next:Segunda línea con ñandú",
                "next:Tercera línea de prueba",
                "next:",
                "next:",
            ],
        )

    def test_pause_freezes_the_line_and_resume_goes_on(self):
        self.assertEqual(
            self.started(
                "state 2 13 14000\nshow 14000\nshow 60000\nposition 60000\n"
                "state 3 13 61000\nstate 1 13 61200\nshow 61200\nshow 63500\n"
            ),
            [LINE_1, LINE_1, "13000", LINE_1, LINE_2],
        )

    def test_seek_moves_to_the_new_time(self):
        self.assertEqual(
            self.started("state 2 13 14000\nstate 3 21 14100\nstate 1 21 14300\nshow 14300\nposition 15300\n"),
            [LINE_3, "22000"],
        )

    def test_the_end_of_the_song_brings_the_face_back(self):
        self.assertEqual(
            self.started(f"state 0 230 240000\nshow 240000\nnow {OTHER} 3 0 241000\nshow 241000\n"),
            ["face", "face"],
        )

    def test_another_video_brings_the_face_back(self):
        self.assertEqual(self.started(f"playlist {OTHER}\nshow 5000\n"), ["face"])
        self.assertEqual(self.started(f"now {OTHER} 3 0 5000\nshow 5000\n"), ["face"])

    def test_a_late_report_about_the_previous_video_is_ignored(self):
        self.assertEqual(
            self.started(f"now {OTHER} -1 109 13500\nshow 13500\nplaylist {SONG}\nshow 13600\n"),
            [LINE_1, LINE_1],
        )

    def test_closing_youtube_brings_the_face_back(self):
        self.assertEqual(self.started("now - -1 0 20000\nshow 20000\n"), ["face"])

    def test_an_ad_shows_the_note_and_holds_the_time(self):
        self.assertEqual(
            self.started(
                "ad 1 13500\nshow 13500\nshow 40000\nposition 40000\n"
                "ad 0 40000\nstate 1 12.5 40100\nshow 40100\nposition 40100\n"
            ),
            ["note", "note", "12500", LINE_1, "12500"],
        )

    def test_an_unknown_state_shows_the_note(self):
        self.assertEqual(
            self.started("state 1081 13 13500\nshow 13500\nstate 1 13 14000\nshow 14000\n"),
            ["note", LINE_1],
        )

    def test_a_late_answer_keeps_the_time_it_was_asked_at(self):
        self.assertEqual(
            self.started("polled AAAAAAAAAAA 1 20 10000 18200\nposition 18200\n"),
            ["28200"],
        )

    def test_an_answer_older_than_the_last_change_is_ignored(self):
        self.assertEqual(
            self.started("state 2 13 14000\npolled AAAAAAAAAAA 1 20 10000 18200\nposition 18200\nshow 18200\n"),
            ["13000", LINE_1],
        )

    def test_a_small_step_back_from_an_answer_is_ignored(self):
        self.assertEqual(
            self.started(
                "polled AAAAAAAAAAA 1 13.7 15000 15100\nposition 15100\n"
                "polled AAAAAAAAAAA 1 14.0 16000 16100\nposition 16100\n"
                "polled AAAAAAAAAAA 1 14.2 17000 17100\nposition 17100\n"
            ),
            ["14100", "14100", "14300"],
        )

    def test_a_big_step_back_from_an_answer_moves_the_time(self):
        self.assertEqual(
            self.started("polled AAAAAAAAAAA 1 13.0 15000 15100\nposition 15100\n"),
            ["13100"],
        )

    def test_a_short_gap_keeps_the_line_instead_of_the_note(self):
        self.assertEqual(
            self.run_script(
                f"load {SONG} short_gap 0\nplaylist {SONG}\nnow {SONG} 3 0 500\nstate 1 0 1000\n"
                "show 16200\nshow 16900\nshow 17400\n"
            ),
            ["line:Una inventada", "line:Una inventada", "line:Dos inventada"],
        )

    def test_an_answer_in_another_state_is_ignored(self):
        self.assertEqual(
            self.started("polled AAAAAAAAAAA 2 20 10000 18200\nposition 18200\n"),
            ["17200"],
        )

    def test_an_answer_about_the_song_starts_it(self):
        self.assertEqual(
            self.run_script(
                f"load {SONG} song 0\n"
                f"polled {OTHER} 1 109 1000 1500\nshow 1500\n"
                f"polled {SONG} 1 20 5000 7000\nposition 7000\nshow 7000\n"
            ),
            ["face", "22000", LINE_3],
        )

    def test_lyrics_for_a_song_that_never_starts_expire(self):
        self.assertEqual(
            self.run_script(f"load {SONG} song 0\nexpire 45000\nshow 45000\nexpire 45001\n"
                            f"now {SONG} 1 0 46000\nshow 46000\n"),
            ["0", "face", "1", "face"],
        )

    def test_a_started_song_does_not_expire(self):
        self.assertEqual(self.started("expire 90000\nshow 90000\n"), ["0", LINE_3])

    def test_off_brings_the_face_back(self):
        self.assertEqual(self.started("off\nshow 13000\n"), ["face"])


def constant(path, name):
    match = re.search(rf"\b{name}\b\s*=?\s*([0-9][0-9 *]*)", (ROOT / path).read_text(encoding="utf-8"))
    if match is None:
        raise AssertionError(f"{name} not found in {path}")
    value = 1
    for factor in match.group(1).split("*"):
        value *= int(factor)
    return value


class SharedLimitsTest(unittest.TestCase):
    def test_server_belly_and_head_agree_on_the_lyrics_limits(self):
        server = "server/providers/youtube/play_song.py"
        for server_name, belly_name in (
            ("MAX_LINES", "kMaxLines"),
            ("MAX_LINE_BYTES", "kMaxText"),
            ("MAX_PAYLOAD_BYTES", "kMaxPayload"),
        ):
            with self.subTest(limit=server_name):
                self.assertEqual(constant(server, server_name), constant("main/narsil/lyrics.h", belly_name))
        for belly_name, head_name in (("kHeadLyricPart", "LINK_LYRIC_PART"), ("kHeadLyricMaxParts", "LINK_LYRIC_PARTS")):
            with self.subTest(limit=belly_name):
                self.assertEqual(
                    constant("main/narsil/head_protocol.h", belly_name), constant("head/main/link_proto.h", head_name)
                )


if __name__ == "__main__":
    unittest.main()
