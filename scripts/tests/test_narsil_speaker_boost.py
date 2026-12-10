"""Guard the belly speaker boost.

esp_codec_dev raises the ES8311 DAC by 20*log10(pa_voltage / 3.3) dB, so the board
expresses each boost as the stock 5.0 V pa_voltage scaled by that many decibels.
"""

import json
import math
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BOARD = ROOT / "main/boards/waveshare/esp32-p4-wifi6-touch-lcd"
STOCK_PA_VOLTAGE = 5.0


def pa_voltages():
    config = (BOARD / "config.h").read_text(encoding="utf-8")
    pairs = re.findall(
        r"#(?:el)?if CONFIG_NARSIL_BELLY_SPEAKER_BOOST_(\d+)\n#define AUDIO_CODEC_PA_VOLTAGE ([\d.]+)f", config
    )
    fallback = re.search(r"#else\n#define AUDIO_CODEC_PA_VOLTAGE ([\d.]+)f", config)
    return {int(db): float(volts) for db, volts in pairs}, float(fallback.group(1))


class SpeakerBoostTest(unittest.TestCase):
    def test_each_step_adds_its_decibels(self):
        steps, _ = pa_voltages()
        self.assertEqual(sorted(steps), [6, 9, 12])
        for db, volts in steps.items():
            with self.subTest(db=db):
                self.assertAlmostEqual(20 * math.log10(volts / STOCK_PA_VOLTAGE), db, delta=0.1)

    def test_without_a_boost_the_board_keeps_its_stock_voltage(self):
        _, fallback = pa_voltages()
        self.assertEqual(fallback, STOCK_PA_VOLTAGE)
        kconfig = (ROOT / "main/Kconfig.projbuild").read_text(encoding="utf-8")
        self.assertIn("default NARSIL_BELLY_SPEAKER_BOOST_0", kconfig)

    def test_board_passes_the_voltage_to_the_codec(self):
        source = (BOARD / "esp32-p4-wifi6-touch-lcd.cc").read_text(encoding="utf-8")
        self.assertRegex(source, r", 0\.0f\s*\n\s*, AUDIO_CODEC_PA_VOLTAGE\s*\n\s*\);")

    def test_both_belly_variants_boost_by_twelve(self):
        builds = json.loads((BOARD / "narsil.json").read_text(encoding="utf-8"))["builds"]
        for build in builds:
            with self.subTest(build=build["name"]):
                self.assertIn("CONFIG_NARSIL_BELLY_SPEAKER_BOOST_12=y", build["sdkconfig_append"])


if __name__ == "__main__":
    unittest.main()
