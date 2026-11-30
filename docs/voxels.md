# Voxel Worlds (Block Games)

SAGE can run worlds made of small blocks that players can break and place, like the [Shardfall](shardfall/README.md) flagship game. Everything a game needs to define (block types, textures, world generation settings) is **data**: JSON files and PNG textures. Gameplay is **Lua**. You don't need to touch C++.

> **Status:** Milestone 1 (voxel core) of the [roadmap](roadmap.md). Generation is a single built-in "hills" generator, and saving voxel worlds, water and block lighting arrive in Milestone 3. The design decisions behind this system are in [ADR 0001](adr/0001-small-beveled-voxels.md), [ADR 0003](adr/0003-integrated-server-architecture.md) and [ADR 0006](adr/0006-voxel-collision-and-region-saves.md).

Try it:

```powershell
.\build\sage.exe --shardfall
```

| Key | Action |
| :--- | :--- |
| Mouse | Look around (the cursor is captured; press `Esc` to free it) |
| `W` `A` `S` `D` / `Shift` / `Space` | Move / sprint / jump. You climb single blocks automatically. |
| Left mouse (hold) / right mouse | Break / place a block |
| `1`–`9` / mouse wheel | Choose the block to place |
| `V` | Switch first-person / third-person camera |
| `F` | Toggle flying (`Space` up, `Ctrl` down) |
| `F3` | Debug info (position, chunks, worker threads, memory) |
| `Esc` | Pause menu |

---

## 1. How it works (the short version)

* **Blocks are 0.5 m cubes.** A player (1.8 m) is 3.6 blocks tall.
* **Chunks:** the world is cut into cubes of 32 × 32 × 32 blocks (16 m). Each chunk stores a small *palette* of the block types it contains, so an all-air chunk costs a few bytes and a typical surface chunk about 16 KB.
* **Worker threads** generate chunks around the camera (nearest first) and build their meshes. The main thread only copies data and uploads finished meshes, so the frame rate stays smooth while the world streams in.
* **Greedy meshing:** neighbouring faces of the same block are merged into large rectangles. Each chunk is drawn with one draw call.
* **Beveled edges are a shader effect.** The voxel shader works out where each block's edges are from the pixel's world position, and tilts the lighting normal there. Merged rectangles still look like individual rounded blocks, and no extra triangles are needed.
* **Same lighting as everything else:** PBR sun with cascaded shadows, sky ambient, point lights, fog, SSAO, bloom. The voxel shader shares the lighting code with models (`engine/shaders/lighting.glsl`).

## 2. Coordinates

Three kinds of coordinates. Mixing them up is the most common voxel bug:

| Name | Units | Example | Convert |
| :--- | :--- | :--- | :--- |
| World position | metres (float) | player feet at `(12.3, 40.0, -7.9)` | — |
| Block position | blocks (integer) | `(24, 80, -16)` | `voxel.worldToBlock(x, y, z)`; the centre is `voxel.blockCenter(bx, by, bz)` |
| Chunk coordinate | chunks (integer) | `(0, 2, -1)` | block ÷ 32, rounded **down** (block −1 is in chunk −1) |

`+Y` is up. Negative coordinates round down: the world position `-0.1` is block `-1`.

## 3. Add a voxel world to a scene

Add a `"voxel"` block to the scene JSON (see [`scenes/shardfall.json`](../scenes/shardfall.json)). Turn the heightmap terrain off, since the voxel world replaces it:

```json
{
  "name": "My block world",
  "terrain": { "enabled": false },
  "voxel": {
    "blocks": "resources/my_game/blocks",
    "textures": "assets/textures/blocks",
    "viewDistance": 8,
    "minChunkY": -2,
    "maxChunkY": 4,
    "maxReach": 6.0,
    "generator": { "type": "hills", "seed": 1234 }
  },
  "sky": { "timeOfDay": 9.5, "fogStart": 55, "fogEnd": 135 },
  "entities": []
}
```

| Field | Default | Meaning |
| :--- | :--- | :--- |
| `blocks` | *(required)* | Folder of block JSON files (all `*.json` files in it, loaded in name order) |
| `textures` | `assets/textures/blocks` | Folder with one `<texture name>.png` per texture |
| `viewDistance` | `8` | Radius in chunks that is drawn (8 = 128 m). Set fog to end a little before it. |
| `minChunkY` / `maxChunkY` | `-2` / `4` | Vertical range of generated chunks (−32 m to +80 m) |
| `maxReach` | `6.0` | Furthest block (metres) a break/place request may target |
| `generator` | hills | See [section 6](#6-world-generation) |
| `enabled` | `true` | `false` turns the voxel world off without deleting the block |

**Hot reload:** saving the scene with *unchanged* voxel settings keeps the running world, including your edits. Changing any voxel setting rebuilds it. Errors name the scene file and the field (for example `voxel.blocks: folder not found`), and the game keeps running without a voxel world.

## 4. Define blocks

Each JSON file in the `blocks` folder holds a list of blocks:

```json
{
  "blocks": [
    { "name": "grass", "textures": { "top": "grass_top", "side": "grass_side", "bottom": "dirt" }, "bevel": 0.35, "roughness": 0.92 },
    { "name": "stone_bricks", "bevel": 1.0, "hardness": 2.5 },
    { "name": "glow_lantern", "emissive": 1.0, "roughness": 0.4 }
  ]
}
```

| Field | Default | Meaning |
| :--- | :--- | :--- |
| `name` | *(required)* | Unique name used in Lua and in other JSON (`"air"` is built in) |
| `texture` | same as `name` | One texture for all six faces |
| `textures` | — | Per-face textures: `all`, `side`, `top`, `bottom`, or single faces `east` (+X), `west` (−X), `south` (+Z), `north` (−Z) |
| `bevel` | `0.6` | How rounded the edges look: `0` flat, `1` strongly rounded. Natural ground looks best around 0.3, bricks and stone around 0.8–1. |
| `roughness` | `0.85` | PBR roughness: `0` mirror-like, `1` matte |
| `emissive` | `0` | `0`–`1`: glows (and blooms) at night |
| `solid` | `true` | Players collide with it |
| `opaque` | `true` | Hides faces behind it (transparent blocks such as glass arrive later) |
| `hardness` | `1` | Gameplay data for scripts (e.g. seconds to break by hand) |
| `sound` | `"stone"` | Sound group for break/place/footstep sounds (see [section 7](#7-sound)) |

Block IDs are assigned in load order. Air is always `0`. Scripts should use **names** (`voxel.blockId("stone")`), not hard-coded numbers.

### Textures

* One PNG per texture in the `textures` folder, named `<texture name>.png`.
* Square, any size (all are resampled to the size of the first one; 32 × 32 matches the Shardfall art style of 64 texels per metre).
* Each image covers **one block face**. Don't paint dark outlines around the edge: the shader adds the bevel and a soft groove.
* **Normal maps (optional):** `<texture name>_n.png` next to the colour texture adds surface detail (cracks, mortar, bark, leaves) that is lit in 3D. Red = sideways slope (+u), green = down the image (+v), blue = out of the surface; flat = (128, 128, 255). Missing normal maps are simply flat. The *Surface detail* setting scales them.
* Missing textures are listed in the log and replaced by placeholder colours, so the game still runs.
* The Shardfall textures (64 × 64 px, with normal maps) are generated by [`tools/generate_block_textures.py`](../tools/generate_block_textures.py), which paints each one with a height map and derives the normal map from it. Replace any of them with hand-painted art by saving PNGs with the same names.

## 5. Lua API

The full list is in the [Lua API reference](lua_api.md#voxel). The important patterns:

### Changing blocks: requests and events

Gameplay code never edits blocks directly. It sends a **request**, the engine checks it during the next fixed tick (is the chunk loaded? is it in reach? is the player standing there?), applies it, and reports what happened as an **event**. This is the multiplayer-ready design from [ADR 0003](adr/0003-integrated-server-architecture.md): later, the same requests travel to a server.

```lua
local function actor()
    return { eye = { ex, ey, ez }, feet = { Player.x, Player.y, Player.z }, halfWidth = 0.3, height = 1.8 }
end

-- Break the block under the crosshair / place one against the face we look at.
local hit = voxel.raycast(ex, ey, ez, dirX, dirY, dirZ, 6.0)
if hit and input.wasMousePressed("Left") then voxel.requestBreak(hit.x, hit.y, hit.z, actor()) end
if hit and input.wasMousePressed("Right") then voxel.requestPlace(hit.px, hit.py, hit.pz, "oak_planks", actor()) end

-- Next tick: what actually happened?
for _, e in ipairs(voxel.events()) do
    if e.type == "changed" then
        audio.playImpact(0.3)
    else
        print("Rejected: " .. e.reason) -- "out of reach", "you are standing there", ...
    end
end
```

`voxel.setBlock(bx, by, bz, "stone")` changes a block immediately, with no checks. Use it only for "server-side" tools such as world-building scripts or a creative-mode editor.

### Outlining the targeted block

```lua
local hit = voxel.raycast(eyeX, eyeY, eyeZ, dirX, dirY, dirZ, 6.0)
if hit then voxel.setHighlight(hit.x, hit.y, hit.z) else voxel.setHighlight() end
```

The voxel fragment shader draws dark edges on the visible faces of that block. Because it runs in the same pass as the blocks themselves, the outline is hidden correctly behind other blocks, stays a constant width in pixels at any distance, and needs no extra geometry or draw call.

### Moving a player

`voxel.moveBox` moves an upright box and slides it along walls. With a step height it climbs single blocks automatically:

```lua
-- Feet position; 0.3 m half-width; 1.8 m tall; this tick's movement; climb up to 0.55 m.
local r = voxel.moveBox(p.x, p.y, p.z, 0.3, 1.8, vx * dt, vy * dt, vz * dt, p.onGround and 0.55 or 0)
p.x, p.y, p.z, p.onGround = r.x, r.y, r.z, r.onGround
if r.hitFloor or r.hitCeiling then vy = 0 end
if r.stepped then -- smooth the camera: the body just moved up a block
end
```

Unloaded chunks count as solid, so players never fall out of the world while it streams in. Wait for `voxel.isAreaReady(x, y, z)` before spawning a player.

## 6. World generation

Generators are deterministic: the same seed always produces the same world, on any machine, in any order. Two built-in generators exist today:

**`hills`**: rolling grassland, sandy lowlands, mountain ranges with snowy peaks, and trees growing in groves.

| Field | Default | Meaning |
| :--- | :--- | :--- |
| `seed` | `1337` | Any integer |
| `baseHeight` | `8` | Average ground height (m) |
| `hillHeight`, `hillScale` | `14`, `90` | Height (m) and width (m) of the rolling hills |
| `mountainHeight` | `26` | Extra height of mountain ranges (m) |
| `waterLevel` | `4` | Ground below this turns to sand (m); water arrives in M3 |
| `snowHeight` | `34` | Surfaces above this are snow (m) |
| `treeDensity` | `0.0035` | Average trees per grass column |
| `blocks` | — | Block names to use: `surface`, `soil`, `stone`, `sand`, `snow`, `log`, `leaves` |

**`flat`**: `{ "type": "flat", "height": 8 }`, grass on dirt on stone. Useful for tests and building experiments.

### New worlds and seeds

A game can start a fresh world without another scene file: `voxel.newWorld(seed)` keeps the scene's blocks, generator settings and view distance, throws the current world (and its edits) away, and generates a new one with that seed. Chunks then stream in again, so wait for `voxel.isAreaReady` before spawning.

```lua
local seed, err = voxel.newWorld("Aethel")   -- or a number, e.g. 20261129
print(voxel.seed())                          -- 3770452102: "Aethel" is hashed
```

* **Numbers** are used as they are (mod 2^32). **Text** is hashed with FNV-1a, so players can share a word instead of a number and get the same world on any machine. `voxel.seedFromText(text)` gives the number without building a world.
* `voxel.surfaceY(x, z)` asks the generator when a chunk isn't loaded, so a game can search for a good spawn point before anything has loaded. Shardfall looks outward in rings for dry land below the snow line (`findSpawn` in `main.lua`), and points the menu camera there so those chunks stream in first.
* `voxel.newWorld` makes an **unsaved** world. For worlds that are saved and listed, use `worlds.create(name, seed)` and `worlds.open(id)`, which rebuild the world the same way and attach its save folder ([Saved Worlds](saves.md)). Scene hot reload rebuilds the world with the scene file's own seed (an open saved world is written first).

Shardfall's **Worlds** screen (`ui/worlds.rml`) lists saved worlds; **New World** (`ui/new_world.rml`) asks for a name and a seed (empty = random). The world's name and seed are shown in the pause menu.

Milestone 3 replaces this with a multi-stage generator (biomes, caves, ores, structures and the Shardfall story regions) that games configure from JSON and Lua ([ADR 0002](adr/0002-hybrid-infinite-world.md)).

## 7. Sound

Each block has a `sound` group. Shardfall ships ten: `grass`, `leaves`, `dirt`, `gravel`, `sand`, `snow`, `stone`, `wood`, `crystal`, `cloth`. Each group has `break_1..3`, `place_1..2` and `step_1..4` files in `assets/audio/shardfall/`, plus `jump`, `land`, `ui_click`, `ui_select` and `toggle`.

* The sounds are **synthesized** by [`tools/generate_voxel_sounds.py`](../tools/generate_voxel_sounds.py): crunchy materials are many tiny noise "grains", stone and wood are a click plus decaying resonances, and crystal is a bell. They are original and CC0. Tweak a material function and rerun to change them, or drop in recorded `.wav` files with the same names.
* [`resources/shardfall/sounds.lua`](../resources/shardfall/sounds.lua) shows how to use them: a random variant and a slightly random pitch every time, 3D position at the block, footsteps every 0.62 m (0.78 m sprinting) using the block under the player's feet, and louder landings after longer falls.
* Ambience reuses the real field recordings in `assets/audio/survival/` (wind, birds by day, crickets at night).

## 8. Voxel characters

The Shardfall hero is made of 7 cm voxels and built by [`tools/build_voxel_character.py`](../tools/build_voxel_character.py). There is no Blender file: each body part is a list of coloured voxels in Python, so you can edit the outfit, face or proportions and rerun the script.

* Each body part (torso, head, arms, legs) is a separate glTF node that pivots at its joint, and the clips `Idle`, `Walk`, `Run`, `Jump`, `Fly` and `Swing` rotate those nodes. No skeleton is needed; play clips with `world.playAnimation("player", "Walk", true, 1.0, 0.2)`.
* `voxel_hero_arm.glb` is the first-person arm. The game places it every tick just right of and below the eye and turns it with the view (see `updateArm` in [`resources/shardfall/main.lua`](../resources/shardfall/main.lua)). Lower the near clip plane with `camera.setClipPlanes(0.06, 900)` so it isn't cut off.
* Preview every clip side by side:

```powershell
.\build\sage.exe --scene scenes/voxel_character_preview.json --resource voxel_character_preview
```

## 9. Performance

Measured on the reference laptop (RTX 5050 Laptop GPU, Release build, 1080p, VSync off, `--benchmark 900`, two runs):

| Metric | Value |
| :--- | :--- |
| Frame time p50 / p95 | ~2.0 ms / ~3.5 ms terrain only; ~2.0 / ~4.0 ms with the hero, first-person arm and sounds (target p95 < 8.3 ms) |
| Voxel opaque pass (GPU) | ~0.4 ms for ~290 visible chunks / 144k quads |
| Mesh one chunk (worker) | ~0.6 ms average |
| Generate one chunk (worker) | ~0.4 ms average |
| Load 2,637 chunks before the first frame | ~270 ms with 11 worker threads |
| Block memory for those chunks | ~4.6 MB |

`--benchmark`, `--smoke-test` and `--screenshot` runs load the whole view distance before the first frame, so measurements don't include streaming. The `voxels` section of `logs/last_session_telemetry.json` records these numbers on every run.

## 10. Where the code lives

| Path | What |
| :--- | :--- |
| `engine/include/sage/voxel/` | `voxel_types.h` (coordinates), `block_registry.h`, `chunk.h` (palette storage), `chunk_mesher.h`, `voxel_generator.h`, `voxel_world.h` |
| `engine/include/sage/core/job_system.h` | The worker-thread pool |
| `engine/src/renderer/gl_voxel.*` | GPU chunk buffers, block texture array, voxel draw calls |
| `engine/shaders/voxel.vert`, `voxel.frag`, `voxel_shadow.vert`, `voxel_common.glsl`, `lighting.glsl` | Voxel shaders (hot-reload on save) |
| `engine/src/scripting/lua_voxel_api.cpp` | The `voxel.*` Lua API |
| `tests/test_voxel_*.cpp` | Headless tests: storage, mesher, streaming, commands, raycasts, collision |
| `tools/generate_block_textures.py`, `tools/build_voxel_character.py`, `tools/generate_voxel_sounds.py` | Regenerate the placeholder textures, the voxel hero and the sound set |

Deep dives: [KB 033: job system and greedy meshing](knowledge-base/033-job-system-and-greedy-meshing.md), [KB 034: voxel rendering, shader bevels and shader includes](knowledge-base/034-voxel-rendering-and-shader-bevels.md).
