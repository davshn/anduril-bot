"""Guard the belly's own screens against pinning the theme's text font.

LVGL styles keep raw lv_font_t pointers. When the assets replace the theme's text
font, LvglDisplay::SetTextFont rebinds the display's own styles and then frees the
previous font. A label of the belly's tabs or GitHub screen that had that font set
on it kept drawing with freed memory, and the belly boot-looped (an instruction
fault in lv_font_get_glyph_dsc, drawing "Anduril" on the tab bar). The narsil UI
must inherit the screen's font instead, so it may not set a text font, keep a raw
font pointer from the theme, or draw on lv_layer_top, which does not inherit the
screen's font. Fonts compiled into flash are the one exception, since nothing frees
them: LVGL's built-in Montserrat and the xiaozhi-fonts Noto Sans, which the home
screen sets for its smaller text, big readouts and symbols.
"""

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
NARSIL = ROOT / "main" / "narsil"
FORBIDDEN = {
    "sets a text font": re.compile(
        r"\blv_obj_set_style_text_font\s*\("
        r"(?![^,;]*,\s*&(?:lv_font_montserrat_\d+|font_noto_sans_basic_\d+_\d+)\s*,)"
    ),
    "keeps a raw theme font pointer": re.compile(r"text_font\(\)\s*->\s*font\(\)"),
    "draws on the top layer": re.compile(r"\blv_layer_top\s*\("),
}


def strip_comments(source):
    source = re.sub(r"//[^\n]*", "", source)
    return re.sub(r"/\*.*?\*/", "", source, flags=re.DOTALL)


class NarsilUiFontTest(unittest.TestCase):
    def test_only_built_in_fonts_may_be_set(self):
        rule = FORBIDDEN["sets a text font"]
        self.assertIsNone(rule.search("lv_obj_set_style_text_font(label, &lv_font_montserrat_48, 0);"))
        self.assertIsNone(
            rule.search("lv_obj_set_style_text_font(label, &font_noto_sans_basic_20_4, 0);")
        )
        self.assertIsNotNone(rule.search("lv_obj_set_style_text_font(label, font, 0);"))
        self.assertIsNotNone(rule.search("lv_obj_set_style_text_font(label, theme->font(), 0);"))

    def test_narsil_ui_inherits_the_screen_font(self):
        sources = sorted(NARSIL.glob("*.cc")) + sorted(NARSIL.glob("*.h"))
        self.assertTrue(sources)
        for path in sources:
            source = strip_comments(path.read_text(encoding="utf-8"))
            for what, pattern in FORBIDDEN.items():
                with self.subTest(file=path.name, rule=what):
                    match = pattern.search(source)
                    line = source.count("\n", 0, match.start()) + 1 if match else 0
                    self.assertIsNone(match, f"{path.name}:{line} {what}")


if __name__ == "__main__":
    unittest.main()
