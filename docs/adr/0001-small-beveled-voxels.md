# 0001 — 0.5 m beveled voxels in 32³ chunks

* **Status:** Accepted
* **Date:** 2026-11-29
* **Milestone:** M1

## Context

Shardfall should look more detailed and modern than classic 1 m cube games. More detail means more blocks: halving the block size multiplies the block count by 8 for the same volume. The world must still stream in smoothly and run at high frame rates on mid-range laptops (our reference machine is an RTX 5050 laptop; see [`ai_learning_log.json`](../ai_learning_log.json)).

## Decision

* **Block size 0.5 m.** The player is ~3.6 blocks tall.
* **Cubic chunks of 32×32×32 blocks (16 m on each side).** Cubic chunks (instead of full-height columns) allow deep caves and tall mountains without paying for empty air.
* **Palette storage:** each chunk stores a small palette of the block types it contains, plus a bit-packed index per block (1 to 16 bits per block, growing as needed). A chunk of only air or only stone is a single value. Typical chunks take 4 to 16 KB instead of 64 KB.
* **Block types are data:** a registry loaded from JSON (`resources/<game>/blocks/*.json`) with numeric runtime IDs. The engine knows nothing about "grass" or "stone".
* **Greedy meshing on worker threads:** neighbouring faces with the same block and lighting are merged into larger quads, which cuts the vertex count by 5 to 20 times. Meshing never runs on the main thread.
* **Bevel in the shader, not the mesh:** the fragment shader works out how close a pixel is to its block's edge (from the world position: `fract(worldPos * 2.0)`) and bends the normal and adds a subtle edge highlight/shadow. Merged quads still look like individual beveled blocks, so greedy meshing keeps working.
* **Texture arrays:** all block textures live in one `GL_TEXTURE_2D_ARRAY` (32×32 px per face, mipmapped), so a whole chunk draws in **one draw call**.
* **Compact vertices:** position within the chunk, normal index, texture layer, ambient occlusion and light packed into about 8 bytes per vertex.
* **Per-vertex ambient occlusion** from neighbouring blocks, on top of SAGE's existing SSAO.

## Alternatives considered

| Option | Why not |
| :--- | :--- |
| 1 m blocks | Simpler and faster, but the user asked for smaller, more detailed blocks; 1 m looks too much like the games we are only inspired by. |
| 0.25 m blocks | 64× the data of 1 m blocks; too heavy for our streaming and memory budget on mid-range hardware. |
| Real geometric bevels (extra triangles per block) | Breaks greedy meshing and multiplies triangle count ~10×. Could be added later for chunks right next to the camera only. |
| Column chunks (full world height) | Wastes memory on air and limits world height. |
| One draw call per block type / texture | Hundreds of draw calls per chunk; texture arrays avoid it. |

## Consequences

* **Good:** detailed look at a manageable cost; one draw call per visible chunk; the voxel engine is reusable by any SAGE game.
* **Costs / risks:** block silhouettes stay sharp (the bevel is lighting only); worker-thread meshing means SAGE needs a job system (new engine work in M1); 8× more blocks than 1 m games means render distance must be tuned carefully.
* **How we'll know it works:**
  * Unit tests for palette storage (set/get, palette growth, round-trip serialization) and the greedy mesher (known shapes produce known quad counts).
  * Benchmark targets in the [roadmap](../roadmap.md): mesh one 32³ chunk in under 2 ms on a worker thread, and a p95 frame time under 8.3 ms (120 FPS) at 1080p with an 8-chunk render distance on the reference laptop.
  * Visual check with screenshots via the [MCP bridge](../mcp.md): beveled edges visible, no cracks between chunks.
