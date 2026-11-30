# Saved Worlds

Players expect their world to be there when they come back. SAGE saves voxel worlds for you: only the chunks a player **changed** are written (everything else is generated again from the seed), compressed with zstd, in a few region files per world ([ADR 0006](adr/0006-voxel-collision-and-region-saves.md)).

## 1. Where worlds are saved

| Platform | Folder |
| :--- | :--- |
| Windows | `%APPDATA%\SAGE\<game>\worlds\<world id>\` |
| Linux | `~/.local/share/SAGE/<game>/worlds/<world id>/` |
| macOS | `~/Library/Application Support/SAGE/<game>/worlds/<world id>/` |

`--worlds <folder>` uses another folder (tests, portable installs). Each world folder holds:

```text
world.json            Name, seed, dates, play time and the game's own data (plain JSON)
regions/r.0.0.0.sgr   Changed chunks of one 256 m region (binary, compressed)
```

`world.json` looks like this. Everything under `"game"` belongs to your game:

```json
{
  "format": 1,
  "name": "Save Test",
  "seed": 3770452102,
  "created": 1796025600,
  "lastPlayed": 1796029200,
  "playSeconds": 1834.5,
  "game": { "player": { "x": 69.6, "y": 25.0, "z": 68.1, "yaw": 123 }, "selected": 3 }
}
```

## 2. Lua API (`worlds.*`)

| Function | What it does |
| :--- | :--- |
| `worlds.list()` | Every saved world, most recently played first: `{ id, name, seed, created, lastPlayed, playSeconds }` |
| `worlds.create(name, seed)` | Makes a new world folder, generates the world from the scene's `"voxel"` settings with that seed (a number, or text such as `"Aethel"`), and opens it. Returns its info, or `nil, error` |
| `worlds.open(id)` | Generates the world from its seed and loads its changed chunks. Returns its info **with `game`** (your saved data), or `nil, error` |
| `worlds.current()` | The open world's info (with `game`), or `nil` |
| `worlds.save([gameTable])` | Writes the changed chunks (on a worker thread) and `world.json`. `gameTable` replaces the `game` data. Returns `ok, error` |
| `worlds.isSaving()` | `true` while chunks are still being written |
| `worlds.close()` | Finishes writing and detaches the save. Call `worlds.save(...)` first so your game data is current |
| `worlds.delete(id)` | Deletes a world folder for good (not the open one). Returns `ok, error` |
| `worlds.rename(id, name)` | Changes the name shown in the list |

`gameTable` can hold numbers, strings, booleans and nested tables (arrays become JSON arrays). Functions are skipped.

```lua
-- Saving (Shardfall's frontend.lua: autosave every 3 minutes, and on quit)
worlds.save({ player = { x = Player.x, y = Player.y, z = Player.z, yaw = Player.yaw } })

-- Loading
local info = worlds.open(id)
if info and info.game.player then
    restore = info.game.player -- Put the player back once the area has loaded
end
```

**Nothing is lost by accident:**

* a changed chunk that streams out of view is kept in memory until the next save;
* when the voxel world is replaced or the game quits, unsaved changes are written;
* Shardfall also saves in `onShutdown()`, which runs on quit and before a script hot reload.

## 3. The file formats

**Region file** (`r.X.Y.Z.sgr`, little-endian). A region holds up to 16 × 16 × 16 chunks; chunk `(cx, cy, cz)` is in region `floor(c / 16)`.

| Bytes | Content |
| :--- | :--- |
| 4 | `SGRF` |
| 4 | Format version (1) |
| 4 | Entry count (4096) |
| 4096 × 12 | For each chunk: offset, compressed size, uncompressed size (all 0 = not saved) |
| ... | zstd-compressed chunk payloads |

**Chunk payload v1:** a version byte, then the palette as block **names** (u16 count, then u8 length + name for each), then the palette storage from `chunk.h` (bits per block, palette ids, packed words). Storing names means that adding, removing or reordering block types in your JSON never corrupts a save. A block that no longer exists loads as air, with a log line.

**Crash safety:** region files and `world.json` are written to a `.tmp` file that then replaces the old file in one step, so an interrupted save leaves the previous version readable. A damaged region file is reported in the log and its chunks are generated again; the game never crashes on a bad save.

## 4. Engine side (C++)

| Class | Job |
| :--- | :--- |
| `ChunkStore` (`sage/voxel/chunk_store.h`) | One world's region files: `encode`/`decode` a chunk, `load` (staged first, then disk), `stage`, `flush`. Thread-safe: workers load while another thread writes |
| `VoxelWorld::setStore` / `saveChanges` / `waitForSave` | Loads saved chunks instead of generating them, tracks changed chunks, stages them when they unload, and flushes on a worker thread |
| `WorldSaves` (`sage/voxel/world_saves.h`) | The world list: create, read, write, delete `world.json` folders |
| `SceneLoader::newVoxelWorld(world, seed)` | Rebuilds the scene's voxel world with another seed |

## 5. Tests

`tests/test_world_saves.cpp` covers:

* payloads surviving a reordered or shrunk block registry;
* region round trips across region borders and negative coordinates, and resaving one chunk without losing its neighbours;
* a leftover `.tmp` and a damaged region file;
* `world.json` create, list, read, write and delete (and refusing ids like `../..`);
* a `VoxelWorld` keeping edits across sessions, including changes never explicitly saved and chunks that streamed out;
* the whole `worlds.*` Lua API.

End to end, Shardfall's save flow (create, edit, quit to menu, reopen from the Worlds screen, delete with confirmation) passes 22 checks through the MCP bridge.
