# 0006 — Custom voxel collision and compressed region-file saves

* **Status:** Accepted. Saves implemented in M3 ([docs/saves.md](../saves.md), [KB 037](../knowledge-base/037-region-file-saves.md)). Chunk payloads store block **names** instead of ids, so changes to the block registry never corrupt a save.
* **Date:** 2026-11-29
* **Milestone:** M1 (collision), M3 (saves)

## Context

**Collision:** SAGE uses Jolt Physics for everything today. Jolt works with fixed shapes; a voxel world changes every time a player breaks or places a block, and rebuilding physics meshes for every edit costs too much. Players and creatures mostly need simple, predictable box movement against a grid.

**Saves:** an endless world can't be saved as one file, and saving one file per chunk creates hundreds of thousands of tiny files.

## Decision

### Collision

* Players and creatures use **axis-aligned box sweeps against the voxel grid**: move along one axis at a time, look up the solid blocks the box would overlap, and stop at the first one. Step-up for slabs and stairs, and slope support from block shape data. It is fast (only nearby blocks are checked), deterministic and needs no physics meshes.
* **Voxel raycasts** (a DDA grid walk) for picking the block under the crosshair, line of sight and projectiles.
* **Jolt stays** for dynamic objects (thrown items, ragdolls, carts, falling debris). Near those bodies only, the engine builds a small Jolt collision shape from the nearby blocks, rebuilt lazily when those blocks change.

### Saves

* Only **chunks the player has changed** are saved; untouched chunks are regenerated from the seed ([ADR 0002](0002-hybrid-infinite-world.md)).
* Chunks are grouped into **region files** of 16×16×16 chunks (256 m on each side): `saves/<world>/regions/r.X.Y.Z.sgr`. Each region file starts with a table of contents (offset and size of each chunk), then the compressed chunk data.
* Chunks are serialized in the same format as network snapshots ([ADR 0003](0003-integrated-server-architecture.md)): palette + packed indices + block entity data (chests, signs), compressed with **zstd** (BSD licence, via `FetchContent`).
* World metadata (seed, game mode, time, player state, story progress) is a readable **`world.json`**, so it stays plain-text first, like the rest of SAGE.
* Every format has a **version number** and migration code; saving writes to a temporary file and then renames it, like SAGE's existing crash-safe per-resource saves.
* Saving runs on a background thread; autosave every few minutes (configurable).

## Alternatives considered

| Option | Why not |
| :--- | :--- |
| Jolt for all voxel collision | Rebuilding shapes on every edit is expensive and leads to stutters. |
| One file per chunk | Filesystem overhead, slow copying and backups. |
| SQLite database | A good option, but a heavier dependency; region files are simple and well-proven in voxel games. |
| JSON for chunks | Plain-text, but 10–50× larger and slow; only the metadata stays JSON. |
| lz4 instead of zstd | Faster, but compresses worse; zstd's fast levels are quick enough for saving in the background. |

## Consequences

* **Good:** predictable, cheap movement; small saves; corruption limited to one region at worst; the same code serves saves and networking.
* **Costs / risks:** two collision systems (voxel + Jolt) must agree at their boundary; the save format needs careful versioning from day one.
* **How we'll know it works:** collision tests (walking into walls, stepping up slabs, no falling through chunk borders at high speed); round-trip save tests (save, load, compare chunk hashes); a crash-safety test (interrupted save leaves the previous version readable).
