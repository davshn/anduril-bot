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
            for name, language, phrases, decoys in (
                ("anduril-en", "en", ["anduril", "an do reel", "ahn doo rill"],
                 ["nar sil", "an do bay", "an dora", "android", "and then", "hello"]),
                ("anduril-cn", "cn", ["an du li er", "an du li"],
                 ["na er xi er", "an du bei", "an duo la", "an zhuo", "ni hao", "hao de"]),
            ):
                files = BUILD.read_assets_entries(str(out / f"{name}.bin"))
                index = json.loads(files["index.json"][0])
                model = index["multinet_model"]
                self.assertEqual(model["language"], language)
                self.assertEqual(model["threshold"], 0.15)
                commands = model["commands"]
                self.assertEqual([c["command"] for c in commands], phrases + decoys)
                self.assertEqual([c["action"] for c in commands],
                                 ["wake"] * len(phrases) + ["ignore"] * len(decoys))
                self.assertTrue(all(c["text"] == "Anduril" for c in commands[:len(phrases)]))
                self.assertEqual(index["srmodels"], "srmodels.bin")
                self.assertNotEqual(files["srmodels.bin"][0], b"wakenet")
                self.assertEqual(files["font.bin"][0], b"font-data")

    def test_only_anduril_wakes_the_belly(self):
        for name, candidate in WAKE.CANDIDATES.items():
            with self.subTest(candidate=name):
                model = WAKE.multinet_model_info(candidate, 0.10)
                woken = {c["text"] for c in model["commands"] if c["action"] == "wake"}
                self.assertEqual(woken, {"Anduril"})
                commands = [c["command"].lower() for c in model["commands"]]
                self.assertEqual(len(commands), len(set(commands)))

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

    def test_default_threshold_is_the_measured_belly_value(self):
        self.assertEqual(WAKE.parse_args([]).threshold, 0.10)

    def test_build_options_keep_their_defaults(self):
        args = WAKE.parse_args([])
        self.assertEqual(args.base, ROOT / "build" / "generated_assets.bin")
        self.assertEqual(args.esp_sr_model_path, ROOT / "managed_components" / "espressif__esp-sr" / "model")
        self.assertEqual(args.idf_target, "esp32p4")

    def test_patch_rejects_options_it_would_ignore(self):
        for option in (["--base", "x.bin"], ["--esp-sr-model-path", "model"], ["--idf-target", "esp32s3"],
                       ["--candidate", "anduril-cn"]):
            with self.subTest(option=option[0]), tempfile.TemporaryDirectory() as directory:
                out = Path(directory) / "out"
                with contextlib.redirect_stderr(io.StringIO()) as stderr, self.assertRaises(SystemExit) as exit:
                    WAKE.main(["--patch", "board.bin", "--out-dir", str(out), *option])
                self.assertEqual(exit.exception.code, 2)
                self.assertIn(f"--patch cannot be combined with {option[0]}", stderr.getvalue())
                self.assertFalse(out.exists())

    def test_patch_changes_only_the_threshold_of_an_existing_image(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            board = root / "assets-device-before.bin"
            index = {"version": 1, "srmodels": "srmodels.bin", "text_font": "font.bin",
                     "multinet_model": {"language": "cn", "duration": 3000, "threshold": 0.2,
                                        "commands": [{"command": "an du li", "text": "Anduril",
                                                      "action": "wake"}]}}
            board.write_bytes(BUILD.pack_assets_entries({
                "font.bin": (b"font-data", 0, 0),
                "index.json": (json.dumps(index, ensure_ascii=False).encode("utf-8"), 0, 0),
                "happy.png": (b"png-data", 64, 48),
                "srmodels.bin": (b"multinet", 0, 0),
            }))
            out = root / "out"

            code = self.run_main("--patch", str(board), "--out-dir", str(out), "--threshold", "0.10")

            self.assertEqual(code, 0)
            patched = out / "assets-device-before-threshold-0.10.bin"
            self.assertEqual(sorted(p.name for p in out.iterdir()), [patched.name])
            before = board.read_bytes()
            after = patched.read_bytes()
            self.assertEqual(len(after), len(before))
            changed = [i for i, (a, b) in enumerate(zip(before, after)) if a != b]
            self.assertTrue(changed and all(i < 12 for i in changed[:-1]))
            self.assertEqual(after[changed[-1]:changed[-1] + 1], b"1")
            original = BUILD.read_assets_entries(str(board))
            files = BUILD.read_assets_entries(str(patched))
            self.assertEqual(list(files), list(original))
            for name in ("font.bin", "happy.png", "srmodels.bin"):
                self.assertEqual(files[name], original[name])
            index["multinet_model"]["threshold"] = 0.1
            self.assertEqual(json.loads(files["index.json"][0]), index)

    def test_patch_refuses_an_image_without_multinet(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            base = root / "generated_assets.bin"
            write_base_assets(base)
            out = root / "out"
            code = self.run_main("--patch", str(base), "--out-dir", str(out))
            self.assertEqual(code, 1)
            self.assertFalse(out.exists() and any(out.iterdir()))


if __name__ == "__main__":
    unittest.main()
