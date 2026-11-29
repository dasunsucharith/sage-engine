"""Synthesizes Shardfall's block and movement sound effects (assets/audio/shardfall/*.wav).

Every sound is generated from noise and resonances, so the files are original and free
to use (CC0), and anyone can tweak a material and regenerate. Materials ("sound groups")
match the "sound" field in resources/shardfall/blocks/*.json:

    grass, leaves, dirt, gravel, sand, snow, stone, wood, crystal, cloth

For each material: break_1..3, place_1..2, step_1..4. Plus jump, land, ui_click,
ui_select and toggle. The techniques (see docs/voxels.md "Sound"):
  * crunchy materials (grass, gravel, snow) = hundreds of tiny filtered noise "grains",
  * hard materials (stone, wood) = a sharp click + a few decaying resonances ("modes"),
  * crystal = bell-like inharmonic partials,
  * soft materials (sand, cloth) = smoothly shaped filtered noise.

Requires numpy:   pip install numpy
Usage:            python tools/generate_voxel_sounds.py [output_folder]
"""

import os
import sys
import wave

import numpy as np

RATE = 44100


def band_noise(n, lo, hi, rng, tilt=0.0):
    """White noise filtered to roughly lo..hi Hz (smooth edges, done in the frequency domain)."""
    spec = np.fft.rfft(rng.standard_normal(n))
    f = np.fft.rfftfreq(n, 1.0 / RATE)
    f[0] = 1.0
    lf = np.log(f)
    centre, width = (np.log(lo) + np.log(hi)) / 2, max((np.log(hi) - np.log(lo)) / 2, 0.05)
    mask = np.exp(-0.5 * ((lf - centre) / width) ** 4)
    if tilt:
        mask *= (f / np.sqrt(lo * hi)) ** tilt
    out = np.fft.irfft(spec * mask, n)
    return out / (np.max(np.abs(out)) + 1e-9)


def envelope(n, attack, decay, curve=1.0):
    t = np.arange(n) / RATE
    a = np.clip(t / max(attack, 1e-4), 0, 1)
    d = np.exp(-np.maximum(t - attack, 0) / max(decay, 1e-4)) ** curve
    return a * d


def grains(dur, density, glen, lo, hi, rng, amp_spread=1.0, shape_decay=None):
    """Many tiny noise bursts at random times: the 'crunch' of grass, gravel or snow."""
    n = int(dur * RATE)
    out = np.zeros(n)
    count = int(density * dur)
    noise = band_noise(max(n, 4096), lo, hi, rng)
    for _ in range(count):
        t0 = rng.random() ** 1.6 * dur                  # Denser at the start
        L = int(rng.uniform(0.5, 1.5) * glen * RATE)
        s = int(t0 * RATE)
        if s + L >= n or L < 4:
            continue
        off = rng.integers(0, len(noise) - L)
        g = noise[off:off + L] * np.hanning(L) * (rng.random() ** amp_spread)
        out[s:s + L] += g
    if shape_decay:
        out *= envelope(n, 0.004, shape_decay)
    return out


def modes(dur, freqs, decays, amps, rng):
    """Decaying resonances: what makes stone ring and wood knock."""
    n = int(dur * RATE)
    t = np.arange(n) / RATE
    out = np.zeros(n)
    for f, d, a in zip(freqs, decays, amps):
        out += a * np.sin(2 * np.pi * f * t + rng.random() * 6.28) * np.exp(-t / d)
    return out


def thump(dur, f0, f1, decay):
    """A low 'body' hit whose pitch drops quickly."""
    n = int(dur * RATE)
    t = np.arange(n) / RATE
    f = f1 + (f0 - f1) * np.exp(-t / 0.02)
    phase = 2 * np.pi * np.cumsum(f) / RATE
    return np.sin(phase) * np.exp(-t / decay)


def click(dur, rng, lo=2500, hi=9000, decay=0.004):
    n = int(dur * RATE)
    return band_noise(n, lo, hi, rng) * envelope(n, 0.0005, decay)


def mix(*parts):
    n = max(len(p) for p, _ in parts)
    out = np.zeros(n)
    for p, gain in parts:
        out[:len(p)] += p * gain
    return out


def finish(x, peak_db):
    x = x - np.mean(x)
    fade = min(len(x), int(0.008 * RATE))
    x[-fade:] *= np.linspace(1, 0, fade)                 # No click at the end
    peak = np.max(np.abs(x)) + 1e-9
    return x * (10 ** (peak_db / 20) / peak)


def write(path, x):
    data = (np.clip(x, -1, 1) * 32767).astype("<i2")
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(data.tobytes())


# --------------------------------------------------------------------------------------
# Materials. `kind` is "break", "place" or "step"; `rng` gives each variant its own voice.
# --------------------------------------------------------------------------------------
def grass(kind, rng):
    dur = {"break": 0.32, "place": 0.2, "step": 0.16}[kind]
    crunch = grains(dur, 900 if kind != "step" else 600, 0.004, 1800, 7500, rng, 1.4, dur * 0.35)
    swish = band_noise(int(dur * RATE), 300, 1400, rng) * envelope(int(dur * RATE), 0.01, dur * 0.3)
    body = thump(dur, 140, 70, 0.05) if kind != "step" else np.zeros(1)
    return mix((crunch, 1.0), (swish, 0.35), (body, 0.45))


def leaves(kind, rng):
    dur = {"break": 0.38, "place": 0.24, "step": 0.18}[kind]
    rustle = grains(dur, 1400, 0.006, 2500, 9500, rng, 1.2, dur * 0.4)
    air = band_noise(int(dur * RATE), 1200, 5000, rng) * envelope(int(dur * RATE), 0.02, dur * 0.35)
    return mix((rustle, 1.0), (air, 0.4))


def dirt(kind, rng):
    dur = {"break": 0.3, "place": 0.2, "step": 0.14}[kind]
    crumble = grains(dur, 500, 0.006, 250, 2200, rng, 1.2, dur * 0.35)
    body = thump(dur, 160, 60, 0.06 if kind != "step" else 0.03)
    return mix((crumble, 1.0), (body, 0.7))


def gravel(kind, rng):
    dur = {"break": 0.34, "place": 0.22, "step": 0.17}[kind]
    crunch = grains(dur, 420, 0.008, 600, 4500, rng, 0.9, dur * 0.4)
    pebbles = mix(*[(modes(0.06, [rng.uniform(2200, 4200)], [0.012], [1.0], rng), 1.0) for _ in range(1)])
    out = mix((crunch, 1.0))
    for _ in range(6 if kind != "step" else 3):
        s = int(rng.uniform(0, dur * 0.6) * RATE)
        p = pebbles * rng.uniform(0.2, 0.5)
        out[s:s + len(p)] += p[:max(0, len(out) - s)]
    return out


def sand(kind, rng):
    dur = {"break": 0.3, "place": 0.2, "step": 0.18}[kind]
    n = int(dur * RATE)
    hiss = band_noise(n, 700, 6000, rng, tilt=-0.3) * envelope(n, 0.025 if kind == "step" else 0.008, dur * 0.3)
    fine = grains(dur, 700, 0.003, 2000, 8000, rng, 1.6, dur * 0.3)
    return mix((hiss, 1.0), (fine, 0.4), (thump(dur, 110, 60, 0.04), 0.3 if kind != "step" else 0.0))


def snow(kind, rng):
    dur = {"break": 0.3, "place": 0.2, "step": 0.2}[kind]
    crunch = grains(dur, 1100, 0.005, 400, 2600, rng, 1.0, dur * 0.45)
    squeak = modes(dur, [rng.uniform(1100, 1500)], [0.03], [0.25], rng) * envelope(int(dur * RATE), 0.02, 0.05)
    return mix((crunch, 1.0), (squeak, 0.6 if kind == "step" else 0.3))


def stone(kind, rng):
    dur = {"break": 0.45, "place": 0.3, "step": 0.14}[kind]
    if kind == "step":
        return mix((click(dur, rng, 1500, 6000, 0.006), 0.8), (thump(dur, 220, 120, 0.02), 0.6),
                   (grains(dur, 200, 0.003, 1500, 6000, rng, 1.5, 0.03), 0.4))
    base = rng.uniform(650, 900)
    ratios = [1.0, 1.58, 2.24, 3.1]
    ring = modes(dur, [base * r * rng.uniform(0.97, 1.03) for r in ratios], [0.07, 0.05, 0.035, 0.025],
                 [1.0, 0.6, 0.4, 0.25], rng)
    crumble = grains(dur, 260, 0.007, 800, 5000, rng, 1.0, 0.12) if kind == "break" else np.zeros(1)
    return mix((click(dur, rng), 1.0), (ring, 0.55), (thump(dur, 180, 90, 0.04), 0.8), (crumble, 0.7))


def wood(kind, rng):
    dur = {"break": 0.4, "place": 0.28, "step": 0.15}[kind]
    base = rng.uniform(190, 260) if kind != "step" else rng.uniform(150, 200)
    knock = modes(dur, [base, base * 2.7, base * 4.1], [0.09, 0.05, 0.03], [1.0, 0.5, 0.25], rng)
    hollow = band_noise(int(dur * RATE), 250, 1200, rng) * envelope(int(dur * RATE), 0.002, 0.03)
    splinter = grains(dur, 300, 0.004, 1500, 6000, rng, 1.3, 0.1) if kind == "break" else np.zeros(1)
    return mix((knock, 1.0), (hollow, 0.5), (click(dur, rng, 1500, 5000, 0.003), 0.5), (splinter, 0.6))


def crystal(kind, rng):
    dur = {"break": 1.1, "place": 0.7, "step": 0.35}[kind]
    f0 = rng.uniform(1250, 1650) * (0.8 if kind == "step" else 1.0)
    partials = [1.0, 2.32, 3.86, 5.41, 6.9]
    bell = modes(dur, [f0 * p for p in partials], [0.5, 0.32, 0.2, 0.12, 0.08], [1.0, 0.55, 0.35, 0.2, 0.12], rng)
    shimmer = grains(dur, 120, 0.01, 4000, 11000, rng, 1.5, dur * 0.3) if kind == "break" else np.zeros(1)
    return mix((bell, 1.0), (click(dur, rng, 3000, 10000, 0.002), 0.4), (shimmer, 0.3))


def cloth(kind, rng):
    dur = {"break": 0.22, "place": 0.18, "step": 0.14}[kind]
    n = int(dur * RATE)
    puff = band_noise(n, 120, 900, rng) * envelope(n, 0.01, dur * 0.3)
    return mix((puff, 1.0), (thump(dur, 120, 70, 0.04), 0.5))


MATERIALS = {
    "grass": grass, "leaves": leaves, "dirt": dirt, "gravel": gravel, "sand": sand,
    "snow": snow, "stone": stone, "wood": wood, "crystal": crystal, "cloth": cloth,
}
VARIANTS = {"break": 3, "place": 2, "step": 4}
LEVEL_DB = {"break": -3.0, "place": -5.0, "step": -8.0}


def misc(rng):
    out = {}
    n = int(0.25 * RATE)
    out["jump"] = finish(mix((band_noise(n, 300, 2500, rng) * envelope(n, 0.03, 0.06), 0.8),
                             (thump(0.25, 90, 140, 0.05), 0.4)), -10)
    out["land"] = finish(mix((thump(0.3, 120, 50, 0.07), 1.0), (grains(0.2, 300, 0.005, 300, 2500, rng, 1.0, 0.05), 0.4)), -6)
    out["ui_click"] = finish(mix((modes(0.08, [2100, 3400], [0.012, 0.008], [1.0, 0.5], rng), 1.0),
                                 (click(0.08, rng, 3000, 9000, 0.002), 0.3)), -10)
    out["ui_select"] = finish(mix((modes(0.12, [880, 1320], [0.03, 0.02], [1.0, 0.4], rng), 1.0)), -12)
    n = int(0.45 * RATE)
    t = np.arange(n) / RATE
    sweep = band_noise(n, 400, 4000, rng) * np.sin(np.pi * np.clip(t / 0.45, 0, 1)) ** 2
    out["toggle"] = finish(sweep, -12)
    return out


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "assets", "audio", "shardfall")
    os.makedirs(out_dir, exist_ok=True)
    count = 0
    for m_index, (name, fn) in enumerate(MATERIALS.items()):
        for k_index, (kind, variants) in enumerate(VARIANTS.items()):
            for v in range(variants):
                rng = np.random.default_rng(1000 * m_index + 100 * k_index + v)
                write(os.path.join(out_dir, f"{name}_{kind}_{v + 1}.wav"), finish(fn(kind, rng), LEVEL_DB[kind]))
                count += 1
    for name, x in misc(np.random.default_rng(7)).items():
        write(os.path.join(out_dir, name + ".wav"), x)
        count += 1
    with open(os.path.join(out_dir, "LICENSE.txt"), "w", encoding="utf-8") as f:
        f.write("Generated by tools/generate_voxel_sounds.py (SAGE). Original synthesized sounds, CC0 1.0 (public domain).\n"
                "Shardfall's ambience reuses assets/audio/survival/amb_*.mp3; see that folder's CREDITS_AND_LICENSES.txt.\n")
    print(f"Wrote {count} sounds to {os.path.abspath(out_dir)}")


if __name__ == "__main__":
    main()
