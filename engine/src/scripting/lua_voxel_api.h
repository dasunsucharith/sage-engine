#pragma once

#include <functional>

namespace sol {
class state;
}

namespace sage {

class World;

// Registers the voxel.* Lua namespace. `getWorld` returns the current world (or null).
void bindVoxelLuaApi(sol::state& state, std::function<World*()> getWorld);

} // namespace sage
