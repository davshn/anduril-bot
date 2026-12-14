import re
import unittest
from pathlib import Path

CONFIG = Path(__file__).resolve().parents[1] / "config.example.yaml"
SERVER_STRIPPED = set(
    "！＂＃＄％＆＇（）＊＋，－。／：；＜＝＞？＠［＼］＾＿｀｛｜｝～"
    + r'!"#$%&\'()*+,-./:;<=>?@[\]^_`{|}~'
    + " 　"
)


def read_config():
    return CONFIG.read_text(encoding="utf-8")


def exit_commands(text):
    block = re.search(r"^exit_commands:\n((?:  - .*\n?)+)", text, re.MULTILINE)
    if not block:
        return []
    return [
        re.fullmatch(r"  - '(.*)'", line).group(1)
        for line in block.group(1).splitlines()
    ]


class ExitCommandsTest(unittest.TestCase):
    def test_entries_survive_the_server_normalization(self):
        commands = exit_commands(read_config())
        self.assertTrue(commands)
        for command in commands:
            with self.subTest(command=command):
                self.assertFalse(set(command) & SERVER_STRIPPED)

    def test_spanish_goodbyes_are_listed(self):
        commands = exit_commands(read_config())
        for phrase in ("chao", "Chao", "¡Chao", "hastaluego", "Hastaluego", "dejadeescuchar", "Dejadeescuchar"):
            with self.subTest(phrase=phrase):
                self.assertIn(phrase, commands)


class SilenceTimeoutTest(unittest.TestCase):
    def test_conversation_closes_after_45_seconds_of_silence(self):
        match = re.search(r"^close_connection_no_voice_time: (\d+)$", read_config(), re.MULTILINE)
        self.assertIsNotNone(match)
        self.assertEqual(int(match.group(1)), 45)


class ToolCallingTest(unittest.TestCase):
    def test_device_tools_reach_the_model_through_function_calling(self):
        self.assertRegex(read_config(), r"(?m)^  Intent: function_call$")

    def test_the_youtube_notes_and_nod_plugins_are_the_extra_server_plugins(self):
        block = re.search(r"(?m)^Intent:\n  function_call:\n((?:    .*\n)+)", read_config())
        self.assertIsNotNone(block)
        self.assertIn("    type: function_call\n", block.group(1))
        self.assertEqual(
            re.findall(r"(?m)^      - (\S+)$", block.group(1)),
            ["search_youtube", "play_song", "notes_search", "notes_read", "notes_append", "nod_ask", "nod_last_reply"],
        )

    def test_the_notes_live_in_one_folder_of_the_synced_vault(self):
        self.assertRegex(read_config(), r"(?m)^  notes:\n    path: notes\n    folder: Anduril$")

    def test_youtube_key_is_empty_in_the_repository(self):
        self.assertRegex(read_config(), r'(?m)^plugins:\n  search_youtube:\n    api_key: ""$')

    def test_nod_token_and_bot_are_empty_in_the_repository(self):
        self.assertRegex(
            read_config(),
            r'(?m)^  nod:\n    url: http://nod-server-1:4310\n    host: ""\n    token: ""\n    bot_id: ""\n    wait_seconds: 10\n    follow_seconds: 180\n    pending_seconds: 900$',
        )

    def test_the_owner_profile_is_the_memory_between_conversations(self):
        text = read_config()
        self.assertRegex(text, r"(?m)^  Memory: NarsilProfile$")
        self.assertRegex(text, r"(?m)^Memory:\n  NarsilProfile:\n    type: mem_profile\n(?:    #.*\n)*    max_chars: 1500$")

    def test_claude_runs_without_thinking_so_the_history_can_change(self):
        self.assertRegex(read_config(), r"(?m)^    thinking: disabled$")

    def test_haiku_runs_at_its_default_medium_effort(self):
        text = read_config()
        self.assertRegex(text, r"(?m)^    model_name: claude-haiku-5-5$")
        self.assertRegex(text, r"(?m)^    effort: medium$")

    def test_the_last_conversation_reaches_the_next_one_for_twenty_minutes(self):
        text = read_config()
        self.assertRegex(text, r"(?m)^    recent_minutes: 20$")
        self.assertRegex(text, r"(?m)^    recent_lines: 12$")


if __name__ == "__main__":
    unittest.main()
