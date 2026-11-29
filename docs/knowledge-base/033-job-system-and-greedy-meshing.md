# 033 — Job System, Palette Chunks & Greedy Meshing (Voxel Core)

> **Milestone:** M1 voxel core (post-`v1.7.0`) · **Code:** `engine/include/sage/core/job_system.h`, `engine/include/sage/voxel/` · **Guide:** [`docs/voxels.md`](../voxels.md) · **Decision:** [ADR 0001](../adr/0001-small-beveled-voxels.md)

## Plain-English Summary

A block world is mostly the same work repeated thousands of times: "make the blocks for this 16 m cube" and "turn those blocks into triangles". Doing that on the main thread freezes the game. So SAGE hands each cube (a **chunk**) to a pool of **worker threads** and keeps the main thread for the frame. Two tricks make the work small:

* **Palette storage.** A chunk lists the few block types it contains and stores, per block, a tiny index into that list. An all-air chunk costs a few bytes, and a surface chunk about 16 KB instead of 64 KB.
* **Greedy meshing.** Instead of two triangles per visible block face, neighbouring faces of the same block are merged into big rectangles. A flat 32 × 32 floor becomes **one** quad on top instead of 1,024.

## Technical Deep Dive

### Job system
`JobSystem` is a fixed pool (cores − 1 threads) with one mutex-protected queue. Jobs never touch World, Lua or OpenGL. Each job receives a **copy** of what it needs (a padded 34³ block copy for meshing, or just a chunk coordinate for generation). It pushes its result into a mutex-protected list that the main thread drains in `VoxelWorld::update()`. `VoxelWorld` counts its in-flight jobs and waits for them in its destructor, so a job can never outlive the world it writes to. With no job system (tests), jobs simply run inline. That makes headless tests deterministic, and a test asserts that threaded and inline results match.

### Streaming order
Wanted chunks are sorted nearest-last and popped from the back (nearest first). A chunk is meshed only once **all 26 neighbours** exist, because faces and ambient occlusion at its border depend on them. Generation therefore covers one extra ring (radius + 1.5 chunks; √2 covers the diagonal neighbours), and meshing covers only the inner radius. Unloading uses a wider radius (hysteresis), so walking back and forth across a border doesn't regenerate the same chunks.

### Edits
`setBlock` marks the chunk dirty, plus any neighbour whose padded copy contains the block: up to 7 extra chunks for a block on a corner. A mesh job records the chunk **revision** it was built from. If the chunk changed while the job ran, the result is discarded and the chunk is meshed again.

### Greedy meshing with AO
For each of the 6 face directions and each of 32 slices, build a 32 × 32 **mask** of face keys: `(blockId + 1) | (4 corner AO values << 16)`. Then cover it with rectangles of identical keys: extend in `u`, then in `v`, while the whole row matches. Faces with different AO never merge, so merged quads interpolate AO correctly. Each corner's AO comes from its two side neighbours and the diagonal one: `0` if both sides are solid, else `3 − (side1 + side2 + corner)`. A quad is split along the diagonal that keeps AO symmetric: rotate the vertex order when `ao0 + ao2 < ao1 + ao3`, otherwise the dark corner smears across the quad.

### Vertex format (8 bytes)
`word0 = x | y<<6 | z<<12 | face<<18 | ao<<21`, `word1 = layer | bevel<<12 | roughness<<16 | emissive<<24`. The data is read in the shader as `uvec2` through `glVertexAttribIPointer`. Every quad uses the same index pattern, so **one** shared index buffer (sized for the worst case, a 3D checkerboard of 98,304 quads) serves all chunks.

## Measured (RTX 5050 Laptop, Release, 11 workers)

| | Before optimisation | After |
| :--- | :--- | :--- |
| Mesh one chunk (avg) | 2.3 ms | **0.6 ms** (identical 143,754 quads) |
| Generate one chunk (avg) | 0.4 ms | 0.4 ms |
| Load 2,637 chunks before frame 1 | 340 ms | **~270 ms** |
| Block memory for those chunks | 4.6 MB | 4.6 MB |

The 3.7× meshing speed-up came from one change: building a flat `opacity[34³]` byte array once, and reading neighbours with plain index strides (`±1`, `±34`, `±34²`). The first version looked each block up in the registry table through lambdas at every one of the 12 AO samples.

## Lessons

* **A "finished" check must include results still waiting in queues.** The first `finishLoading()` returned when no jobs were running, but finished meshes were still sitting in the result list. With inline jobs that meant *nothing* was ever meshed. Idle = no wanted chunks, no running jobs, **and** empty result lists.
* **Prove the invariant before blaming the mesher.** Triangle-shaped "holes" on terraces turned out to be real one-block step faces where the contour zig-zags diagonally. A raycast through the suspicious pixels (via the MCP bridge) showed the exposed face. A new test now checks that every quad's two triangles face outward, so a real winding bug would be caught.

## How SAGE Uses This
The voxel engine is generic: block types, textures and generator settings are scene and resource data ([`docs/voxels.md`](../voxels.md)). Shardfall is the first game built on it. The job system is general-purpose and is meant for future background work (asset decoding, pathfinding, saving).
