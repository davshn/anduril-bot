import contextlib
import importlib.util
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
SPEC = importlib.util.spec_from_file_location("narsil_wake_word", ROOT / "scripts" / "narsil_wake_word.py")
WAKE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(WAKE)

import build_default_assets as BUILD  # noqa: E402


def write_base_assets(path):
    index = {"version": 1, "srmodels": "srmodels.bin", "text_font": "font.bin"}
    path.write_bytes(BUILD.pack_assets_entries({
        "index.json": (json.dumps(index).encode("utf-8"), 0, 0),
        "srmodels.bin": (b"wakenet", 0, 0),
        "font.bin": (b"font-data", 0, 0),
    }))


def write_models(model_path):
    for name in ("mn7_en", "mn7_cn", "fst"):
        directory = model_path / "multinet_model" / name
        directory.mkdir(parents=True)
        (directory / "_MODEL_INFO_").write_text(name, encoding="utf-8")


class NarsilWakeWordTest(unittest.TestCase):
    def run_main(self, *argv):
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            return WAKE.main(list(argv))

    def test_writes_restore_image_and_multinet_candidates(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            base = root / "generated_assets.bin"
            write_base_assets(base)
            write_models(root / "model")
            out = root / "out"

            code = self.run_main("--base", str(base), "--esp-sr-model-path", str(root / "model"),
                                 "--out-dir", str(out), "--threshold", "0.15")

            self.assertEqual(code, 0)
            self.assertEqual((out / "hiesp.bin").read_bytes(), base.read_bytes())
            for name, language, phrases in (
                ("anduril-en", "en", ["anduril", "an do reel", "ahn doo rill", "hi ESP"]),
                ("anduril-cn", "cn", ["an du li er", "an du li"]),
            ):
                files = BUILD.read_assets_entries(str(out / f"{name}.bin"))
                index = json.loads(files["index.json"][0])
                model = index["multinet_model"]
                self.assertEqual(model["language"], language)
                self.assertEqual(model["threshold"], 0.15)
                self.assertEqual([c["command"] for c in model["commands"]], phrases)
                self.assertTrue(all(c["action"] == "wake" for c in model["commands"]))
                self.assertEqual(index["srmodels"], "srmodels.bin")
                self.assertNotEqual(files["srmodels.bin"][0], b"wakenet")
                self.assertEqual(files["font.bin"][0], b"font-data")

    def test_missing_base_fails_without_writing(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            code = self.run_main("--base", str(root / "missing.bin"), "--out-dir", str(root / "out"))
            self.assertEqual(code, 1)
            self.assertFalse((root / "out").exists())

    def test_missing_model_fails(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            base = root / "generated_assets.bin"
            write_base_assets(base)
            (root / "model").mkdir()
            code = self.run_main("--base", str(base), "--esp-sr-model-path", str(root / "model"),
                                 "--out-dir", str(root / "out"), "--candidate", "anduril-en")
            self.assertEqual(code, 1)
            self.assertFalse((root / "out" / "anduril-en.bin").exists())

    def test_candidate_option_builds_only_that_image(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            base = root / "generated_assets.bin"
            write_base_assets(base)
            write_models(root / "model")
            out = root / "out"
            code = self.run_main("--base", str(base), "--esp-sr-model-path", str(root / "model"),
                                 "--out-dir", str(out), "--candidate", "anduril-cn")
            self.assertEqual(code, 0)
            self.assertTrue((out / "anduril-cn.bin").is_file())
            self.assertFalse((out / "anduril-en.bin").exists())

    def test_failed_candidate_removes_a_stale_image(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            base = root / "generated_assets.bin"
            write_base_assets(base)
            (root / "model").mkdir()
            out = root / "out"
            out.mkdir()
            (out / "anduril-en.bin").write_bytes(b"stale")
            code = self.run_main("--base", str(base), "--esp-sr-model-path", str(root / "model"),
                                 "--out-dir", str(out), "--candidate", "anduril-en")
            self.assertEqual(code, 1)
            self.assertFalse((out / "anduril-en.bin").exists())

    def test_threshold_must_be_a_fraction(self):
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            WAKE.parse_args(["--threshold", "20"])


if __name__ == "__main__":
    unittest.main()
