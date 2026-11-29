#include "sage/voxel/voxel_generator.h"

#include "sage/voxel/block_registry.h"

#include <algorithm>
#include <cmath>

namespace sage {

namespace voxel_noise {

std::uint32_t hash3(int x, int y, int z, std::uint32_t seed) {
    // A small integer hash (based on the "lowbias32" mixer): fast, well-distributed and,
    // unlike std:: random engines + distributions, identical on every compiler.
    std::uint32_t h = seed ^ 0x9E3779B9u;
    h ^= static_cast<std::uint32_t>(x) * 0x85EBCA6Bu;
    h = (h ^ (h >> 16)) * 0x7FEB352Du;
    h ^= static_cast<std::uint32_t>(y) * 0xC2B2AE35u;
    h = (h ^ (h >> 15)) * 0x846CA68Bu;
    h ^= static_cast<std::uint32_t>(z) * 0x27D4EB2Fu;
    h = (h ^ (h >> 16)) * 0x7FEB352Du;
    h ^= h >> 15;
    return h;
}

float hash01(int x, int y, int z, std::uint32_t seed) {
    return static_cast<float>(hash3(x, y, z, seed) >> 8) * (1.0f / 16777216.0f);
}

float valueNoise2(float x, float z, std::uint32_t seed) {
    const float fx = std::floor(x);
    const float fz = std::floor(z);
    const int ix = static_cast<int>(fx);
    const int iz = static_cast<int>(fz);
    float tx = x - fx;
    float tz = z - fz;
    tx = tx * tx * (3.0f - 2.0f * tx); // Smoothstep: no visible grid creases
    tz = tz * tz * (3.0f - 2.0f * tz);
    const float a = hash01(ix, 0, iz, seed);
    const float b = hash01(ix + 1, 0, iz, seed);
    const float c = hash01(ix, 0, iz + 1, seed);
    const float d = hash01(ix + 1, 0, iz + 1, seed);
    return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * tz;
}

float fbm2(float x, float z, std::uint32_t seed, int octaves) {
    float sum = 0.0f;
    float amp = 0.5f;
    float norm = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * valueNoise2(x, z, seed + static_cast<std::uint32_t>(i) * 1013u);
        norm += amp;
        // Rotate-ish offset between octaves hides the value-noise lattice.
        const float nx = x * 1.71f + z * 0.53f + 19.1f;
        const float nz = z * 1.71f - x * 0.53f + 7.3f;
        x = nx;
        z = nz;
        amp *= 0.5f;
    }
    return sum / norm;
}

} // namespace voxel_noise

namespace {

using namespace voxel_noise;

BlockId requireBlock(const BlockRegistry& r, const std::string& name, const char* role, std::string& error) {
    if (!r.has(name)) {
        error = std::string("voxel generator: ") + role + " block '" + name + "' is not in the block registry";
        return kAirBlock;
    }
    return r.idOf(name);
}

class HillsGenerator final : public VoxelGenerator {
public:
    HillsGenerator(const HillsGeneratorSettings& s, BlockId surface, BlockId soil, BlockId stone, BlockId sand,
                   BlockId snow, BlockId log, BlockId leaves)
        : m_s(s), m_surface(surface), m_soil(soil), m_stone(stone), m_sand(sand), m_snow(snow), m_log(log), m_leaves(leaves) {}

    int surfaceHeight(int bx, int bz) const override {
        const float x = static_cast<float>(bx) * kBlockSize;
        const float z = static_cast<float>(bz) * kBlockSize;
        const float hills = fbm2(x / m_s.hillScale, z / m_s.hillScale, m_s.seed, 5);
        const float ranges = fbm2(x / (m_s.hillScale * 3.7f) + 31.0f, z / (m_s.hillScale * 3.7f) - 17.0f, m_s.seed ^ 0xA53Fu, 3);
        float mountain = std::clamp((ranges - 0.52f) / 0.22f, 0.0f, 1.0f);
        mountain = mountain * mountain * (3.0f - 2.0f * mountain);
        // Ridged detail on mountains: sharp crests instead of round blobs.
        const float ridge = 1.0f - std::fabs(fbm2(x / 38.0f, z / 38.0f, m_s.seed ^ 0x51EDu, 3) * 2.0f - 1.0f);
        const float metres = m_s.baseHeight + m_s.hillHeight * (hills - 0.35f) * 1.6f +
                             m_s.mountainHeight * mountain * (0.55f + 0.45f * ridge);
        return static_cast<int>(std::floor(metres * kBlocksPerMetre));
    }

    void generate(Chunk& chunk) const override {
        const ChunkCoord c = chunk.coord();
        const int x0 = c.x * kChunkSize;
        const int y0 = c.y * kChunkSize;
        const int z0 = c.z * kChunkSize;
        const int waterBlocks = static_cast<int>(std::floor(m_s.waterLevel * kBlocksPerMetre));
        const int snowBlocks = static_cast<int>(std::floor(m_s.snowHeight * kBlocksPerMetre));

        int heights[kChunkSize][kChunkSize];
        int maxH = -1 << 30;
        int minH = 1 << 30;
        for (int z = 0; z < kChunkSize; ++z) {
            for (int x = 0; x < kChunkSize; ++x) {
                const int h = surfaceHeight(x0 + x, z0 + z);
                heights[z][x] = h;
                maxH = std::max(maxH, h);
                minH = std::min(minH, h);
            }
        }
        constexpr int kTreeTop = 18; // Trees reach at most this many blocks above the surface
        if (y0 > maxH + kTreeTop) return;          // Pure sky
        if (y0 + kChunkSize - 1 < minH - 8) {      // Deep underground: all stone
            chunk.fill(m_stone);
            return;
        }

        for (int y = 0; y < kChunkSize; ++y) {
            const int wy = y0 + y;
            for (int z = 0; z < kChunkSize; ++z) {
                for (int x = 0; x < kChunkSize; ++x) {
                    const int h = heights[z][x];
                    if (wy > h) continue;
                    const bool beach = h <= waterBlocks + 1;
                    BlockId id = m_stone;
                    if (wy == h) {
                        id = beach ? m_sand : (h >= snowBlocks ? m_snow : m_surface);
                    } else if (wy >= h - 5) {
                        id = beach ? m_sand : m_soil;
                    }
                    // Exposed rock on steep slopes reads better than grass on a cliff.
                    if (wy == h && !beach && id == m_surface) {
                        const int hx = (x + 1 < kChunkSize) ? heights[z][x + 1] : surfaceHeight(x0 + x + 1, z0 + z);
                        const int hz = (z + 1 < kChunkSize) ? heights[z + 1][x] : surfaceHeight(x0 + x, z0 + z + 1);
                        if (std::abs(hx - h) >= 4 || std::abs(hz - h) >= 4) id = m_stone;
                    }
                    chunk.set(x, y, z, id);
                }
            }
        }
        placeTrees(chunk, x0, y0, z0);
    }

private:
    // Trees use a jittered grid (one candidate per 8x8-block cell) so they never overlap and
    // every chunk can find all trees touching it, even ones rooted in a neighbouring chunk.
    void placeTrees(Chunk& chunk, int x0, int y0, int z0) const {
        constexpr int kCell = 8;
        constexpr int kReach = 4; // Leaf radius in blocks
        const int waterBlocks = static_cast<int>(std::floor(m_s.waterLevel * kBlocksPerMetre));
        const int snowBlocks = static_cast<int>(std::floor(m_s.snowHeight * kBlocksPerMetre));
        const float chance = std::clamp(m_s.treeDensity * kCell * kCell, 0.0f, 1.0f);
        const int cx0 = floorDiv(x0 - kReach, kCell), cx1 = floorDiv(x0 + kChunkSize + kReach, kCell);
        const int cz0 = floorDiv(z0 - kReach, kCell), cz1 = floorDiv(z0 + kChunkSize + kReach, kCell);
        for (int cz = cz0; cz <= cz1; ++cz) {
            for (int cx = cx0; cx <= cx1; ++cx) {
                // Trees grow in groves: a slow noise field turns density up in forests and
                // down to almost nothing in open meadows.
                const float grove = fbm2(static_cast<float>(cx) * 0.045f, static_cast<float>(cz) * 0.045f, m_s.seed ^ 0x6B0Fu, 3);
                const float groveFactor = std::clamp((grove - 0.42f) / 0.18f, 0.05f, 1.6f);
                if (hash01(cx, 7, cz, m_s.seed ^ 0x7EEu) >= chance * groveFactor) continue;
                const int tx = cx * kCell + 1 + static_cast<int>(hash3(cx, 1, cz, m_s.seed) % (kCell - 2));
                const int tz = cz * kCell + 1 + static_cast<int>(hash3(cx, 2, cz, m_s.seed) % (kCell - 2));
                const int ground = surfaceHeight(tx, tz);
                if (ground <= waterBlocks + 1 || ground >= snowBlocks - 4) continue;
                // No trees on steep ground (matches the exposed-rock rule above).
                if (std::abs(surfaceHeight(tx + 1, tz) - ground) >= 3 || std::abs(surfaceHeight(tx, tz + 1) - ground) >= 3) continue;
                const int trunk = 8 + static_cast<int>(hash3(cx, 3, cz, m_s.seed) % 4); // 4-6 m
                const int top = ground + trunk;
                const float radius = 3.0f + static_cast<float>(hash3(cx, 4, cz, m_s.seed) % 2);
                const int r = static_cast<int>(std::ceil(radius));
                // Leaves: a slightly flattened, noisy sphere around the top of the trunk.
                for (int dy = -r; dy <= r + 1; ++dy) {
                    const int wy = top + dy - 1;
                    if (wy < y0 || wy >= y0 + kChunkSize) continue;
                    for (int dz = -r; dz <= r; ++dz) {
                        const int wz = tz + dz;
                        if (wz < z0 || wz >= z0 + kChunkSize) continue;
                        for (int dx = -r; dx <= r; ++dx) {
                            const int wx = tx + dx;
                            if (wx < x0 || wx >= x0 + kChunkSize) continue;
                            const float fy = static_cast<float>(dy) * 1.25f;
                            const float dist = std::sqrt(static_cast<float>(dx * dx + dz * dz) + fy * fy);
                            const float jitter = hash01(wx, wy, wz, m_s.seed ^ 0x1EAFu) * 0.9f;
                            if (dist + jitter > radius + 0.4f) continue;
                            const int lx = wx - x0, ly = wy - y0, lz = wz - z0;
                            if (chunk.get(lx, ly, lz) == kAirBlock) chunk.set(lx, ly, lz, m_leaves);
                        }
                    }
                }
                // Trunk (overrides leaves).
                if (tx >= x0 && tx < x0 + kChunkSize && tz >= z0 && tz < z0 + kChunkSize) {
                    for (int wy = ground + 1; wy < top; ++wy) {
                        if (wy < y0 || wy >= y0 + kChunkSize) continue;
                        chunk.set(tx - x0, wy - y0, tz - z0, m_log);
                    }
                }
            }
        }
    }

    HillsGeneratorSettings m_s;
    BlockId m_surface, m_soil, m_stone, m_sand, m_snow, m_log, m_leaves;
};

class FlatGenerator final : public VoxelGenerator {
public:
    FlatGenerator(int height, BlockId top, BlockId soil, BlockId stone) : m_height(height), m_top(top), m_soil(soil), m_stone(stone) {}
    int surfaceHeight(int, int) const override { return m_height - 1; }
    void generate(Chunk& chunk) const override {
        const int y0 = chunk.coord().y * kChunkSize;
        if (y0 >= m_height) return;
        for (int y = 0; y < kChunkSize; ++y) {
            const int wy = y0 + y;
            if (wy >= m_height) break;
            const BlockId id = (wy == m_height - 1) ? m_top : (wy >= m_height - 4 ? m_soil : m_stone);
            for (int z = 0; z < kChunkSize; ++z)
                for (int x = 0; x < kChunkSize; ++x) chunk.set(x, y, z, id);
        }
    }

private:
    int m_height;
    BlockId m_top, m_soil, m_stone;
};

} // namespace

std::unique_ptr<VoxelGenerator> createHillsGenerator(const HillsGeneratorSettings& s, const BlockRegistry& r, std::string& error) {
    error.clear();
    const BlockId surface = requireBlock(r, s.surfaceBlock, "surface", error);
    const BlockId soil = requireBlock(r, s.soilBlock, "soil", error);
    const BlockId stone = requireBlock(r, s.stoneBlock, "stone", error);
    const BlockId sand = requireBlock(r, s.sandBlock, "sand", error);
    const BlockId snow = requireBlock(r, s.snowBlock, "snow", error);
    const BlockId log = requireBlock(r, s.logBlock, "log", error);
    const BlockId leaves = requireBlock(r, s.leavesBlock, "leaves", error);
    if (!error.empty()) return nullptr;
    return std::make_unique<HillsGenerator>(s, surface, soil, stone, sand, snow, log, leaves);
}

std::unique_ptr<VoxelGenerator> createFlatGenerator(int surfaceBlocks, const BlockRegistry& r, std::string& error) {
    error.clear();
    // Uses the first block types it finds so tests can run with any registry.
    const auto pick = [&](const char* name) { return r.has(name) ? r.idOf(name) : static_cast<BlockId>(r.size() > 1 ? 1 : 0); };
    if (r.size() < 2) {
        error = "voxel generator 'flat': the block registry has no blocks";
        return nullptr;
    }
    return std::make_unique<FlatGenerator>(surfaceBlocks, pick("grass"), pick("dirt"), pick("stone"));
}

} // namespace sage
