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


if __name__ == "__main__":
    unittest.main()
