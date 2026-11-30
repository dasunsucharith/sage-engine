#pragma once

#include "sage/voxel/world_saves.h"

#include <filesystem>
#include <functional>
#include <memory>

namespace sol {
class state;
}

namespace sage {

class ChunkStore;
class World;

// What the worlds.* API remembers between calls (and across script hot reloads).
struct WorldsApiState {
    std::filesystem::path root;        // <user folder>/worlds (or --worlds <folder>)
    bool open = false;
    WorldInfo current;                 // The open world
    std::shared_ptr<ChunkStore> store; // Its chunk store, attached to the voxel world
    double openedAt = 0.0;             // Real time when opened or last saved (for play time)
};

// Registers the worlds.* Lua namespace (docs/saves.md). `realTime` returns seconds since start.
void bindWorldsLuaApi(sol::state& state, std::function<World*()> getWorld, WorldsApiState* worlds,
                      std::function<double()> realTime);

} // namespace sage
