# Architecture Decision Records (ADRs)

An ADR is a short note that records **one important technical decision**: the problem, what we chose, what we rejected, and what it costs us. Code shows *what* the engine does; ADRs explain *why*, so new contributors (human or AI) don't have to reverse-engineer intent or re-argue settled questions.

## When to write one

Write an ADR **before** starting work that would be expensive to undo:
* a new engine subsystem or a new third-party dependency,
* a file format or save/network format,
* a rule that many future features will have to follow.

Bug fixes and normal features don't need one. Lessons learned *after* building something go to the [Knowledge Base](../knowledge-base/README.md) and [`ai_learning_log.json`](../ai_learning_log.json).

## How

1. Copy [`template.md`](template.md) to `NNNN-short-title.md` using the next free number.
2. Set **Status: Proposed**, open a PR and discuss it.
3. When it is merged, set **Status: Accepted**. Never delete an ADR: if a later decision replaces it, set **Status: Superseded by NNNN** and link the new one.

## Index

| # | Decision | Status |
| :- | :--- | :--- |
| [0001](0001-small-beveled-voxels.md) | 0.5 m beveled voxels in 32³ chunks with palette storage and greedy meshing | Accepted |
| [0002](0002-hybrid-infinite-world.md) | Endless procedural world with hand-designed story regions at fixed places | Accepted |
| [0003](0003-integrated-server-architecture.md) | Integrated server: single-player runs as server + client for future multiplayer | Accepted |
| [0004](0004-rmlui-game-ui.md) | RmlUi for game menus and HUD; Dear ImGui stays for developer tools | Accepted |
| [0005](0005-voxel-lighting.md) | Flood-fill voxel light combined with SAGE's real-time PBR lighting | Accepted |
| [0006](0006-voxel-collision-and-region-saves.md) | Custom voxel collision and compressed region-file saves | Accepted |
| [0007](0007-settings-and-input-actions.md) | `settings.json` + an input action map for rebindable controls | Accepted |
| [0008](0008-translation-files.md) | One JSON translation file per language (`lang/<code>.json`), `@{key}` in RML | Accepted |
