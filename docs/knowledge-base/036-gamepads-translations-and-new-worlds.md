# 036 — Gamepads, Translations & New Worlds

*Milestone M2 (post-`v1.7.0`). Guides: [Settings and Input](../settings_and_input.md#gamepads), [Translations](../translations.md), [Voxel Worlds](../voxels.md#new-worlds-and-seeds). Decision: [ADR 0008](../adr/0008-translation-files.md).*

## 1. Plain-English Summary

Three features turn the Shardfall front end into something anyone can play:

* **Gamepads:** walk with the left stick, look with the right, and drive every menu with the D-pad and A. Controls are rebindable like keys.
* **Translations:** every word on screen comes from a small text file per language (`lang/es.json`). Switch language in Settings and the menus change instantly.
* **New worlds:** a *New World* screen asks for a seed. The same seed, even a word like "Aethel", always makes the same world.

Think of the translation files as a phrase book the game looks words up in: if a page is missing from the Spanish book, it uses the English one rather than leaving the sentence blank.

## 2. Technical Deep Dive

### Gamepads: one input model, three slots

Each input action has three binding slots: two for keyboard/mouse and one for the gamepad (`"gamepad": "PadA"` in `input.json`). Sticks and triggers become **virtual buttons** (`PadLeftStickUp`, `PadRightTrigger`) with hysteresis: pressed above 0.5, released below 0.35. That way a digital action like `forward` works with the stick, and a stick resting near the threshold doesn't flicker. Analog values (`input.getGamepadAxis`) use a **radial dead zone** rescaled to keep the full 0..1 range, so diagonal movement isn't cut off and small movements still register.

**Every connected pad is opened.** The development laptop reports four phantom "PS3 Controller" devices. Opening only the first gamepad meant the real one was ignored.

**Menus** reuse RmlUi's keyboard navigation: the D-pad and left stick send arrow keys into the context, and A clicks the focused element, so mouse, keyboard and gamepad press the same button the same way. A modal document takes focus when it opens, and focus starts on its `autofocus` element without the visible outline (`Focus(false)`), which only appears once the player navigates.

### Translations: replace text while RmlUi loads it

RmlUi passes every piece of text it loads through `SystemInterface::TranslateString`. SAGE replaces `@{key}` tokens there, so RML files need no script support. Strings live in a flat `key → text` map per language, built from nested JSON (keys joined with dots). Lookups fall back from the current language to English, then to the caller's fallback, then to the key.

Two details matter:

* **Reloading loses script text.** Changing the language reloads every document (it is the only way RmlUi re-runs the translation), and text inserted by Lua is part of the old document. `gameui.reloadCount()` lets scripts notice and refill it. The same mechanism makes `.rml` hot reload safe.
* **A setting whose choices grow later.** The engine declares `accessibility.language` with its own languages, and a game's `lang` folder adds more as it loads. A saved `"fr"` used to be discarded at the first declaration. `Settings::declare` now keeps a value that doesn't fit aside, still saved, until a later declaration accepts it. Choosing another value replaces it.

Translation files hot-reload too: the engine checks the loaded folders' newest write time twice a second.

### New worlds: rebuild from the scene's own settings

`World` remembers the scene's `"voxel"` block (as JSON text) and its file. `SceneLoader::newVoxelWorld(seed)` changes `generator.seed` and runs the normal loader again. That gives the same blocks, textures and view distance, a new `VoxelWorld` instance, and a renderer that notices the new instance ID and drops its meshes. Text seeds are hashed with FNV-1a: tiny, stable across compilers and platforms, and good enough for spreading seeds.

A good spawn point is found before any chunk exists: `voxel.surfaceY` falls back to the generator's height function for unloaded columns, so Shardfall searches rings outward for dry land below the snow line, then points the loading camera there so those chunks stream first.

## 3. How SAGE Uses This

| Piece | Where |
| :--- | :--- |
| Gamepad state, virtual buttons, dead zone | `engine/src/platform/input.cpp`, `input_actions.cpp` (3 slots) |
| Opening all pads, virtual test pad | `engine/src/platform/window.cpp` |
| Menu navigation and modal focus | `engine/src/ui/game_ui.cpp` |
| Strings, fallback, `@{key}`, hot reload | `engine/src/core/localization.cpp`, `game_ui.cpp` (`TranslateString`) |
| `i18n.*`, translated `settings.list` / `input.actions` | `engine/src/scripting/lua_i18n_api.cpp`, `lua_engine.cpp` |
| New worlds, seeds | `SceneLoader::newVoxelWorld` / `seedFromText`, `voxel.newWorld` |
| Shardfall | `resources/shardfall/lang/`, `ui/new_world.rml`, `frontend.lua`, `hud.lua`, `main.lua` (`findSpawn`) |

**Measured and verified:** 50 headless tests (translation fallback, hot reload, kept-aside language, gamepad capture with a virtual pad), plus end-to-end runs through the MCP bridge: 16 mouse/keyboard checks, 10 gamepad-only checks (three runs in a row) and 18 translation/new-world checks.

## 4. Lessons

* **SDL drops gamepad events while the window is in the background.** Automated tests usually run with another window focused, so gamepad tests passed or failed depending on which window was in front. The virtual test pad now sets `SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS`. Real players never get that pad, so their controller still does nothing while the game is alt-tabbed.
* **Wait for results, not for time.** Right after a new world is created, frames are slow while chunks generate. Fixed sleeps in tests then read the state before the press was handled. Polling for the expected state, with a timeout, made the gamepad suite reliable.
* **Shaped scripts need more than a font.** Sinhala, Tamil, Arabic and Devanagari need HarfBuzz shaping in RmlUi's font engine. Shardfall ships English and Spanish until that is added (ADR 0008).

## 5. Closing Milestone 2: splash, block outline and proof

* **Splash:** a class-driven reveal (`ui/splash.rml` + `frontend.lua`) that fades into the live main menu. `sage.isMeasuring()` skips it in `--benchmark`, `--smoke-test` and `--screenshot` runs, so menu benchmarks stay comparable with earlier ones.
* **Block outline:** `voxel.setHighlight(bx, by, bz)` sets one `vec4` uniform. The voxel fragment shader finds the faces of that block (`floor(worldPos/0.5 - faceNormal*0.01)`) and darkens a line whose width is measured in pixels using `fwidth`. It is depth-correct with no extra pass.
* **Measured:** `gameUi` = 0.11 ms CPU per frame in the menu (Release `--benchmark 900`, two runs: p50 0.85/0.86 ms per frame overall) and 0.11 ms in game (live snapshot). The target was < 0.5 ms.
* **Layouts** were checked at 1280×720, 1920×1080 and 2560×1440 in Spanish, the longest strings. Two fixes came out of it: setting values no longer wrap ("8 chunks"), and buttons in the New World screen are aligned.
