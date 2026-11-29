# Settings and Rebindable Controls

Players expect a settings menu whose choices stick, and controls they can change. SAGE provides both as engine systems ([ADR 0007](adr/0007-settings-and-input-actions.md)):

* **Settings:** a typed registry of every option (graphics, audio, controls, accessibility, plus your game's own), saved to `settings.json` in the player's user folder.
* **Input actions:** gameplay asks about **actions** ("jump") instead of keys, and players rebind them.

Shardfall's settings screen ([Game Menus](game_ui.md)) is built entirely from these two systems.

## 1. Where settings are saved

| Platform | File |
| :--- | :--- |
| Windows | `%APPDATA%\SAGE\<game>\settings.json` |
| Linux | `~/.local/share/SAGE/<game>/settings.json` |
| macOS | `~/Library/Application Support/SAGE/<game>/settings.json` |

`<game>` is `shardfall` for `--shardfall`, `echo_island` for `--survival`, and `sage` otherwise. `--settings <file>` uses a specific file instead, which is useful for tests and portable installs.

* Only values that differ from the defaults are written. Settings nobody declared (for example from a mod that is currently disabled) are kept.
* Saving happens about a second after the last change, and on exit. Saves are crash-safe: a temporary file is written, then renamed.
* A broken file is reported in the log and replaced by defaults. The game always starts.
* **`--benchmark`, `--smoke-test` and `--screenshot` ignore the file** and use defaults, so measurements are the same on every machine.
* Command-line flags such as `--no-vsync` **override** a setting for that run only and are never saved.

## 2. Engine settings

| Key | Type | Default | Notes |
| :--- | :--- | :--- | :--- |
| `graphics.preset` | low / medium / high / ultra / custom | high | Sets render distance and effects at once. Changing one of those switches to *custom* |
| `graphics.displayMode` | windowed / borderless / fullscreen | windowed | Applied live |
| `graphics.vsync` | bool | true | |
| `graphics.fpsLimit` | 0–360 | 0 | 0 = unlimited. Caps the frame rate when VSync is off (saves power and heat on laptops) |
| `graphics.fov` | 50–110° | 72 | Games read it for their camera |
| `graphics.renderDistance` | 3–24 chunks | 8 | Voxel worlds follow it live |
| `graphics.shadows`, `ssao`, `ssr`, `bloom`, `godRays`, `fxaa`, `cloudShadows` | bool | true | **Upper limits:** a game still decides when it uses an effect, but one the player turned off stays off |
| `graphics.bevelStrength`, `graphics.normalMaps` | 0–1.5 | 1 | Voxel block edges and surface detail |
| `graphics.brightness` | 0.5–1.5 | 1 | Multiplies the scene exposure |
| `audio.master`, `effects`, `ambience`, `music`, `ui` | 0–1 | 0.9 / 1 / 0.8 / 0.7 / 0.8 | Volume buses: `effects` = `audio.playSfx`/`playSfx3D`, `ambience` = ambient loops, `ui` = `audio.playUi` |
| `audio.muteUnfocused` | bool | true | Silence while the window is in the background |
| `controls.mouseSensitivity` | 0.1–3 | 1 | Games multiply their own sensitivity by it |
| `controls.invertY`, `controls.toggleSprint` | bool | false | Read by games |
| `accessibility.uiScale` | 0.75–2 | 1 | Scales all RmlUi menus |
| `accessibility.reduceMotion`, `accessibility.subtitles` | bool | false / true | Read by games |

## 3. Adding your game's settings

Name a settings file in your resource's manifest:

```json
{ "name": "my_game", "scripts": ["main.lua"], "settings": "settings.json", "input": "input.json" }
```

`settings.json`:

```json
{
  "settings": [
    { "key": "gameplay.difficulty", "type": "choice", "choices": ["easy", "normal", "hard"], "default": "normal",
      "label": "Difficulty", "description": "Enemy damage and health." },
    { "key": "gameplay.headBob", "type": "bool", "default": true, "label": "Head bobbing" },
    { "key": "gameplay.hudOpacity", "type": "float", "default": 0.8, "min": 0.2, "max": 1, "step": 0.05, "unit": "%", "label": "HUD opacity" }
  ],
  "presets": {
    "gameplay.difficulty": { "hard": { "gameplay.hudOpacity": 0.5 } }
  }
}
```

The part of the key before the first `.` is the **category**, which becomes a settings tab. Types are `bool`, `int`, `float`, `choice` and `string`. Numbers are clamped into `min`..`max`. A wrong type or an unknown choice is rejected with a message that lists the valid values.

### Lua

| Function | What it does |
| :--- | :--- |
| `settings.get(key)` | Current value (`nil` if unknown) |
| `settings.set(key, value)` | Validates, stores and applies. Returns `ok, errorMessage` |
| `settings.reset(keyOrCategory)` | Back to defaults |
| `settings.applyPreset(presetKey, name)` | e.g. `settings.applyPreset("graphics.preset", "ultra")` |
| `settings.categories()` | Category names in declaration order |
| `settings.list([category])` | Everything a settings screen needs: `{ key, type, label, description, unit, min, max, step, choices, value, default, requiresRestart, overridden }` |

## 4. Input actions

`input.json` (named in the manifest):

```json
{
  "actions": [
    { "name": "jump", "label": "Jump", "category": "Movement", "bindings": ["Space"] },
    { "name": "forward", "label": "Move forward", "category": "Movement", "bindings": ["W", "Up"] },
    { "name": "attack", "label": "Attack", "category": "Combat", "bindings": ["MouseLeft"] }
  ]
}
```

* Each action has up to **two bindings** (primary and secondary).
* Binding names are the key names of `input.isKeyDown` (`"W"`, `"Space"`, `"LeftShift"`, `"F3"`, `"1"`) or `"MouseLeft"`, `"MouseRight"`, `"MouseMiddle"`. An unknown name is reported with the file and action.
* Gameplay code uses actions:

```lua
if input.isActionDown("forward") then ... end
if input.wasActionPressed("jump") then ... end -- Once per press, never missed at any frame rate
```

### Rebinding

| Function | What it does |
| :--- | :--- |
| `input.actions()` | `{ name, label, category, bindings = {primary, secondary}, defaults = {...} }` for every action |
| `input.startRebind(name, slot)` | The next key or mouse press becomes the binding (slot 1 or 2). Escape cancels |
| `input.isRebinding()` / `input.cancelRebind()` | Poll until it finishes; refresh your list afterwards |
| `input.setBinding(name, slot, "G")` | Set a binding directly (`""` clears it) |
| `input.resetBindings([name])` | Back to the defaults (all actions, or one) |
| `input.bindingConflicts(name, "W")` | Other actions in the same category that already use that binding |

The player's changes are stored in `settings.json` (section `bindings`). Only actions that differ from their defaults are saved.

## 5. Tests

`tests/test_settings.cpp`, `tests/test_input_actions.cpp` and `tests/test_lua_settings.cpp` cover:

* validation and clamping;
* presets and Custom;
* saving only changes, while keeping unknown keys;
* overrides that are never saved;
* broken files;
* capture, cancel, conflicts and persistence;
* a resource declaring its own settings and actions and using them from Lua.
