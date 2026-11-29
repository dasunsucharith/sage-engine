#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace sage {

class PhysicsWorld;
class World;

// Loads human- and AI-readable plain-text JSON scenes (scenes/*.json) into World
// and automatically registers any entity "collider" definitions in PhysicsWorld.
class SceneLoader {
public:
    static bool loadFromFile(const std::filesystem::path& scenePath, World& world, PhysicsWorld* physics = nullptr);
    static bool saveToFile(
        const std::filesystem::path& scenePath,
        const World& world,
        const std::string& sceneName = "SAGE Exported Scene");

    // "New world": rebuilds the current scene's voxel world with another generator seed
    // (same blocks, generator settings and view distance). The old world and its edits are
    // dropped. Returns false with `error` set if there is no voxel world to rebuild.
    static bool newVoxelWorld(World& world, std::uint32_t seed, std::string& error);
    // Seed typed by a player: digits are used as the number (mod 2^32), any other text is
    // hashed (FNV-1a), so "Aethel" is always the same world. Empty text = 0.
    static std::uint32_t seedFromText(const std::string& text);
    // The generator seed of the current voxel world (0 if none / not given).
    static std::uint32_t voxelSeed(const World& world);
};

} // namespace sage
