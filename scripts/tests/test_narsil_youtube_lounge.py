"""Run the YouTube Lounge code of the Anduril belly on the host, against recorded answers."""

import os
import shlex
import shutil
import subprocess
import tempfile
import unittest
import urllib.parse
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

DIAL_RUNNING = (
    '<?xml version="1.0" encoding="UTF-8"?><service xmlns="urn:dial-multiscreen-org:schemas:dial" '
    'dialVer="2.2"><name>YouTube</name><options allowStop="true"/><state>running</state>'
    '<link rel="run" href="run"/><additionalData><brand>LG</brand><model>OLED48A2PSA</model>'
    "<yumi>REDACTED</yumi><screenId>screen-id-1</screenId><theme>cl</theme>"
    "<deviceId>tv-device-id</deviceId></additionalData></service>"
)
DIAL_STOPPED = (
    '<?xml version="1.0" encoding="UTF-8"?><service xmlns="urn:dial-multiscreen-org:schemas:dial" '
    'dialVer="2.2"><name>YouTube</name><options allowStop="true"/><state>stopped</state>'
    "<additionalData><brand>LG</brand></additionalData></service>"
)
TOKEN = (
    '{"screens":[{"screenId":"screen-id-1","refreshIntervalInMillis":1123200000,'
    '"loungeTokenLifespanMs":1209600000,"loungeToken":"lounge-token-1","expiration":1797346603491}]}'
)
ONLINE = '{"screens":[{"loungeToken":"lounge-token-1","status":"online"}]}'
OFFLINE = '{"screens":[{"loungeToken":"lounge-token-1","status":"offline"}]}'
CONNECT = (
    '2062\n[[0,["c","session-id-1","",8]]\n,[1,["S","gsession-1"]]\n'
    ',[2,["loungeStatus",{"queueId":"q","devices":"[{\\"app\\":\\"lb-v4\\",\\"name\\":\\"YouTube on TV\\"}]"}]]\n'
    ',[3,["playlistModified",{"listId":"q","firstVideoId":"7gfhnUkaF2w","videoId":"p5nl9zD7_yk"}]]\n'
    ',[4,["onAutoplayModeChanged",{"autoplayMode":"ENABLED"}]]\n'
    ',[5,["onPlaylistModeChanged",{"shuffleEnabled":"false","loopEnabled":"false"}]]\n]\n'
)

EVENTS = (
    '412\n[[0,["c","session-id-1","",8]]\n,[1,["S","gsession-1"]]\n'
    ',[2,["loungeStatus",{"devices":"[{\\"app\\":\\"lb-v4\\",\\"name\\":\\"YouTube [TV] }\\"}]"}]]\n'
    ',[3,["playlistModified",{"listId":"q","videoId":"AAAAAAAAAAA"}]]\n]\n'
    '180\n[[4,["nowPlaying",{"currentTime":"0","duration":"0","videoId":"AAAAAAAAAAA","state":"3"}]]\n'
    ',[5,["onStateChange",{"currentTime":"0.5","state":"1"}]]\n'
    ',[6,["noop"]]\n]\n'
    '42\n[[7,["nowPlaying",{"listId":"q"}]]\n]\n'
)
EVENTS_SEEN = (
    "0:c:::;1:S:::;2:loungeStatus:::;3:playlistModified:AAAAAAAAAAA::;"
    "4:nowPlaying:AAAAAAAAAAA:3:0;5:onStateChange::1:0.5;6:noop:::;7:nowPlaying:::;"
)

FIXTURES = {
    "events": EVENTS,
    "dial_running": DIAL_RUNNING,
    "dial_stopped": DIAL_STOPPED,
    "dial_garbage": "<html>forbidden</html>",
    "token": TOKEN,
    "token_empty": '{"screens":[]}',
    "online": ONLINE,
    "offline": OFFLINE,
    "connect": CONNECT,
    "connect_unknown": '20\n[[0,["noop"]]\n]\n',
}

DRIVER = r'''
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include "narsil/youtube_lounge.h"

using namespace lounge;

static std::string Read(const std::string& dir, const char* name)
{
    std::ifstream file(dir + "/" + name, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

static void Dial(const std::string& dir, const char* name)
{
    auto app = ParseDialApp(Read(dir, name));
    if (app) {
        std::printf("%s=%s|%s\n", name, app->state.c_str(), app->screen_id.c_str());
    } else {
        std::printf("%s=none\n", name);
    }
}

static void Session(const std::string& dir, const char* name)
{
    auto session = ParseBindSession(Read(dir, name));
    if (session) {
        std::printf("%s=%s|%s|%s\n", name, session->sid.c_str(), session->gsession.c_str(),
                    session->aid.c_str());
    } else {
        std::printf("%s=none\n", name);
    }
}

static std::string Events(EventStream& stream, const std::string& bytes, size_t chunk)
{
    std::string out;
    for (size_t at = 0; at < bytes.size(); at += chunk) {
        for (const Event& event : stream.Feed(std::string_view(bytes).substr(at, chunk))) {
            out += std::to_string(event.id) + ":" + event.name + ":" + EventField(event.data, "videoId") +
                   ":" + EventField(event.data, "state") + ":" + EventField(event.data, "currentTime") + ";";
        }
    }
    return out;
}

static void Stream(const std::string& dir, const char* name, size_t chunk, const std::string& before)
{
    EventStream stream;
    std::string seen = Events(stream, before, before.size() + 1);
    seen += Events(stream, Read(dir, "events"), chunk);
    std::printf("%s=%s\n", name, seen.c_str());
}

int main(int argc, char** argv)
{
    std::string dir = argc > 1 ? argv[1] : ".";
    std::printf("dial_url=%s\n", DialAppUrl("192.168.1.2").c_str());
    std::printf("dial_origin=%s\n", kDialOrigin);
    Dial(dir, "dial_running");
    Dial(dir, "dial_stopped");
    Dial(dir, "dial_garbage");
    std::printf("token_url=%s\n", kTokenUrl);
    std::printf("token_body=%s\n", TokenBody("screen id/1").c_str());
    std::printf("token=%s\n", ParseLoungeToken(Read(dir, "token")).c_str());
    std::printf("token_empty=[%s]\n", ParseLoungeToken(Read(dir, "token_empty")).c_str());
    std::printf("availability_url=%s\n", kAvailabilityUrl);
    std::printf("availability_body=%s\n", AvailabilityBody("lounge-token-1").c_str());
    std::printf("online=%d\n", IsScreenOnline(Read(dir, "online")));
    std::printf("offline=%d\n", IsScreenOnline(Read(dir, "offline")));
    std::printf("online_garbage=%d\n", IsScreenOnline("not json"));
    std::printf("connect_url=%s\n", kConnectUrl);
    std::printf("connect_body=%s\n", ConnectBody("lounge-token-1", "device-1", "Andúril").c_str());
    Session(dir, "connect");
    Session(dir, "connect_unknown");
    BindSession session{"session-id-1", "gsession-1", "5"};
    std::printf("command_url=%s\n", CommandUrl("lounge-token-1", session, "Andúril").c_str());
    std::printf("play_body=%s\n", SetPlaylistBody("p5nl9zD7_yk").c_str());
    std::printf("command_url_rid=%s\n", CommandUrl("lounge-token-1", session, "Andúril", 7).c_str());
    std::printf("now_playing_body=%s\n", CommandBody("getNowPlaying", 3).c_str());
    std::printf("next_body=%s\n", CommandBody("next", 4).c_str());
    std::printf("previous_body=%s\n", CommandBody("previous", 5).c_str());
    std::printf("poll_url=%s\n", PollUrl("lounge-token-1", session, "Andúril").c_str());
    Stream(dir, "events_whole", 1 << 20, "");
    Stream(dir, "events_bytes", 1, "");
    Stream(dir, "events_chunks", 7, "");
    Stream(dir, "events_after_garbage", 1 << 20, "<html>forbidden</html>");
    Stream(dir, "events_after_overflow", 1 << 20, "12\n[[0,[\"c\"" + std::string(70 * 1024, 'x'));
    EventStream open;
    open.Feed("12\n[[0,[\"c\"");
    open.Reset();
    std::printf("events_after_reset=%s\n", Events(open, Read(dir, "events"), 1 << 20).c_str());
    return 0;
}
'''


def form(text):
    return dict(urllib.parse.parse_qsl(text, keep_blank_values=True, strict_parsing=True))


def run_driver():
    compiler = shlex.split(os.environ.get("CXX", "c++"))
    if not compiler or shutil.which(compiler[0]) is None:
        raise unittest.SkipTest("requires a host C++ compiler")
    with tempfile.TemporaryDirectory() as directory:
        base = Path(directory)
        for name, text in FIXTURES.items():
            (base / name).write_text(text, encoding="utf-8")
        driver = base / "driver.cc"
        driver.write_text(DRIVER, encoding="utf-8")
        binary = base / "driver"
        subprocess.run(
            [
                *compiler,
                "-std=c++17",
                "-Wall",
                "-Wextra",
                "-Werror",
                f"-I{ROOT / 'main'}",
                str(driver),
                str(ROOT / "main" / "narsil" / "youtube_lounge.cc"),
                "-o",
                str(binary),
            ],
            check=True,
        )
        output = subprocess.run([str(binary), str(base)], check=True, capture_output=True).stdout
    return dict(line.split("=", 1) for line in output.decode("utf-8").splitlines())


class YouTubeLoungeTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.results = run_driver()

    def test_dial_finds_the_screen_of_a_running_app(self):
        self.assertEqual(self.results["dial_url"], "http://192.168.1.2:36866/apps/YouTube")
        self.assertEqual(self.results["dial_origin"], "package:com.google.android.youtube")
        self.assertEqual(self.results["dial_running"], "running|screen-id-1")
        self.assertEqual(self.results["dial_stopped"], "stopped|")
        self.assertEqual(self.results["dial_garbage"], "none")

    def test_lounge_token_from_the_screen_id(self):
        self.assertEqual(
            self.results["token_url"], "https://www.youtube.com/api/lounge/pairing/get_lounge_token_batch"
        )
        self.assertEqual(form(self.results["token_body"]), {"screen_ids": "screen id/1"})
        self.assertEqual(self.results["token"], "lounge-token-1")
        self.assertEqual(self.results["token_empty"], "[]")

    def test_screen_availability(self):
        self.assertEqual(
            self.results["availability_url"],
            "https://www.youtube.com/api/lounge/pairing/get_screen_availability",
        )
        self.assertEqual(form(self.results["availability_body"]), {"lounge_token": "lounge-token-1"})
        self.assertEqual(
            (self.results["online"], self.results["offline"], self.results["online_garbage"]), ("1", "0", "0")
        )

    def test_connect_opens_a_remote_control_session(self):
        self.assertEqual(
            self.results["connect_url"],
            "https://www.youtube.com/api/lounge/bc/bind?RID=1&VER=8&CVER=1&auth_failure_option=send_error",
        )
        body = form(self.results["connect_body"])
        self.assertEqual(body["loungeIdToken"], "lounge-token-1")
        self.assertEqual(body["id"], "device-1")
        self.assertEqual(body["name"], "Andúril")
        self.assertEqual((body["app"], body["device"], body["mdx-version"]), ("web", "REMOTE_CONTROL", "3"))
        self.assertEqual(self.results["connect"], "session-id-1|gsession-1|5")
        self.assertEqual(self.results["connect_unknown"], "none")

    def test_set_playlist_plays_the_video(self):
        url = urllib.parse.urlsplit(self.results["command_url"])
        self.assertEqual(url._replace(query="").geturl(), "https://www.youtube.com/api/lounge/bc/bind")
        self.assertEqual(
            form(url.query),
            {
                "name": "Andúril",
                "loungeIdToken": "lounge-token-1",
                "SID": "session-id-1",
                "AID": "5",
                "gsessionid": "gsession-1",
                "device": "REMOTE_CONTROL",
                "app": "youtube-desktop",
                "VER": "8",
                "v": "2",
                "RID": "1",
            },
        )
        self.assertEqual(
            form(self.results["play_body"]),
            {"count": "1", "ofs": "0", "req0__sc": "setPlaylist", "req0_videoId": "p5nl9zD7_yk"},
        )

    def test_later_commands_count_their_request_id(self):
        url = urllib.parse.urlsplit(self.results["command_url_rid"])
        self.assertEqual(form(url.query)["RID"], "7")
        self.assertEqual(
            form(self.results["now_playing_body"]), {"count": "1", "ofs": "3", "req0__sc": "getNowPlaying"}
        )

    def test_next_and_previous_are_plain_session_commands(self):
        self.assertEqual(form(self.results["next_body"]), {"count": "1", "ofs": "4", "req0__sc": "next"})
        self.assertEqual(
            form(self.results["previous_body"]), {"count": "1", "ofs": "5", "req0__sc": "previous"}
        )

    def test_the_poll_streams_the_session_events(self):
        url = urllib.parse.urlsplit(self.results["poll_url"])
        self.assertEqual(url._replace(query="").geturl(), "https://www.youtube.com/api/lounge/bc/bind")
        query = form(url.query)
        self.assertEqual((query["RID"], query["CI"], query["TYPE"]), ("rpc", "0", "xmlhttp"))
        self.assertEqual((query["SID"], query["AID"], query["gsessionid"]), ("session-id-1", "5", "gsession-1"))
        self.assertEqual(query["loungeIdToken"], "lounge-token-1")

    def test_events_are_read_whatever_the_pieces_they_arrive_in(self):
        for name in ("events_whole", "events_bytes", "events_chunks"):
            with self.subTest(name=name):
                self.assertEqual(self.results[name], EVENTS_SEEN)

    def test_a_broken_stream_does_not_hide_later_events(self):
        for name in ("events_after_garbage", "events_after_overflow", "events_after_reset"):
            with self.subTest(name=name):
                self.assertEqual(self.results[name], EVENTS_SEEN)


if __name__ == "__main__":
    unittest.main()
