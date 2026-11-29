"""Draws Shardfall's app icon: an isometric grass block with a glowing shard above it.

Writes resources/shardfall/icon/shardfall.ico (16-256 px, used for Shardfall.exe) and
shardfall.png (256 px, used for the window and taskbar).

Requires Pillow:   pip install pillow
Usage:             python tools/make_game_icon.py
"""

import math
import os

from PIL import Image, ImageDraw, ImageFilter

S = 1024  # Draw large, then scale down for clean edges
OUT = os.path.join(os.path.dirname(__file__), "..", "resources", "shardfall", "icon")


def poly(draw, pts, fill):
    draw.polygon([(x * S, y * S) for x, y in pts], fill=fill)


def main():
    os.makedirs(OUT, exist_ok=True)
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    # Background: deep night-blue rounded square with a soft vertical gradient.
    bg = Image.new("RGBA", (S, S))
    bd = ImageDraw.Draw(bg)
    for y in range(S):
        t = y / S
        bd.line([(0, y), (S, y)], fill=(int(14 + 16 * t), int(22 + 18 * t), int(44 + 10 * t), 255))
    mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, S - 1, S - 1], radius=int(S * 0.2), fill=255)
    img.paste(bg, (0, 0), mask)

    # Isometric block: top (grass), left and right faces (dirt with a grass lip).
    cx, top, w, h, depth = 0.5, 0.50, 0.30, 0.15, 0.27
    T = [(cx, top), (cx + w, top + h), (cx, top + 2 * h), (cx - w, top + h)]
    L = [(cx - w, top + h), (cx, top + 2 * h), (cx, top + 2 * h + depth), (cx - w, top + h + depth)]
    R = [(cx, top + 2 * h), (cx + w, top + h), (cx + w, top + h + depth), (cx, top + 2 * h + depth)]
    poly(d, L, (112, 74, 46, 255))
    poly(d, R, (86, 56, 36, 255))
    lip = 0.055
    poly(d, [L[0], L[1], (L[1][0], L[1][1] + lip), (L[0][0], L[0][1] + lip)], (78, 132, 50, 255))
    poly(d, [R[0], R[1], (R[1][0], R[1][1] + lip), (R[0][0], R[0][1] + lip)], (62, 110, 42, 255))
    poly(d, T, (104, 166, 64, 255))
    # Bevel highlight along the top edges.
    d.line([(T[3][0] * S, T[3][1] * S), (T[0][0] * S, T[0][1] * S), (T[1][0] * S, T[1][1] * S)], fill=(170, 220, 120, 255), width=int(S * 0.012))

    # Glowing shard above the block.
    glow = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    gd = ImageDraw.Draw(glow)
    gd.ellipse([S * 0.30, S * 0.08, S * 0.70, S * 0.50], fill=(120, 220, 255, 150))
    glow = glow.filter(ImageFilter.GaussianBlur(S * 0.06))
    img = Image.alpha_composite(img, glow)
    d = ImageDraw.Draw(img)
    sx, sy = 0.5, 0.29
    shard = [(sx, sy - 0.17), (sx + 0.075, sy - 0.02), (sx + 0.03, sy + 0.13), (sx - 0.045, sy + 0.12), (sx - 0.075, sy - 0.03)]
    poly(d, shard, (150, 230, 255, 255))
    poly(d, [shard[0], shard[1], shard[2], (sx, sy + 0.02)], (90, 180, 240, 255))      # Shaded facet
    poly(d, [shard[0], (sx, sy + 0.02), shard[4]], (215, 248, 255, 255))                 # Bright facet

    # Keep only the rounded square.
    final = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    final.paste(img, (0, 0), mask)
    png = final.resize((256, 256), Image.LANCZOS)
    png.save(os.path.join(OUT, "shardfall.png"))
    png.save(os.path.join(OUT, "shardfall.ico"), sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
    print("Wrote", os.path.abspath(OUT))


if __name__ == "__main__":
    main()
