"""Generates the placeholder block textures for Shardfall (assets/textures/blocks/*.png).

These are procedural, hand-tuned "painted" textures: good enough to build and test the
voxel engine, and easy to replace one by one with hand-painted art later (same file name,
any square size; all layers are resampled to the size of the first one).

Requires Pillow:   pip install pillow
Usage:             python tools/generate_block_textures.py [output_folder]

Each texture covers ONE block face (0.5 m). Don't paint block outlines: the engine adds
the bevelled edge in the shader (engine/shaders/voxel.frag).
"""

import math
import os
import random
import sys

from PIL import Image

SIZE = 32


def clamp(v, lo=0, hi=255):
    return max(lo, min(hi, int(round(v))))


class Noise:
    """Tileable value noise, so textures repeat seamlessly across neighbouring blocks."""

    def __init__(self, seed, cells):
        rnd = random.Random(seed)
        self.cells = cells
        self.v = [[rnd.random() for _ in range(cells)] for _ in range(cells)]

    def at(self, x, y):
        c = self.cells
        fx, fy = x * c / SIZE, y * c / SIZE
        x0, y0 = int(math.floor(fx)) % c, int(math.floor(fy)) % c
        x1, y1 = (x0 + 1) % c, (y0 + 1) % c
        tx, ty = fx - math.floor(fx), fy - math.floor(fy)
        tx, ty = tx * tx * (3 - 2 * tx), ty * ty * (3 - 2 * ty)
        a = self.v[y0][x0] + (self.v[y0][x1] - self.v[y0][x0]) * tx
        b = self.v[y1][x0] + (self.v[y1][x1] - self.v[y1][x0]) * tx
        return a + (b - a) * ty


def fbm(seed, octaves=(4, 8, 16), weights=(0.55, 0.3, 0.15)):
    layers = [Noise(seed * 31 + i, o) for i, o in enumerate(octaves)]
    return lambda x, y: sum(w * n.at(x, y) for w, n in zip(weights, layers))


def mix(a, b, t):
    return tuple(a[i] + (b[i] - a[i]) * t for i in range(3))


def shade(c, f):
    return tuple(ch * f for ch in c)


def make(fn):
    img = Image.new("RGBA", (SIZE, SIZE))
    px = img.load()
    for y in range(SIZE):
        for x in range(SIZE):
            r, g, b = fn(x, y)
            px[x, y] = (clamp(r), clamp(g), clamp(b), 255)
    return img


def speckled(seed, base, dark, light, contrast=1.0, speck=0.0):
    n = fbm(seed)
    rnd = random.Random(seed)
    specks = {(rnd.randrange(SIZE), rnd.randrange(SIZE)) for _ in range(int(speck * SIZE * SIZE))}

    def f(x, y):
        t = (n(x, y) - 0.5) * contrast + 0.5
        c = mix(dark, base, min(1, t * 2)) if t < 0.5 else mix(base, light, (t - 0.5) * 2)
        if (x, y) in specks:
            c = shade(c, 0.78)
        return c

    return f


def grass_top():
    n = fbm(11, (4, 8, 32), (0.4, 0.3, 0.3))
    rnd = random.Random(5)
    blades = {(rnd.randrange(SIZE), rnd.randrange(SIZE)) for _ in range(140)}

    def f(x, y):
        t = n(x, y)
        c = mix((56, 92, 34), (92, 128, 52), t)
        if (x, y) in blades:
            c = shade(c, 1.18)
        return c

    return f


def grass_side():
    dirt = speckled(21, (112, 80, 54), (78, 54, 36), (138, 102, 70), 1.2, 0.05)
    top = grass_top()
    edge = Noise(3, 8)

    def f(x, y):
        depth = 5 + edge.at(x, 0) * 5
        if y < depth:
            return top(x, y)
        if y < depth + 1.2:
            return shade(top(x, y), 0.8)
        return dirt(x, y)

    return f


def stone():
    return speckled(31, (128, 128, 126), (92, 92, 92), (158, 156, 152), 1.4, 0.04)


def cobblestone():
    rnd = random.Random(41)
    pts = [(rnd.uniform(0, SIZE), rnd.uniform(0, SIZE), rnd.uniform(0.85, 1.12)) for _ in range(9)]
    n = fbm(42)

    def f(x, y):
        d = []
        for px_, py_, s in pts:
            for ox in (-SIZE, 0, SIZE):
                for oy in (-SIZE, 0, SIZE):
                    d.append((math.hypot(x - px_ - ox, y - py_ - oy), s))
        d.sort()
        (d1, s1), (d2, _) = d[0], d[1]
        edgeT = min(1.0, (d2 - d1) / 2.2)
        c = shade((126, 124, 120), s1 * (0.85 + 0.3 * n(x, y)))
        return mix((70, 68, 66), c, edgeT)

    return f


def sand():
    return speckled(51, (214, 196, 146), (186, 166, 118), (232, 218, 172), 1.0, 0.06)


def gravel():
    return speckled(61, (128, 120, 112), (86, 80, 74), (168, 160, 150), 2.2, 0.12)


def snow():
    return speckled(71, (234, 240, 248), (204, 214, 230), (250, 252, 255), 0.8)


def log_side(seed, bark, barkDark):
    n = Noise(seed, 16)
    m = fbm(seed + 1)

    def f(x, y):
        stripe = 0.5 + 0.5 * math.sin((x + n.at(x, y) * 6) * 1.1)
        t = 0.6 * stripe + 0.4 * m(x, y)
        return mix(barkDark, bark, t)

    return f


def log_top(seed, wood, ring, bark):
    n = fbm(seed)

    def f(x, y):
        cx, cy = x - SIZE / 2 + 0.5, y - SIZE / 2 + 0.5
        r = math.hypot(cx, cy)
        if max(abs(cx), abs(cy)) > SIZE / 2 - 2.2:
            return bark
        rings = 0.5 + 0.5 * math.sin(r * 1.5 + n(x, y) * 3)
        return mix(ring, wood, rings)

    return f


def planks(seed, light, dark):
    n = fbm(seed, (2, 8, 32), (0.3, 0.3, 0.4))

    def f(x, y):
        row = y // 8
        grain = n((x + row * 11) % SIZE, y)
        c = mix(dark, light, 0.35 + 0.65 * grain)
        if y % 8 == 0:
            c = shade(c, 0.62)
        offset = (row * 13) % SIZE
        if (x + offset) % SIZE == 0:
            c = shade(c, 0.7)
        return c

    return f


def leaves(seed, base, dark):
    n = fbm(seed, (4, 16, 32), (0.3, 0.3, 0.4))
    rnd = random.Random(seed)
    holes = {(rnd.randrange(SIZE), rnd.randrange(SIZE)) for _ in range(70)}

    def f(x, y):
        c = mix(dark, base, n(x, y))
        if (x, y) in holes:
            c = shade(c, 0.55)
        return c

    return f


def bricks(seed, brick, mortar, rows=4):
    n = fbm(seed)
    h = SIZE // rows

    def f(x, y):
        row = y // h
        bx = (x + (row % 2) * (SIZE // 4)) % SIZE
        if y % h == 0 or bx % (SIZE // 2) == 0:
            return shade(mortar, 0.9 + 0.2 * n(x, y))
        tint = 0.85 + 0.3 * Noise(seed + row * 7 + bx // (SIZE // 2), 2).at(0, 0)
        return shade(brick, tint * (0.9 + 0.2 * n(x, y)))

    return f


def stone_bricks():
    return bricks(81, (132, 130, 126), (86, 84, 80), rows=2)


def red_bricks():
    return bricks(91, (150, 72, 54), (188, 178, 160), rows=4)


def basalt():
    n = fbm(101)

    def f(x, y):
        col = 0.5 + 0.5 * math.cos(x / SIZE * math.tau * 2)
        return mix((40, 40, 46), (76, 74, 82), 0.5 * n(x, y) + 0.5 * col * 0.6)

    return f


def moss():
    return speckled(111, (78, 118, 52), (50, 82, 36), (110, 150, 70), 1.6, 0.08)


def ore(seed, fleck):
    base = stone()
    rnd = random.Random(seed)
    centers = [(rnd.uniform(3, SIZE - 3), rnd.uniform(3, SIZE - 3)) for _ in range(6)]

    def f(x, y):
        for cx, cy in centers:
            d = math.hypot(x - cx, y - cy)
            if d < 2.3:
                return shade(fleck, 1.15 - d * 0.12)
        return base(x, y)

    return f


def shard_crystal():
    n = fbm(131)

    def f(x, y):
        facet = abs(((x + y) % 16) - 8) / 8.0
        t = 0.55 * facet + 0.45 * n(x, y)
        return mix((70, 150, 220), (190, 240, 255), t)

    return f


def glow_lantern():
    def f(x, y):
        cx, cy = abs(x - 15.5), abs(y - 15.5)
        if cx > 13 or cy > 13:
            return (58, 46, 36)
        if (x % 8 == 0) or (y % 8 == 0):
            return (82, 64, 44)
        r = math.hypot(cx, cy) / 16
        return mix((255, 236, 170), (255, 170, 80), r)

    return f


def wool():
    n = fbm(141, (8, 16, 32), (0.3, 0.3, 0.4))
    return lambda x, y: mix((206, 204, 198), (240, 238, 232), n(x, y))


def roof_tiles():
    n = fbm(151)

    def f(x, y):
        row = y // 8
        bx = (x + (row % 2) * 4) % 8
        curve = 1.0 - (abs(bx - 3.5) / 4.0) ** 2 * 0.35
        c = shade((120, 58, 46), curve * (0.85 + 0.3 * n(x, y)))
        if y % 8 == 7:
            c = shade(c, 0.6)
        return c

    return f


TEXTURES = {
    "grass_top": grass_top(),
    "grass_side": grass_side(),
    "dirt": speckled(21, (112, 80, 54), (78, 54, 36), (138, 102, 70), 1.2, 0.05),
    "stone": stone(),
    "cobblestone": cobblestone(),
    "sand": sand(),
    "gravel": gravel(),
    "snow": snow(),
    "oak_log": log_side(161, (110, 84, 56), (64, 46, 30)),
    "oak_log_top": log_top(162, (176, 140, 92), (138, 104, 64), (82, 60, 38)),
    "oak_planks": planks(171, (178, 140, 90), (128, 96, 60)),
    "oak_leaves": leaves(181, (70, 128, 48), (36, 78, 30)),
    "birch_log": log_side(191, (226, 222, 210), (60, 56, 52)),
    "birch_log_top": log_top(192, (220, 202, 160), (186, 166, 124), (214, 210, 200)),
    "birch_planks": planks(201, (222, 204, 160), (186, 166, 122)),
    "stone_bricks": stone_bricks(),
    "bricks": red_bricks(),
    "basalt": basalt(),
    "moss": moss(),
    "copper_ore": ore(211, (210, 120, 70)),
    "iron_ore": ore(221, (214, 182, 156)),
    "shard_crystal": shard_crystal(),
    "glow_lantern": glow_lantern(),
    "wool": wool(),
    "roof_tiles": roof_tiles(),
}


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "assets", "textures", "blocks")
    os.makedirs(out, exist_ok=True)
    for name, fn in TEXTURES.items():
        make(fn).save(os.path.join(out, name + ".png"))
    print(f"Wrote {len(TEXTURES)} textures ({SIZE}x{SIZE}) to {os.path.abspath(out)}")


if __name__ == "__main__":
    main()
