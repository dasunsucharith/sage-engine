#pragma once

// Chunk mesher: turns a chunk's blocks into GPU-ready quads (ADR 0001, KB 033).
//
//  * Only faces next to a non-opaque block (air) are emitted ("face culling").
//  * Neighbouring faces with the same block and the same ambient occlusion are merged into
//    one big rectangle ("greedy meshing"), typically cutting the quad count 5-20x.
//  * Each corner gets an ambient-occlusion value (0 = dark crease, 3 = open) from the 3
//    blocks touching it, so creases and corners darken softly.
//  * Pure CPU code with no shared state: safe to run on any worker thread.
//
// Input is a PADDED copy of the chunk: 34 x 34 x 34 blocks, i.e. the chunk plus a 1-block
// border taken from its neighbours, so faces and AO at chunk edges are correct.

#include "sage/voxel/voxel_types.h"

#include <cstdint>
#include <vector>

namespace sage {

class BlockRegistry;

constexpr int kPaddedSize = kChunkSize + 2;
constexpr int kPaddedVolume = kPaddedSize * kPaddedSize * kPaddedSize;
// Padded index of local block (x, y, z), where each coordinate is -1..32.
constexpr int paddedIndex(int x, int y, int z) {
    return (x + 1) + (z + 1) * kPaddedSize + (y + 1) * kPaddedSize * kPaddedSize;
}

// Per-block data the mesher needs, flattened for fast lookups (built once per registry).
struct VoxelMeshTable {
    std::vector<std::uint8_t> opaque;     // [blockId]
    std::vector<std::uint32_t> faceBits;  // [blockId * 6 + face]: packed material word (see below)
    static VoxelMeshTable fromRegistry(const BlockRegistry& registry);
};

// One vertex = two 32-bit words (8 bytes), decoded in engine/shaders/voxel.vert:
//   word0: x (6 bits) | y (6) | z (6) | face (3) | ao (2)       x/y/z in blocks, 0..32 inside the chunk
//   word1: layer (12 bits) | bevel (4) | roughness (8) | emissive (4)
// Quads are 4 vertices; draw them with the shared index pattern 0,1,2, 0,2,3.
struct ChunkMeshData {
    std::vector<std::uint32_t> vertices; // 2 words per vertex, 4 vertices per quad
    std::uint32_t quadCount = 0;
};

namespace voxel_vertex {
constexpr std::uint32_t pack0(int x, int y, int z, int face, int ao) {
    return static_cast<std::uint32_t>(x) | (static_cast<std::uint32_t>(y) << 6) | (static_cast<std::uint32_t>(z) << 12) |
           (static_cast<std::uint32_t>(face) << 18) | (static_cast<std::uint32_t>(ao) << 21);
}
constexpr int x(std::uint32_t w0) { return static_cast<int>(w0 & 63u); }
constexpr int y(std::uint32_t w0) { return static_cast<int>((w0 >> 6) & 63u); }
constexpr int z(std::uint32_t w0) { return static_cast<int>((w0 >> 12) & 63u); }
constexpr int face(std::uint32_t w0) { return static_cast<int>((w0 >> 18) & 7u); }
constexpr int ao(std::uint32_t w0) { return static_cast<int>((w0 >> 21) & 3u); }
constexpr int layer(std::uint32_t w1) { return static_cast<int>(w1 & 4095u); }
} // namespace voxel_vertex

// Builds the mesh for one padded chunk. `greedy` = false emits one quad per visible face
// (used by tests and for comparisons).
void buildChunkMesh(const std::vector<BlockId>& padded, const VoxelMeshTable& table, ChunkMeshData& out, bool greedy = true);

} // namespace sage
