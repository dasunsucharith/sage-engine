# 037 — Region-File Saves: Changed Chunks Only, Names Not Ids, Crash-Safe Background Writes

*Milestone M3 (post-`v1.7.0`). Guide: [Saved Worlds](../saves.md). Decision: [ADR 0006](../adr/0006-voxel-collision-and-region-saves.md).*

## 1. Plain-English Summary

An endless voxel world is far too big to save block by block. Most of it doesn't need saving at all: the generator makes exactly the same land again from the seed. So SAGE only saves the chunks a player **changed**, like a notebook of edits to a printed map.

Those chunks go into **region files**, each covering a 256 m cube (16 × 16 × 16 chunks). Each region file starts with a table of contents and then holds compressed chunks, so a big world is a handful of files rather than hundreds of thousands. Next to them, `world.json` keeps the name, seed, play time and the game's own data in plain text.

## 2. Technical Deep Dive

**Why regions:** one file per chunk overwhelms file systems and backups, and one file for the whole world means rewriting everything on every save. Regions are the middle ground most voxel games settled on: a fixed-size table of contents (4096 entries × 12 bytes) gives O(1) lookup, and saving rewrites only the regions that changed.

**Why block names inside chunks:** block ids depend on the order of the block JSON files. Saving ids would silently turn stone into planks the day someone adds a block. Each chunk's palette is small (usually under 16 entries), so storing the palette's names costs a few dozen bytes per chunk before compression. On load, `PaletteStorage::remapPalette` translates the names to today's ids, and `compact()` now merges duplicates (two removed blocks both becoming air).

**zstd level 3:** terrain chunks of packed palette indices compress very well. Level 3 is fast enough to run on a worker thread during play.

**Crash safety:** a region is assembled in memory (the old blobs copied still compressed, the new ones compressed) and written to `.tmp`, then renamed over the old file. A crash leaves either the old or the new file, never half of one. A damaged file is logged and its chunks regenerate.

**Threading without losing edits:**

1. The main thread encodes changed chunks (a cheap copy) and **stages** them.
2. A worker compresses and writes them.
3. Loads check the staging map first, so a chunk that unloads and reloads before the write finishes still has its edits.
4. Staged entries are removed only after they are on disk, and only if they weren't staged again meanwhile (serial numbers).
5. One file mutex serialises readers and the writer. That is needed on Windows anyway, where renaming over an open file fails.

**Where saving hooks into `VoxelWorld`:**

* `setBlock` marks the slot `changed`.
* `unloadFarChunks` stages changed chunks.
* Generation jobs try `store->load()` before running the generator.
* The destructor writes anything unsaved, so swapping worlds or quitting never drops edits.

## 3. How SAGE Uses This

| Piece | Where |
| :--- | :--- |
| Region files, payloads, staging, flush | `engine/src/voxel/chunk_store.cpp` |
| World folders and `world.json` | `engine/src/voxel/world_saves.cpp` |
| Load-before-generate, change tracking, background save | `engine/src/voxel/voxel_world.cpp` |
| `worlds.*` in Lua (state survives script reloads) | `engine/src/scripting/lua_worlds_api.cpp` |
| Shardfall: Worlds screen, autosave, restore the player | `resources/shardfall/frontend.lua`, `main.lua`, `ui/worlds.rml` |

**Proof:**

* 7 new headless test cases, including one shown to fail when change tracking is removed.
* 22 end-to-end checks through the MCP bridge: create, edit, quit, reopen with the player and block restored, two-step delete.
* The menu, gamepad and translation suites still pass with the new flow.

## 4. Lessons

* Store names, not ids, in anything that outlives one run of the program.
* Make "nothing lost" structural, not a rule scripts must follow: the destructor flushes, unloads stage, and loads read staged data first.
* Test saves at the edges: negative coordinates (`floorDiv`, not `/`), chunks on region borders, resaving one chunk without dropping its neighbours, a leftover `.tmp`, and a garbage region file.
