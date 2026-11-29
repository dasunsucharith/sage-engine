# 035 — Settings Registry, Input Actions & RmlUi Game Menus (Milestone 2, part 1)

> **Milestone:** M2 frontend (post-`v1.7.0`) · **Code:** `engine/include/sage/core/settings.h`, `engine/include/sage/platform/input_actions.h`, `engine/include/sage/ui/game_ui.h` · **Guides:** [`docs/settings_and_input.md`](../settings_and_input.md), [`docs/game_ui.md`](../game_ui.md) · **Decisions:** [ADR 0004](../adr/0004-rmlui-game-ui.md), [ADR 0007](../adr/0007-settings-and-input-actions.md)

## Plain-English Summary

A game feels finished when it has a real menu, options that are remembered, and controls you can change. This milestone gives every SAGE game three engine pieces for that:

1. **Settings registry:** every option is declared once (type, range, label), validated, saved to `settings.json`, and applied live.
2. **Input actions:** scripts ask "is *jump* pressed?" instead of "is *Space* pressed?", so players can rebind anything.
3. **RmlUi menus:** screens written like web pages (RML/RCSS), drawn inside the engine and driven from Lua.

Shardfall uses all three for its main menu (over a live flight across the world), its settings screen (generated, not hand-written), and its pause and loading screens.

## Technical Deep Dive

### Settings as data, applied as limits
* `Settings` stores definitions and values as `nlohmann::json`, so one class covers bools, numbers, choices and strings. Validation clamps numbers (it never rejects them) and rejects wrong types or unknown choices with a message listing the valid ones.
* **Load order problem:** the engine loads `settings.json` *before* games declare their settings. Unknown keys are therefore parked in an `m_unknown` object. When a game declares the key later, the value is validated and adopted. Keys that are never declared are written back unchanged, so a disabled mod's options survive.
* **Overrides** (`--no-vsync`) sit in a separate map that wins on read and is never saved. Measured runs (`--benchmark`, `--smoke-test`) skip the file entirely, so a player's "Low" preset can't skew a benchmark.
* **Presets** are named value sets. A change to any key a preset controls switches the preset to *custom*. Listeners hear the change itself first, then the preset switch.
* **Graphics settings are upper limits, not values.** The renderer ANDs the game's sky flags with the player's choices (`GraphicsOptions`). Stunt City keeps its look, and a player who disables bloom never sees bloom again. Copying the settings straight into `world.sky()` would have broken every existing game's own toggles.
* **Volume buses:** effects, ambience and interface multiply the master volume. Ambient loops remember their base volume, so a bus change updates loops that are already playing.

### Input actions
* Up to two bindings per action (keys or mouse buttons). Persistence goes in the settings file's `bindings` section, and only actions that differ from their defaults are saved.
* **Rebinding capture** runs in the engine's fixed tick, *before* Lua. It takes the first key or button press from the per-tick latches added in M1 (KB 033, L025), and Escape cancels. A UI pitfall: the Escape that cancels a capture is still visible to the game's script in the same tick, so the settings screen would close too. The front end ignores Escape in the tick where a capture ended.

### RmlUi inside the engine
* FreeType and RmlUi 6.3 are fetched from source. RmlUi's `find_package(Freetype)` is soft, and it only checks that the target `Freetype::Freetype` exists, so an alias to FetchContent's `freetype` target satisfies it with no find-module tricks.
* RmlUi's own **SDL3 platform** and **OpenGL 3 renderer** backends are compiled into `sage_core`. Two small subclasses do the rest:
  * The renderer loads PNG/JPG through stb_image (the stock backend reads only TGA) and premultiplies alpha.
  * The system interface routes RmlUi messages into the SAGE log.
* The GL3 renderer draws into its own layers and restores GL state, so it composes after SAGE's final pass and before ImGui. It is skipped entirely when no document is visible.
* **Lua is never called from inside RmlUi.** A single event listener per document queues `{doc, action, type, value}`, where `action` is the nearest `data-action` or `id`. Scripts drain the queue in `onTick`. That avoids re-entrancy during layout or render, and keeps menu logic in one readable place.
* Hot reload compares the `.rml` file's time and every `.rcss` file next to it, clears RmlUi's style-sheet and template caches, reopens the documents and keeps their visibility.
* **Gotchas found:**
  * Lato's internal family name is `LatoLatin`. The wrong name gives invisible text and a "No font face defined" warning per element.
  * RmlUi has no user-agent style sheet: `div` is inline until a rule says `display: block`.
  * Form controls are invisible until styled.
  * Hover padding grows buttons unless they use `box-sizing: border-box`.

### Verifying menus without a human
New MCP abilities: `screenshot` with `include_ui` draws the game UI into the capture. `send_input` pushes real SDL mouse and key events (`SDL_PushEvent`), so they travel the same path as a player's. A Python script then ran 14 end-to-end checks:
* click Settings, toggle Shadows, and confirm the preset switched to Custom;
* open the Controls tab, rebind "Move forward" to G, and confirm that Escape cancels a second capture without closing the screen;
* close settings with Escape, Play, wait for loading, pause and resume.

The resulting `settings.json` contained exactly the three changed values.

## Measured (RTX 5050 Laptop, Release, 1080p)
* Main menu UI: **~0.2 ms CPU per frame** (`gameUi`; target < 0.5 ms).
* Whole frame on the menu: p50 ~2.6 ms, p95 ~4.1–4.4 ms (two runs).

## How SAGE Uses This
Any resource can add settings and actions in JSON next to its scripts and ship RML screens. A settings screen like Shardfall's can be generated from `settings.list()` and `input.actions()`, so new options appear without UI work.
