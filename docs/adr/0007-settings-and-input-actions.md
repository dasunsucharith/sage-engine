# 0007 — `settings.json` and an input action map

* **Status:** Accepted
* **Date:** 2026-11-29
* **Milestone:** M2

## Context

Players expect to change graphics, audio and controls from a settings menu, and for those choices to stick. Today SAGE reads keys directly (`input.isKeyDown("W")`) and takes options from command-line flags. That makes rebinding controls and gamepad support hard.

## Decision

### Settings

* One **`settings.json`** per user, in the platform's save folder (`SDL_GetPrefPath`, for example `%APPDATA%/SAGE/<game>/` on Windows), never inside the install folder.
* The engine owns a typed **settings registry**: each setting has a key (`graphics.renderDistance`), type, default, min/max and whether it applies live or needs a restart. Games add their own settings to the registry from JSON.
* Command-line flags (`--no-vsync`, `--resolution`) still work and **override** the saved settings for that run only, so benchmarks stay reproducible.
* Graphics presets (Low/Medium/High/Ultra) are JSON files listing setting values. Changing a single option switches the preset to "Custom".
* Unknown or invalid values fall back to defaults with a clear log line (file, key and reason), following SAGE's "no silent magic" rule.

### Input actions

* Gameplay code asks about **actions**, not keys: `input.isActionDown("jump")`, `input.actionValue("move_x")`.
* A game declares its actions and default bindings in `resources/<game>/input.json` (keyboard, mouse and gamepad bindings per action). The player's changes are saved in `settings.json`.
* The existing `input.isKeyDown` API stays for quick prototypes and debug keys.
* The settings screen's "press a key to rebind" uses an engine call that captures the next input and reports conflicts.

## Alternatives considered

| Option | Why not |
| :--- | :--- |
| Keep direct key checks | Rebinding and gamepads would need changes in every script. |
| A settings file in the game folder | Breaks on read-only installs and gets overwritten by updates. |
| INI or binary settings | JSON is already SAGE's plain-text format, easy to diff and edit by hand. |

## Consequences

* **Good:** every control is rebindable; gamepad support comes almost free; benchmarks still use exact flags.
* **Costs / risks:** existing demo scripts keep using `isKeyDown` until migrated; the registry needs tests for loading, defaults and invalid values.
* **How we'll know it works:** headless tests for the settings registry (load, save, invalid values, CLI override) and the action map (two bindings to one action, conflicts); the [Lua API](../lua_api.md) documents the new calls when they ship.
