"""Run the belly's wake word pause check (main/narsil/wake_pause.cc) on the host.

Each step is a stretch of audio frames the AFE marked as speech ("S") or silence ("-"),
with its length in milliseconds. The check is built with a 600 ms pause and a 3000 ms
speech limit, the belly's defaults.
"""

import os
import shlex
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
NARSIL = ROOT / "main" / "narsil"

DRIVER = r'''
#include <iostream>
#include <string>

#include "narsil/wake_pause.h"

int main() {
    narsil::WakePause pause(600, 3000);
    std::string op;
    while (std::cin >> op) {
        if (op == "R") {
            pause.Reset();
        } else if (op == "Q") {
            std::cout << pause.SpeechMs() << " " << (pause.IsOnPurpose() ? 1 : 0) << "\n";
        } else {
            int ms = 0;
            std::cin >> ms;
            // The AFE hands out 32 ms frames.
            for (; ms > 0; ms -= 32) {
                pause.Observe(op == "S", ms < 32 ? ms : 32);
            }
        }
    }
    return 0;
}
'''


def judge(*steps):
    """The speech length and whether a wake word heard after the steps is taken, per "Q"."""
    compiler = shlex.split(os.environ.get("CXX", "c++"))
    if not compiler or shutil.which(compiler[0]) is None:
        raise unittest.SkipTest("requires a host compiler (c++)")
    with tempfile.TemporaryDirectory() as directory:
        driver = Path(directory) / "driver.cc"
        driver.write_text(DRIVER, encoding="utf-8")
        binary = Path(directory) / "driver"
        subprocess.run(
            [*compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", f"-I{ROOT / 'main'}",
             str(NARSIL / "wake_pause.cc"), str(driver), "-o", str(binary)],
            check=True,
        )
        script = "\n".join(" ".join(str(part) for part in step) for step in steps) + "\n"
        output = subprocess.run([str(binary)], input=script, check=True, capture_output=True,
                                encoding="utf-8").stdout
    return [(int(ms), flag == "1") for ms, flag in (line.split() for line in output.splitlines())]


class WakePauseTest(unittest.TestCase):
    def test_nothing_heard_takes_the_wake_word(self):
        self.assertEqual(judge(("Q",)), [(0, True)])

    def test_a_short_word_after_a_pause_is_on_purpose(self):
        self.assertEqual(judge(("-", 1000), ("S", 800), ("Q",)), [(800, True)])

    def test_the_wake_word_said_right_after_waking_is_on_purpose(self):
        self.assertEqual(judge(("S", 800), ("Q",)), [(800, True)])

    def test_unbroken_talk_is_background(self):
        self.assertEqual(judge(("-", 1000), ("S", 4000), ("Q",)), [(4000, False)])

    def test_short_gaps_do_not_end_the_talk(self):
        steps = [("-", 1000)]
        for _ in range(5):
            steps += [("S", 600), ("-", 320)]
        steps += [("S", 600), ("Q",)]
        self.assertEqual(judge(*steps), [(5200, False)])

    def test_a_pause_starts_a_new_stretch(self):
        self.assertEqual(judge(("S", 5000), ("Q",), ("-", 640), ("S", 700), ("Q",)),
                         [(5000, False), (700, True)])

    def test_a_gap_just_under_the_pause_continues_the_talk(self):
        self.assertEqual(judge(("S", 2016), ("-", 576), ("S", 512), ("Q",)), [(3104, False)])

    def test_speech_up_to_the_limit_is_on_purpose(self):
        self.assertEqual(judge(("-", 1000), ("S", 3000), ("Q",), ("S", 32), ("Q",)),
                         [(3000, True), (3032, False)])

    def test_the_wake_word_heard_after_the_speech_ends_judges_that_speech(self):
        self.assertEqual(judge(("-", 1000), ("S", 900), ("-", 400), ("Q",)), [(900, True)])

    def test_reset_forgets_the_talk(self):
        self.assertEqual(judge(("S", 5000), ("R",), ("Q",), ("S", 700), ("Q",)),
                         [(0, True), (700, True)])


if __name__ == "__main__":
    unittest.main()
