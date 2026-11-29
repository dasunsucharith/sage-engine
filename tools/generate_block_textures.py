"""Generates Shardfall's block textures: assets/textures/blocks/<name>.png (colour) and
<name>_n.png (normal map) for every block face texture.

Each texture is painted procedurally at 64 x 64 px (128 texels per metre) together with a
HEIGHT map (cracks and mortar are low, pebbles and bark ridges are high). The height map is
turned into a normal map, which the voxel shader uses to light the surface detail in 3D.
All patterns tile seamlessly, so neighbouring blocks join without visible seams.

Replace any texture with hand-painted art by saving a PNG with the same name (any square
size; layers are resampled to the size of the first texture). A missing *_n.png simply
means "flat". Don't paint block outlines: the engine adds the bevel in the shader.

Requires numpy and Pillow:   pip install numpy pillow
Usage:                       python tools/generate_block_textures.py [output_folder]
"""

import os
import sys

import numpy as np
from PIL import Image

S = 64  # Pixels per block face
YY, XX = np.mgrid[0:S, 0:S].astype(np.float64)


# --------------------------------------------------------------------------------------
# Tileable building blocks
# --------------------------------------------------------------------------------------
def vnoise(cells, seed):
    """Smooth value noise in 0..1 that wraps around at the edges."""
    rng = np.random.default_rng(seed)
    g = rng.random((cells, cells))
    u = XX * cells / S
    v = YY * cells / S
    x0, y0 = np.floor(u).astype(int), np.floor(v).astype(int)
    fx, fy = u - x0, v - y0
    fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
    x0, y0 = x0 % cells, y0 % cells
    x1, y1 = (x0 + 1) % cells, (y0 + 1) % cells
    a = g[y0, x0] + (g[y0, x1] - g[y0, x0]) * fx
    b = g[y1, x0] + (g[y1, x1] - g[y1, x0]) * fx
    return a + (b - a) * fy


def fbm(seed, octaves=((4, 0.5), (8, 0.27), (16, 0.15), (32, 0.08))):
    total = sum(w for _, w in octaves)
    return sum(vnoise(c, seed + i * 97) * w for i, (c, w) in enumerate(octaves)) / total


def voronoi(n, seed, jitter=1.0, aspect=1.0):
    """Cells around n random points (wrapping). Returns F1, F2 distances (px) and cell ids."""
    rng = np.random.default_rng(seed)
    pts = rng.random((n, 2)) * S
    f1 = np.full((S, S), 1e9)
    f2 = np.full((S, S), 1e9)
    ids = np.zeros((S, S), int)
    for i, (px, py) in enumerate(pts):
        for ox in (-S, 0, S):
            for oy in (-S, 0, S):
                d = np.sqrt(((XX - px - ox) * aspect) ** 2 + (YY - py - oy) ** 2)
                closer = d < f1
                f2 = np.where(closer, f1, np.minimum(f2, d))
                ids = np.where(closer, i, ids)
                f1 = np.where(closer, d, f1)
    return f1, f2, ids


def cracks(seed, count, length, wobble=0.6):
    """Thin wandering lines (wrapping): 1 on the crack, 0 elsewhere."""
    rng = np.random.default_rng(seed)
    m = np.zeros((S, S))
    for _ in range(count):
        x, y = rng.random(2) * S
        ang = rng.random() * 6.283
        for _ in range(length):
            ang += rng.normal(0, wobble)
            x, y = (x + np.cos(ang)) % S, (y + np.sin(ang)) % S
            m[int(y) % S, int(x) % S] = 1.0
    # Soften slightly so cracks have a dark core and a faint edge.
    soft = (m + 0.35 * (np.roll(m, 1, 0) + np.roll(m, -1, 0) + np.roll(m, 1, 1) + np.roll(m, -1, 1))) / 1.0
    return np.clip(soft, 0, 1)


def dots(seed, count, rmin, rmax):
    """Round bumps (pebbles, nuggets): returns height 0..1 and per-dot id mask."""
    rng = np.random.default_rng(seed)
    h = np.zeros((S, S))
    idm = np.full((S, S), -1)
    for i in range(count):
        cx, cy = rng.random(2) * S
        r = rng.uniform(rmin, rmax)
        for ox in (-S, 0, S):
            for oy in (-S, 0, S):
                d = np.sqrt((XX - cx - ox) ** 2 + (YY - cy - oy) ** 2) / r
                bump = np.sqrt(np.clip(1 - d * d, 0, 1))
                take = bump > h
                idm = np.where(take & (bump > 0), i, idm)
                h = np.maximum(h, bump)
    return h, idm


def col(*rgb):
    return np.array(rgb, dtype=np.float64) / 255.0


def lerp(a, b, t):
    t = np.clip(t, 0, 1)[..., None] if np.ndim(t) else t
    return a + (b - a) * t


def ramp(t, stops):
    """Colour gradient: stops = [(t, colour), ...] sorted by t."""
    t = np.clip(t, 0, 1)
    out = np.zeros((S, S, 3)) + stops[0][1]
    for (t0, c0), (t1, c1) in zip(stops, stops[1:]):
        k = np.clip((t - t0) / max(t1 - t0, 1e-6), 0, 1)[..., None]
        inside = (t >= t0)[..., None]
        out = np.where(inside, c0 + (c1 - c0) * k, out)
    return out


def shade(c, f):
    return c * np.asarray(f)[..., None] if np.ndim(f) else c * f


# --------------------------------------------------------------------------------------
# Textures: each returns (colour HxWx3 in 0..1 sRGB, height HxW in 0..1, normal strength)
# --------------------------------------------------------------------------------------
def grass_top():
    n = fbm(11)
    patches = fbm(12, ((2, 0.6), (4, 0.4)))
    c = ramp(n, [(0.0, col(44, 82, 30)), (0.45, col(70, 118, 44)), (1.0, col(110, 150, 62))])
    c = lerp(c, col(124, 140, 60), np.clip((patches - 0.62) * 3, 0, 0.45))  # Sun-dried patches
    rng = np.random.default_rng(13)
    h = n * 0.3
    for _ in range(420):  # Blade tips
        x, y = rng.integers(0, S, 2)
        length = rng.integers(2, 5)
        dx = rng.choice([-1, 0, 1])
        bright = rng.uniform(1.05, 1.35)
        for k in range(length):
            xx, yy = (x + dx * k // 2) % S, (y - k) % S
            c[yy, xx] = np.clip(c[yy, xx] * bright, 0, 1)
            h[yy, xx] = 0.5 + 0.5 * k / length
    return c, h, 2.2


def dirt_tex(seed=21):
    n = fbm(seed)
    f1, f2, ids = voronoi(18, seed + 1)
    clod = np.clip((f2 - f1) / 6, 0, 1)
    base = ramp(n, [(0.0, col(78, 52, 34)), (0.5, col(110, 76, 50)), (1.0, col(140, 102, 70))])
    rng = np.random.default_rng(seed + 2)
    tint = rng.uniform(0.85, 1.12, 18)[ids]
    c = shade(base, tint * (0.8 + 0.25 * clod))
    peb, pid = dots(seed + 3, 10, 1.0, 2.2)
    c = lerp(c, col(120, 112, 100), (peb > 0.05) * 0.85)
    h = 0.55 * clod + 0.25 * n + 0.5 * peb
    return c, h, 2.5


def grass_side():
    dc, dh, _ = dirt_tex(22)
    gc, gh, _ = grass_top()
    edge = 9 + vnoise(8, 23)[0] * 0 + vnoise(16, 24)[0:1, :].repeat(S, 0) * 9  # Ragged grass edge per column
    rng = np.random.default_rng(25)
    drips = (rng.random(S) < 0.22) * rng.integers(2, 8, S)
    limit = edge + drips[None, :]
    is_grass = YY < limit
    shadow = (YY >= limit) & (YY < limit + 2)
    c = np.where(is_grass[..., None], gc, dc)
    c = np.where(shadow[..., None], dc * 0.62, c)
    h = np.where(is_grass, 0.6 + 0.3 * gh, dh * 0.8)
    return c, h, 2.5


def stone_tex(seed=31, base=(128, 128, 126)):
    n = fbm(seed)
    big = fbm(seed + 1, ((2, 0.6), (4, 0.4)))
    cr = cracks(seed + 2, 3, 26, 0.3) * 0.7
    b = col(*base)
    c = shade(np.zeros((S, S, 3)) + b, 0.78 + 0.32 * n + 0.18 * (big - 0.5))
    rng = np.random.default_rng(seed + 3)
    speck = rng.random((S, S))
    c = np.where((speck > 0.965)[..., None], c * 1.18, c)
    c = np.where((speck < 0.03)[..., None], c * 0.75, c)
    c = shade(c, 1 - 0.38 * cr)
    h = 0.5 * n + 0.3 * big - 0.5 * cr
    return c, h, 3.0


def cobblestone():
    f1, f2, ids = voronoi(11, 41, aspect=1.0)
    edge = np.clip((f2 - f1) / 3.2, 0, 1)
    n = fbm(42)
    rng = np.random.default_rng(43)
    tone = rng.uniform(0.75, 1.15, 11)[ids]
    hue = rng.integers(0, 3, 11)[ids]
    greys = np.stack([col(130, 128, 122), col(118, 116, 112), col(138, 130, 116)])
    c = greys[hue] * (tone * (0.82 + 0.3 * n))[..., None]
    c = lerp(col(56, 54, 50), c, edge ** 0.6)
    dome = np.sqrt(np.clip(edge, 0, 1))
    h = 0.75 * dome + 0.2 * n
    return c, h, 4.0


def sand():
    n = fbm(51, ((8, 0.4), (16, 0.3), (32, 0.3)))
    ripple = 0.5 + 0.5 * np.sin((YY + 4 * vnoise(4, 52)) / S * 6.283 * 4)
    c = ramp(n, [(0.0, col(196, 172, 122)), (0.5, col(218, 198, 148)), (1.0, col(236, 222, 176))])
    c = shade(c, 0.94 + 0.08 * ripple)
    rng = np.random.default_rng(53)
    g = rng.random((S, S))
    c = np.where((g > 0.97)[..., None], c * 0.82, c)
    h = 0.6 * ripple + 0.4 * n
    return c, h, 1.6


def gravel():
    h, pid = dots(61, 70, 2.2, 4.8)
    rng = np.random.default_rng(62)
    palette = np.stack([col(140, 134, 126), col(110, 104, 98), col(160, 150, 136), col(96, 92, 90), col(128, 112, 96)])
    pc = palette[rng.integers(0, 5, 70)][np.clip(pid, 0, None)]
    c = np.where((pid >= 0)[..., None], pc * (0.7 + 0.4 * h)[..., None], col(58, 54, 50))
    n = fbm(63)
    c = shade(c, 0.9 + 0.2 * n)
    return c, h, 4.0


def snow():
    n = fbm(71, ((4, 0.5), (8, 0.3), (16, 0.2)))
    c = ramp(n, [(0.0, col(212, 222, 238)), (1.0, col(248, 251, 255))])
    rng = np.random.default_rng(72)
    sp = rng.random((S, S)) > 0.985
    c = np.where(sp[..., None], np.ones(3), c)
    return c, n, 1.4


def bark(seed, light, dark, furrows=9):
    warp = vnoise(4, seed) * 6
    ridge = 0.5 + 0.5 * np.cos((XX + warp) / S * 6.283 * furrows)
    n = fbm(seed + 1, ((4, 0.3), (8, 0.3), (32, 0.4)))
    cr = cracks(seed + 2, 4, 20, 0.25)
    h = 0.65 * ridge ** 1.5 + 0.35 * n - 0.4 * cr
    c = lerp(col(*dark), col(*light), np.clip(h * 1.1, 0, 1))
    return c, h, 3.5


def birch_bark():
    n = fbm(195)
    c = ramp(n, [(0.0, col(212, 206, 194)), (1.0, col(238, 234, 224))])
    h = 0.6 + 0.2 * n
    rng = np.random.default_rng(196)
    for _ in range(14):  # Dark horizontal lenticels
        x, y = rng.integers(0, S, 2)
        w = rng.integers(4, 14)
        for k in range(w):
            c[y, (x + k) % S] = col(54, 48, 44)
            h[y, (x + k) % S] = 0.2
            if rng.random() < 0.5:
                c[(y + 1) % S, (x + k) % S] = col(80, 72, 64)
    return c, h, 2.5


def log_top(seed, wood, ring, barkc):
    cx = XX - S / 2 + 0.5
    cy = YY - S / 2 + 0.5
    r = np.sqrt(cx * cx + cy * cy)
    n = fbm(seed)
    rings = 0.5 + 0.5 * np.sin(r * 0.9 + n * 4)
    c = lerp(col(*ring), col(*wood), rings)
    ang = np.arctan2(cy, cx)
    split = (np.abs(np.sin(ang * 0.5 + seed)) < 0.035) & (r < S * 0.38)
    c = np.where(split[..., None], c * 0.55, c)
    border = np.maximum(np.abs(cx), np.abs(cy)) > S / 2 - 4.5
    c = np.where(border[..., None], col(*barkc) * (0.8 + 0.3 * n)[..., None], c)
    h = np.where(border, 0.8, 0.45 + 0.15 * rings) - 0.4 * split
    return c, h, 2.0


def planks(seed, light, dark, boards=4):
    bh = S // boards
    row = (YY // bh).astype(int)
    rng = np.random.default_rng(seed)
    offs = rng.integers(0, S, boards)[row]
    tone = rng.uniform(0.86, 1.1, boards)[row]
    gx = (XX + offs) % S
    grain = vnoise(32, seed + 1)
    # Stretch noise along the board for long grain lines.
    lines = 0.5 + 0.5 * np.sin(YY * 1.9 + vnoise(4, seed + 2) * 9 + grain * 2)
    n = fbm(seed + 3)
    t = 0.55 * lines + 0.45 * n
    c = shade(lerp(col(*dark), col(*light), t), tone)
    seam = (YY % bh) < 1
    endj = gx < 1
    c = np.where((seam | endj)[..., None], c * 0.45, c)
    nail = ((np.abs(gx - 4) < 1.2) | (np.abs(gx - S + 4) < 1.2)) & (np.abs((YY % bh) - bh / 2) < 1.2)
    c = np.where(nail[..., None], col(70, 66, 62), c)
    h = 0.55 + 0.25 * t - 0.6 * (seam | endj) - 0.2 * nail
    return c, h, 2.5


def leaves(seed, base, dark, light):
    rng = np.random.default_rng(seed)
    c = np.zeros((S, S, 3)) + col(*dark) * 0.55
    h = np.zeros((S, S))
    for _ in range(140):
        cx, cy = rng.random(2) * S
        a = rng.random() * 3.14
        lw, ll = rng.uniform(2.0, 3.2), rng.uniform(3.5, 6.0)
        tone = rng.uniform(0, 1)
        leaf_col = lerp(col(*base), col(*light), tone * 0.8)
        for ox in (-S, 0, S):
            for oy in (-S, 0, S):
                dx, dy = XX - cx - ox, YY - cy - oy
                u = dx * np.cos(a) + dy * np.sin(a)
                v = -dx * np.sin(a) + dy * np.cos(a)
                d = (u / ll) ** 2 + (v / lw) ** 2
                inside = d < 1
                hh = np.sqrt(np.clip(1 - d, 0, 1)) * (0.6 + 0.4 * rng.random())
                take = inside & (hh > h)
                vein = np.abs(v) < 0.35
                lc = np.where(vein[..., None], leaf_col * 1.15, leaf_col * (0.78 + 0.3 * hh)[..., None])
                c = np.where(take[..., None], lc, c)
                h = np.where(take, hh, h)
    return c, h, 3.0


def brick_wall(seed, brick, mortar, rows, cols_per_row):
    bh = S / rows
    bw = S / cols_per_row
    row = np.floor(YY / bh).astype(int)
    xs = (XX + (row % 2) * bw / 2) % S
    colm = np.floor(xs / bw).astype(int)
    lx, ly = xs - colm * bw, YY - row * bh
    edge = np.minimum(np.minimum(lx, bw - lx), np.minimum(ly, bh - ly))
    rng = np.random.default_rng(seed)
    tone = rng.uniform(0.8, 1.15, (rows, cols_per_row + 1))[row, colm]
    n = fbm(seed + 1)
    chips = fbm(seed + 2, ((16, 0.6), (32, 0.4)))
    mortar_w = 1.4 + 1.2 * (chips > 0.68)
    is_brick = edge > mortar_w
    bc = col(*brick) * (tone * (0.84 + 0.28 * n))[..., None]
    c = np.where(is_brick[..., None], bc, col(*mortar) * (0.85 + 0.2 * n)[..., None])
    bevel = np.clip((edge - mortar_w) / 2.5, 0, 1)
    c = np.where(is_brick[..., None], c * (0.82 + 0.18 * bevel)[..., None], c)
    h = np.where(is_brick, 0.55 + 0.35 * bevel + 0.1 * n, 0.1)
    return c, h, 4.0


def stone_bricks():
    c, h, k = brick_wall(81, (132, 130, 124), (78, 76, 72), 2, 2)
    cr = cracks(82, 3, 22)
    return shade(c, 1 - 0.4 * cr), h - 0.3 * cr, k


def red_bricks():
    return brick_wall(91, (150, 70, 50), (196, 186, 166), 4, 2)


def basalt():
    f1, f2, ids = voronoi(5, 101, aspect=0.35)  # Tall columns
    edge = np.clip((f2 - f1) / 3, 0, 1)
    n = fbm(102, ((8, 0.4), (16, 0.3), (32, 0.3)))
    rng = np.random.default_rng(103)
    tone = rng.uniform(0.8, 1.15, 5)[ids]
    c = col(54, 54, 62) * (tone * (0.8 + 0.35 * n))[..., None]
    c = lerp(col(24, 24, 28), c, edge ** 0.5)
    return c, 0.7 * edge ** 0.5 + 0.3 * n, 3.5


def moss():
    sc, sh, _ = stone_tex(111, (110, 112, 104))
    m = fbm(112, ((4, 0.5), (8, 0.3), (32, 0.2)))
    cover = np.clip((m - 0.38) * 4, 0, 1)
    n = fbm(113, ((16, 0.5), (32, 0.5)))
    mc = ramp(n, [(0.0, col(46, 80, 32)), (1.0, col(104, 140, 62))])
    c = lerp(sc, mc, cover)
    return c, sh * (1 - cover) + (0.6 + 0.3 * n) * cover, 2.8


def ore(seed, nugget, glint):
    sc, sh, _ = stone_tex(seed, (122, 122, 120))
    h, pid = dots(seed + 1, 12, 1.6, 3.2)
    rng = np.random.default_rng(seed + 2)
    nc = lerp(col(*nugget), col(*glint), h ** 2)
    c = np.where((pid >= 0)[..., None], nc * (0.7 + 0.4 * h)[..., None], sc)
    return c, np.maximum(sh * 0.7, 0.3 + 0.7 * h), 3.5


def shard_crystal():
    f1, f2, ids = voronoi(9, 131)
    rng = np.random.default_rng(132)
    facet = rng.uniform(0, 1, 9)[ids]
    grad = (XX * rng.uniform(-1, 1, 9)[ids] + YY * rng.uniform(-1, 1, 9)[ids]) / S
    t = np.clip(0.5 * facet + 0.5 * (grad + 0.5), 0, 1)
    c = ramp(t, [(0.0, col(40, 110, 190)), (0.6, col(110, 200, 245)), (1.0, col(220, 248, 255))])
    edge = np.clip((f2 - f1) / 2, 0, 1)
    c = lerp(col(240, 252, 255), c, edge)
    return c, 0.4 + 0.5 * t * edge, 2.5


def glow_lantern():
    ax, ay = np.abs(XX - 31.5), np.abs(YY - 31.5)
    frame = (ax > 26) | (ay > 26) | (ax < 1.5) | (ay < 1.5)
    r = np.sqrt(ax ** 2 + ay ** 2) / 40
    glass = ramp(1 - r, [(0.0, col(255, 150, 60)), (0.6, col(255, 206, 120)), (1.0, col(255, 244, 200))])
    n = fbm(141)
    metal = col(60, 46, 34) * (0.8 + 0.4 * n)[..., None]
    c = np.where(frame[..., None], metal, glass)
    return c, np.where(frame, 0.9, 0.3), 3.0


def wool():
    # Knitted "V" stitches.
    sx = (XX % 8) - 4
    sy = YY % 6
    v = np.abs(np.abs(sx) * 0.75 - sy + 1.5)
    stitch = np.clip(1 - v / 2.2, 0, 1)
    n = fbm(151, ((16, 0.5), (32, 0.5)))
    c = lerp(col(196, 194, 188), col(244, 242, 236), 0.5 * stitch + 0.5 * n)
    return c, 0.4 + 0.5 * stitch, 2.0


def roof_tiles():
    rows = 4
    th = S / rows
    row = np.floor(YY / th).astype(int)
    tw = S / 4
    xs = (XX + (row % 2) * tw / 2) % S
    lx = (xs % tw) / tw
    ly = (YY - row * th) / th
    curve = 1 - (2 * lx - 1) ** 2
    n = fbm(161)
    rng = np.random.default_rng(162)
    tone = rng.uniform(0.85, 1.12, (rows, 5))[row, np.floor(xs / tw).astype(int)]
    c = col(132, 62, 46) * (tone * (0.6 + 0.4 * curve) * (0.9 + 0.2 * n))[..., None]
    lip = ly > 0.86
    c = np.where(lip[..., None], c * 0.5, c)
    h = 0.3 + 0.5 * curve * (0.4 + 0.6 * ly) - 0.4 * lip
    return c, h, 3.5


TEXTURES = {
    "grass_top": grass_top,
    "grass_side": grass_side,
    "dirt": dirt_tex,
    "stone": stone_tex,
    "cobblestone": cobblestone,
    "sand": sand,
    "gravel": gravel,
    "snow": snow,
    "oak_log": lambda: bark(171, (118, 88, 58), (52, 36, 24)),
    "oak_log_top": lambda: log_top(172, (184, 146, 96), (140, 104, 64), (84, 60, 40)),
    "oak_planks": lambda: planks(173, (186, 146, 94), (132, 98, 60)),
    "oak_leaves": lambda: leaves(181, (62, 120, 44), (24, 60, 22), (120, 170, 70)),
    "birch_log": birch_bark,
    "birch_log_top": lambda: log_top(192, (224, 206, 164), (190, 168, 126), (222, 218, 206)),
    "birch_planks": lambda: planks(201, (228, 210, 166), (190, 168, 124)),
    "stone_bricks": stone_bricks,
    "bricks": red_bricks,
    "basalt": basalt,
    "moss": moss,
    "copper_ore": lambda: ore(211, (196, 104, 58), (255, 190, 130)),
    "iron_ore": lambda: ore(221, (196, 164, 140), (240, 226, 210)),
    "shard_crystal": shard_crystal,
    "glow_lantern": glow_lantern,
    "wool": wool,
    "roof_tiles": roof_tiles,
}


def normal_map(h, strength):
    """Tangent-space normal from height: x = right (+u), y = down the image (+v), z = out."""
    dx = (np.roll(h, -1, 1) - np.roll(h, 1, 1)) * 0.5
    dy = (np.roll(h, -1, 0) - np.roll(h, 1, 0)) * 0.5
    nx, ny, nz = -dx * strength, -dy * strength, np.ones_like(h)
    length = np.sqrt(nx * nx + ny * ny + nz * nz)
    n = np.stack([nx, ny, nz], -1) / length[..., None]
    return n * 0.5 + 0.5


def save(path, rgb01):
    Image.fromarray((np.clip(rgb01, 0, 1) * 255 + 0.5).astype(np.uint8), "RGB").save(path)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "assets", "textures", "blocks")
    os.makedirs(out, exist_ok=True)
    for name, fn in TEXTURES.items():
        c, h, k = fn()
        h = (h - h.min()) / max(h.max() - h.min(), 1e-6)
        save(os.path.join(out, name + ".png"), c)
        save(os.path.join(out, name + "_n.png"), normal_map(h, k))
    print(f"Wrote {len(TEXTURES)} textures + normal maps ({S}x{S}) to {os.path.abspath(out)}")


if __name__ == "__main__":
    main()
