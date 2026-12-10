"""Guard the belly's stored wake reply.

With CONFIG_NARSIL_WAKE_REPLY the belly answers the wake word itself with a short
recorded reply in Anduril's voice and starts listening, instead of sending the wake
word to the server and waiting for Claude and the TTS to answer it.
"""

import json
import re
import struct
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SOUNDS = ROOT / "main" / "narsil" / "sounds"
REPLIES = ("wake_si.ogg", "wake_dime.ogg", "wake_aqui.ogg")
OPUS_RATE = 48000


def strip_comments(source):
    source = re.sub(r"//[^\n]*", "", source)
    return re.sub(r"/\*.*?\*/", "", source, flags=re.DOTALL)


def function_body(source, signature):
    start = source.index(signature)
    open_brace = source.index("{", start)
    depth = 0
    for index in range(open_brace, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[open_brace : index + 1]
    raise AssertionError(f"{signature!r} has no closing brace")


def ogg_pages(data):
    offset = 0
    while offset < len(data):
        if data[offset : offset + 4] != b"OggS":
            raise AssertionError(f"no Ogg page at byte {offset}")
        granule = struct.unpack_from("<q", data, offset + 6)[0]
        segments = data[offset + 26]
        lacing = data[offset + 27 : offset + 27 + segments]
        body = offset + 27 + segments
        yield granule, data[body : body + sum(lacing)]
        offset = body + sum(lacing)


class WakeReplySoundsTest(unittest.TestCase):
    def test_each_reply_is_short_mono_opus(self):
        for name in REPLIES:
            with self.subTest(name=name):
                pages = list(ogg_pages((SOUNDS / name).read_bytes()))
                head = pages[0][1]
                self.assertEqual(head[:8], b"OpusHead")
                self.assertEqual(head[9], 1, "mono")
                pre_skip = struct.unpack_from("<H", head, 10)[0]
                seconds = (pages[-1][0] - pre_skip) / OPUS_RATE
                self.assertGreater(seconds, 0.1)
                self.assertLess(seconds, 1.5)


class WakeReplyWiringTest(unittest.TestCase):
    def test_option_is_off_unless_a_board_turns_it_on(self):
        kconfig = (ROOT / "main" / "Kconfig.projbuild").read_text(encoding="utf-8")
        block = re.search(r"config NARSIL_WAKE_REPLY\n(.*?)\n\n", kconfig, re.DOTALL)
        self.assertIsNotNone(block)
        self.assertIn("default n", block.group(1))

    def test_both_belly_variants_turn_it_on(self):
        config = json.loads(
            (ROOT / "main/boards/waveshare/esp32-p4-wifi6-touch-lcd/narsil.json").read_text(encoding="utf-8")
        )
        for build in config["builds"]:
            with self.subTest(build=build["name"]):
                self.assertIn("CONFIG_NARSIL_WAKE_REPLY=y", build["sdkconfig_append"])

    def test_sounds_are_embedded_only_with_the_option(self):
        cmake = (ROOT / "main" / "CMakeLists.txt").read_text(encoding="utf-8")
        block = re.search(r"if \(CONFIG_NARSIL_WAKE_REPLY\)(.*?)endif ?\(\)", cmake, re.DOTALL)
        self.assertIsNotNone(block)
        self.assertIn("narsil/wake_reply.cc", block.group(1))
        self.assertIn("narsil/sounds/wake_*.ogg", block.group(1))
        self.assertRegex(cmake, r"EMBED_FILES \$\{LANG_SOUNDS\} \$\{COMMON_SOUNDS\} \$\{NARSIL_SOUNDS\}")

    def test_every_reply_is_offered(self):
        source = (ROOT / "main" / "narsil" / "wake_reply.cc").read_text(encoding="utf-8")
        for name in REPLIES:
            symbol = "_binary_" + name.replace(".", "_") + "_start"
            with self.subTest(name=name):
                self.assertIn(symbol, source)

    def test_wake_word_is_not_sent_to_the_server(self):
        source = strip_comments((ROOT / "main" / "application.cc").read_text(encoding="utf-8"))
        body = function_body(source, "void Application::ContinueWakeWordInvoke(")
        self.assertIn("#if CONFIG_SEND_WAKE_WORD_DATA && !CONFIG_NARSIL_WAKE_REPLY", body)

    def test_reply_plays_before_the_audio_channel_opens(self):
        source = strip_comments((ROOT / "main" / "application.cc").read_text(encoding="utf-8"))
        body = function_body(source, "void Application::BeginWakeWordInvoke(")
        connecting = body.index("SetDeviceState(kDeviceStateConnecting)")
        reply = body.index("#if CONFIG_NARSIL_WAKE_REPLY\n    audio_service_.PlaySound(WakeReplySound());")
        self.assertLess(connecting, reply)
        self.assertLess(reply, body.index("IsAudioChannelOpened()"))
        self.assertIn("wake_reply_pending_ = true;", body)

    def test_reply_is_not_played_twice(self):
        source = strip_comments((ROOT / "main" / "application.cc").read_text(encoding="utf-8"))
        body = function_body(source, "void Application::ContinueWakeWordInvoke(")
        self.assertIn("#if !CONFIG_NARSIL_WAKE_REPLY\n    play_popup_on_listening_ = true;\n#endif", body)

    def test_listening_waits_for_the_reply_to_finish(self):
        source = strip_comments((ROOT / "main" / "application.cc").read_text(encoding="utf-8"))
        self.assertRegex(
            source,
            r"\(listening_mode_ == kListeningModeAutoStop \|\| wake_reply_pending_\) &&\s+!audio_service_\.IsPlaybackIdle\(\)",
        )
        body = function_body(source, "void Application::StartListeningAudio(")
        self.assertIn("wake_reply_pending_ = false;", body)

    def test_a_wake_word_mid_conversation_keeps_the_popup(self):
        # The microphone is already live there, so a spoken reply would reach the recognizer.
        source = strip_comments((ROOT / "main" / "application.cc").read_text(encoding="utf-8"))
        self.assertIn(
            "audio_service_.PlaySound(Lang::Sounds::OGG_POPUP)",
            function_body(source, "void Application::StartListeningAudio("),
        )
        self.assertIn(
            "audio_service_.PlaySound(Lang::Sounds::OGG_POPUP)",
            function_body(source, "void Application::HandleWakeWordDetectedEvent("),
        )
        self.assertEqual(source.count("WakeReplySound()"), 1)

    def test_idle_forgets_a_reply_that_never_led_to_listening(self):
        source = strip_comments((ROOT / "main" / "application.cc").read_text(encoding="utf-8"))
        body = function_body(source, "void Application::HandleStateChangedEvent(")
        idle = body[body.index("case kDeviceStateIdle:") : body.index("case kDeviceStateConnecting:")]
        self.assertIn("wake_reply_pending_ = false;", idle)


if __name__ == "__main__":
    unittest.main()
