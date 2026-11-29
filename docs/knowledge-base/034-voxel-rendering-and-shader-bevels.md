# 034 — Voxel Rendering: Shader Bevels, Texture Arrays, Shader Includes, Voxel Characters & Synthesized Sound

> **Milestone:** M1 voxel core (post-`v1.7.0`) · **Code:** `engine/shaders/voxel*.{vert,frag,glsl}`, `engine/shaders/lighting.glsl`, `engine/src/renderer/gl_voxel.*`, `tools/build_voxel_character.py`, `tools/generate_voxel_sounds.py` · **Guide:** [`docs/voxels.md`](../voxels.md)

## Plain-English Summary

Shardfall's blocks look "crafted", with soft rounded edges that catch the light, even though every block face is just a flat rectangle. The trick is to fake the rounding in the **lighting**: near a block's edge, the shader tilts the surface direction outward, so the edge brightens or darkens like a real bevel. Because this is computed from each pixel's position, it works even when hundreds of blocks are merged into one big rectangle.

## Technical Deep Dive

### Bevel from world position
In `voxel.frag`: `bp = worldPos / 0.5` gives the position in block units, and `fract()` along the two in-plane axes gives the position inside one block (0..1). A profile `hi² − lo²` is −1 at one edge, +1 at the other and 0 in the middle, over a bevel width of 11% of the block. It tilts the normal: `N = normalize(faceN + axisA·ta + axisB·tb)`. Strength = per-block `bevel` (from JSON) × a global setting × **distance fade**. When a block edge becomes thinner than about a pixel (`fwidth(bp)`), the bevel fades out, so distant terrain doesn't shimmer. A faint groove (`albedo *= 1 − 0.16·edge²·strength`) and a ±5% per-block brightness hash make individual blocks readable.

* **Shadows use the flat face normal.** Normal-offset shadow sampling with the beveled normal made the bias wobble along edges.
* **UVs come from world position too.** One texture repeat per block, oriented so "up" is up on side faces and nothing is mirrored. Sampling uses `GL_REPEAT` on unbounded coordinates (no `fract()`), so mipmaps have no seams.
* **Known limit:** silhouettes stay sharp. A geometric bevel only for chunks next to the camera is a possible later upgrade (ADR 0001).

### Texture array: one draw per chunk
All block textures are layers of one `GL_TEXTURE_2D_ARRAY` (32 × 32, mipmapped, 8× anisotropic). The vertex carries the layer index, so a chunk with 20 block types is still one draw call. Missing PNGs are listed in the log and replaced by placeholder colours; the game keeps running.

### Shader `#include`
`ShaderLibrary` now expands `#include "file.glsl"` (nested, each file once per shader). It inserts `#line 1 N` / `#line L parent` directives and prints a "source number → file" table with compile errors, so driver messages like `1(42)` point at line 42 of the right file. The shared lighting (cascaded shadows, cloud shadows, hemisphere ambient, environment specular, clustered point lights, fog) moved from `lit.frag` into `lighting.glsl`. Models and voxels now use **one** lighting model. **Verification:** screenshots of Echo Island and Stunt City before and after the move differed by less than the run-to-run noise between two identical runs (mean difference 0.13–0.32 against a 0.36 noise floor).

### Voxel characters without skinning
`tools/build_voxel_character.py` writes the hero `.glb` directly (no Blender). It has six body parts made of 7 cm voxels, only exposed faces are written, and each part is a glTF **node** pivoting at its joint (hip, shoulder, neck). Animation clips (Idle, Walk, Run, Jump, Fly, Swing) are plain node rotation/translation keyframes. SAGE's existing glTF node animation and crossfading play them, so no skeleton or skin weights are needed, and rigid voxel limbs look right. Colours come from a palette texture with 3 shades per colour, and each voxel picks a random shade for a hand-painted look. The emissive shard pendant is a second material with `emissiveFactor`. A separate one-arm model is the **first-person arm**. It is placed every tick at a shoulder offset in camera space (right × 0.31, up × −0.25), rotated yaw-then-pitch with the view, and moved with `setPosition` (not `teleport`) so it is render-interpolated exactly like the camera. This needed a new `camera.setClipPlanes(near, far)`: the old fixed 0.5 m near plane clipped anything held in the hand.

### Synthesized sound by material
`tools/generate_voxel_sounds.py` (numpy only) writes 95 original CC0 sounds. Crunchy materials (grass, leaves, gravel, snow) are hundreds of 3–8 ms band-filtered noise **grains**, front-weighted in time. Hard materials (stone, wood) are a sharp click plus a few exponentially decaying **modes** (stone around 650–900 Hz with ratios 1 : 1.58 : 2.24 : 3.1; wood around 200 Hz with 1 : 2.7 : 4.1) and a pitch-dropping thump. Crystal is inharmonic bell partials (1 : 2.32 : 3.86 : 5.41). Filtering is done in the frequency domain (an FFT mask on noise), so all 95 sounds generate in about 1 s. Blocks pick a group with the new `"sound"` field. The game plays a random variant at a random pitch (±8%), positioned in 3D, with footsteps every 0.62 m (0.78 m sprinting) on the block under the player's feet.

## Measured
Voxel opaque pass ≈ 0.4 ms GPU for ~290 chunks / 144k quads at 1080p. Whole frame p95 ≈ 3.5 ms (terrain only) and ≈ 4.0 ms with the hero, first-person arm and sounds (Release `--benchmark 900`, two runs each).

## How SAGE Uses This
Any SAGE game can use the voxel renderer by adding a `"voxel"` block to its scene. Any shader can `#include "lighting.glsl"` to match the engine's lighting. Both tools are templates for game-specific characters and sound sets.
