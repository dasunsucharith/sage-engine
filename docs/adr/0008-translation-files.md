# 0008 — Translation files: one JSON file per language

* **Status:** Accepted
* **Date:** 2026-11-29
* **Milestone:** M2

## Context

Menus, settings labels, tips and messages were written in English directly in RML files, Lua scripts and C++. Translating the game would mean editing code. Players also need to choose a language in the settings menu.

We wanted translation that:

* needs no tools: a translator edits one text file and sees the result in the running game;
* works for the engine's own text (settings labels) and for each game's text, and lets a game reword engine text;
* never shows a blank button when a string is missing;
* fits SAGE's plain-text, diff-friendly rule and its hot-reload workflow.

## Decision

* **Format:** one JSON file per language, named by its code: `lang/en.json`, `lang/es.json`. Nested objects are joined with dots (`{"menu": {"play": "Play"}}` is `menu.play`). `"_language"` holds the language's own name for the language list ("Español"). Keys starting with `_comment` are ignored.
* **Where:** the engine's strings are in `assets/lang/`. A resource adds a folder with `"lang": "lang"` in its manifest. Folders load in that order and later ones win, so a game can reword an engine string.
* **Fallback:** current language, then English, then the caller's fallback, then the key itself.
* **Placeholders:** numbered, `{1}`, `{2}`, because word order differs between languages.
* **In RML:** write `@{menu.play}` in text. RmlUi passes all loaded text through the system interface's `TranslateString`, which replaces these tokens. Documents reload when the language changes.
* **In Lua:** `i18n.t(key, ...)`, `i18n.get(key, fallback)`, `i18n.has`, `i18n.language`, `i18n.languages`. `settings.list()` and `input.actions()` return labels already translated (`setting.<key>.label`, `choice.<id>`, `action.<name>`...).
* **Language choice:** the `accessibility.language` setting, whose choices are the languages that have files. It is declared again when a game's folder adds a language. A saved choice that isn't available yet is kept, not reset (see `Settings::declare`).

## Alternatives considered

| Option | Why not |
| :--- | :--- |
| gettext `.po` files | Standard and well supported by translation tools, but needs a compile step (`.mo`) or a parser, and keys are English sentences: changing the English text breaks every translation. |
| One CSV with a column per language | Easy in spreadsheets, but merge conflicts touch every language at once, and quoting rules trip up hand editing. |
| Fluent (Mozilla) | Handles plurals and gender well, but adds a dependency and a new syntax for a need we don't have yet. |
| Translating in Lua only | The engine's settings labels and RML text would stay English. |

## Consequences

* Translators edit `lang/<code>.json`; missing keys show English, so partial translations are usable.
* Text set from Lua (`gameui.setText`) is lost when documents reload. Scripts compare `gameui.reloadCount()` each tick and fill it in again (Shardfall's `frontend.lua` and `hud.lua` show how).
* Plurals and right-to-left scripts are not handled. Scripts that need shaping (for example Sinhala, Arabic, Devanagari) also need HarfBuzz in RmlUi's font engine. We will revisit this with a new ADR when a translation needs it.
* Fonts must contain the language's characters. Lato covers Latin scripts; other scripts need extra font files in `assets/fonts/`.
