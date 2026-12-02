"""Pack the head's lyrics font, head/main/lyrics_font.bin, from Noto Sans.

The glyphs come from the LVGL C fonts of the 78/noto-fonts component the belly already uses
(managed_components/78__xiaozhi-fonts, fetched by a belly build): Noto Sans at 30 and 20 px,
4 bits per pixel, uncompressed. Only printable ASCII and Latin-1 are kept, which covers Spanish
and English lyrics; the server turns typographic quotes and dashes into ASCII first.

Run it from the repository root:

    python3 head/tools/make-lyrics-font.py

Format, little-endian:

    "LYF1", u8 font count, then per font, largest first:
      u8 size, u8 ascent, u8 descent, u16 glyph count,
      glyph count x {u16 codepoint, u16 advance in 1/16 px, u8 box width, u8 box height,
                     i8 x offset, i8 y offset above the baseline, u32 bitmap offset},
      u32 bitmap bytes, then the bitmaps: 4 bits per pixel, high nibble first, rows packed
      without padding, each glyph starting on a byte.

Noto Sans is under the SIL Open Font License 1.1.
"""

import argparse
import re
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SOURCES = ROOT / "managed_components" / "78__xiaozhi-fonts" / "src"
SIZES = (30, 20)
RANGES = ((0x20, 0x7E), (0xA1, 0xFF))
GLYPH = struct.Struct("<HHBBbbI")


def strip_comments(text):
    return re.sub(r"/\*.*?\*/", "", text, flags=re.DOTALL)


def array_body(text, name):
    match = re.search(re.escape(name) + r"\[\]\s*=\s*\{(.*?)\};", text, flags=re.DOTALL)
    if match is None:
        raise SystemExit(f"{name} not found")
    return match.group(1)


def load_lvgl_font(path):
    raw = path.read_text(encoding="utf-8")
    if "--no-compress" not in raw or ".bpp = 4" not in raw or ".bitmap_format = 0" not in raw:
        raise SystemExit(f"{path.name}: expected an uncompressed 4 bpp LVGL font")
    text = strip_comments(raw)
    bitmap = bytes(int(value, 16) for value in re.findall(r"0x[0-9a-fA-F]+", array_body(text, "glyph_bitmap")))
    glyphs = [
        {key: int(value) for key, value in re.findall(r"\.(\w+)\s*=\s*(-?\d+)", entry)}
        for entry in re.findall(r"\{([^{}]*)\}", array_body(text, "glyph_dsc"))
    ]
    cmaps = {}
    for entry in re.findall(r"\{([^{}]*)\}", array_body(text, "cmaps")):
        fields = dict(re.findall(r"\.(\w+)\s*=\s*([\w]+)", entry))
        if fields.get("type") == "LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY":
            cmaps[int(fields["range_start"])] = (int(fields["range_length"]), int(fields["glyph_id_start"]))
    return bitmap, glyphs, cmaps


def pack_font(size):
    bitmap, glyphs, cmaps = load_lvgl_font(SOURCES / f"font_noto_sans_basic_{size}_4.c")
    entries = []
    blob = bytearray()
    for first, last in RANGES:
        length, glyph_start = cmaps[first]
        if first + length - 1 < last:
            raise SystemExit(f"{size} px: range {first:#x}-{last:#x} is not complete")
        for codepoint in range(first, last + 1):
            glyph = glyphs[glyph_start + codepoint - first]
            width, height = glyph["box_w"], glyph["box_h"]
            count = (width * height + 1) // 2
            start = glyph["bitmap_index"]
            entries.append((codepoint, glyph["adv_w"], width, height, glyph["ofs_x"], glyph["ofs_y"], len(blob)))
            blob += bitmap[start : start + count]
    ascent = max(entry[5] + entry[3] for entry in entries)
    descent = max(-entry[5] for entry in entries)
    out = struct.pack("<BBBH", size, ascent, descent, len(entries))
    out += b"".join(GLYPH.pack(*entry) for entry in entries)
    out += struct.pack("<I", len(blob)) + bytes(blob)
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("-o", "--output", type=Path, default=ROOT / "head" / "main" / "lyrics_font.bin")
    args = parser.parse_args()
    data = b"LYF1" + bytes([len(SIZES)]) + b"".join(pack_font(size) for size in SIZES)
    args.output.write_bytes(data)
    print(f"{args.output}: {len(data)} bytes")


if __name__ == "__main__":
    main()
