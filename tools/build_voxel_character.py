"""Builds Shardfall's voxel hero (assets/models/shardfall/voxel_hero.glb) and the first-person
arm (voxel_hero_arm.glb) from code: no Blender needed, and every voxel is editable below.

How the model is made (see docs/voxels.md "Voxel characters"):
  * The hero is built from small cubes ("voxels", VOXEL = 7 cm) in six body parts: torso,
    head, two arms and two legs. Each part is a separate glTF node with its pivot at the
    joint (hip, shoulder, neck), so animations are simple node rotations, no skinning.
  * Only faces between a voxel and empty space are written (hidden faces are skipped).
  * Colours come from a small palette texture; each colour has 3 shades and every voxel
    picks one at random, which gives the hand-painted "voxel art" look.
  * Clips: Idle, Walk, Run, Jump, Fly, Swing (mining). The engine plays them by name with
    world.playAnimation(id, "Walk", true, speed, blendSeconds).

The model faces +Z with its feet at the origin, like every SAGE character.

Requires Pillow:   pip install pillow
Usage:             python tools/build_voxel_character.py
"""

import io
import json
import math
import os
import random
import struct

from PIL import Image

VOXEL = 0.07  # Metres per voxel: 26 voxels tall = 1.82 m
OUT_DIR = os.path.join(os.path.dirname(__file__), "..", "assets", "models", "shardfall")

# --------------------------------------------------------------------------------------
# Palette: name -> base colour (sRGB). Every colour gets 3 shades in the texture.
# --------------------------------------------------------------------------------------
PALETTE = {
    "skin": (226, 172, 132),
    "skin_dark": (196, 140, 104),
    "hair": (74, 46, 30),
    "hair_light": (104, 68, 42),
    "eye_white": (240, 240, 236),
    "eye": (40, 70, 110),
    "mouth": (160, 92, 80),
    "tunic": (40, 116, 128),
    "tunic_trim": (226, 196, 112),
    "scarf": (176, 52, 46),
    "belt": (92, 60, 36),
    "buckle": (232, 196, 86),
    "pants": (52, 58, 84),
    "boot": (110, 72, 44),
    "boot_sole": (60, 40, 26),
    "pack": (138, 98, 60),
    "pack_strap": (96, 64, 38),
    "shard": (120, 220, 255),
}
CELL = 8          # Pixels per palette cell
SHADES = (0.90, 1.0, 1.08)
NAMES = list(PALETTE.keys())


def build_palette_png():
    cols = len(SHADES)
    img = Image.new("RGBA", (cols * CELL, len(NAMES) * CELL))
    px = img.load()
    for row, name in enumerate(NAMES):
        base = PALETTE[name]
        for s, f in enumerate(SHADES):
            c = tuple(max(0, min(255, int(ch * f))) for ch in base) + (255,)
            for y in range(CELL):
                for x in range(CELL):
                    px[s * CELL + x, row * CELL + y] = c
    buf = io.BytesIO()
    img.save(buf, "PNG")
    return buf.getvalue(), img.size


def uv_for(name, shade, size):
    w, h = size
    row = NAMES.index(name)
    return ((shade * CELL + CELL / 2) / w, (row * CELL + CELL / 2) / h)


# --------------------------------------------------------------------------------------
# Body parts as voxel sets. Coordinates are integers in voxels. The character faces +Z,
# so +X is the character's LEFT (glTF is right-handed).
# --------------------------------------------------------------------------------------
def box(x0, x1, y0, y1, z0, z1):
    return [(x, y, z) for x in range(x0, x1) for y in range(y0, y1) for z in range(z0, z1)]


def make_leg(side):
    vox = {}
    for (x, y, z) in box(0, 4, 0, 9, 0, 4):
        if y <= 0:
            c = "boot_sole"
        elif y <= 3:
            c = "boot"
        else:
            c = "pants"
        vox[(x, y, z)] = c
    # Boot toe sticks out a little at the front.
    for x in range(4):
        vox[(x, 0, 4)] = "boot_sole"
        vox[(x, 1, 4)] = "boot"
    return vox  # Pivot at the top centre of the leg: (2, 9, 2)


def make_torso():
    vox = {}
    for (x, y, z) in box(0, 8, 0, 9, 0, 4):
        c = "tunic"
        if y == 0:
            c = "tunic_trim"            # Hem
        if y in (2, 3):
            c = "belt"
            if z == 3 and x in (3, 4):
                c = "buckle"
        if y >= 8:
            c = "scarf"
        if z == 3 and x in (3, 4) and y in (5, 6):
            c = "shard"                 # Glowing Heartstone shard pendant (Pip's home)
        vox[(x, y, z)] = c
    # Backpack.
    for (x, y, z) in box(1, 7, 3, 8, -3, 0):
        vox[(x, y, z)] = "pack"
    for (x, y, z) in box(1, 7, 6, 7, -3, -2):
        vox[(x, y, z)] = "pack_strap"   # Flap edge
    for y in range(3, 9):
        vox[(1, y, 4)] = "pack_strap"   # Shoulder straps across the chest
        vox[(6, y, 4)] = "pack_strap"
    return vox  # Pivot at the hip: (4, 0, 2)


def make_arm():
    vox = {}
    for (x, y, z) in box(0, 3, 0, 9, 0, 3):
        if y <= 2:
            c = "skin"                  # Hand
        elif y == 3:
            c = "tunic_trim"            # Cuff
        else:
            c = "tunic"
        vox[(x, y, z)] = c
    return vox  # Pivot at the shoulder: (1.5, 8.5, 1.5)


def make_head():
    vox = {}
    for (x, y, z) in box(0, 8, 0, 8, 0, 8):
        c = "skin"
        front = (z == 7)
        if y >= 6 or z <= 1 or (y >= 4 and (x == 0 or x == 7) and z <= 4):
            c = "hair"
        if front:
            if y == 7 or (y == 6 and x not in (2, 3, 4, 5)):
                c = "hair"
            elif y in (3, 4) and x in (1, 2, 5, 6):
                c = "eye_white"
                if x in (2, 5) and y == 3:
                    c = "eye"
                if x in (2, 5) and y == 4:
                    c = "eye"
            elif y == 1 and x in (3, 4):
                c = "mouth"
            elif y == 2 and x in (3, 4):
                c = "skin_dark"         # Nose shadow
        vox[(x, y, z)] = c
    # Messy hair tufts on top and a fringe.
    for (x, z) in ((1, 2), (2, 5), (4, 3), (5, 6), (6, 2), (3, 7)):
        vox[(x, 8, z)] = "hair_light"
    return vox  # Pivot at the neck: (4, 0, 4)


# --------------------------------------------------------------------------------------
# Meshing: one face per exposed voxel side.
# --------------------------------------------------------------------------------------
FACES = [
    ((1, 0, 0), [(1, 0, 0), (1, 1, 0), (1, 1, 1), (1, 0, 1)]),
    ((-1, 0, 0), [(0, 0, 1), (0, 1, 1), (0, 1, 0), (0, 0, 0)]),
    ((0, 1, 0), [(0, 1, 0), (0, 1, 1), (1, 1, 1), (1, 1, 0)]),
    ((0, -1, 0), [(0, 0, 0), (1, 0, 0), (1, 0, 1), (0, 0, 1)]),
    ((0, 0, 1), [(1, 0, 1), (1, 1, 1), (0, 1, 1), (0, 0, 1)]),
    ((0, 0, -1), [(0, 0, 0), (0, 1, 0), (1, 1, 0), (1, 0, 0)]),
]


def mesh_part(vox, pivot, size, seed, emissive_colors=()):
    """Returns two (positions, normals, uvs, indices) sets: normal and emissive voxels."""
    rnd = random.Random(seed)
    out = {False: ([], [], [], []), True: ([], [], [], [])}
    shade_of = {p: rnd.randrange(len(SHADES)) for p in sorted(vox)}
    for p in sorted(vox):
        color = vox[p]
        glow = color in emissive_colors
        pos, nor, uvs, idx = out[glow]
        u, v = uv_for(color, shade_of[p], size)
        for n, corners in FACES:
            q = (p[0] + n[0], p[1] + n[1], p[2] + n[2])
            if q in vox:
                continue
            base = len(pos)
            for c in corners:
                pos.append(((p[0] + c[0] - pivot[0]) * VOXEL, (p[1] + c[1] - pivot[1]) * VOXEL, (p[2] + c[2] - pivot[2]) * VOXEL))
                nor.append(n)
                uvs.append((u, v))
            # Corners are listed counter-clockwise seen from outside.
            idx.extend([base, base + 1, base + 2, base, base + 2, base + 3])
    return out


# --------------------------------------------------------------------------------------
# Animation helpers
# --------------------------------------------------------------------------------------
def qx(deg):
    a = math.radians(deg) / 2
    return (math.sin(a), 0.0, 0.0, math.cos(a))


def qz(deg):
    a = math.radians(deg) / 2
    return (0.0, 0.0, math.sin(a), math.cos(a))


def qy(deg):
    a = math.radians(deg) / 2
    return (0.0, math.sin(a), 0.0, math.cos(a))


def qmul(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return (aw * bx + ax * bw + ay * bz - az * by,
            aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw,
            aw * bw - ax * bx - ay * by - az * bz)


def sampled(duration, fn, steps=16):
    """Samples fn(t in 0..1) at evenly spaced times; the last key equals the first (seamless loop)."""
    times = [duration * i / steps for i in range(steps + 1)]
    return times, [fn(i / steps) for i in range(steps + 1)]


class GltfBuilder:
    def __init__(self):
        self.bin = bytearray()
        self.views, self.accessors, self.meshes, self.nodes, self.anims = [], [], [], [], []

    def _view(self, data, target=None):
        while len(self.bin) % 4:
            self.bin.append(0)
        view = {"buffer": 0, "byteOffset": len(self.bin), "byteLength": len(data)}
        if target:
            view["target"] = target
        self.bin.extend(data)
        self.views.append(view)
        return len(self.views) - 1

    def accessor(self, values, comps, kind, ctype=5126, target=None, minmax=False):
        flat = [c for v in values for c in (v if isinstance(v, (tuple, list)) else (v,))]
        fmt = {5126: "f", 5125: "I"}[ctype]
        view = self._view(struct.pack("<%d%s" % (len(flat), fmt), *flat), target)
        acc = {"bufferView": view, "componentType": ctype, "count": len(values), "type": kind}
        if minmax:
            acc["min"] = [min(v[i] for v in values) for i in range(comps)]
            acc["max"] = [max(v[i] for v in values) for i in range(comps)]
        self.accessors.append(acc)
        return len(self.accessors) - 1

    def mesh(self, name, groups):
        prims = []
        for glow, (pos, nor, uvs, idx) in groups.items():
            if not idx:
                continue
            prims.append({
                "attributes": {
                    "POSITION": self.accessor(pos, 3, "VEC3", target=34962, minmax=True),
                    "NORMAL": self.accessor(nor, 3, "VEC3", target=34962),
                    "TEXCOORD_0": self.accessor(uvs, 2, "VEC2", target=34962),
                },
                "indices": self.accessor(idx, 1, "SCALAR", ctype=5125, target=34963),
                "material": 1 if glow else 0,
            })
        self.meshes.append({"name": name, "primitives": prims})
        return len(self.meshes) - 1

    def node(self, name, translation=(0, 0, 0), mesh=None, children=None):
        n = {"name": name, "translation": list(translation)}
        if mesh is not None:
            n["mesh"] = mesh
        if children:
            n["children"] = children
        self.nodes.append(n)
        return len(self.nodes) - 1

    def animation(self, name, channels):
        """channels: list of (node, path, times, values)."""
        samplers, chans = [], []
        for node, path, times, values in channels:
            inp = self.accessor(times, 1, "SCALAR", minmax=False)
            self.accessors[inp]["min"] = [min(times)]
            self.accessors[inp]["max"] = [max(times)]
            out = self.accessor(values, len(values[0]), "VEC4" if path == "rotation" else "VEC3")
            samplers.append({"input": inp, "output": out, "interpolation": "LINEAR"})
            chans.append({"sampler": len(samplers) - 1, "target": {"node": node, "path": path}})
        self.anims.append({"name": name, "samplers": samplers, "channels": chans})

    def write(self, path, png, roots):
        image_view = self._view(png)
        gltf = {
            "asset": {"version": "2.0", "generator": "SAGE tools/build_voxel_character.py"},
            "scene": 0,
            "scenes": [{"nodes": roots}],
            "nodes": self.nodes,
            "meshes": self.meshes,
            "materials": [
                {"name": "voxel", "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}, "metallicFactor": 0.0, "roughnessFactor": 0.82}},
                {"name": "voxel_glow", "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}, "metallicFactor": 0.0, "roughnessFactor": 0.3},
                 "emissiveFactor": [0.16, 0.34, 0.42]},
            ],
            "textures": [{"source": 0, "sampler": 0}],
            "samplers": [{"magFilter": 9728, "minFilter": 9984, "wrapS": 33071, "wrapT": 33071}],
            "images": [{"bufferView": image_view, "mimeType": "image/png"}],
            "buffers": [{"byteLength": len(self.bin)}],
            "bufferViews": self.views,
            "accessors": self.accessors,
        }
        if self.anims:
            gltf["animations"] = self.anims
        js = json.dumps(gltf, separators=(",", ":")).encode()
        js += b" " * ((4 - len(js) % 4) % 4)
        binary = bytes(self.bin) + b"\0" * ((4 - len(self.bin) % 4) % 4)
        total = 12 + 8 + len(js) + 8 + len(binary)
        with open(path, "wb") as f:
            f.write(struct.pack("<III", 0x46546C67, 2, total))
            f.write(struct.pack("<II", len(js), 0x4E4F534A) + js)
            f.write(struct.pack("<II", len(binary), 0x004E4942) + binary)


def build_hero(png, size):
    g = GltfBuilder()
    glow = ("shard",)
    # Part meshes (pivot = joint position inside the part, in voxels).
    torso = g.mesh("Torso", mesh_part(make_torso(), (4, 0, 2), size, 1, glow))
    head = g.mesh("Head", mesh_part(make_head(), (4, 0, 4), size, 2))
    arm_l = g.mesh("ArmL", mesh_part(make_arm(), (1.5, 8.5, 1.5), size, 3))
    arm_r = g.mesh("ArmR", mesh_part(make_arm(), (1.5, 8.5, 1.5), size, 4))
    leg_l = g.mesh("LegL", mesh_part(make_leg(1), (2, 9, 2), size, 5))
    leg_r = g.mesh("LegR", mesh_part(make_leg(-1), (2, 9, 2), size, 6))

    V = VOXEL
    n_head = g.node("Head", (0, 9 * V, 0), head)
    n_arm_l = g.node("ArmL", (5.5 * V, 8.5 * V, 0), arm_l)   # +X = character's left
    n_arm_r = g.node("ArmR", (-5.5 * V, 8.5 * V, 0), arm_r)
    n_body = g.node("Body", (0, 9 * V, 0), torso, [n_head, n_arm_l, n_arm_r])
    n_leg_l = g.node("LegL", (2 * V, 9 * V, 0), leg_l)
    n_leg_r = g.node("LegR", (-2 * V, 9 * V, 0), leg_r)
    root = g.node("VoxelHero", (0, 0, 0), None, [n_body, n_leg_l, n_leg_r])

    body_rest = (0, 9 * V, 0)
    tau = 2 * math.pi

    def rot(node, duration, deg_fn, axis=qx, steps=16):
        t, vals = sampled(duration, lambda u: axis(deg_fn(u)), steps)
        return (node, "rotation", t, vals)

    def bob(duration, fn, steps=16):
        t, vals = sampled(duration, lambda u: (0.0, body_rest[1] + fn(u), 0.0), steps)
        return (n_body, "translation", t, vals)

    # Negative X rotation swings a limb FORWARD (+Z).
    def gait(name, period, leg_amp, arm_amp, lean, bob_amp):
        g.animation(name, [
            rot(n_leg_l, period, lambda u: -leg_amp * math.sin(u * tau)),
            rot(n_leg_r, period, lambda u: leg_amp * math.sin(u * tau)),
            rot(n_arm_l, period, lambda u: arm_amp * math.sin(u * tau)),
            rot(n_arm_r, period, lambda u: -arm_amp * math.sin(u * tau)),
            rot(n_body, period, lambda u: lean + 2.0 * math.sin(u * 2 * tau)),
            rot(n_head, period, lambda u: -lean * 0.6),
            bob(period, lambda u: bob_amp * abs(math.sin(u * tau))),
        ])

    g.animation("Idle", [
        bob(2.4, lambda u: 0.012 * math.sin(u * tau)),
        rot(n_arm_l, 2.4, lambda u: -3 + 2.5 * math.sin(u * tau)),
        rot(n_arm_r, 2.4, lambda u: -3 + 2.5 * math.sin(u * tau + 1.0)),
        rot(n_head, 2.4, lambda u: 5 * math.sin(u * tau), qy),
        rot(n_leg_l, 2.4, lambda u: 0.0),
        rot(n_leg_r, 2.4, lambda u: 0.0),
        rot(n_body, 2.4, lambda u: 0.0),
    ])
    gait("Walk", 0.8, 30, 26, 3, 0.035)
    gait("Run", 0.52, 46, 48, 10, 0.06)
    g.animation("Jump", [
        rot(n_leg_l, 0.8, lambda u: -28 + 3 * math.sin(u * tau)),
        rot(n_leg_r, 0.8, lambda u: 18 + 3 * math.sin(u * tau)),
        rot(n_arm_l, 0.8, lambda u: 0.0),
        rot(n_arm_r, 0.8, lambda u: -70 + 4 * math.sin(u * tau)),
        rot(n_body, 0.8, lambda u: 4.0),
        bob(0.8, lambda u: 0.0),
    ])
    # Arms out to the sides (rotation about Z), legs trailing.
    g.animation("Fly", [
        rot(n_arm_l, 1.6, lambda u: 75 + 5 * math.sin(u * tau), qz),
        rot(n_arm_r, 1.6, lambda u: -75 - 5 * math.sin(u * tau), qz),
        rot(n_leg_l, 1.6, lambda u: 12 + 6 * math.sin(u * tau)),
        rot(n_leg_r, 1.6, lambda u: 12 - 6 * math.sin(u * tau)),
        rot(n_body, 1.6, lambda u: 12.0),
        bob(1.6, lambda u: 0.02 * math.sin(u * tau)),
    ])
    # Mining swing with the right arm (play once, not looped).
    g.animation("Swing", [
        rot(n_arm_r, 0.3, lambda u: -115 * math.sin(u * math.pi) ** 0.8),
        rot(n_body, 0.3, lambda u: 6 * math.sin(u * math.pi), qy),
    ])
    path = os.path.join(OUT_DIR, "voxel_hero.glb")
    g.write(path, png, [root])
    return path


def build_arm(png, size):
    """First-person arm: the right arm alone, pivot at the shoulder, pointing forward (+Z)."""
    g = GltfBuilder()
    arm = g.mesh("ArmR", mesh_part(make_arm(), (1.5, 8.5, 1.5), size, 4))
    n_arm = g.node("ArmR", (0, 0, 0), arm)
    root = g.node("FirstPersonArm", (0, 0, 0), None, [n_arm])
    tau = 2 * math.pi
    # Rest pose: arm raised forward (-80 deg about X) so the hand sits in front of the camera.
    g.animation("Idle", [(n_arm, "rotation", *sampled(2.0, lambda u: qx(-84 + 1.5 * math.sin(u * tau))))])
    g.animation("Walk", [(n_arm, "rotation", *sampled(0.8, lambda u: qmul(qx(-84 + 5 * math.sin(u * tau)), qy(3 * math.sin(u * tau)))))])
    g.animation("Swing", [(n_arm, "rotation", *sampled(0.3, lambda u: qx(-84 - 40 * math.sin(u * math.pi))))])
    path = os.path.join(OUT_DIR, "voxel_hero_arm.glb")
    g.write(path, png, [root])
    return path


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    png, size = build_palette_png()
    for p in (build_hero(png, size), build_arm(png, size)):
        print("Wrote", os.path.abspath(p), os.path.getsize(p), "bytes")


if __name__ == "__main__":
    main()
