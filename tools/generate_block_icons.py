"""Builds an isometric icon for every block (hotbar/inventory pictures) from its textures.

Reads every block in resources/<game>/blocks/*.json, takes its top and side textures from
assets/textures/blocks/, and draws a small shaded cube:
    assets/textures/blocks/icons/<block name>.png   (64 x 64, transparent background)

Rerun it after adding blocks or changing textures.

Requires numpy and Pillow:   pip install numpy pillow
Usage:                       python tools/generate_block_icons.py [game]   (default: shardfall)
"""

import glob
import json
import os
import sys

import numpy as np
from PIL import Image, ImageDraw

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
TEX = os.path.join(ROOT, "assets", "textures", "blocks")
OUT = os.path.join(TEX, "icons")
N = 64       # Icon size
SS = 4       # Supersampling for smooth edges


def face_textures(block):
    """(top, side) texture names, following the same rules as the engine's BlockRegistry."""
    allt = block.get("texture", block["name"])
    tex = block.get("textures", {})
    allt = tex.get("all", allt)
    side = tex.get("side", tex.get("south", allt))
    top = tex.get("top", allt)
    return top, side


def affine_inverse(origin, ex, ey, tex_size):
    """PIL AFFINE coefficients mapping OUTPUT pixels back to TEXTURE pixels, for a face whose
    texture corner (0,0) lands at `origin` and whose u/v axes land along ex/ey."""
    m = np.array([[ex[0] - origin[0], ey[0] - origin[0]], [ex[1] - origin[1], ey[1] - origin[1]]]) / tex_size
    inv = np.linalg.inv(m)
    o = np.array(origin)
    c = -inv @ o
    return (inv[0, 0], inv[0, 1], c[0], inv[1, 0], inv[1, 1], c[1])


def draw_face(canvas, texture, corners, shade):
    """corners = (origin, along-u, along-v, opposite) in output pixels."""
    size = N * SS
    t = texture.convert("RGBA")
    coeffs = affine_inverse(corners[0], corners[1], corners[2], t.width)
    warped = t.transform((size, size), Image.AFFINE, coeffs, resample=Image.BILINEAR)
    arr = np.asarray(warped).astype(np.float32)
    arr[..., :3] *= shade
    warped = Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8), "RGBA")
    mask = Image.new("L", (size, size), 0)
    ImageDraw.Draw(mask).polygon([corners[0], corners[1], corners[3], corners[2]], fill=255)
    canvas.paste(warped, (0, 0), mask)


def icon(top_img, side_img):
    s = SS
    p = lambda x, y: (x * s, y * s)
    canvas = Image.new("RGBA", (N * s, N * s), (0, 0, 0, 0))
    top, right, bottom, left = p(32, 3), p(61, 17.5), p(32, 32), p(3, 17.5)
    down = 29 * s
    lower = lambda q: (q[0], q[1] + down)
    draw_face(canvas, top_img, (top, right, left, bottom), 1.0)                 # Top
    draw_face(canvas, side_img, (left, bottom, lower(left), lower(bottom)), 0.80)  # Left side
    draw_face(canvas, side_img, (bottom, right, lower(bottom), lower(right)), 0.62)  # Right side
    return canvas.resize((N, N), Image.LANCZOS)


def main():
    game = sys.argv[1] if len(sys.argv) > 1 else "shardfall"
    os.makedirs(OUT, exist_ok=True)
    count = 0
    for path in sorted(glob.glob(os.path.join(ROOT, "resources", game, "blocks", "*.json"))):
        for block in json.load(open(path, encoding="utf-8"))["blocks"]:
            top, side = face_textures(block)
            try:
                top_img = Image.open(os.path.join(TEX, top + ".png"))
                side_img = Image.open(os.path.join(TEX, side + ".png"))
            except FileNotFoundError as e:
                print("skip", block["name"], "-", e)
                continue
            icon(top_img, side_img).save(os.path.join(OUT, block["name"] + ".png"))
            count += 1
    print(f"Wrote {count} block icons to {OUT}")


if __name__ == "__main__":
    main()
