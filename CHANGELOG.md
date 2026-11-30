# Changelog

All notable changes to SAGE Engine. Each entry links to the knowledge-base article that explains the change in depth.

## Unreleased

### For game makers & AI assistants
- **MCP bridge:** AI assistants (Claude Code, Claude Desktop, any MCP client) can work with a *running* game: list and inspect entities, spawn (with `snap_to_ground`), move, hide or destroy them, steer the camera, take screenshots they can see (from any viewpoint, without moving the game camera), read the engine log, check live performance, run sandboxed Lua and hot-reload. Start the game with `--remote` (localhost only), or let the assistant call `launch_game`. A zero-dependency Python MCP server (`tools/sage_mcp/server.py`) is registered in `.mcp.json`. See [`docs/mcp.md`](docs/mcp.md) and [KB 032](docs/knowledge-base/032-mcp-bridge.md).
- **Screenshots:** can now be saved as downscaled JPEG (`Renderer::captureScreenshotScaled`).

### Milestone 3 (in progress): worlds that save
- **Saved worlds:** only the chunks a player changed are saved, zstd-compressed in 16×16×16-chunk region files, with a readable `world.json` (name, seed, play time, the game's own data). Chunks store block names, so changing the block list never corrupts a save; writes are crash-safe (temp file + rename) and run on a worker thread. Lua: `worlds.list/create/open/save/close/delete/rename`. New flag `--worlds <folder>`. See [`docs/saves.md`](docs/saves.md) and [KB 037](docs/knowledge-base/037-region-file-saves.md).
- **Shardfall:** a **Worlds** screen (play, new world, delete with confirmation), a name field on New World, autosave every 3 minutes, saving on quit, and the player put back exactly where they left off.
- **Menus:** arrow keys and the D-pad now move left/right between buttons too (for example between the three binding columns in Settings > Controls).
- **New dependency:** zstd 1.5.7 (BSD), built from source with `FetchContent`.

### Milestone 2: menus, settings and rebindable controls
- **Splash screen:** Shardfall opens on a short animated title card that fades into the main menu; any key, click or button skips it. `sage.isMeasuring()` lets games skip intros in `--benchmark`/`--smoke-test`/`--screenshot` runs.
- **Block outline:** the block under the crosshair is outlined by the voxel shader (`voxel.setHighlight(bx, by, bz)`): depth-correct, constant width in pixels, no extra draw call.
- **Milestone 2 complete:** UI costs 0.11 ms CPU per frame (Release benchmark); menus checked at 720p, 1080p and 1440p. Fixes: settings values no longer wrap ("8 chunks"), keyboard/gamepad focus moves to the visible screen when one is hidden, aligned New World buttons.
- **Gamepad support:** every action has a gamepad slot (`"gamepad": "PadA"` in `input.json`, rebindable in the controls screen), sticks and triggers work as buttons (`PadLeftStickUp`), and `input.getGamepadAxis` gives analog values with a radial dead zone (`controls.stickDeadzone`). Menus work with the D-pad/left stick and A. Shardfall plays fully on a gamepad (walk, look with `controls.gamepadLookSpeed`, hotbar on the bumpers, Start to pause, B to go back). See [`docs/settings_and_input.md`](docs/settings_and_input.md#gamepads) and [KB 036](docs/knowledge-base/036-gamepads-translations-and-new-worlds.md).
- **Translations:** one JSON file per language (`assets/lang/`, plus a game's `"lang"` folder), `@{key}` in RML, `i18n.t(key, ...)` in Lua, fallback to English, hot reload, and an `accessibility.language` setting. Setting and control labels come translated from `settings.list()` and `input.actions()`. Shardfall ships in English and Spanish. See [`docs/translations.md`](docs/translations.md) and [ADR 0008](docs/adr/0008-translation-files.md).
- **New worlds from a seed:** `voxel.newWorld(seed)` regenerates the scene's voxel world with a number or a word (`voxel.seedFromText`). Shardfall's **New World** screen takes a seed (or picks a random one), finds dry land to spawn on, and shows the seed in the pause menu. See [`docs/voxels.md`](docs/voxels.md#new-worlds-and-seeds).
- **HUD in RmlUi:** Shardfall's crosshair, block label, hotbar with rendered block icons (`tools/generate_block_icons.py`), messages and F3 panel are now an RML document instead of Dear ImGui.
- **Resolution setting:** `graphics.resolution` lists the monitor's modes and applies live (window size, or the screen mode in fullscreen).
- **Playable game executable:** `cmake --build build --target shardfall` builds `Shardfall.exe` (no console, own icon, starts the game directly, works from any folder, logs to `%APPDATA%\SAGE\shardfall\log.txt`, error box if it can't start). `python tools/package_game.py shardfall` packs a standalone folder + zip (~14 MB) with only the game's files, the VC++ runtime DLLs and licence notices. Any game can do the same with `sage_add_game(...)` and a `package.json`. See [`docs/packaging.md`](docs/packaging.md).
- **Game menus with RmlUi 6.3 (MIT):** screens are RML/RCSS files (HTML/CSS-like) that hot-reload on save; Lua opens them and reads clicks with `gameui.events()`. See [`docs/game_ui.md`](docs/game_ui.md).
- **Settings registry:** typed options (graphics, audio, controls, accessibility + each game's own) saved to `settings.json` in the user folder, with presets, live application (VSync, display mode, render distance, volume buses, UI scale, frame-rate limit) and command-line overrides that are never saved. Graphics settings act as upper limits on what games enable. See [`docs/settings_and_input.md`](docs/settings_and_input.md).
- **Rebindable input actions:** games declare actions in `input.json`; `input.isActionDown("jump")`, rebinding with capture/cancel/conflicts, saved per player.
- **Shardfall:** main menu over a slow flight across the world, generated settings screen (all tabs, sliders, toggles, dropdowns, key rebinding), pause and loading screens.
- **Textures:** Shardfall's block textures are now 64 × 64 px with **normal maps** (`<name>_n.png`), lit in 3D by the voxel shader.
- **Fix: missing chunks.** Chunks generated at the edge of view distance could stay without a mesh when the player walked toward them, leaving invisible but solid holes. They are now re-queued whenever the streaming centre moves (regression test added).
- **New Lua:** `settings.*`, `gameui.*`, `i18n.*`, input action and gamepad functions, `voxel.newWorld`/`seed`/`seedFromText`, `audio.playUi`, `world.setFog`. `voxel.events()` rejections now carry a `reasonCode` for translated messages.
- **MCP:** `screenshot` can include the game UI (`include_ui`); `send_input` clicks, presses keys and drives a virtual gamepad (`pad_button`, `pad_axis`) through the real input path. New flags: `--settings <file>`, `--screenshot-ui <file>`.

### Voxel worlds & Shardfall Milestone 1
- **Voxel engine:** 0.5 m blocks in 32³ palette-compressed chunks, generated and greedy-meshed (with per-vertex ambient occlusion) on a new worker-thread **job system**, streamed nearest-first around the camera, one draw call per chunk, frustum-culled and shadow-casting. Blocks get rounded **beveled edges** in the shader. Block types are JSON, textures are PNGs in one texture array, and the world is configured by a `"voxel"` scene block. See [`docs/voxels.md`](docs/voxels.md), [KB 033](docs/knowledge-base/033-job-system-and-greedy-meshing.md) and [KB 034](docs/knowledge-base/034-voxel-rendering-and-shader-bevels.md).
- **Multiplayer-ready block changes:** gameplay sends break/place **requests**, which the simulation validates (loaded, in reach, not inside the player) and reports as events ([ADR 0003](docs/adr/0003-integrated-server-architecture.md)).
- **New Lua APIs:** `voxel.*` (blocks, raycast, `moveBox` collision with automatic step-up, requests/events, stats), `input.wasMousePressed`, `input.getMouseWheel`, `input.setMouseLocked`/`isMouseLocked`, digit keys `"0"`–`"9"`, `ui.beginOverlay`, `ui.drawText`, `ui.measureText`, `camera.setClipPlanes`.
- **Shardfall M1 (`sage.exe --shardfall`):** a hills/trees test world, walking, sprinting, jumping, flying, break/place with a hotbar, switchable first/third-person camera, a **voxel hero** with 6 animation clips and a **first-person arm** (`tools/build_voxel_character.py`), and 95 synthesized **material sound effects** for breaking, placing, footsteps, jumps, landings and UI (`tools/generate_voxel_sounds.py`, CC0), plus ambience.
- **Shader `#include`:** shared GLSL in `*.glsl` files, with correct file/line numbers in errors. Lighting is now one shared `lighting.glsl` (no visible change: verified by screenshot diff).
- **MCP:** `run_lua` accepts `resource` to run inside a game script's environment.
- **Fix: input between ticks.** `onTick` runs at 60 Hz, but key presses, clicks and mouse motion were tracked per frame, so above 60 FPS some never reached scripts. They are now collected per tick. Mouse-look in existing games (e.g. Echo Island's right-drag camera) may feel faster at high frame rates, because no motion is dropped any more.

### Design & planning
- **Shardfall design + roadmap:** the flagship voxel survival game is documented before any code: a [game design document](docs/shardfall/game-design.md), a joint engine + game [roadmap](docs/roadmap.md) (M1 voxel core to M8 multiplayer), and [Architecture Decision Records](docs/adr/README.md) explaining each major technical choice.

## v1.7.0 — Foundations: Measurement, Correctness & Hot-Reloadable Everything

v1.7 is a foundation release. It makes the engine measurable, safer, faster where measured, and easier to build games on. There are no changes to existing Lua scripts or scenes.

### For game makers
- **Data-driven terrain:** shape whole landscapes in a scene's `"terrain"` block (noise, island coastlines, peaks, lakes, plateaus, climbing roads, colour layers, snow, grass, collision) or from a 16-bit heightmap PNG, with no C++. Clear errors for every typo. See [`docs/terrain.md`](docs/terrain.md) and [KB 022](docs/knowledge-base/022-data-driven-terrain.md).
- **Shader hot reload:** shaders now live in `engine/shaders/`. Edit and save while the game runs; a shader with an error keeps the last working version running and reports the file and line ([KB 030](docs/knowledge-base/030-renderer-split-and-shader-hot-reload.md)).
- **Smooth motion above 60 Hz:** render interpolation between fixed simulation ticks. New `world.teleport()` and `camera.cut()` for instant moves ([KB 021](docs/knowledge-base/021-render-interpolation.md)).
- **Per-mod saves:** each resource saves into `saves/<resource>/`, with crash-safe writes, automatic migration of old saves, and a new `sage.deleteData()` ([KB 023](docs/knowledge-base/023-per-resource-saves.md)).
- **Safer scripts:** no `dofile`/`loadfile`/binary bytecode, project-relative `fileExists`, and a watchdog that pauses a runaway script instead of freezing the engine. `sage.getTime()` is now deterministic simulation time; the new `sage.getRealTime()` gives wall-clock time ([KB 020](docs/knowledge-base/020-honest-benchmarks-simulation-clock-and-lua-sandbox.md)).
- **New demos:** `scenes/terrain_demo.json` and `scenes/heightmap_demo.json` with the `terrain_demo` resource.

### Performance & profiling
- **`--benchmark`:** warm-up, VSync off, mean/p50/p95/p99 frame times in telemetry ([KB 020](docs/knowledge-base/020-honest-benchmarks-simulation-clock-and-lua-sandbox.md)).
- **Per-pass GPU timing** (non-blocking timer queries, per shadow cascade) and **CPU frame sections** in `--benchmark`, telemetry and the F1 editor ([KB 024](docs/knowledge-base/024-gpu-pass-timing.md), [KB 025](docs/knowledge-base/025-cpu-frame-timing.md)).
- **Opaque pass draw order for early-Z:** front-to-back with terrain last. Same image; GPU −14.8% in Stunt City and −8.2% on Echo Island at 720p ([KB 027](docs/knowledge-base/027-opaque-pass-draw-order.md)).
- **Clustered point-light culling** (exact; groundwork for more than 16 lights) ([KB 028](docs/knowledge-base/028-point-light-cost-analysis.md)).
- **New flags:** `--resolution WxH`, `--no-vsync`, `--no-interp`, `--no-light-tiles`.

### Fixes
- **Missing shadows:** objects lying along the sun direction dropped out of the mid and far cascades. Cascades now cull against the exact light-space box ([KB 026](docs/knowledge-base/026-shadow-pass-analysis.md)).
- **Determinism:** physics and water used wall-clock time; they now use the simulation clock.
- **Hot reload:** terrain edits now rebuild the mesh, grass and collider; scene export keeps the terrain block.
- **Misc:** version strings are single-sourced from CMake, and `stb` is pinned to a commit.

### Engine internals
- **Entities:** generational `EntityHandle`s (stale-safe, O(1)) and `ComponentStore<T>` components; ragdoll and look-at moved out of `Entity`, which shrank from 416 to 336 bytes ([KB 029](docs/knowledge-base/029-entity-handles-and-components.md)).
- **Renderer split:** `gl_renderer.cpp` went from 4,469 to 2,473 lines, split into `gl_model`, `gl_animation`, `gl_shaders` and `gl_profiler`.
- **Tests & CI:** an automated headless test suite (`tests/`, doctest + CTest, mutation-checked) and GitHub Actions CI on every push and pull request ([KB 031](docs/knowledge-base/031-automated-tests-and-ci.md)).
- **Git LFS:** large assets (`.glb`, `.blend`, audio, textures under `assets/`) are stored with Git LFS from this release on.

### Upgrading from v1.6
- Run `git lfs install` once, then `git lfs pull`, to get the asset files.
- Run `sage.exe` from the project folder (it needs `engine/shaders/`).
- Old saves are migrated automatically the first time each game loads them.

## v1.6.0 and earlier
See the roadmap in [`README.md`](README.md) and knowledge-base entries 001–019.
