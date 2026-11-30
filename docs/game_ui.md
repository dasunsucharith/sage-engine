# Game Menus and HUDs (RmlUi)

SAGE games build their menus, settings screens and HUDs from **RML/RCSS files**, which look like HTML and CSS. [RmlUi](https://github.com/mikke89/RmlUi) (MIT) renders them inside the engine, and Lua opens the screens and reacts to clicks. You don't need any C++. Shardfall's main menu, settings, pause and loading screens are complete examples in [`resources/shardfall/ui/`](../resources/shardfall/ui/) and [`resources/shardfall/frontend.lua`](../resources/shardfall/frontend.lua). The decision behind this is [ADR 0004](adr/0004-rmlui-game-ui.md).

> The F1 developer editor stays Dear ImGui. Game UI and developer UI are separate layers, and the editor always draws on top.

## 1. A first menu

`resources/my_game/ui/menu.rml`:

```html
<rml>
<head>
    <link type="text/rcss" href="theme.rcss"/>
    <style>
        #box { position: absolute; left: 100dp; top: 200dp; }
    </style>
</head>
<body>
    <div id="box">
        <h1>My Game</h1>
        <button data-action="play" autofocus>Play</button>
        <button data-action="quit">Quit</button>
    </div>
</body>
</rml>
```

`resources/my_game/main.lua`:

```lua
local menu

function onStart()
    menu = gameui.open("resources/my_game/ui/menu.rml") -- Path from the project root
    gameui.show(menu)
    input.setMouseLocked(false)                          -- Show the cursor
end

function onTick(dt)
    for _, e in ipairs(gameui.events()) do
        if e.action == "play" then
            gameui.hide(menu)
            input.setMouseLocked(true)
        elseif e.action == "quit" then
            sage.quit()
        end
    end
end
```

Every click, value change and form submit is queued and read with `gameui.events()` during `onTick`. An event's `action` is the element's `data-action` attribute (or its `id`), so menus need no script code inside the RML.

## 2. Things to know about RML/RCSS

* **There are no browser default styles.** Declare block elements yourself: `body, div, h1, p { display: block; }`. Copy the top of [`shardfall.rcss`](../resources/shardfall/ui/shardfall.rcss) as a starting point.
* **Use `dp` units.** 1 dp is 1 pixel at 1080p. The engine scales dp with the window height and the player's *Interface scale* setting, so the UI looks the same at 720p and 4K.
* **Fonts** are every `.ttf`/`.otf` in `assets/fonts/`. The bundled one is Lato (SIL OFL), whose family name is **`LatoLatin`** (`font-family: LatoLatin;`). A wrong name shows up in the log as "No font face defined".
* **Form controls need styling.** Sliders (`input.range` with `slidertrack`/`sliderbar`), checkboxes and `select` boxes (`selectvalue`/`selectarrow`/`selectbox`) are invisible until styled. `shardfall.rcss` styles them all.
* **Supported:** flexbox, `border-radius`, `box-shadow`, `linear-gradient` decorators, transitions and animations, `:hover`/`:focus-visible`/`:checked`, scrolling (`overflow-y: auto`), keyboard/gamepad-style navigation (`nav`, `autofocus`). Images (`<img src="...png">`) load PNG/JPG/TGA.
* **Hot reload:** saving any `.rml` or `.rcss` file reloads every open document within half a second, and their visibility is kept. Text your script inserted (`setText`/`setRml`) is gone after a reload: check `gameui.reloadCount()` each tick and fill it in again.
* **Translations:** write `@{menu.play}` instead of `Play` and the text comes from `lang/<language>.json`. Changing the language reloads the documents. See [Translations](translations.md).
* **Keyboard and gamepad:** arrow keys, the D-pad and the left stick move focus between buttons; Enter or A presses the focused one. Opening a modal document (`gameui.show(doc, true)`) moves focus into it, onto its `autofocus` element. The focus outline only appears once the player navigates, so mouse players never see it.
* Mistakes are logged with the file name, as `[SAGE][UI] Warning: ...`.

## 3. Lua API (`gameui.*`)

| Function | What it does |
| :--- | :--- |
| `gameui.isAvailable()` | `false` if RmlUi couldn't start (the game should then skip its menus) |
| `gameui.open(path)` | Loads an `.rml` file (hidden); returns a document number or `nil` |
| `gameui.show(doc [, modal])` / `gameui.hide(doc)` / `gameui.isVisible(doc)` / `gameui.close(doc)` | Visibility. `modal` keeps keyboard focus in the document |
| `gameui.events()` | Clicks and changes since the last call: `{ doc, action, type = "click"/"change"/"submit", value }` |
| `gameui.setText(doc, id, text)` | Replaces an element's content with plain text (safely escaped) |
| `gameui.setRml(doc, id, rml)` | Replaces an element's content with markup (e.g. a generated list) |
| `gameui.setClass(doc, id, class, on)` | Adds or removes a CSS class (show/hide panels, highlight a tab) |
| `gameui.setStyle(doc, id, property, value)` | Sets one style property, e.g. a progress bar's `width` |
| `gameui.setAttribute(doc, id, name, value)` | Sets an attribute |
| `gameui.getValue(doc, id)` / `gameui.setValue(doc, id, value)` | Form control values (sliders, text, checkboxes `"true"/"false"`, selects) |
| `gameui.focus(doc, id)` | Moves keyboard focus |
| `gameui.wantsMouse()` | `true` while the mouse is over an interactive element. Mouse functions such as `input.isMouseDown` return `false` then, so a click on a menu never breaks a block behind it |
| `gameui.reloadCount()` | Goes up each time documents reload (file saved, language changed) |
| `gameui.focused()` | `"doc:action"` of the focused element, for tests |

Event values: sliders report their number as text (`"0.75"`), checkboxes `"true"`/`"false"`, and selects the chosen option's `value`. For a click, `value` is the element's `data-value` attribute, if it has one.

## 4. Generated screens: the settings menu

Shardfall's settings screen has no hand-written rows. `frontend.lua` asks the engine for every setting (`settings.list("graphics")`) and every action (`input.actions()`), builds the RML for them and inserts it with `gameui.setRml`. New engine or game settings therefore appear automatically, with the right control: checkbox, slider with live value and unit, or dropdown. See [Settings and Input](settings_and_input.md).

## 5. A splash screen

Shardfall's `ui/splash.rml` shows how to sequence a screen from Lua: every part starts hidden (`opacity: 0`), and `frontend.lua` adds the class `on` to each part at set times, so RCSS transitions do the animation. When it ends, the main menu is shown **under** the splash, the splash is shown again to bring it to the front, and its class `out` fades it away, revealing the menu and its camera flight.

Two RmlUi details matter here:

* **Opacity doesn't pass to children that have their own `opacity`.** Fading the parent left the title fully visible, so the RCSS fades the parts too (`#splash.out .part { opacity: 0; }`).
* **Hiding a document hands focus to the screen now on top,** so Enter or A presses the main menu's `autofocus` button right after the splash.

Skip intros in measured runs: `if sage.isMeasuring() then Frontend.setState("menu") end`.

## 6. A HUD

Shardfall's in-game HUD (`ui/hud.rml` + `hud.lua`) is an RmlUi document too: crosshair, the name of the block you look at, a hotbar with block icons, messages and the F3 debug panel. Two things make a HUD different from a menu:

* `body { pointer-events: none; }` so it never takes the mouse from the game;
* the script only touches the page when something changed (a different target block, a new hotbar slot), so it costs almost nothing per tick.

The block icons are small isometric renders made by `python tools/generate_block_icons.py` from the block textures (`assets/textures/blocks/icons/*.png`). Run it again after changing a texture.

## 7. Testing menus with an AI assistant

The [MCP bridge](mcp.md) can see and use menus:

* `screenshot` with `include_ui: true` draws the menus into the image.
* `send_input` clicks at window pixel coordinates or presses keys through the real input path, exactly as a player would.
* `run_lua` with `resource: "my_game"` reads the game's state to check the result.

* `send_input` with `pad_button` / `pad_axis` drives a virtual gamepad, so gamepad-only navigation is tested the same way.

Shardfall's menus are verified this way: 17 mouse/keyboard checks (skip the splash, open settings, toggle an option, rebind a key, cancel with Escape, new world, play, pause and resume), 10 gamepad-only checks (navigate, create a world, walk, look, hotbar, fly, pause, resume) and 18 translation checks (switch to Spanish and back, translated labels, a seeded world).

## 8. Performance

RmlUi only re-lays out what changed and draws in a few batched calls. Shardfall's main menu and in-game HUD each cost about **0.11 ms CPU per frame** (Release `--benchmark`) (`gameUi` in the CPU profiler; target < 0.5 ms). With no document visible, the UI costs nothing.
