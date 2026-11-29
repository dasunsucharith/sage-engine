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
| `graphics.resolution` | the monitor's modes, e.g. `1920x1080` | the window size at start | Window size; in fullscreen also the screen mode (borderless always uses the desktop size). Choices come from the monitor, so it is declared after the window opens. `--resolution` overrides it |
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
| `controls.gamepadLookSpeed` | 0.2–3 | 1 | Games multiply their right-stick camera speed by it |
| `controls.stickDeadzone` | 0.05–0.4 | 0.18 | Stick movement below this is ignored (worn sticks drift). Applied by the engine to every stick |
| `accessibility.language` | the languages that have files (`en`, `es`...) | `en` | Menus and text. A game's `lang` folder can add languages. See [Translations](translations.md) |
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
| `settings.list([category])` | Everything a settings screen needs: `{ key, type, label, description, unit, min, max, step, choices, choiceLabels, value, default, requiresRestart, overridden }`. `label`, `description`, `unit` and `choiceLabels` are in the player's language ([Translations](translations.md)) |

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

* Each action has up to **two keyboard/mouse bindings** (primary and secondary) and **one gamepad binding** (`"gamepad": "PadA"`).
* Binding names are the key names of `input.isKeyDown` (`"W"`, `"Space"`, `"LeftShift"`, `"F3"`, `"1"`) or `"MouseLeft"`, `"MouseRight"`, `"MouseMiddle"`. An unknown name is reported with the file and action.
* Gamepad names are `Pad` + an Xbox-style button: `PadA`, `PadB`, `PadX`, `PadY`, `PadStart`, `PadBack`, `PadLeftShoulder`, `PadRightShoulder`, `PadLeftTrigger`, `PadRightTrigger`, `PadLeftStick`/`PadRightStick` (stick clicks), `PadDpadUp`... and the stick directions `PadLeftStickUp`, `PadLeftStickDown`, `PadLeftStickLeft`, `PadLeftStickRight` (same for `PadRightStick...`). Triggers and stick directions count as pressed past half-way, so `isActionDown("forward")` works with the left stick too. PlayStation, Switch and other pads use the same names (SDL maps them).
* Gameplay code uses actions:

```lua
if input.isActionDown("forward") then ... end
if input.wasActionPressed("jump") then ... end -- Once per press, never missed at any frame rate
```

### Rebinding

| Function | What it does |
| :--- | :--- |
| `input.actions()` | `{ name, label, category, categoryId, bindings = {primary, secondary, gamepad}, defaults = {...} }` for every action. `label` and `category` are translated; `categoryId` is the name from `input.json` |
| `input.startRebind(name, slot)` | The next key or mouse press becomes the binding (slot 1 or 2). Slot 3 waits for a gamepad button instead. Escape (or Back on the pad) cancels |
| `input.isRebinding()` / `input.cancelRebind()` | Poll until it finishes; refresh your list afterwards |
| `input.setBinding(name, slot, "G")` | Set a binding directly (`""` clears it) |
| `input.resetBindings([name])` | Back to the defaults (all actions, or one) |
| `input.bindingConflicts(name, "W")` | Other actions in the same category that already use that binding |

The player's changes are stored in `settings.json` (section `bindings`). Only actions that differ from their defaults are saved.

### Gamepads

Every connected gamepad is opened (some laptops report phantom ones, so SAGE never relies on "the first pad"). For movement and camera, read the analog values directly:

| Function | What it does |
| :--- | :--- |
| `input.isGamepadConnected()` | `true` while any gamepad is connected |
| `input.getGamepadAxis(name)` | `"LeftX"`, `"LeftY"`, `"RightX"`, `"RightY"` from -1 to 1 (Y is positive **down**), or `"LeftTrigger"`, `"RightTrigger"` from 0 to 1. The `controls.stickDeadzone` is already applied (radial, rescaled so values still reach 1) |
| `input.isGamepadDown(button)` / `input.wasGamepadPressed(button)` | Raw buttons, without `Pad` (`"A"`, `"Start"`, `"DpadUp"`). Use for menu keys such as Start to pause; use actions for gameplay |

```lua
-- From Shardfall's player.lua: right stick turns the camera (degrees per second).
local rx, ry = input.getGamepadAxis("RightX"), input.getGamepadAxis("RightY")
if rx ~= 0 or ry ~= 0 then
    local speed = 200.0 * (settings.get("controls.gamepadLookSpeed") or 1.0)
    Player.yaw = Player.yaw - rx * speed * dt
    Player.pitch = Player.pitch - ry * speed * 0.7 * dt
end
```

**Menus with a gamepad:** RmlUi menus need no code. The D-pad and left stick move focus like the arrow keys, A presses the focused button, and a modal document (settings, new world...) takes focus when it opens. Mark the button to start on with `autofocus`. Back/B and Start are left to the game's script.

## 5. Tests

`tests/test_settings.cpp`, `tests/test_input_actions.cpp` and `tests/test_lua_settings.cpp` cover:

* validation and clamping;
* presets and Custom;
* saving only changes, while keeping unknown keys;
* overrides that are never saved;
* broken files;
* capture, cancel, conflicts and persistence;
* a resource declaring its own settings and actions and using them from Lua;
* gamepad bindings, stick directions, dead zone and gamepad capture (a virtual gamepad, no hardware needed);
* a saved language a game adds later is kept until it is declared, and translated labels in `settings.list()` and `input.actions()` (`tests/test_localization.cpp`).

The MCP bridge's `send_input` can press gamepad buttons and move sticks on a virtual gamepad (`pad_button`, `pad_axis`), so gamepad-only navigation is tested end to end too ([MCP](mcp.md)).
