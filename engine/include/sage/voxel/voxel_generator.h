#pragma once

// World generators fill chunks with blocks from a seed (ADR 0002).
//
// A generator must be DETERMINISTIC (same seed + chunk coordinate = same blocks, on every
// machine, in any order) and THREAD-SAFE (generate() is const and runs on worker threads).
// That is why SAGE uses its own integer-hash noise instead of std:: random distributions,
// whose output differs between standard libraries.
//
// M1 ships one built-in generator, "hills": rolling grassland with stone underneath, sandy
// lowlands, snowy peaks and trees, configured from the scene JSON "voxel.generator" block.
// The full multi-stage biome pipeline arrives in M3 (see docs/roadmap.md).

#include "sage/voxel/chunk.h"

#include <cstdint>
#include <memory>
#include <string>

namespace sage {

class BlockRegistry;

// Deterministic noise helpers (also used by tests and future generators).
namespace voxel_noise {
std::uint32_t hash3(int x, int y, int z, std::uint32_t seed);
float hash01(int x, int y, int z, std::uint32_t seed);              // 0..1
float valueNoise2(float x, float z, std::uint32_t seed);            // Smooth 0..1
float fbm2(float x, float z, std::uint32_t seed, int octaves);      // Smooth ~0..1
} // namespace voxel_noise

class VoxelGenerator {
public:
    virtual ~VoxelGenerator() = default;
    virtual void generate(Chunk& chunk) const = 0;
    // Height of the solid surface (in blocks) at a block column, for spawning players.
    virtual int surfaceHeight(int blockX, int blockZ) const = 0;
};

struct HillsGeneratorSettings {
    std::uint32_t seed = 1337;
    float baseHeight = 8.0f;        // Metres
    float hillHeight = 14.0f;       // Metres added by the rolling hills
    float hillScale = 90.0f;        // Metres per hill (bigger = wider hills)
    float mountainHeight = 26.0f;   // Extra height of the occasional mountain range
    float waterLevel = 4.0f;        // Metres; land below this turns to sand (water arrives in M3)
    float snowHeight = 34.0f;       // Metres; surface above this is snow
    float treeDensity = 0.0035f;    // Trees per grass column, on average (groves are denser)
    std::string surfaceBlock = "grass", soilBlock = "dirt", stoneBlock = "stone", sandBlock = "sand",
                snowBlock = "snow", logBlock = "oak_log", leavesBlock = "oak_leaves";
};

// Built-in generators. Return nullptr and fill `error` if a block name is missing from the registry.
std::unique_ptr<VoxelGenerator> createHillsGenerator(const HillsGeneratorSettings& s, const BlockRegistry& registry, std::string& error);
std::unique_ptr<VoxelGenerator> createFlatGenerator(int surfaceBlocks, const BlockRegistry& registry, std::string& error);

} // namespace sage
