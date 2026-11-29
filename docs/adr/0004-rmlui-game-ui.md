# 0004 — RmlUi for game menus and HUD

* **Status:** Accepted, implemented in M2 with RmlUi 6.3 (LICENSE.txt verified: MIT) and FreeType 2.14.3 (FreeType License). See [KB 035](../knowledge-base/035-settings-input-actions-and-game-ui.md).
* **Date:** 2026-11-29
* **Milestone:** M2

## Context

Shardfall needs a polished frontend like popular games: an animated main menu, world list, settings with tabs, sliders, dropdowns and key rebinding, a HUD and an inventory. SAGE currently has Dear ImGui (great for developer tools, but it looks like a debugger) and a small Lua `ui.*` drawing API (good for HUD shapes, not full menus). Menus should be easy for modders and AI agents to edit as text.

## Decision

* Add **[RmlUi](https://github.com/mikke89/RmlUi)** (MIT licence) as the game UI library, pulled in with CMake `FetchContent` like every other SAGE dependency. Its **FreeType** dependency is fetched the same way.
* Screens are written in **RML/RCSS**, which look like HTML/CSS (flexbox, transitions, animations, data bindings), and live in `resources/<game>/ui/` next to the Lua that drives them. They **hot-reload** like scripts and shaders.
* SAGE provides an OpenGL 3.3 render interface for RmlUi in `engine/src/ui/`, behind an interface in `engine/include/sage/ui/` so a future Vulkan/DX12 backend can implement it too.
* A Lua API (`gameui.*`, documented in [`lua_api.md`](../lua_api.md) when built) opens/closes documents, binds data models (settings values, inventory slots) and listens for events.
* **Dear ImGui stays** for the F1 inspector, profiler and other developer tools. Game UI and developer UI are separate layers.
* Gamepad navigation (focus moving between buttons) is supported from the start.

## Alternatives considered

| Option | Why not |
| :--- | :--- |
| Dear ImGui with heavy styling | Immediate-mode layouts are hard to animate and theme; not friendly to non-programmer designers. |
| Our own retained UI framework | Months of work to match flexbox, text layout, animations and data binding. |
| Embedded web browser (CEF / Ultralight) | Very heavy (tens of MB, separate processes) and/or licence restrictions. |
| Noesis GUI | Commercial licence; doesn't fit an open-source engine. |

## Consequences

* **Good:** HTML/CSS-like files that contributors and AI agents already know how to write; good-looking, animated menus; data bindings make the settings screen mostly declarative.
* **Costs / risks:** two new dependencies (RmlUi, FreeType) increase build time; RmlUi implements a subset of CSS, so some web habits won't work (document the gotchas in the knowledge base); text rendering and UI scaling must be tested at several resolutions.
* **How we'll know it works:** the main menu, settings and pause screens render at 720p, 1080p and 1440p (MCP screenshots); a UI frame costs under 0.5 ms CPU in the `ui` profiler section; full keyboard-only and gamepad-only navigation works.
