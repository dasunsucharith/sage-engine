#pragma once

// Basic voxel types shared by every voxel system (see docs/voxels.md and ADR 0001).
//
// Coordinates come in three flavours, and mixing them up is the most common voxel bug:
//   * world position  (float metres)   e.g. the player's feet at (12.3, 40.0, -7.9)
//   * block position  (int, blocks)    one block = kBlockSize metres, so block x = floor(worldX / 0.5)
//   * chunk coordinate (int, chunks)    one chunk = kChunkSize blocks = 16 m on each side
// The helpers below convert between them. Negative coordinates use floor division, so
// block -1 belongs to chunk -1 (not chunk 0).

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>

namespace sage {

using BlockId = std::uint16_t;          // 0 is always air
constexpr BlockId kAirBlock = 0;

constexpr int kChunkSize = 32;                                   // Blocks per chunk edge
constexpr int kChunkVolume = kChunkSize * kChunkSize * kChunkSize; // 32768 blocks
constexpr float kBlockSize = 0.5f;                               // Metres per block edge
constexpr float kBlocksPerMetre = 1.0f / kBlockSize;
constexpr float kChunkWorldSize = kChunkSize * kBlockSize;       // 16 m

struct BlockPos {
    int x = 0, y = 0, z = 0;
    bool operator==(const BlockPos& o) const { return x == o.x && y == o.y && z == o.z; }
    bool operator!=(const BlockPos& o) const { return !(*this == o); }
};

struct ChunkCoord {
    int x = 0, y = 0, z = 0;
    bool operator==(const ChunkCoord& o) const { return x == o.x && y == o.y && z == o.z; }
    bool operator!=(const ChunkCoord& o) const { return !(*this == o); }
};

struct ChunkCoordHash {
    std::size_t operator()(const ChunkCoord& c) const noexcept {
        // Large odd multipliers spread neighbouring coordinates across hash buckets.
        std::uint64_t h = static_cast<std::uint32_t>(c.x) * 0x9E3779B97F4A7C15ull;
        h ^= static_cast<std::uint32_t>(c.y) * 0xC2B2AE3D27D4EB4Full + (h << 6) + (h >> 2);
        h ^= static_cast<std::uint32_t>(c.z) * 0x165667B19E3779F9ull + (h << 6) + (h >> 2);
        return static_cast<std::size_t>(h);
    }
};

// Floor division and modulo that behave correctly for negative numbers.
constexpr int floorDiv(int a, int b) { return (a >= 0) ? (a / b) : ((a - b + 1) / b); }
constexpr int floorMod(int a, int b) { return a - floorDiv(a, b) * b; }

inline ChunkCoord chunkOf(const BlockPos& p) {
    return {floorDiv(p.x, kChunkSize), floorDiv(p.y, kChunkSize), floorDiv(p.z, kChunkSize)};
}
inline BlockPos localOf(const BlockPos& p) {
    return {floorMod(p.x, kChunkSize), floorMod(p.y, kChunkSize), floorMod(p.z, kChunkSize)};
}
inline BlockPos blockAtWorld(float x, float y, float z) {
    return {static_cast<int>(std::floor(x * kBlocksPerMetre)),
            static_cast<int>(std::floor(y * kBlocksPerMetre)),
            static_cast<int>(std::floor(z * kBlocksPerMetre))};
}
inline ChunkCoord chunkAtWorld(float x, float y, float z) { return chunkOf(blockAtWorld(x, y, z)); }

// Index of a block inside a chunk's 32x32x32 array. Y-major, so one horizontal slice is
// contiguous in memory (most terrain changes with height).
constexpr int localIndex(int x, int y, int z) { return x + z * kChunkSize + y * kChunkSize * kChunkSize; }

// The six face directions, in the order used by meshes and shaders.
enum class Face : std::uint8_t { PosX = 0, NegX = 1, PosY = 2, NegY = 3, PosZ = 4, NegZ = 5 };
constexpr int kFaceNormals[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};

} // namespace sage
