"""Build head/main/anduril.bin from Anduril's art.

usage: python make-anduril.py <art-dir> <out.bin>

<art-dir> holds anduril-neutral.png, anduril-blink.png (the neutral face with
the eyes closed), one anduril-<face>.png per expression in FACES and, for the
faces with open eyes, anduril-<face>-blink.png with those eyes closed. All are
the same size and lined up with the neutral face. The file holds everything
the head animates, little-endian:

    "ANDR"  u16 version (2)  u16 width  u16 height
    u16 eye_x eye_y eye_w eye_h
    u16 gem_count  u16 face_count
    gem_count x (u16 x y w h)
    face_count x (u16 x y w h  u16 blink_x blink_y blink_w blink_h)
    base sprite          width * height * 2 bytes, RGB565 big-endian
    closed-eyes patch    eye_w * eye_h * 2 bytes, RGB565 big-endian
    one mask per gem     w * h bytes, 1 where the pixel is part of the gem
    per face             its patch, w * h * 2 bytes, then its closed-eyes
                         patch, blink_w * blink_h * 2 bytes (all zero and
                         empty for a face that does not blink)

Faces follow the order of FACES, which matches anduril_face_t in anduril.h;
the neutral face is the base sprite itself. Every rectangle is in sprite
coordinates.

Black is transparent in the prism, so the background is forced to pure black
and the art is brightened: dark browns and greens look dim in the cube.
"""

import os
import struct
import sys

from PIL import Image, ImageChops, ImageEnhance

FACES = ["happy", "sad", "angry", "surprised", "thinking", "loving", "sleepy"]
MAX_W = 220
MAX_H = 200
BRIGHTNESS = 1.25
SATURATION = 1.15
BLACK_BELOW = 18
CHANGE_DIFF = 60
GEM_SIDE = 0.3


def to_rgb565_be(pixels):
    out = bytearray()
    for r, g, b in pixels:
        c = (r & 0xF8) << 8 | (g & 0xFC) << 3 | b >> 3
        out += struct.pack(">H", c)
    return bytes(out)


def bbox(points):
    xs = [p[0] for p in points]
    ys = [p[1] for p in points]
    return min(xs), min(ys), max(xs) - min(xs) + 1, max(ys) - min(ys) + 1


def is_gem(r, g, b):
    return r > 195 and 100 <= g <= 220 and b < 110 and r - b > 100


def largest_cluster(points):
    left = set(points)
    best = set()
    while left:
        seed = left.pop()
        cluster, todo = {seed}, [seed]
        while todo:
            x, y = todo.pop()
            for n in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
                if n in left:
                    left.remove(n)
                    cluster.add(n)
                    todo.append(n)
        if len(cluster) > len(best):
            best = cluster
    return best


def prepare(image, box, size):
    art = image.crop(box).resize(size, Image.LANCZOS)
    art = ImageEnhance.Brightness(art).enhance(BRIGHTNESS)
    art = ImageEnhance.Color(art).enhance(SATURATION)
    px = art.load()
    for y in range(art.height):
        for x in range(art.width):
            if max(px[x, y]) < BLACK_BELOW:
                px[x, y] = (0, 0, 0)
    return art


def changed_rect(base, other, name, base_name="anduril-neutral.png"):
    diff = ImageChops.difference(base, other).convert("L")
    dpx = diff.load()
    w, h = base.size
    changed = [(x, y) for y in range(h) for x in range(w) if dpx[x, y] > CHANGE_DIFF]
    if not changed:
        sys.exit("%s does not differ from %s" % (name, base_name))
    x, y, rw, rh = bbox(changed)
    x, y = max(x - 2, 0), max(y - 2, 0)
    return x, y, min(rw + 4, w - x), min(rh + 4, h - y)


def main():
    if len(sys.argv) != 3:
        print(__doc__.splitlines()[2], file=sys.stderr)
        sys.exit(2)
    art_dir = sys.argv[1]

    def load(name):
        return Image.open(os.path.join(art_dir, "anduril-%s.png" % name)).convert("RGB")

    neutral = load("neutral")
    blinking = [name for name in FACES if os.path.exists(os.path.join(art_dir, "anduril-%s-blink.png" % name))]
    others = {name: load(name) for name in ["blink"] + FACES + ["%s-blink" % name for name in blinking]}
    for name, image in others.items():
        if image.size != neutral.size:
            sys.exit("anduril-%s.png is not the size of anduril-neutral.png" % name)

    box = neutral.convert("L").point(lambda v: 255 if v > 24 else 0).getbbox()
    if box is None:
        sys.exit("neutral art is all black")
    bw, bh = box[2] - box[0], box[3] - box[1]
    scale = min(MAX_W / bw, MAX_H / bh)
    size = (round(bw * scale), round(bh * scale))

    raw = neutral.crop(box).resize(size, Image.LANCZOS)
    base = prepare(neutral, box, size)
    layers = {name: prepare(image, box, size) for name, image in others.items()}
    w, h = base.size

    ex, ey, ew, eh = changed_rect(base, layers["blink"], "anduril-blink.png")

    rpx = raw.load()
    gems = []
    for lo, hi in ((0, int(w * GEM_SIDE)), (w - int(w * GEM_SIDE), w)):
        points = [
            (x, y)
            for y in range(h)
            for x in range(lo, hi)
            if is_gem(*rpx[x, y]) and not (ex <= x < ex + ew and ey <= y < ey + eh)
        ]
        if not points:
            sys.exit("no gem found between columns %d and %d" % (lo, hi))
        gem = largest_cluster(points)
        gx, gy, gw, gh = bbox(gem)
        mask = bytes(1 if (gx + x, gy + y) in gem else 0 for y in range(gh) for x in range(gw))
        gems.append(((gx, gy, gw, gh), mask))

    faces = []
    for name in FACES:
        rect = changed_rect(base, layers[name], "anduril-%s.png" % name)
        blink, closed = (0, 0, 0, 0), None
        if name in blinking:
            closed = layers["%s-blink" % name]
            blink = changed_rect(layers[name], closed, "anduril-%s-blink.png" % name, "anduril-%s.png" % name)
        faces.append((name, rect, layers[name], blink, closed))

    out = bytearray(b"ANDR")
    out += struct.pack("<HHH", 2, w, h)
    out += struct.pack("<HHHH", ex, ey, ew, eh)
    out += struct.pack("<HH", len(gems), len(faces))
    for rect, _ in gems:
        out += struct.pack("<HHHH", *rect)
    for _, rect, _, blink, _ in faces:
        out += struct.pack("<HHHHHHHH", *rect, *blink)
    out += to_rgb565_be(base.get_flattened_data())
    out += to_rgb565_be(layers["blink"].crop((ex, ey, ex + ew, ey + eh)).get_flattened_data())
    for _, mask in gems:
        out += mask
    for _, (fx, fy, fw, fh), layer, (bx, by, bw, bh), closed in faces:
        out += to_rgb565_be(layer.crop((fx, fy, fx + fw, fy + fh)).get_flattened_data())
        if closed is not None:
            out += to_rgb565_be(closed.crop((bx, by, bx + bw, by + bh)).get_flattened_data())
    with open(sys.argv[2], "wb") as f:
        f.write(out)
    print("wrote %s (%d bytes): sprite %dx%d, eyes %s, gems %s"
          % (sys.argv[2], len(out), w, h, (ex, ey, ew, eh), [r for r, _ in gems]))
    for name, rect, _, blink, _ in faces:
        print("  %s patch %s, blink %s" % (name, rect, blink))


if __name__ == "__main__":
    main()
