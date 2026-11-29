# Translations

Every word a player reads can come from a translation file, so a game can be played in any language without changing code ([ADR 0008](adr/0008-translation-files.md)). Shardfall ships in **English** and **Spanish** as the working example.

## 1. The files

One JSON file per language, named by its language code:

```text
assets/lang/en.json              The engine's own text (settings labels...)
assets/lang/es.json
resources/shardfall/lang/en.json The game's text (menus, tips, block names...)
resources/shardfall/lang/es.json
```

A resource turns its folder on in `manifest.json`:

```json
{ "name": "my_game", "scripts": ["main.lua"], "lang": "lang" }
```

Inside, nest objects however you like. Keys are joined with dots:

```json
{
  "_language": "Español",
  "menu": { "play": "Jugar", "quit": "Salir" },
  "loading": { "detail": "{1} chunks listos, faltan {2}" }
}
```

* `_language` is the language's own name, shown in the language list.
* Keys starting with `_comment` are ignored, so you can leave notes for translators.
* `{1}`, `{2}`... are filled in by the game. A translation may put them in any order.

**Missing strings never show a blank:** the current language is tried first, then English, then the key itself (`menu.play`). A half-finished translation is therefore playable, and a missing key is easy to spot.

Folders load in order (engine first, then each resource), and later ones win, so a game can reword an engine string by using the same key.

## 2. Using it

**In RML menus**, write `@{key}` anywhere in text:

```html
<button data-action="play" autofocus>@{menu.play}</button>
<p class="muted">@{menu.creditsText}</p>
```

**In Lua:**

| Function | What it does |
| :--- | :--- |
| `i18n.t(key, ...)` | The string in the player's language. Extra arguments fill `{1}`, `{2}`...: `i18n.t("loading.detail", done, queued)` |
| `i18n.get(key, fallback)` | Like `t`, but returns `fallback` (not the key) when no language has the string. Handy for generated keys: `i18n.get("block." .. name, prettyName)` |
| `i18n.has(key)` | Whether the string exists (in this language or English) |
| `i18n.language()` | Current code, e.g. `"es"` |
| `i18n.languages()` | `{ { code = "en", name = "English" }, { code = "es", name = "Español" } }` |
| `i18n.revision()` | Goes up whenever strings or the language change |

**Engine labels are already translated.** `settings.list()` and `input.actions()` look these keys up for you, falling back to the English text from the JSON or C++ declaration:

| Key | Used for |
| :--- | :--- |
| `setting.<key>.label`, `setting.<key>.description` | A setting's name and help line, e.g. `setting.graphics.fov.label` |
| `setting.<key>.choices.<id>`, else `choice.<id>` | Dropdown entries (returned as `choiceLabels`) |
| `unit.<unit>` | Units such as `chunks` |
| `action.<name>`, `actionCategory.<category>` | Controls screen labels and groups |

## 3. Changing the language

The language is a normal setting, `accessibility.language`. Its choices are every language that has at least one file, so dropping a new `fr.json` into a `lang` folder adds French to the menu.

**Translation files hot-reload:** save a `lang/*.json` file while the game runs and, within half a second, the strings reload and every menu shows the new text. A new language file appears in the language list straight away.

```lua
settings.set("accessibility.language", "es")
```

When the language changes, every open RML document **reloads** so its `@{key}` text is translated again. Text your script set with `gameui.setText`/`setRml` is part of the old document and is lost, so fill it in again when `gameui.reloadCount()` changes:

```lua
local reloads = gameui.reloadCount()
if reloads ~= lastReloads then
    lastReloads = reloads
    gameui.setText(pauseMenu, "seedinfo", i18n.t("newWorld.seedUsed", seed))
end
```

The same check also covers saving an `.rml` file while the game runs. Shardfall's `frontend.lua` (`refreshScriptText`) and `hud.lua` do exactly this.

## 4. Adding a language

1. Copy `resources/<game>/lang/en.json` to `<code>.json` (use ISO 639-1 codes: `fr`, `de`, `pt`, `ja`...) and translate the values. Set `_language`.
2. Do the same for `assets/lang/en.json` if you want the engine's settings labels translated too.
3. Start the game, open **Settings → Accessibility → Language** and pick it.
4. Check the screens: `screenshot` with `include_ui: true` from the MCP bridge shows every menu ([MCP](mcp.md)). Longer words may need wider buttons.

**Fonts:** the text is drawn with the fonts in `assets/fonts/`. Lato covers Latin alphabets (accents included). Other scripts need a font that contains them. Scripts that need shaping, such as Sinhala, Tamil, Arabic or Devanagari, also need HarfBuzz in RmlUi's font engine, which SAGE doesn't include yet (see the ADR).

## 5. Tests

`tests/test_localization.cpp` checks nesting, fallbacks, placeholders, `@{key}` replacement, later folders winning, bad files being skipped, hot reload, and that a saved language a game adds later is kept. `tests/test_lua_settings.cpp` checks the Lua functions, translated setting and action labels, and a game adding a language through its manifest.
