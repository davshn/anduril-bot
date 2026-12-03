import unittest
from pathlib import Path

DOCKERFILE = Path(__file__).resolve().parents[1] / "Dockerfile"


def read_dockerfile():
    return DOCKERFILE.read_text(encoding="utf-8")


class PromptRulesTest(unittest.TestCase):
    def test_play_song_is_called_once_per_turn_and_kept_without_lyrics(self):
        text = read_dockerfile()
        self.assertIn(
            'Call play_song once per turn, never twice in the same turn, even with other words: '
            'when it answers lyrics "none", say this song has no lyrics and keep it playing.',
            text,
        )
        # The image build fails if the upstream prompt no longer takes the rule.
        self.assertIn("grep -q 'Call play_song once per turn' narsil-prompt.txt", text)

    def test_a_command_carried_out_ends_the_conversation_without_a_question(self):
        text = read_dockerfile()
        self.assertIn(
            "When a command is carried out (the light, the TV, its volume, the lyrics, the screen, or "
            "play_song playing a song), the conversation ends after your answer, as after a goodbye: "
            "confirm it in one short sentence, say what is playing for a song, and never ask anything. "
            "Questions, status reads, searches and pairing the TV keep the conversation open.",
            text,
        )
        self.assertIn(
            "grep -q 'When a command is carried out (the light, the TV' narsil-prompt.txt",
            text,
        )
        self.assertNotIn("When play_song plays a song, the conversation ends", text)

    def test_the_earlier_play_song_rules_are_still_checked(self):
        text = read_dockerfile()
        for check in (
            "grep -q 'a song or music on the TV → play_song' narsil-prompt.txt",
            "grep -q 'When play_song answers found false, tell the owner you did not find that song' "
            "narsil-prompt.txt",
            "grep -q '→ self_tv_lyrics with action \"follow\"' narsil-prompt.txt",
        ):
            with self.subTest(check=check):
                self.assertIn(check, text)


if __name__ == "__main__":
    unittest.main()
