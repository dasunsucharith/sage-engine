#pragma once

// BlockRegistry: every block type a game uses, loaded from JSON (resources/<game>/blocks/*.json).
//
// The engine knows nothing about "grass" or "stone": a game describes its blocks as data,
// and the registry gives each one a small numeric BlockId used in chunks. IDs are assigned
// in load order (air is always 0). Saved worlds will store a name table alongside chunk
// data so IDs can change between versions without breaking saves (M3).
//
// Example block file:
//   { "blocks": [
//       { "name": "grass", "textures": { "top": "grass_top", "side": "grass_side", "bottom": "dirt" },
//         "bevel": 0.35, "roughness": 0.9 },
//       { "name": "shard_crystal", "texture": "shard_crystal", "emissive": 1.0, "bevel": 1.0 }
//   ] }
// See docs/voxels.md for every field.

#include "sage/voxel/voxel_types.h"

#include <array>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace sage {

struct BlockType {
    std::string name;
    BlockId id = kAirBlock;
    bool solid = true;          // Players and creatures collide with it
    bool opaque = true;         // Hides the faces behind it (false for air; later glass, leaves...)
    // Texture-array layer per face, indexed by Face (PosX, NegX, PosY, NegY, PosZ, NegZ).
    std::array<std::uint16_t, 6> faceLayers{};
    float bevel = 0.6f;         // 0 = flat faces, 1 = strongly rounded edges (shader effect)
    float roughness = 0.85f;    // PBR roughness (0 = mirror, 1 = matte)
    float emissive = 0.0f;      // 0..1: glows in the dark (and in bloom)
    float hardness = 1.0f;      // Seconds to break by hand (gameplay data, read from Lua)
    std::string sound = "stone"; // Sound group (gameplay data): which break/place/step sounds to play
};

class BlockRegistry {
public:
    BlockRegistry(); // Starts with only "air"

    // Loads one JSON file; returns false and fills `error` (with file and JSON path) on failure.
    // Blocks keep any previously loaded ones; a duplicate name is an error.
    bool loadFile(const std::filesystem::path& file, std::string& error);
    // Loads every *.json file in a folder, sorted by file name so IDs are stable.
    bool loadDirectory(const std::filesystem::path& dir, std::string& error);
    // Same, from a JSON string (used by tests and tools). `sourceName` appears in errors.
    bool loadJson(const std::string& jsonText, const std::string& sourceName, std::string& error);

    const BlockType& get(BlockId id) const { return id < m_types.size() ? m_types[id] : m_types[0]; }
    bool isValid(BlockId id) const { return id < m_types.size(); }
    // Returns kAirBlock if unknown (check with has()).
    BlockId idOf(const std::string& name) const;
    bool has(const std::string& name) const { return m_byName.count(name) != 0; }
    std::size_t size() const { return m_types.size(); }
    const std::vector<BlockType>& types() const { return m_types; }

    // Texture names in layer order; layer i of the GPU texture array is textureNames()[i].
    const std::vector<std::string>& textureNames() const { return m_textureNames; }

    // Fast per-id flags for hot loops (meshing, collision).
    bool isOpaque(BlockId id) const { return id < m_opaque.size() && m_opaque[id]; }
    bool isSolid(BlockId id) const { return id < m_solid.size() && m_solid[id]; }

private:
    std::uint16_t layerFor(const std::string& textureName);

    std::vector<BlockType> m_types;
    std::unordered_map<std::string, BlockId> m_byName;
    std::vector<std::string> m_textureNames;
    std::unordered_map<std::string, std::uint16_t> m_layerByName;
    std::vector<bool> m_opaque;
    std::vector<bool> m_solid;
};

} // namespace sage
