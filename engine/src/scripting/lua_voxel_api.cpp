// Lua voxel.* API (docs/lua_api.md "voxel" section, docs/voxels.md).
//
// Split in two on purpose, following ADR 0003:
//   * Queries (getBlock, raycast, moveBox, surfaceY...) read the world directly: they are
//     safe on both the client and the server side.
//   * Changes from gameplay go through REQUESTS (requestBreak / requestPlace). The
//     simulation validates and applies them during the fixed tick and reports what happened
//     via voxel.events(). Only "server" code (world generation tools, creative editors) uses
//     voxel.setBlock, which changes the world immediately without checks.

#include "scripting/lua_voxel_api.h"

#include "sage/voxel/voxel_world.h"
#include "sage/world/scene_loader.h"
#include "sage/world/world.h"

#include <sol/sol.hpp>

#include <cmath>
#include <cstdint>
#include <iostream>
#include <tuple>

namespace sage {

namespace {

BlockId resolveBlock(const VoxelWorld& v, const sol::object& block) {
    if (block.is<std::string>()) {
        const std::string name = block.as<std::string>();
        if (!v.registry().has(name)) return kAirBlock;
        return v.registry().idOf(name);
    }
    if (block.is<int>()) {
        const int id = block.as<int>();
        return v.registry().isValid(static_cast<BlockId>(id)) && id >= 0 ? static_cast<BlockId>(id) : kAirBlock;
    }
    return kAirBlock;
}

} // namespace

void bindVoxelLuaApi(sol::state& state, std::function<World*()> getWorld) {
    sol::table t = state.create_named_table("voxel");
    const auto voxels = [getWorld]() -> VoxelWorld* {
        World* w = getWorld();
        return w ? w->voxels() : nullptr;
    };

    t.set_function("isEnabled", [voxels]() -> bool { return voxels() != nullptr; });
    t.set_function("blockSize", []() -> float { return kBlockSize; });

    // --- New worlds (docs/voxels.md#new-worlds-and-seeds) ---
    // voxel.seed(): the current world's generator seed.
    t.set_function("seed", [getWorld]() -> std::int64_t {
        World* w = getWorld();
        return w ? static_cast<std::int64_t>(SceneLoader::voxelSeed(*w)) : 0;
    });
    // voxel.seedFromText("Aethel"): the seed a player's text stands for (digits = that
    // number, other text is hashed, empty = 0). Same text, same world, on every machine.
    t.set_function("seedFromText", [](const std::string& text) -> std::int64_t {
        return static_cast<std::int64_t>(SceneLoader::seedFromText(text));
    });
    // voxel.newWorld(seed): throws away the current voxel world and generates a new one
    // from the scene's settings with this seed (a number, or text for seedFromText).
    // Returns the seed used, or nil and an error.
    t.set_function("newWorld", [getWorld](sol::object seedArg) -> std::tuple<sol::optional<std::int64_t>, std::string> {
        World* w = getWorld();
        if (!w) return {sol::nullopt, "no world"};
        std::uint32_t seed = 0;
        if (seedArg.is<double>()) {
            const double d = std::floor(seedArg.as<double>());
            seed = static_cast<std::uint32_t>(static_cast<std::int64_t>(d) & 0xffffffffll);
        } else if (seedArg.is<std::string>()) {
            seed = SceneLoader::seedFromText(seedArg.as<std::string>());
        } else {
            return {sol::nullopt, "voxel.newWorld(seed): seed must be a number or text"};
        }
        std::string error;
        if (!SceneLoader::newVoxelWorld(*w, seed, error)) return {sol::nullopt, error};
        return {static_cast<std::int64_t>(seed), ""};
    });

    // --- Block types ---
    t.set_function("blockId", [voxels](const std::string& name) -> sol::optional<int> {
        VoxelWorld* v = voxels();
        if (!v || !v->registry().has(name)) return sol::nullopt;
        return static_cast<int>(v->registry().idOf(name));
    });
    t.set_function("blockName", [voxels](int id) -> std::string {
        VoxelWorld* v = voxels();
        if (!v || id < 0 || !v->registry().isValid(static_cast<BlockId>(id))) return "";
        return v->registry().get(static_cast<BlockId>(id)).name;
    });
    t.set_function("blockInfo", [voxels](sol::this_state ts, sol::object block) -> sol::object {
        VoxelWorld* v = voxels();
        if (!v) return sol::make_object(ts, sol::lua_nil);
        const BlockId id = resolveBlock(*v, block);
        if (id == kAirBlock && !(block.is<std::string>() && block.as<std::string>() == "air")) {
            return sol::make_object(ts, sol::lua_nil);
        }
        const BlockType& b = v->registry().get(id);
        sol::state_view lua(ts);
        sol::table info = lua.create_table();
        info["id"] = static_cast<int>(b.id);
        info["name"] = b.name;
        info["solid"] = b.solid;
        info["opaque"] = b.opaque;
        info["hardness"] = b.hardness;
        info["emissive"] = b.emissive;
        info["sound"] = b.sound;
        return info;
    });
    t.set_function("blockNames", [voxels](sol::this_state ts) -> sol::table {
        sol::state_view lua(ts);
        sol::table out = lua.create_table();
        if (VoxelWorld* v = voxels()) {
            int i = 1;
            for (const BlockType& b : v->registry().types()) {
                if (b.id != kAirBlock) out[i++] = b.name;
            }
        }
        return out;
    });

    // --- Coordinates ---
    t.set_function("worldToBlock", [](float x, float y, float z) -> std::tuple<int, int, int> {
        const BlockPos p = blockAtWorld(x, y, z);
        return {p.x, p.y, p.z};
    });
    t.set_function("blockCenter", [](int bx, int by, int bz) -> std::tuple<float, float, float> {
        return {(static_cast<float>(bx) + 0.5f) * kBlockSize, (static_cast<float>(by) + 0.5f) * kBlockSize,
                (static_cast<float>(bz) + 0.5f) * kBlockSize};
    });

    // --- Reading blocks ---
    t.set_function("getBlock", [voxels](int bx, int by, int bz) -> int {
        VoxelWorld* v = voxels();
        return v ? static_cast<int>(v->getBlock({bx, by, bz})) : 0;
    });
    t.set_function("isSolidAt", [voxels](float x, float y, float z) -> bool {
        VoxelWorld* v = voxels();
        return v && v->isSolidForCollision(blockAtWorld(x, y, z));
    });
    t.set_function("surfaceY", [voxels](float x, float z) -> float {
        VoxelWorld* v = voxels();
        return v ? v->surfaceY(x, z) : 0.0f;
    });
    t.set_function("isAreaReady", [voxels](float x, float y, float z) -> bool {
        VoxelWorld* v = voxels();
        return v && v->isAreaReady(x, y, z);
    });

    // --- Changing blocks ---
    // Immediate, unchecked (server-side tools). Returns true if the chunk was loaded.
    t.set_function("setBlock", [voxels](int bx, int by, int bz, sol::object block) -> bool {
        VoxelWorld* v = voxels();
        if (!v) return false;
        const BlockId id = resolveBlock(*v, block);
        if (id == kAirBlock && block.is<std::string>() && block.as<std::string>() != "air") {
            std::cerr << "[SAGE][Lua] voxel.setBlock: unknown block '" << block.as<std::string>() << "'\n";
            return false;
        }
        return v->setBlock({bx, by, bz}, id);
    });
    // Gameplay requests: validated next fixed tick. `actor` (optional) = { eye = {x,y,z},
    // feet = {x,y,z}, halfWidth = 0.3, height = 1.8 } enables reach and "not inside me" checks.
    static std::uint32_t s_nextRequest = 1;
    const auto readActor = [](VoxelCommand& cmd, const sol::optional<sol::table>& actor) {
        if (!actor) return;
        const sol::table a = *actor;
        sol::optional<sol::table> eye = a["eye"];
        sol::optional<sol::table> feet = a["feet"];
        if (eye) {
            cmd.hasActor = true;
            cmd.eyeX = (*eye)[1].get_or(0.0f);
            cmd.eyeY = (*eye)[2].get_or(0.0f);
            cmd.eyeZ = (*eye)[3].get_or(0.0f);
        }
        if (feet) {
            cmd.hasActor = true;
            cmd.feetX = (*feet)[1].get_or(0.0f);
            cmd.feetY = (*feet)[2].get_or(0.0f);
            cmd.feetZ = (*feet)[3].get_or(0.0f);
            cmd.halfWidth = a["halfWidth"].get_or(0.3f);
            cmd.height = a["height"].get_or(1.8f);
        }
        if (cmd.hasActor && !eye) { // Feet only: assume eyes near the top of the body
            cmd.eyeX = cmd.feetX;
            cmd.eyeY = cmd.feetY + cmd.height * 0.9f;
            cmd.eyeZ = cmd.feetZ;
        }
    };
    t.set_function("requestBreak", [voxels, readActor](int bx, int by, int bz, sol::optional<sol::table> actor) -> int {
        VoxelWorld* v = voxels();
        if (!v) return 0;
        VoxelCommand cmd;
        cmd.type = VoxelCommand::Type::Break;
        cmd.pos = {bx, by, bz};
        cmd.requestId = s_nextRequest++;
        readActor(cmd, actor);
        v->submit(cmd);
        return static_cast<int>(cmd.requestId);
    });
    t.set_function("requestPlace", [voxels, readActor](int bx, int by, int bz, sol::object block,
                                                       sol::optional<sol::table> actor) -> int {
        VoxelWorld* v = voxels();
        if (!v) return 0;
        VoxelCommand cmd;
        cmd.type = VoxelCommand::Type::Place;
        cmd.pos = {bx, by, bz};
        cmd.block = resolveBlock(*v, block);
        cmd.requestId = s_nextRequest++;
        readActor(cmd, actor);
        v->submit(cmd);
        return static_cast<int>(cmd.requestId);
    });
    // Everything that happened since the last call:
    //   { type = "changed" | "rejected", x, y, z, old = id, new = id, request = id, reason = "...", reasonCode = "out_of_reach" }
    t.set_function("events", [voxels](sol::this_state ts) -> sol::table {
        sol::state_view lua(ts);
        sol::table out = lua.create_table();
        VoxelWorld* v = voxels();
        if (!v) return out;
        int i = 1;
        for (const VoxelEvent& e : v->drainEvents()) {
            sol::table ev = lua.create_table();
            ev["type"] = (e.type == VoxelEvent::Type::BlockChanged) ? "changed" : "rejected";
            ev["x"] = e.pos.x;
            ev["y"] = e.pos.y;
            ev["z"] = e.pos.z;
            ev["old"] = static_cast<int>(e.oldBlock);
            ev["new"] = static_cast<int>(e.newBlock);
            ev["request"] = static_cast<int>(e.requestId);
            if (!e.reason.empty()) ev["reason"] = e.reason;
            if (!e.reasonCode.empty()) ev["reasonCode"] = e.reasonCode;
            out[i++] = ev;
        }
        return out;
    });

    // --- Physics-style queries (metres) ---
    // Returns nil on a miss, else a table { x, y, z (block), nx, ny, nz (face normal),
    // px, py, pz (block in front of the face, where a placed block goes), distance, id, name }.
    // voxel.setHighlight(bx, by, bz): outline this block (e.g. the raycast hit under the
    // crosshair). voxel.setHighlight() or voxel.setHighlight(nil) removes the outline.
    t.set_function("setHighlight", [voxels](sol::optional<int> bx, sol::optional<int> by, sol::optional<int> bz) {
        VoxelWorld* v = voxels();
        if (!v) return;
        if (bx && by && bz) v->setHighlight(BlockPos{*bx, *by, *bz});
        else v->setHighlight(std::nullopt);
    });
    t.set_function("raycast", [voxels](sol::this_state ts, float ox, float oy, float oz, float dx, float dy, float dz,
                                       sol::optional<float> maxDist) -> sol::object {
        VoxelWorld* v = voxels();
        if (!v) return sol::make_object(ts, sol::lua_nil);
        const VoxelRayHit h = v->raycast(ox, oy, oz, dx, dy, dz, maxDist.value_or(8.0f));
        if (!h.hit) return sol::make_object(ts, sol::lua_nil);
        sol::state_view lua(ts);
        sol::table r = lua.create_table();
        r["x"] = h.block.x;
        r["y"] = h.block.y;
        r["z"] = h.block.z;
        r["nx"] = h.normal[0];
        r["ny"] = h.normal[1];
        r["nz"] = h.normal[2];
        r["px"] = h.adjacent.x;
        r["py"] = h.adjacent.y;
        r["pz"] = h.adjacent.z;
        r["distance"] = h.distance;
        r["id"] = static_cast<int>(h.id);
        r["name"] = v->registry().get(h.id).name;
        r["sound"] = v->registry().get(h.id).sound;
        return r;
    });
    // Moves an upright box (feet position) and returns a table:
    //   { x, y, z, onGround, hitX, hitZ, hitFloor, hitCeiling, stepped }
    t.set_function("moveBox", [voxels](sol::this_state ts, float x, float y, float z, float halfWidth, float height,
                                       float dx, float dy, float dz, sol::optional<float> stepHeight) -> sol::table {
        sol::state_view lua(ts);
        sol::table r = lua.create_table();
        VoxelWorld* v = voxels();
        if (!v) {
            r["x"] = x + dx;
            r["y"] = y + dy;
            r["z"] = z + dz;
            r["onGround"] = false;
            return r;
        }
        const VoxelMoveResult m = v->moveBox(x, y, z, halfWidth, height, dx, dy, dz, stepHeight.value_or(0.0f));
        r["x"] = m.x;
        r["y"] = m.y;
        r["z"] = m.z;
        r["onGround"] = m.onGround;
        r["hitX"] = m.hitX;
        r["hitZ"] = m.hitZ;
        r["hitFloor"] = m.hitFloor;
        r["hitCeiling"] = m.hitCeiling;
        r["stepped"] = m.stepped;
        return r;
    });

    // --- Diagnostics ---
    t.set_function("stats", [voxels](sol::this_state ts) -> sol::table {
        sol::state_view lua(ts);
        sol::table r = lua.create_table();
        VoxelWorld* v = voxels();
        if (!v) return r;
        const VoxelStats s = v->stats();
        r["loadedChunks"] = s.loadedChunks;
        r["meshedChunks"] = s.meshedChunks;
        r["quads"] = s.totalQuads;
        r["pendingJobs"] = s.pendingJobs;
        r["queuedForGeneration"] = s.queuedForGeneration;
        r["queuedForMeshing"] = s.queuedForMeshing;
        r["avgGenerateMs"] = s.avgGenerateMs;
        r["avgMeshMs"] = s.avgMeshMs;
        r["memoryMB"] = static_cast<double>(s.memoryBytes) / (1024.0 * 1024.0);
        r["viewDistance"] = v->config().viewDistance;
        return r;
    });
}

} // namespace sage
