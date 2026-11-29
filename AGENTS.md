# AGENTS.md — AI Developer & Contributor Guide for SAGE Engine

Welcome! **SAGE (Scriptable AI Game Engine)** is designed to be **AI-Native**. Whether you are an AI coding agent helping build the C++20 core engine or helping a game developer create a game on top of SAGE, follow these rules and conventions.

---

## 1. Two Modes of Working in This Repo

1. **Engine Development (`engine/`):** Writing clean, beginner-readable, well-commented **C++20** systems (platform, renderer, ECS, physics, audio, Lua bindings).
2. **Game Development (`scenes/`, `resources/`, `assets/`):** Creating games **without touching C++** — by editing plain-text JSON scenes, adding `.glb`/`.gltf` 3D models to `assets/models/`, and writing FiveM-style **Lua** scripts inside `resources/<resource_name>/`. Landscapes (hills, islands, mountains, lakes, roads, colours, grass) belong in the scene's `"terrain"` block; see [`docs/terrain.md`](docs/terrain.md). Never hard-code map-specific coordinates in engine C++.

---

## 2. Core Architectural Rules

* **Entities = handles + components:** refer to entities in hot C++ paths by `EntityHandle` (O(1), stale-safe), and add new optional per-entity data as a `ComponentStore<T>` in `World`, not as new fields on `Entity`. See [`docs/knowledge-base/029-entity-handles-and-components.md`](docs/knowledge-base/029-entity-handles-and-components.md).
* **Shaders are files:** GLSL lives in `engine/shaders/` and hot-reloads on save; never embed shader source in C++. Compile errors report the file and line. See [`docs/knowledge-base/030-renderer-split-and-shader-hot-reload.md`](docs/knowledge-base/030-renderer-split-and-shader-hot-reload.md).
* **Decisions are written down first:** before adding a subsystem, a dependency, or a file/save/network format, read [`docs/adr/`](docs/adr/README.md) and write a new ADR if none covers it. Follow accepted ADRs; supersede them with a new ADR rather than silently diverging.
* **Shardfall is game content, not engine code:** the flagship game ([`docs/shardfall/`](docs/shardfall/README.md)) lives in `resources/shardfall/`. Engine systems it needs (voxels, game UI, settings, networking) must stay generic. Work milestone by milestone from [`docs/roadmap.md`](docs/roadmap.md); a milestone is done only with its engine, game, docs and proof (tests + benchmarks).
* **Keep C++ clean & modular:** Every subsystem lives behind a clear interface under `engine/include/sage/` so backends (e.g., OpenGL → Vulkan/DX12) can evolve without rewriting game code.
* **Plain-text first in dev:** Scenes (`scenes/*.json`), resource manifests (`manifest.json`), and configs must stay valid, well-formatted JSON so AI agents and humans can diff and edit them cleanly.
* **Always update docs alongside code:**
  * Whenever you add or change a Lua-exposed function in C++, update [`docs/lua_api.md`](docs/lua_api.md) in the same commit.
  * Whenever a major architectural lesson or system is learned/built, record it in [`docs/knowledge-base/`](docs/knowledge-base/).
* **Prefer `FetchContent` in CMake:** Dependencies should build automatically from source via CMake so contributors never have to manually hunt for `.dll` or `.lib` files.
* **No silent magic:** Log clear, actionable messages (with file path and line numbers) when a `.glb` asset, `.json` scene, or `.lua` script fails to load so AI agents can self-correct immediately.

---

## 3. FiveM-Style Lua Resource Convention

Each gameplay feature or mod lives in its own folder under `resources/`:

```text
resources/
└── my_feature/
    ├── manifest.json    # Name, version, author, and ordered list of scripts
    └── main.lua         # Gameplay logic using SAGE's Lua API
```

Read [`docs/lua_api.md`](docs/lua_api.md) before writing Lua scripts to verify which APIs are currently implemented vs. planned.

---

## 4. Working With the Running Game (MCP)

The `sage` MCP server ([`docs/mcp.md`](docs/mcp.md), registered in [`.mcp.json`](.mcp.json)) gives you live access to a running game. Use it to **see the effect of your changes** instead of guessing:
* After editing a scene, Lua script or shader, call `reload` (shaders reload on save automatically), then `screenshot` from a relevant viewpoint.
* After a gameplay change, check `get_logs` with `errors_only` and test it with `run_lua`.
* Place objects with `spawn` (+ `snap_to_ground`), check them visually, then write the final positions into the scene JSON so they persist.
* For menus/HUDs: `screenshot` with `include_ui: true` to see them, `send_input` to click buttons and press keys like a player, and `run_lua` with `resource` to read the game's state. Menus are RML/RCSS files that hot-reload ([`docs/game_ui.md`](docs/game_ui.md)).
* Gameplay scripts should read rebindable **actions** (`input.isActionDown("jump")`) and the player's **settings** (`settings.get("graphics.fov")`) rather than hard-coded keys and values ([`docs/settings_and_input.md`](docs/settings_and_input.md)).

## 5. Knowledge Base & AI Self-Learning Protocol

Before making big architectural decisions or starting a new engine version:
1. **Read past engineering memory first:** Check [`docs/ai_learning_log.json`](docs/ai_learning_log.json), [`logs/last_session_telemetry.json`](logs/last_session_telemetry.json) (auto-generated on every engine run), and [`docs/knowledge-base/README.md`](docs/knowledge-base/README.md) so you build on proven patterns, target real measured hardware metrics, and never repeat a past mistake.
2. **Verify visually & on real GPU hardware:** Always build and run `build/sage.exe --smoke-test` (and render multi-angle Blender previews whenever authoring hero 3D models/animations) before publishing a release.
   * **Performance claims need `--benchmark`, not `--smoke-test`.** Compare versions only with the `steadyState` p50/p95/p99 from a **Release** `--benchmark` run (VSync off). Run it at least twice per scene and treat differences smaller than the run-to-run spread as noise. When comparing builds, **rotate the run order** (each build first, middle and last equally often) and compare **medians**: laptops heat up during back-to-back runs, so whichever build always runs last looks slower (see learning log L023). A 12-frame smoke-test average mostly measures the first-frame hitch.
   * **Find the bottleneck before optimizing.** Read `steadyState.cpu.sections`, not just GPU totals. Time in `present` (and in `ui`, where the OpenGL driver can also block) is the CPU *waiting for the GPU*. If that dominates, the frame is GPU/driver-bound, so optimize the costliest pass in `steadyState.gpu.passes`. If real work (`renderSubmit`, `lua`, `physics`) dominates, it's CPU-bound, so check `steadyState.cpu.renderPasses` for which pass is expensive to submit. GPU timer totals exclude the ImGui overlay and desktop compositing, so `gpu.total` < frame time does **not** by itself mean CPU-bound. The F1 editor shows both breakdowns live.
3. **Run and extend the automated tests:** `ctest --test-dir build --output-on-failure` must pass before committing engine changes. When you add or change engine behaviour, add a headless test in `tests/` (World, Physics, Lua and SceneLoader all run without a GPU). Prove a new test can fail by temporarily breaking the code it guards. See [`docs/knowledge-base/031-automated-tests-and-ci.md`](docs/knowledge-base/031-automated-tests-and-ci.md).
4. **Record what you learned:** After solving any tricky bug or shipping a milestone, append the concrete lesson & benchmark entry to [`docs/ai_learning_log.json`](docs/ai_learning_log.json) and write a Knowledge Base entry in [`docs/knowledge-base/`](docs/knowledge-base/) so every future AI session gets measurably better.
