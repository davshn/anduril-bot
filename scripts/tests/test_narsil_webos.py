"""Run the LG webOS TV protocol code of the Anduril belly on the host."""

import base64
import json
import os
import shlex
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

DRIVER = r'''
#include <cstdio>
#include <string>
#include "narsil/webos_protocol.h"

using namespace webos;

static std::string Hex(const std::vector<uint8_t>& bytes)
{
    std::string out;
    char byte[3];
    for (uint8_t value : bytes) {
        std::snprintf(byte, sizeof(byte), "%02x", value);
        out += byte;
    }
    return out;
}

static std::string HexText(const std::string& text)
{
    return Hex(std::vector<uint8_t>(text.begin(), text.end()));
}

static void Ssdp(const char* name, const char* reply)
{
    auto tv = ParseSsdpReply(reply);
    if (!tv) {
        std::printf("%s=none\n", name);
        return;
    }
    std::printf("%s=%s|%s|%s\n", name, tv->ip.c_str(), tv->usn.c_str(), tv->name.c_str());
}

static void Decode(const char* name, const std::vector<uint8_t>& bytes, size_t max_payload)
{
    Frame frame;
    DecodeStatus status = DecodeFrame(bytes.data(), bytes.size(), max_payload, &frame);
    if (status == DecodeStatus::kNeedMore) {
        std::printf("%s=more\n", name);
    } else if (status == DecodeStatus::kError) {
        std::printf("%s=error\n", name);
    } else {
        std::printf("%s=%d,%d,%zu,%s\n", name, frame.fin, (int)frame.opcode, frame.consumed,
                    HexText(frame.payload).c_str());
    }
}

static void Match(const char* name, const std::vector<Choice>& choices, const char* wanted)
{
    auto id = MatchChoice(choices, wanted);
    std::printf("%s=%s\n", name, id ? id->c_str() : "none");
}

static void Validate(const char* name, const char* action, const char* value, int level)
{
    Command command{action, value, level};
    std::printf("%s=%s\n", name, ValidateCommand(command).empty() ? "ok" : "error");
}

int main(void)
{
    std::printf("search=%s\n", HexText(SsdpSearch()).c_str());
    Ssdp("ssdp", "HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=1800\r\n"
                 "location: http://192.168.1.40:1754/\r\n"
                 "st: urn:lge-com:service:webos-second-screen:1\r\n"
                 "USN: uuid:4d1c2a3b-0000-1111-2222-333344445555::urn:lge-com:service:webos-second-screen:1\r\n"
                 "DLNADeviceName.lge.com: %5bLG%5d%20webOS%20TV%20OLED55\r\n\r\n");
    Ssdp("ssdp_other_target", "HTTP/1.1 200 OK\r\nLOCATION: http://192.168.1.41:80/\r\n"
                              "ST: upnp:rootdevice\r\nUSN: uuid:x\r\n\r\n");
    Ssdp("ssdp_no_location", "HTTP/1.1 200 OK\r\nST: urn:lge-com:service:webos-second-screen:1\r\n\r\n");
    Ssdp("ssdp_notify", "NOTIFY * HTTP/1.1\r\nLOCATION: http://192.168.1.40:1754/\r\n"
                        "NT: urn:lge-com:service:webos-second-screen:1\r\n\r\n");

    const uint8_t nonce[16] = {0x10, 0x21, 0x32, 0x43, 0x54, 0x65, 0x76, 0x87,
                               0x98, 0xa9, 0xba, 0xcb, 0xdc, 0xed, 0xfe, 0x0f};
    std::printf("b64_16=%s\n", Base64(nonce, 16).c_str());
    std::printf("b64_1=%s\n", Base64(nonce, 1).c_str());
    std::printf("b64_2=%s\n", Base64(nonce, 2).c_str());
    std::printf("handshake=%s\n", HexText(HandshakeRequest("192.168.1.40", 3001, "abc==")).c_str());
    std::printf("accepted=%d\n", IsHandshakeAccepted("HTTP/1.1 101 Switching Protocols\r\n"));
    std::printf("rejected=%d\n", IsHandshakeAccepted("HTTP/1.1 400 Bad Request\r\n"));

    std::array<uint8_t, 4> mask = {0x12, 0x34, 0x56, 0x78};
    std::printf("frame_short=%s\n", Hex(EncodeFrame(Opcode::kText, "hola", mask)).c_str());
    std::printf("frame_medium=%s\n", Hex(EncodeFrame(Opcode::kText, std::string(200, 'a'), mask)).c_str());
    std::printf("frame_long=%s\n", Hex(EncodeFrame(Opcode::kText, std::string(70000, 'b'), mask)).substr(0, 40).c_str());
    std::printf("frame_pong=%s\n", Hex(EncodeFrame(Opcode::kPong, "", mask)).c_str());

    Decode("decode_text", {0x81, 0x05, 'h', 'e', 'l', 'l', 'o', 0x99}, 1024);
    std::vector<uint8_t> medium = {0x81, 0x7e, 0x01, 0x00};
    medium.resize(4 + 256, 'z');
    Decode("decode_medium", medium, 1024);
    Decode("decode_partial", {0x81, 0x05, 'h', 'e'}, 1024);
    Decode("decode_header_only", {0x81}, 1024);
    Decode("decode_too_big", medium, 100);
    Decode("decode_masked", {0x81, 0x82, 0x01, 0x02, 0x03, 0x04, 'h' ^ 0x01, 'i' ^ 0x02}, 1024);
    Decode("decode_ping", {0x89, 0x02, 'p', 'g'}, 1024);
    Decode("decode_fragment", {0x01, 0x02, 'a', 'b'}, 1024);
    Decode("decode_reserved", {0xc1, 0x01, 'a'}, 1024);
    Decode("decode_bad_opcode", {0x83, 0x01, 'a'}, 1024);

    std::printf("json_string=%s\n", JsonString("di \"hola\"\\\n\t\x01 ñ").c_str());
    std::printf("register_new=%s\n", RegisterMessage("").c_str());
    std::printf("register_known=%s\n", RegisterMessage("k3y\"").c_str());
    std::printf("register_unsigned=%s\n", RegisterMessage("k3y", false).c_str());
    std::printf("request=%s\n", RequestMessage("req_1", "audio/setVolume", "{\"volume\":12}").c_str());
    std::printf("request_empty=%s\n", RequestMessage("req_2", "system/turnOff", "").c_str());

    auto mac = ParseMac("A8:23:FE:01:9b:cd");
    std::printf("mac=%s\n", mac ? Hex(std::vector<uint8_t>(mac->begin(), mac->end())).c_str() : "none");
    std::printf("mac_dash=%s\n", ParseMac("a8-23-fe-01-9b-cd") ? "ok" : "none");
    std::printf("mac_plain=%s\n", ParseMac("a823fe019bcd") ? "ok" : "none");
    std::printf("mac_short=%s\n", ParseMac("a8:23:fe") ? "ok" : "none");
    std::printf("mac_zero=%s\n", ParseMac("00:00:00:00:00:00") ? "ok" : "none");
    std::printf("mac_bad=%s\n", ParseMac("zz:23:fe:01:9b:cd") ? "ok" : "none");
    std::printf("magic=%s\n", Hex(MagicPacket(*mac)).c_str());

    std::vector<Choice> apps = {{"youtube.leanback.v4", "YouTube"},
                                {"netflix", "Netflix"},
                                {"com.disney.disneyplus-prod", "Disney+"},
                                {"amazon", "Prime Video"}};
    std::vector<Choice> inputs = {{"HDMI_1", "HDMI 1"}, {"HDMI_2", "PlayStation"}, {"HDMI_3", "HDMI 3"}};
    Match("app_exact", apps, "netflix");
    Match("app_case", apps, "YOUTUBE");
    Match("app_prefix", apps, "disney");
    Match("app_contains", apps, "prime");
    Match("app_in_sentence", apps, "abre netflix por favor");
    Match("app_unknown", apps, "spotify");
    Match("app_empty", apps, "  ");
    Match("input_label", inputs, "hdmi 1");
    Match("input_id", inputs, "HDMI_2");
    Match("input_word", inputs, "hdmi tres");
    Match("input_renamed", inputs, "playstation");

    Validate("valid_off", "off", "", -1);
    Validate("valid_set_volume", "set_volume", "", 20);
    Validate("valid_volume_up", "volume_up", "", -1);
    Validate("valid_open_app", "open_app", "YouTube", -1);
    Validate("invalid_action", "dance", "", -1);
    Validate("invalid_set_volume", "set_volume", "", -1);
    Validate("invalid_level", "set_volume", "", 101);
    Validate("invalid_step", "volume_down", "", 0);
    Validate("invalid_open_app", "open_app", " ", -1);
    Validate("invalid_input", "input", "", -1);
    Validate("valid_play_youtube", "play_youtube", "a-B_9cDeFgH", -1);
    Validate("invalid_play_youtube_empty", "play_youtube", "", -1);
    Validate("invalid_play_youtube_url", "play_youtube", "https://youtu.be/a-B_9cDeFgH", -1);
    Validate("invalid_play_youtube_short", "play_youtube", "a-B_9cDeFg", -1);
    Validate("invalid_play_youtube_quote", "play_youtube", "a-B_9cDeF\"H", -1);
    Validate("valid_play_youtube_form", "play_youtube", "a-B_9cDeFgH", 4);
    Validate("invalid_play_youtube_form", "play_youtube", "a-B_9cDeFgH", 5);
    std::printf("youtube_app=%s\n", kYouTubeAppId);
    std::printf("youtube_launch=%s\n", YouTubeLaunchPayload("youtube.leanback.v4", "a-B_9cDeFgH").c_str());
    std::printf("youtube_launch_escaped=%s\n", YouTubeLaunchPayload("you\"tube", "a-B_9cDeFgH").c_str());
    for (int form = -1; form <= 5; form++) {
        std::printf("youtube_form_%d=%s\n", form + 1,
                    YouTubeLaunchPayload("youtube.leanback.v4", "a-B_9cDeFgH", form).c_str());
    }
    return 0;
}
'''


def text_hex(text):
    return text.encode().hex()


def client_frame(opcode, payload, mask=bytes([0x12, 0x34, 0x56, 0x78])):
    length = len(payload)
    if length < 126:
        header = bytes([0x80 | opcode, 0x80 | length])
    elif length < 65536:
        header = bytes([0x80 | opcode, 0x80 | 126]) + length.to_bytes(2, "big")
    else:
        header = bytes([0x80 | opcode, 0x80 | 127]) + length.to_bytes(8, "big")
    masked = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
    return (header + mask + masked).hex()


NONCE = bytes([0x10, 0x21, 0x32, 0x43, 0x54, 0x65, 0x76, 0x87, 0x98, 0xA9, 0xBA, 0xCB, 0xDC, 0xED, 0xFE, 0x0F])
MAC = bytes.fromhex("a823fe019bcd")

EXPECTED = {
    "search": text_hex(
        "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\n"
        "ST: urn:lge-com:service:webos-second-screen:1\r\n\r\n"
    ),
    "ssdp": "192.168.1.40|uuid:4d1c2a3b-0000-1111-2222-333344445555|[LG] webOS TV OLED55",
    "ssdp_other_target": "none",
    "ssdp_no_location": "none",
    "ssdp_notify": "none",
    "b64_16": base64.b64encode(NONCE).decode(),
    "b64_1": base64.b64encode(NONCE[:1]).decode(),
    "b64_2": base64.b64encode(NONCE[:2]).decode(),
    "handshake": text_hex(
        "GET / HTTP/1.1\r\nHost: 192.168.1.40:3001\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
        "Sec-WebSocket-Key: abc==\r\nSec-WebSocket-Version: 13\r\n\r\n"
    ),
    "accepted": "1",
    "rejected": "0",
    "frame_short": client_frame(0x1, b"hola"),
    "frame_medium": client_frame(0x1, b"a" * 200),
    "frame_long": client_frame(0x1, b"b" * 70000)[:40],
    "frame_pong": client_frame(0xA, b""),
    "decode_text": "1,1,7," + text_hex("hello"),
    "decode_medium": "1,1,260," + text_hex("z" * 256),
    "decode_partial": "more",
    "decode_header_only": "more",
    "decode_too_big": "error",
    "decode_masked": "1,1,8," + text_hex("hi"),
    "decode_ping": "1,9,4," + text_hex("pg"),
    "decode_fragment": "0,1,4," + text_hex("ab"),
    "decode_reserved": "error",
    "decode_bad_opcode": "error",
    "mac": MAC.hex(),
    "mac_dash": "ok",
    "mac_plain": "ok",
    "mac_short": "none",
    "mac_zero": "none",
    "mac_bad": "none",
    "magic": (b"\xff" * 6 + MAC * 16).hex(),
    "app_exact": "netflix",
    "app_case": "youtube.leanback.v4",
    "app_prefix": "com.disney.disneyplus-prod",
    "app_contains": "amazon",
    "app_in_sentence": "netflix",
    "app_unknown": "none",
    "app_empty": "none",
    "input_label": "HDMI_1",
    "input_id": "HDMI_2",
    "input_word": "HDMI_3",
    "input_renamed": "HDMI_2",
    "valid_off": "ok",
    "valid_set_volume": "ok",
    "valid_volume_up": "ok",
    "valid_open_app": "ok",
    "invalid_action": "error",
    "invalid_set_volume": "error",
    "invalid_level": "error",
    "invalid_step": "error",
    "invalid_open_app": "error",
    "invalid_input": "error",
    "valid_play_youtube": "ok",
    "invalid_play_youtube_empty": "error",
    "invalid_play_youtube_url": "error",
    "invalid_play_youtube_short": "error",
    "invalid_play_youtube_quote": "error",
    "valid_play_youtube_form": "ok",
    "invalid_play_youtube_form": "error",
    "youtube_app": "youtube.leanback.v4",
}

JSON_KEYS = (
    "json_string",
    "register_new",
    "register_known",
    "register_unsigned",
    "request",
    "request_empty",
    "youtube_launch",
    "youtube_launch_escaped",
    *(f"youtube_form_{i}" for i in range(7)),
)


def run_driver():
    compiler = shlex.split(os.environ.get("CXX", "c++"))
    if not compiler or shutil.which(compiler[0]) is None:
        raise unittest.SkipTest("requires a host C++ compiler")
    with tempfile.TemporaryDirectory() as directory:
        driver = Path(directory) / "driver.cc"
        driver.write_text(DRIVER, encoding="utf-8")
        binary = Path(directory) / "driver"
        subprocess.run(
            [
                *compiler,
                "-std=c++17",
                "-Wall",
                "-Wextra",
                "-Werror",
                f"-I{ROOT / 'main'}",
                str(driver),
                str(ROOT / "main" / "narsil" / "webos_protocol.cc"),
                "-o",
                str(binary),
            ],
            check=True,
        )
        output = subprocess.run([str(binary)], check=True, capture_output=True).stdout.decode("utf-8")
    return dict(line.split("=", 1) for line in output.splitlines())


class WebOsProtocolTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.results = run_driver()

    def test_ssdp_websocket_wake_and_matching(self):
        self.assertEqual({k: v for k, v in self.results.items() if k not in JSON_KEYS}, EXPECTED)

    def test_json_strings_are_escaped(self):
        self.assertEqual(json.loads(self.results["json_string"]), 'di "hola"\\\n\t\x01 ñ')

    def test_register_carries_the_signed_manifest_and_the_saved_key(self):
        new = json.loads(self.results["register_new"])
        self.assertEqual((new["type"], new["id"]), ("register", "register_0"))
        self.assertEqual(new["payload"]["pairingType"], "PROMPT")
        self.assertIs(new["payload"]["forcePairing"], False)
        self.assertNotIn("client-key", new["payload"])
        manifest = new["payload"]["manifest"]
        self.assertEqual(manifest["signed"]["appId"], "com.lge.test")
        self.assertIn("CONTROL_POWER", manifest["permissions"])
        self.assertTrue(manifest["signatures"][0]["signature"].startswith("eyJhbGdvcml0aG0iOiJSU0Et"))
        self.assertEqual(manifest["signed"]["localizedAppNames"]["ko-KR"], "리모컨 앱")
        known = json.loads(self.results["register_known"])
        self.assertEqual(known["payload"]["client-key"], 'k3y"')
        self.assertEqual(known["payload"]["manifest"], manifest)

    def test_unsigned_register_merges_permissions_like_aiowebostv(self):
        signed = json.loads(self.results["register_new"])["payload"]["manifest"]
        unsigned = json.loads(self.results["register_unsigned"])
        self.assertEqual(unsigned["payload"]["client-key"], "k3y")
        manifest = unsigned["payload"]["manifest"]
        self.assertNotIn("signatures", manifest)
        self.assertNotIn("signed", manifest)
        self.assertEqual(
            manifest["permissions"],
            sorted({*signed["permissions"], *signed["signed"]["permissions"]}),
        )
        self.assertEqual(
            {k: v for k, v in manifest.items() if k != "permissions"},
            {k: v for k, v in signed.items() if k not in ("permissions", "signatures", "signed")},
        )

    def test_requests_use_ssap_uris(self):
        self.assertEqual(
            json.loads(self.results["request"]),
            {"id": "req_1", "type": "request", "uri": "ssap://audio/setVolume", "payload": {"volume": 12}},
        )
        self.assertEqual(
            json.loads(self.results["request_empty"]),
            {"id": "req_2", "type": "request", "uri": "ssap://system/turnOff", "payload": {}},
        )

    def test_youtube_launch_opens_the_video_by_content_id(self):
        self.assertEqual(
            json.loads(self.results["youtube_launch"]),
            {"id": "youtube.leanback.v4", "contentId": "a-B_9cDeFgH"},
        )
        self.assertEqual(
            json.loads(self.results["youtube_launch_escaped"]),
            {"id": 'you"tube', "contentId": "a-B_9cDeFgH"},
        )

    def test_youtube_launch_forms(self):
        app = "youtube.leanback.v4"
        video = "a-B_9cDeFgH"
        bare = {"id": app, "contentId": video}
        expected = [
            bare,
            bare,
            {"id": app, "contentId": f"v={video}"},
            {"id": app, "contentId": f"https://www.youtube.com/watch?v={video}"},
            {"id": app, "params": {"contentTarget": f"v={video}"}},
            {"id": app, "params": {"contentTarget": f"https://www.youtube.com/tv?v={video}"}},
            bare,
        ]
        self.assertEqual([json.loads(self.results[f"youtube_form_{i}"]) for i in range(7)], expected)


if __name__ == "__main__":
    unittest.main()
