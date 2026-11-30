# SAGE + Shardfall Roadmap

SAGE and its flagship game, [Shardfall](shardfall/README.md), grow together. Each milestone delivers:

* **Engine:** a generic, reusable system any SAGE game can use (no Shardfall-specific C++).
* **Game:** the Shardfall content that proves the system works in a real game.
* **Docs:** guides, [Lua API](lua_api.md) updates, [Knowledge Base](knowledge-base/README.md) entries and learning-log lessons.
* **Proof:** headless tests, Release `--benchmark` numbers (see [`AGENTS.md`](../AGENTS.md)) and MCP screenshots.

A milestone is **done** only when all four are done. Decisions behind each milestone are in the [ADRs](adr/README.md).

Performance targets are for the reference laptop (RTX 5050 laptop GPU, 1080p, Release build, VSync off) and are **p95 frame times** from `steadyState`.

---

## M1 — Voxel core

> **Status: done (engine, game, docs, proof)** except two items moved to M2: separate server/client Lua script states (block changes already go through validated commands) and a targeted-block highlight. Extras delivered: voxel hero and first-person arm, synthesized material sounds, shader `#include`, per-tick input, `run_lua` inside a resource. Measured: p95 ≈ 4.0 ms at 1080p (target 8.3), mesh ≈ 0.6 ms per chunk (target 2). See [KB 033](knowledge-base/033-job-system-and-greedy-meshing.md) and [KB 034](knowledge-base/034-voxel-rendering-and-shader-bevels.md).

*Goal: walk around a flat-ish voxel test world, break and place beveled blocks.*

| Area | Deliverables |
| :--- | :--- |
| Engine | Job system (worker threads) · chunk storage with palettes ([ADR 0001](adr/0001-small-beveled-voxels.md)) · JSON block registry · greedy mesher on workers · voxel shader with bevel, texture array and per-vertex AO · chunk renderer (one draw per chunk, frustum culled, shadow pass) · voxel raycast · box-sweep player collision ([ADR 0006](adr/0006-voxel-collision-and-region-saves.md)) · server/client split skeleton with loopback channel and break/place commands ([ADR 0003](adr/0003-integrated-server-architecture.md)) · Lua `voxel.*` API |
| Game | `resources/shardfall/` skeleton · ~20 starter blocks with textures · simple test terrain · first/third-person switchable camera · break/place with a hotbar |
| Docs | `docs/voxels.md` guide · Lua API · KB entries: job system, greedy meshing, shader bevels |
| Proof | Tests: palette storage, mesher quad counts, raycast, collision, command round-trip · Mesh a 32³ chunk < 2 ms on one worker · p95 < 8.3 ms with an 8-chunk render distance |

## M2 — Frontend, menus and settings

> **Status: done (engine, game, docs, proof)** except the world list, which needs saves and moves to M3. Delivered: RmlUi menus and HUD with hot reload and Lua events, settings registry + `settings.json` + presets + command-line overrides, volume buses, live display mode/VSync/resolution/render distance, frame-rate limit, rebindable input actions, **gamepad** (actions, analog sticks, menu navigation), **translation files** (English + Spanish, hot reload), **splash → main menu → new world (seed) → loading → playing → paused**, a generated settings screen, an outline on the targeted block (moved from M1). Separate server/client script states (also from M1) move to M8, where networking needs them; block edits already go through validated requests. **Proof:** 50 headless tests; end-to-end runs through the MCP bridge (17 mouse/keyboard, 10 gamepad-only, 18 translation checks); screenshots at 1280×720, 1920×1080 and 2560×1440 (Spanish, the longest text); UI cost **0.11 ms CPU per frame** in the menu (Release `--benchmark`, two runs) and in game (live snapshot), target < 0.5 ms. See [KB 035](knowledge-base/035-settings-input-actions-and-game-ui.md) and [KB 036](knowledge-base/036-gamepads-translations-and-new-worlds.md).

*Goal: the game boots into a polished main menu and every setting works.*

| Area | Deliverables |
| :--- | :--- |
| Engine | RmlUi integration with OpenGL render interface and hot reload ([ADR 0004](adr/0004-rmlui-game-ui.md)) · game state machine (splash → menu → loading → playing → paused) · settings registry + `settings.json` + presets ([ADR 0007](adr/0007-settings-and-input-actions.md)) · input action map, rebinding and gamepad · audio volume buses · display-mode / resolution switching at runtime · translation files |
| Game | Splash, main menu with a live 3D background, world list, create-world screen, loading screen, pause menu, all settings tabs from the [design document](shardfall/game-design.md#92-settings), first HUD |
| Docs | `docs/game_ui.md` (making menus with RML/RCSS) · `docs/settings_and_input.md` · Lua API · KB entry on RmlUi integration |
| Proof | Tests: settings load/save/invalid values/CLI override, action map conflicts · UI < 0.5 ms CPU per frame · screenshots at 720p/1080p/1440p · keyboard-only and gamepad-only navigation |

## M3 — World generation, streaming, lighting and saves

> **Status: in progress.** Done: region-file saves with zstd (changed chunks only, block names in chunks, crash-safe writes, background saving, `worlds.*` in Lua) and world create/load/delete wired to real saves in Shardfall, including the world list moved from M2. See [docs/saves.md](saves.md) and [KB 037](knowledge-base/037-region-file-saves.md).

*Goal: an endless, beautiful procedural world that streams smoothly and saves.*

| Area | Deliverables |
| :--- | :--- |
| Engine | Deterministic hash-based noise library · generator pipeline with stages and biome blending ([ADR 0002](adr/0002-hybrid-infinite-world.md)) · chunk streaming around the player with priorities · sky light + coloured block light flood fill ([ADR 0005](adr/0005-voxel-lighting.md)) · region-file saves with zstd ([ADR 0006](adr/0006-voxel-collision-and-region-saves.md)) · water/lava rendering on voxels · distant-chunk LOD (simplified meshes) |
| Game | First biomes (plains, forest, hills, beach, ocean, mountains, caves) · trees and plants · day/night cycle · world create/load wired to real saves |
| Docs | `docs/world_generation.md` (writing your own generator in JSON/Lua) · save format spec · KB entries: deterministic noise, light flood fill, streaming |
| Proof | Tests: generation determinism across orders, golden hashes, light flood fill across borders, save round-trip and crash safety · no frame over 33 ms while flying at sprint speed · p95 < 8.3 ms at 12-chunk render distance |

## M4 — Survival loop

*Goal: a real survival game with inventory, crafting, hunger and danger.*

| Area | Deliverables |
| :--- | :--- |
| Engine | Item and inventory system (data-driven, server-authoritative) · recipe system · block entities (chests, furnaces) · drop/pickup physics · fluid flow simulation · generic stats/effects (health, hunger, buffs) |
| Game | Health, hunger, stamina · tools tiers stone → iron · workbench and furnace crafting · recipe book · beds and respawn · death satchel · inventory and crafting UI |
| Docs | `docs/items_and_crafting.md` · Lua API · KB entries |
| Proof | Tests: inventory transactions (no duplication!), recipes, fluid flow · UI screenshots |

## M5 — Creatures and combat

*Goal: the world is alive; fights feel good.*

| Area | Deliverables |
| :--- | :--- |
| Engine | Voxel-aware pathfinding · behaviour framework (states/behaviour trees in Lua) · spawning rules by biome/light/time · melee hit detection, knockback, projectiles · animation events (footsteps, hit frames) · creature LOD and update budgets |
| Game | First roster: Woolbacks, Burrowhares, Thornbacks, Hushlings, Hollow Knights · bows · dodge and block · the Hush Tide at night |
| Docs | `docs/creatures.md` (adding a creature with a `.glb` + JSON + Lua) · KB entries on pathfinding |
| Proof | Tests: pathfinding on known maps, spawn rules · 100 active creatures within the frame budget |

## M6 — Vertical slice: the Verdant Reach

*Goal: one complete story region, polished enough to show the world.*

| Area | Deliverables |
| :--- | :--- |
| Engine | Designed structure placement · boss framework (phases, arenas, boss bar, music cues) · quest/progress flags · dialogue/subtitle system · world "healing" (colour grading and ambience by area) · resonance block logic |
| Game | Verdant Reach Heartland · **Pip** companion · **Verdant Colossus** boss fight · first Heartstone restored, with the land visibly healing · first resonance blocks and machines |
| Docs | `docs/bosses.md`, `docs/resonance.md` · a "build your own boss" tutorial |
| Proof | Full playthrough of the slice without errors in the log · boss fight within the frame budget · trailer-quality screenshots |

## M7 — The rest of Aethel

Remaining five Heartlands and guardians, mounts (Stridehorn, Gale Ray), the skyship, Echo Ruins, Creative and Hardcore modes, accessibility pass, achievements, Sundered Core finale. Engine work driven by needs, likely: volumetric clouds, weather per biome, better water, GPU-driven chunk rendering.

## M8 — Multiplayer

Replace the loopback channel with real networking ([ADR 0003](adr/0003-integrated-server-architecture.md)): dedicated and host-from-game servers, client prediction and reconciliation, interest management (send only nearby chunks and entities), and co-op story progress. Engine deliverable: a generic networking layer any SAGE game can use.

---

## Engine-only work that continues alongside

From the existing SAGE roadmap in the [README](../README.md#roadmap): Vulkan/DX12 backend, dynamic global illumination, and further profiling and tooling improvements. These are scheduled when a milestone needs them, not in isolation.
