# 0002 — Endless procedural world with designed story regions

* **Status:** Accepted
* **Date:** 2026-11-29
* **Milestone:** M3 (generation), M6 (first Heartland)

## Context

The story needs designed places: boss arenas, landmarks and paths that lead the player. Players also want to explore endlessly. A fully hand-made world can't be endless; a fully random one can't deliver a designed story.

## Decision

* **The world is generated from a seed, chunk by chunk, forever.** Generation is deterministic: the same seed and chunk coordinate always produce the same blocks, on any machine and in any order. That keeps saves small (we only store chunks the player changed) and is needed for multiplayer.
* **Six Heartlands sit at fixed positions** in a ring around the start (first guess: 600 m to 3 km away). Their positions and shapes come from data (`resources/shardfall/world/heartlands.json`), not C++.
* **Each Heartland has a biome mask** that blends its terrain into the surrounding procedural land, plus **hand-built structures** (arenas, ruins, landmarks) stored as structure files and placed on top.
* **Generation pipeline** (each stage is a separate, testable function):
  1. climate (temperature, moisture), pinned to the Heartland theme near a Heartland;
  2. biome selection;
  3. height and density (layered noise; 3D noise for overhangs and caves);
  4. surface blocks (grass, sand, snow…);
  5. caves and ores;
  6. structures (designed ones first, then procedural Echo Ruins);
  7. decoration (trees, plants, rocks).
* **World height:** generation fills about −128 m to +256 m; cubic chunks allow building beyond that.
* Generators are **plugins**: the engine provides noise, biome blending and structure placement; games register their own biomes and rules in JSON/Lua.

## Alternatives considered

| Option | Why not |
| :--- | :--- |
| Fixed, hand-made map | Not endless; huge art cost. |
| Pure random world, story "finds you" | Hard to pace a story or design boss arenas. |
| Heartland positions random per seed | Possible later as an option; fixed positions make guides, tests and the first release simpler. |

## Consequences

* **Good:** designed story + endless exploration; small saves; reproducible bugs ("seed 1234, chunk (5, −2, 9)").
* **Costs / risks:** blending designed and procedural terrain needs careful tuning; generation must stay deterministic across compilers (no `std::` random distributions, whose output differs between standard libraries; we use our own hash-based noise).
* **How we'll know it works:** a determinism test that generates the same chunks twice in different orders and compares hashes; a golden-hash test per generator stage; MCP screenshots of each Heartland border.
