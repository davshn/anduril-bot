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
        reply = body.index("audio_service_.PlaySound(WakeReplySound());")
        self.assertLess(connecting, reply)
        self.assertLess(reply, body.index("IsAudioChannelOpened()"))

    def test_reply_is_not_played_twice(self):
        source = strip_comments((ROOT / "main" / "application.cc").read_text(encoding="utf-8"))
        body = function_body(source, "void Application::ContinueWakeWordInvoke(")
        self.assertIn("#if !CONFIG_NARSIL_WAKE_REPLY\n    play_popup_on_listening_ = true;\n#endif", body)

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



class WakePrerollTest(unittest.TestCase):
    """What the owner says right after the reply, while the audio channel opens, is kept."""

    def setUp(self):
        self.app = strip_comments((ROOT / "main" / "application.cc").read_text(encoding="utf-8"))
        self.service = strip_comments((ROOT / "main" / "audio" / "audio_service.cc").read_text(encoding="utf-8"))
        self.header = (ROOT / "main" / "audio" / "audio_service.h").read_text(encoding="utf-8")

    def test_recording_starts_before_the_audio_channel_opens(self):
        body = function_body(self.app, "void Application::BeginWakeWordInvoke(")
        connecting = body.index("SetDeviceState(kDeviceStateConnecting)")
        recording = body.index("audio_service_.EnableVoiceProcessing(true);")
        reply = body.index("audio_service_.PlaySound(WakeReplySound());")
        discard = body.index("audio_service_.DiscardInputUntilPlaybackDrains();")
        self.assertLess(connecting, recording)
        self.assertLess(recording, reply)
        self.assertLess(reply, discard)
        self.assertLess(discard, body.index("IsAudioChannelOpened()"))
        self.assertIn("wake_preroll_ = true;", body)

    def test_the_reply_itself_is_never_queued_for_the_server(self):
        body = function_body(self.service, "void AudioService::OpusCodecTask(")
        drained = body.index("if (discard_input_until_drained_ && IsPlaybackDrainedLocked())")
        kept = body.index("if (!discard_input_until_drained_)")
        push = body.index("audio_send_queue_.push_back(std::move(packet));")
        self.assertLess(drained, kept)
        self.assertLess(kept, push)
        self.assertIn("--discard_input_tail_packets_;", body[drained:kept])
        self.assertIn("discard_input_until_drained_ = false;", body[drained:kept])

    def test_arming_the_discard_drops_what_was_already_encoded(self):
        setter = function_body(self.service, "void AudioService::DiscardInputUntilPlaybackDrains(")
        self.assertIn("audio_send_queue_.clear();", setter)
        self.assertIn("discard_input_tail_packets_ = kDiscardInputTailPackets;", setter)
        self.assertRegex(self.header, r"static constexpr int kDiscardInputTailPackets = [1-9];")

    def test_disabling_voice_processing_cancels_the_discard(self):
        body = function_body(self.service, "void AudioService::EnableVoiceProcessing(")
        self.assertIn("discard_input_until_drained_ = false;", body[body.index("} else {") :])
        setter = function_body(self.service, "void AudioService::DiscardInputUntilPlaybackDrains(")
        self.assertIn("std::lock_guard<std::mutex> lock(audio_queue_mutex_);", setter)
        self.assertIn("discard_input_until_drained_ = true;", setter)

    def test_held_audio_is_not_sent_before_start_listening(self):
        self.assertRegex(self.app, r"if \(\(bits & MAIN_EVENT_SEND_AUDIO\) && !wake_preroll_\)\s*\{\s*SendQueuedAudio\(\);")
        body = function_body(self.app, "void Application::StartListeningAudio(")
        start = body.index("protocol_->SendStartListening(listening_mode_);")
        held = body.index("if (wake_preroll_)")
        self.assertLess(start, held)
        branch = function_body(body[held:], "if (wake_preroll_)")
        self.assertIn("wake_preroll_ = false;", branch)
        self.assertIn("SendQueuedAudio();", branch)
        self.assertNotIn("EnableVoiceProcessing", branch)

    def test_listening_starts_while_the_reply_may_still_play(self):
        body = function_body(self.app, "void Application::HandleStateChangedEvent(")
        listening = body[body.index("case kDeviceStateListening:") : body.index("case kDeviceStateSpeaking:")]
        branch = function_body(listening, "if (wake_preroll_)")
        self.assertIn("StartListeningAudio();", branch)
        self.assertLess(listening.index("if (wake_preroll_)"), listening.index("IsAudioProcessorRunning()"))
        self.assertRegex(listening, r"listening_mode_ == kListeningModeAutoStop &&\s+!audio_service_\.IsPlaybackIdle\(\)")
        self.assertNotIn("wake_reply_pending_", self.app)

    def test_any_state_but_connecting_or_listening_drops_the_held_audio(self):
        body = function_body(self.app, "void Application::HandleStateChangedEvent(")
        self.assertRegex(
            body[: body.index("switch (new_state)")],
            r"if \(wake_preroll_ && new_state != kDeviceStateConnecting &&\s+"
            r"new_state != kDeviceStateListening\)\s*\{\s*DropWakePreroll\(\);",
        )
        drop = function_body(self.app, "void Application::DropWakePreroll(")
        self.assertIn("wake_preroll_ = false;", drop)
        self.assertIn("while (audio_service_.PopPacketFromSendQueue())", drop)

    def test_a_channel_that_fails_to_open_drops_the_held_audio(self):
        body = function_body(self.app, "void Application::ContinueWakeWordInvoke(")
        failed = body[body.index("if (!protocol_->OpenAudioChannel())") :]
        idle = failed.index("SetDeviceState(kDeviceStateIdle);")
        self.assertLess(failed.index("DropWakePreroll();"), idle)
        self.assertLess(failed.index("audio_service_.EnableVoiceProcessing(false);"), idle)

    def test_listening_falls_back_when_recording_never_started(self):
        body = function_body(self.app, "void Application::HandleStateChangedEvent(")
        listening = body[body.index("case kDeviceStateListening:") : body.index("case kDeviceStateSpeaking:")]
        branch = function_body(listening, "if (wake_preroll_)")
        self.assertLess(branch.index("IsAudioProcessorRunning()"), branch.index("StartListeningAudio();"))
        self.assertIn("DropWakePreroll();", branch)

    def test_the_send_queue_holds_a_slow_channel_open(self):
        block = re.search(
            r"#if CONFIG_NARSIL_WAKE_REPLY\n(?://[^\n]*\n)*#define MAX_SEND_PACKETS_IN_QUEUE \((\d+) / OPUS_FRAME_DURATION_MS\)\n#else\n"
            r"#define MAX_SEND_PACKETS_IN_QUEUE \(2400 / OPUS_FRAME_DURATION_MS\)\n#endif",
            self.header,
        )
        self.assertIsNotNone(block)
        self.assertGreaterEqual(int(block.group(1)), 6000)


if __name__ == "__main__":
    unittest.main()
