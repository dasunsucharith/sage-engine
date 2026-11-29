# Shardfall — Game Design Document

> **Status:** Draft v0.1 (design only, nothing built yet) · **Working title:** "Shardfall" is a working title. A quick search found no major game with that name, but a few small projects use it or similar names, so check again before any public release.
>
> **Where this fits:** Shardfall is the flagship game built on SAGE. The game and the engine grow together: each milestone in the [roadmap](../roadmap.md) adds a reusable engine system *and* the game content that proves it. The technical decisions behind this document are recorded in the [Architecture Decision Records](../adr/README.md).

---

## 1. The pitch (one paragraph)

Shardfall is a block-building survival adventure set in **Aethel**, a beautiful world that was broken long ago. You can explore forever, gather, craft and build anything you imagine, but under the sandbox runs a story: six living **Heartstones** were shattered, and a silent grey blight called **the Hush** is creeping out of the cracks, draining the colour and life from everything it touches. Restore the Heartstones by fighting the great guardians that the Hush has corrupted, and the world visibly heals around you. Or ignore all of it and build a city on a floating island. Both are valid ways to play.

**Inspired by, not copied from, the classic block-survival genre.** What is our own:

| Shardfall's own idea | Why it matters |
| :--- | :--- |
| **Small 0.5 m beveled blocks** | Twice the detail of the classic 1 m cube, with soft rounded edges that catch light. It reads "modern" at a glance. |
| **Colour is the story** | Hush-touched land is desaturated and quiet; healed land is vivid, full of sound and wildlife. Players *see* their progress across the whole world. |
| **Resonance** | Crystal shards carry "resonance" (tones/colours) through conduits to power doors, lifts, lights and machines. Our own logic system with its own rules, not a copy of anyone else's. |
| **Pip** | A small lantern-sprite companion who guides, comments, lights caves and grows with the story. |
| **Designed Heartlands inside an endless world** | Six hand-crafted story regions with bosses and landmarks, placed inside an infinite procedural world. |
| **Better graphics** | SAGE's PBR lighting, cascaded shadows, SSAO, SSR water, bloom, god-rays, volumetric fog, animated grass and weather, applied to a voxel world. |

---

## 2. Design pillars

Every feature must serve at least one pillar. If it serves none, cut it.

1. **Explore a world worth looking at.** Every vista should be screenshot-worthy. Graphics, lighting and sound are features, not polish.
2. **Build anything.** Small blocks, many shapes (slabs, stairs, slopes, panels), and resonance machines. Creative freedom is never gated behind the story.
3. **Fights you remember.** Every boss has a readable pattern, a twist and an arena. Regular creatures have personalities, not just health bars.
4. **The world heals because of you.** Story progress changes the world in visible, permanent ways.
5. **Open by design.** Everything data-driven and moddable: blocks, items, recipes, creatures and structures live in JSON and Lua under `resources/`, so the community can extend the game without C++.

---

## 3. World and story

### 3.1 Aethel and the Sundering

Aethel was once held together by six Heartstones, each the living heart of a land. Long ago an event called **the Sundering** cracked them. Shards rained across the world (the *shardfall*), and through the cracks came **the Hush**: not a monster but an absence, a grey silence that eats colour, sound and life.

The player wakes on a small, still-green island near the centre of the world with Pip, a spark that escaped the shattered Heartstone of Growth. Pip can sense the Heartstones but cannot reach them alone.

### 3.2 The six Heartlands

The Heartlands sit at **fixed, designed locations** in a ring around the starting island. They are hand-shaped (landmarks, dungeons, arenas) and blended into the surrounding procedural terrain. Distances grow with difficulty, so the world naturally leads the player outwards.

| # | Heartland | Look and feel | Guardian (boss) | Heartstone restores… |
| :- | :--- | :--- | :--- | :--- |
| 1 | **Verdant Reach** | Giant mossy trees, meadows, waterfalls | **The Verdant Colossus**, a moss-and-stone giant whose weak points bloom when it slams the ground | Growth: crops grow faster, flowers spread |
| 2 | **Glasswater Coast** | Turquoise shallows, coral, sea caves, shipwrecks | **The Drowned Leviathan**, fought from collapsing platforms as the tide rises and falls | Tides: underwater breathing charms, sea travel |
| 3 | **Ashen Expanse** | Basalt columns, lava rivers, glowing vents | **The Cinder Wyrm**, which burrows through magma and reshapes the arena | Forge: advanced smelting, resonance alloys |
| 4 | **Frostspire Peaks** | Ice cliffs, aurora skies, frozen ruins | **The Rime Matriarch**, a giant ice moth whose wingbeats freeze the ground and spawn blizzards | Warmth: cold resistance, aurora lanterns |
| 5 | **Mirelight Hollows** | Vast underground caverns, glowing fungi, crystal lakes | **The Mycelord**, a fungal mind that controls the creatures around it | Sight: cave-light, ore-sensing |
| 6 | **Skyreach Isles** | Floating islands, wind currents, ancient towers | **The Stormherald**, fought on islands that drift apart mid-fight | Wind: gliding, the skyship |

After all six: the **Sundered Core**, at the centre of the world, beneath the starting island, where the Hush began. The final fight is against **the Hush itself**, which takes the shapes of the guardians you defeated. Restoring the Core heals the world completely, but the Hush can still drift in at night from unexplored land, so survival never stops entirely.

### 3.3 Endless world beyond the story

Outside the Heartlands the world is **procedurally generated forever** from the world seed:

* Biome variants of each Heartland theme, plus in-between biomes (plains, birch hills, badlands, mangroves, tundra…).
* **Echo Ruins**: small procedural dungeons with loot, lore fragments and mini-bosses, so exploring far away stays rewarding.
* **Shard sites**: meteor craters with rare crystals for resonance.
* The Hush is stronger the further you go from healed land, so exploration has natural risk.

### 3.4 How the story is told

* **Pip** talks: short, optional lines when you find something important. Can be muted in settings.
* **Lore fragments** found in ruins (collectable journal).
* **Environmental storytelling**: the world itself (grey land, broken structures, healed colour).
* **No forced cutscenes.** Boss intros are short in-engine camera moments that can be skipped.

---

## 4. Blocks and building

### 4.1 Block scale

* **One block = 0.5 m.** The player is about 1.8 m tall (3.6 blocks), so doors are 2×4 blocks and ceilings feel natural.
* Every block has a soft **bevel** on its edges (a shader effect, see [ADR 0001](../adr/0001-small-beveled-voxels.md)), so surfaces look crafted rather than flat.
* **Shapes:** full block, slab (half), stairs, slopes, quarter panels, posts and fences. Shapes are data (JSON), so modders can add more.

### 4.2 Block families (first pass)

| Family | Examples |
| :--- | :--- |
| Natural | grass, dirt, sand, gravel, clay, stone, basalt, snow, ice, moss |
| Wood | logs, planks, leaves for 6 tree types (oak, birch, pine, mangrove, glowcap, skywood) |
| Ores and crystals | copper, iron, silver, aethersteel, and 6 Heartstone shard colours |
| Crafted | bricks, tiles, glass (clear and coloured), lanterns, doors, windows, chests, beds |
| Resonance | conduits, emitters, receivers, tuners, pistons, lifts (see 4.3) |
| Fluids | water and lava, using a simple level-based flow model |

### 4.3 Resonance (our logic system)

* **Emitters** (levers, pressure plates, shard crystals) produce a resonance **tone**, one of six colours.
* **Conduits** carry a tone a limited distance; it fades block by block.
* **Receivers** (doors, lamps, pistons, lifts, music blocks) react when a tone reaches them.
* **Tuners** change one tone into another, so colours act like channels and players can build logic with them.
* Design goal: easier to start with than classic redstone-style systems (colour-coded, visible pulses), with room to build deep machines.

---

## 5. Survival loop

```text
explore → gather → craft → build a base → prepare → fight → heal a Heartland → unlock new tools → explore further
```

* **Health and hunger.** Food restores hunger; cooked and combined meals give buffs.
* **Stamina** for sprinting, climbing and dodging in combat.
* **Temperature** in Frostspire (cold) and the Ashen Expanse (heat). Clothing, fires and potions counter it.
* **Day/night cycle** (about 20 real minutes per day, configurable). At night the **Hush Tide** pushes from unhealed land and spawns Hush creatures; light and healed land keep it back.
* **Tools** progress through stone, copper, iron, silver and aethersteel, plus Heartstone upgrades.
* **Crafting** at workbenches with recipe discovery: you learn a recipe when you first pick up its ingredients, shown in a searchable recipe book.
* **Death:** respawn at your bed/shrine; your items drop in a glowing satchel you can recover (Hardcore mode: permanent death).

---

## 6. Creatures

All creatures are data-driven (`resources/shardfall/creatures/*.json` + Lua behaviour). First roster:

| Type | Creatures | Notes |
| :--- | :--- | :--- |
| Passive | **Woolbacks** (fluffy grazers), **Burrowhares**, **Glimmerfish**, **Lanternbugs** | Food, wool, light; flee from danger |
| Tameable and mounts | **Stridehorn** (fast land mount), **Gale Ray** (gliding sky mount, Skyreach), **Hearthfox** (pet that finds items) | Taming via favourite food and trust |
| Neutral | **Tusked Grazers**, **Shellbacks** (coastal crabs), **Golem sprouts** | Only fight back when attacked |
| Hostile (natural) | **Thornbacks** (spiked boars), **Mire Lurkers**, **Ember Imps**, **Frost Wraiths**, **Cliff Raptors** | Region-specific, distinct attack patterns |
| Hostile (Hush) | **Hushlings** (grey stalkers), **Hollow Knights** (armoured), **Echo Shades** (copy your moves), **Hush Weavers** (ranged) | Spawn at night and on unhealed land; weak to light |
| Bosses | The six guardians + the Hush (section 3.2) | Arena, phases and a signature mechanic each |

**Combat basics:** light/heavy attacks, block, dodge-roll (stamina), bows and crossbows, thrown items, and Heartstone abilities unlocked by the story. Enemies telegraph their attacks with clear animations and sounds.

---

## 7. Camera and controls

* **Switchable first-person / third-person** at any time (default key `V`). Third-person has a shoulder camera that avoids walls; first-person shows hands and the held item.
* Full keyboard + mouse and **gamepad** support from day one.
* Every action goes through an **input action map** (for example `move_forward`, `jump`, `attack`, `use`, `toggle_camera`), so **every control can be rebound** in settings.

| Default (KB+M) | Action |
| :--- | :--- |
| `WASD` / `Space` / `Ctrl` / `Shift` | Move / jump / crouch / sprint |
| Left / right mouse | Attack-break / use-place |
| `1`–`9`, mouse wheel | Hotbar |
| `E` | Inventory and crafting |
| `Q` | Dodge |
| `V` | Toggle first/third person |
| `F` | Talk to Pip / interact |
| `M` / `J` | Map / journal |
| `Esc` | Pause menu |

---

## 8. Game modes

| Mode | What it is |
| :--- | :--- |
| **Story Survival** (default) | Full survival with the story, Pip and bosses. |
| **Free Survival** | Same world and survival rules, but story prompts are off. Bosses still exist if you find them. |
| **Creative** | Unlimited blocks, flying, no damage. Bosses are optional. |
| **Hardcore** | Story Survival with one life. |

Difficulty: **Peaceful / Easy / Normal / Hard**, changeable per world (except in Hardcore).

**Multiplayer** is not in the first release, but the game is **built multiplayer-ready**: the game runs as a server and a client even in single-player (see [ADR 0003](../adr/0003-integrated-server-architecture.md)), so co-op can be added later without a rewrite.

---

## 9. Menus and settings (a polished frontend like popular games)

### 9.1 Screens and flow

```text
Splash (SAGE + Shardfall logos)
  └─> Main Menu  (live 3D world in the background, slow camera fly-over, music)
        ├─ Play ─> World List ─> [Create World] or [Load World] ─> Loading Screen ─> In Game
        ├─ Settings
        ├─ Mods & Resources   (list of resources/ with on/off toggles; later)
        ├─ Credits            (open-source contributors and asset licences)
        └─ Quit
In Game
  └─ Esc ─> Pause Menu: Resume · Settings · Journal · Save & Quit to Menu · Quit to Desktop
```

* **Main menu:** title logo over a slowly drifting camera above a real, generated Aethel landscape (day/night time and weather change over time). Animated buttons with hover sounds.
* **World list:** cards with a screenshot thumbnail, world name, mode, play time and last played date. Actions: Play, Edit (rename/settings), Duplicate, Delete (asks for confirmation), Open Folder.
* **Create world:** name, seed (random or typed), mode, difficulty, and advanced options (day length, Hush strength, starting kit, cheats).
* **Loading screen:** world name, progress bar (generating/loading chunks), rotating tips and lore lines.
* **HUD:** health, hunger, stamina, hotbar, crosshair, compass, Pip indicator, boss bar. It can be scaled or hidden (`F1` in game screenshots, kept separate from the engine inspector).

### 9.2 Settings

Settings apply live where possible, and are saved to `settings.json` in the user's save folder. Every tab has **Reset to defaults**.

| Tab | Options |
| :--- | :--- |
| **Graphics** | Preset (Low / Medium / High / Ultra / Custom), render distance (chunks), resolution scale, display mode (windowed / borderless / fullscreen), resolution, VSync, frame-rate cap, field of view, shadow quality, SSAO, SSR (water reflections), bloom, god-rays, volumetric fog, anti-aliasing (off / FXAA), grass density, cloud quality, bevel strength, brightness/gamma |
| **Audio** | Master, Music, Effects, Ambience, Creatures, UI and Pip voice volume sliders; output device; mute when unfocused |
| **Controls** | Rebind every action (keyboard + gamepad), mouse sensitivity (with separate ADS/zoom), invert Y, gamepad deadzones and sensitivity, toggle vs hold for sprint/crouch |
| **Gameplay** | Default camera (1st/3rd), camera bobbing, auto-jump, show coordinates, Pip chattiness (Full / Quiet / Off), damage numbers, autosave interval |
| **Accessibility** | UI scale, subtitles (size and background), colour-blind modes (resonance colours also get distinct patterns), reduce camera shake / motion, high-contrast HUD, hold-to-press alternatives |
| **Language** | Language selection (all UI text lives in translation files from the start) |

---

## 10. Art and audio direction

* **Palette:** saturated but natural colours in healed land; desaturated, cold, slightly foggy greys in Hush land. A stark, deliberate contrast.
* **Lighting:** warm golden hours, blue nights with stars and aurora, torch and crystal light that bounces off nearby blocks (voxel light, [ADR 0005](../adr/0005-voxel-lighting.md)).
* **Blocks:** 32×32 px textures per 0.5 m face (64 texels per metre), hand-painted with PBR roughness. Textures live in `assets/textures/blocks/` and ship as a texture array.
* **Creatures:** stylised, chunky but smooth (not blocky), modelled in Blender, exported as rigged `.glb` like the existing SAGE asset pipeline.
* **Audio:** layered ambience per biome; music swells near Heartlands and in boss fights; the Hush is represented by *silence and muffled sound*, a signature audio idea.

---

## 11. Where things live in the repo

| Path | What |
| :--- | :--- |
| `engine/…/voxel/` | Generic voxel engine (chunks, meshing, lighting, collision, streaming). **No Shardfall-specific code.** |
| `engine/…/ui/` | Game UI layer (RmlUi) used by any SAGE game. |
| `resources/shardfall/` | The game: `manifest.json`, Lua server/client scripts, block/item/recipe/creature JSON. |
| `resources/shardfall/ui/` | Menus and HUD as `.rml` / `.rcss` files (HTML/CSS-like). |
| `scenes/shardfall.json` | Entry scene: world generator settings, sky, lighting. |
| `assets/textures/blocks/`, `assets/models/shardfall/` | Art (stored with Git LFS). |
| `docs/shardfall/` | This document and future per-system design notes. |

The rule from [`AGENTS.md`](../../AGENTS.md) still applies: **engine code stays generic**. Anything that only makes sense for Shardfall (a boss, a block type, a recipe) belongs in `resources/shardfall/` as data or Lua.

---

## 12. Open questions (to decide during development)

* Final title (check trademarks before any public release).
* Exact world size of the Heartland ring (first guess: 600 m to 3 km from spawn; tune by playtesting).
* Day length and Hush Tide strength defaults.
* Whether creatures should use voxel-aware navigation meshes or grid A* (decide in Milestone 5).
* Licences for music and sound (CC0 / commissioned).
