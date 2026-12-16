#!/usr/bin/env python3
"""Write Narsil assets images that wake the belly with "Anduril" through MultiNet.

The app binary is the same for WakeNet and MultiNet: the detector, its language,
threshold and phrases come from the assets partition. Each candidate is a copy of
the stock build/generated_assets.bin whose speech models are replaced. With
--patch, only the threshold of an existing image changes, such as a copy read
back from the board.

MultiNet gives every sound it hears to the closest phrase it knows, so each
candidate also lists decoys: words often said near the belly that sound close to
Anduril. A decoy takes those sounds and wakes nothing.
"""

import argparse
import json
import shutil
import sys
from pathlib import Path

SCRIPTS_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(SCRIPTS_DIR))

from build_default_assets import (  # noqa: E402
    configure_assets_models,
    pack_assets_entries,
    read_assets_entries,
)

PROJECT_DIR = SCRIPTS_DIR.parent
DEFAULT_BASE = PROJECT_DIR / "build" / "generated_assets.bin"
DEFAULT_MODEL_PATH = PROJECT_DIR / "managed_components" / "espressif__esp-sr" / "model"
DEFAULT_IDF_TARGET = "esp32p4"
BUILD_ONLY_OPTIONS = ("base", "esp_sr_model_path", "idf_target", "candidate")
ASSETS_PARTITION_SIZE = 8 * 1024 * 1024
LISTEN_WINDOW_MS = 3000
RESTORE_IMAGE = "hiesp"

DECOY_ACTION = "ignore"

CANDIDATES = {
    "anduril-en": {
        "model": "mn7_en",
        "language": "en",
        "commands": [
            ("anduril", "Anduril"),
            ("an do reel", "Anduril"),
            ("ahn doo rill", "Anduril"),
        ],
        "decoys": [
            ("nar sil", "Narsil"),
            ("an do bay", "anduve"),
            ("an dora", "Andorra"),
            ("android", "Android"),
            ("and then", "and then"),
            ("hello", "hello"),
        ],
    },
    "anduril-cn": {
        "model": "mn7_cn",
        "language": "cn",
        "commands": [
            ("an du li er", "Anduril"),
            ("an du li", "Anduril"),
        ],
        "decoys": [
            ("na er xi er", "Narsil"),
            ("an du bei", "anduve"),
            ("an duo la", "Andorra"),
            ("an zhuo", "Android"),
            ("ni hao", "ni hao"),
            ("hao de", "hao de"),
        ],
    },
}


def multinet_model_info(candidate, threshold):
    wake = [{"command": command, "text": text, "action": "wake"}
            for command, text in candidate["commands"]]
    decoys = [{"command": command, "text": text, "action": DECOY_ACTION}
              for command, text in candidate["decoys"]]
    return {
        "language": candidate["language"],
        "duration": LISTEN_WINDOW_MS,
        "threshold": threshold,
        "commands": wake + decoys,
    }


def build_candidate(name, base_assets, output, model_path, threshold, idf_target, name_length):
    candidate = CANDIDATES[name]
    model_dirs = [
        Path(model_path) / "multinet_model" / candidate["model"],
        Path(model_path) / "multinet_model" / "fst",
    ]
    for model_dir in model_dirs:
        if not model_dir.is_dir():
            raise ValueError(f"MultiNet model directory not found: {model_dir}")
    configure_assets_models(
        str(base_assets),
        str(output),
        [],
        [str(model_dir) for model_dir in model_dirs],
        idf_target=idf_target,
        multinet_model_info=multinet_model_info(candidate, threshold),
        name_length=name_length,
        max_size=ASSETS_PARTITION_SIZE,
    )


def patch_threshold(image, output, threshold, name_length):
    files = read_assets_entries(str(image), name_length)
    if "index.json" not in files:
        raise ValueError("The image has no index.json")
    data, width, height = files["index.json"]
    index = json.loads(data)
    model = index.get("multinet_model") if isinstance(index, dict) else None
    if not isinstance(model, dict):
        raise ValueError("The image has no MultiNet wake word to adjust")
    model["threshold"] = threshold
    files["index.json"] = (json.dumps(index, ensure_ascii=False).encode("utf-8"), width, height)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(pack_assets_entries(files, name_length))


def threshold_value(text):
    value = float(text)
    if not 0 < value < 1:
        raise argparse.ArgumentTypeError("threshold must be between 0 and 1, for example 0.20")
    return value


def parse_args(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--base", type=Path,
                        help="Stock assets image produced by the normal build "
                             "(default build/generated_assets.bin)")
    parser.add_argument("--esp-sr-model-path", type=Path,
                        help="ESP-SR model directory (default managed_components/espressif__esp-sr/model)")
    parser.add_argument("--out-dir", type=Path, default=PROJECT_DIR / "build" / "anduril",
                        help="Directory for the generated images")
    parser.add_argument("--threshold", type=threshold_value, default=0.10,
                        help="MultiNet detection threshold (default 0.10)")
    parser.add_argument("--patch", type=Path, metavar="IMAGE",
                        help="Change only the threshold of this existing assets image, such as "
                             "a backup read from the board, keeping every other byte")
    parser.add_argument("--idf-target", help=f"Target chip of the speech models (default {DEFAULT_IDF_TARGET})")
    parser.add_argument("--name-length", type=int, default=32,
                        help="Assets filename field length of the base image")
    parser.add_argument("--candidate", choices=sorted(CANDIDATES), action="append",
                        help="Build only this candidate (repeatable)")
    args = parser.parse_args(argv)
    if args.patch is not None:
        for name in BUILD_ONLY_OPTIONS:
            if getattr(args, name) is not None:
                parser.error(f"--patch cannot be combined with --{name.replace('_', '-')}")
    args.base = args.base or DEFAULT_BASE
    args.esp_sr_model_path = args.esp_sr_model_path or DEFAULT_MODEL_PATH
    args.idf_target = args.idf_target or DEFAULT_IDF_TARGET
    return args


def main(argv=None):
    args = parse_args(argv)
    if args.patch is not None:
        output = args.out_dir / f"{args.patch.stem}-threshold-{args.threshold:.2f}.bin"
        try:
            patch_threshold(args.patch, output, args.threshold, args.name_length)
        except (ValueError, OSError) as error:
            output.unlink(missing_ok=True)
            print(f"{args.patch}: {error}", file=sys.stderr)
            return 1
        print(f"{output} ({output.stat().st_size} bytes): {args.patch.name} "
              f"with threshold {args.threshold:.2f}")
        return 0
    if not args.base.is_file():
        print(f"Base assets not found: {args.base}. Run scripts/build.py first.", file=sys.stderr)
        return 1
    args.out_dir.mkdir(parents=True, exist_ok=True)

    restore = args.out_dir / f"{RESTORE_IMAGE}.bin"
    shutil.copyfile(args.base, restore)
    print(f"{restore} ({restore.stat().st_size} bytes): stock Hi ESP assets")

    for name in args.candidate or sorted(CANDIDATES):
        output = args.out_dir / f"{name}.bin"
        try:
            build_candidate(name, args.base, output, args.esp_sr_model_path, args.threshold,
                            args.idf_target, args.name_length)
        except (ValueError, OSError) as error:
            output.unlink(missing_ok=True)
            print(f"{name}: {error}", file=sys.stderr)
            return 1
        phrases = ", ".join(command for command, _ in CANDIDATES[name]["commands"])
        decoys = ", ".join(command for command, _ in CANDIDATES[name]["decoys"])
        print(f"{output} ({output.stat().st_size} bytes): {CANDIDATES[name]['model']}, "
              f"threshold {args.threshold:.2f}, phrases: {phrases}; decoys: {decoys}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
