// Lua worlds.* API: saved worlds (docs/saves.md, ADR 0006).
//
//   local info = worlds.create("My world", "Aethel")   -- new world, saved from now on
//   worlds.save({ player = { x = Player.x, y = Player.y, z = Player.z } })
//   for _, w in ipairs(worlds.list()) do print(w.name, w.seed) end
//   local info = worlds.open(id); Player.x = info.game.player.x ...
//
// The voxel world is rebuilt from the scene's settings with the saved seed, and chunks the
// player changed come from the save. worlds.save() writes changed chunks on a worker thread.

#include "scripting/lua_worlds_api.h"

#include "sage/voxel/chunk_store.h"
#include "sage/voxel/voxel_world.h"
#include "sage/world/scene_loader.h"
#include "sage/world/world.h"

#include <sol/sol.hpp>

#include <cmath>
#include <iostream>
#include <string>

namespace sage {

namespace {

using nlohmann::json;

// Lua value -> JSON. Tables with keys 1..n become arrays; other tables become objects with
// string keys. Functions and userdata are skipped. Depth-limited (no cycles).
json toJson(const sol::object& o, int depth = 0) {
    if (depth > 32) return nullptr;
    switch (o.get_type()) {
    case sol::type::boolean: return o.as<bool>();
    case sol::type::number: {
        const double d = o.as<double>();
        if (std::isfinite(d) && d == std::floor(d) && std::abs(d) < 9.0e15) return static_cast<std::int64_t>(d);
        return std::isfinite(d) ? json(d) : json(nullptr);
    }
    case sol::type::string: return o.as<std::string>();
    case sol::type::table: {
        const sol::table t = o.as<sol::table>();
        const std::size_t n = t.size();
        std::size_t count = 0;
        for (const auto& kv : t) {
            (void)kv;
            ++count;
        }
        if (n > 0 && n == count) {
            json arr = json::array();
            for (std::size_t i = 1; i <= n; ++i) arr.push_back(toJson(t[i], depth + 1));
            return arr;
        }
        json obj = json::object();
        for (const auto& [k, v] : t) {
            std::string key;
            if (k.get_type() == sol::type::string) key = k.as<std::string>();
            else if (k.get_type() == sol::type::number) key = std::to_string(static_cast<long long>(k.as<double>()));
            else continue;
            const sol::type vt = v.get_type();
            if (vt == sol::type::function || vt == sol::type::userdata || vt == sol::type::lightuserdata) continue;
            obj[key] = toJson(v, depth + 1);
        }
        return obj;
    }
    default: return nullptr;
    }
}

sol::object toLua(sol::state_view lua, const json& j) {
    if (j.is_boolean()) return sol::make_object(lua, j.get<bool>());
    if (j.is_number_integer()) return sol::make_object(lua, j.get<std::int64_t>());
    if (j.is_number()) return sol::make_object(lua, j.get<double>());
    if (j.is_string()) return sol::make_object(lua, j.get<std::string>());
    if (j.is_array()) {
        sol::table t = lua.create_table();
        int i = 1;
        for (const auto& v : j) t[i++] = toLua(lua, v);
        return t;
    }
    if (j.is_object()) {
        sol::table t = lua.create_table();
        for (const auto& [k, v] : j.items()) t[k] = toLua(lua, v);
        return t;
    }
    return sol::make_object(lua, sol::lua_nil);
}

sol::table infoTable(sol::state_view lua, const WorldInfo& w, bool withGame) {
    sol::table t = lua.create_table();
    t["id"] = w.id;
    t["name"] = w.name;
    t["seed"] = static_cast<std::int64_t>(w.seed);
    t["created"] = w.created;
    t["lastPlayed"] = w.lastPlayed;
    t["playSeconds"] = w.playSeconds;
    if (withGame) t["game"] = toLua(lua, w.game);
    return t;
}

std::uint32_t seedFrom(const sol::object& o) {
    if (o.get_type() == sol::type::number) {
        return static_cast<std::uint32_t>(static_cast<std::int64_t>(std::floor(o.as<double>())) & 0xffffffffll);
    }
    if (o.get_type() == sol::type::string) return SceneLoader::seedFromText(o.as<std::string>());
    return 0;
}

} // namespace

void bindWorldsLuaApi(sol::state& state, std::function<World*()> getWorld, WorldsApiState* s,
                      std::function<double()> realTime) {
    sol::table t = state.create_named_table("worlds");

    // The open world is only "open" while its store is still the voxel world's store: a
    // scene reload that rebuilt the voxel world closes it.
    const auto isOpen = [getWorld, s]() {
        if (!s->open) return false;
        World* w = getWorld();
        if (w && w->voxels() && w->voxels()->store() == s->store.get()) return true;
        s->open = false;
        s->store.reset();
        return false;
    };
    // Rebuilds the voxel world with the world's seed and attaches its save folder.
    const auto attach = [getWorld, s, realTime](const WorldInfo& info, std::string& error) -> bool {
        World* w = getWorld();
        if (!w) {
            error = "no world";
            return false;
        }
        if (!SceneLoader::newVoxelWorld(*w, info.seed, error)) return false;
        WorldSaves saves(s->root);
        s->store = std::make_shared<ChunkStore>(saves.folderOf(info.id));
        w->voxels()->setStore(s->store);
        s->current = info;
        s->open = true;
        s->openedAt = realTime();
        return true;
    };
    // Adds play time since the last call and writes world.json.
    const auto writeInfo = [s, realTime](std::string& error) -> bool {
        const double t = realTime();
        s->current.playSeconds += std::max(0.0, t - s->openedAt);
        s->openedAt = t;
        s->current.lastPlayed = WorldSaves::now();
        return WorldSaves(s->root).write(s->current, error);
    };

    // worlds.list(): every saved world, most recently played first:
    // { { id, name, seed, created, lastPlayed, playSeconds }, ... }
    t.set_function("list", [s](sol::this_state ts) -> sol::table {
        sol::state_view lua(ts);
        sol::table out = lua.create_table();
        int i = 1;
        for (const WorldInfo& w : WorldSaves(s->root).list()) out[i++] = infoTable(lua, w, false);
        return out;
    });

    // worlds.create(name, seed): a new saved world (seed = number or text). Generates it
    // and opens it. Returns its info, or nil and an error.
    t.set_function("create", [s, isOpen, attach](sol::this_state ts, const std::string& name, sol::object seedArg)
                                 -> std::tuple<sol::object, std::string> {
        sol::state_view lua(ts);
        if (isOpen()) {
            return {sol::make_object(lua, sol::lua_nil), "close the open world first (worlds.close())"};
        }
        WorldInfo info;
        std::string error;
        if (!WorldSaves(s->root).create(name, seedFrom(seedArg), info, error) || !attach(info, error)) {
            std::cerr << "[SAGE][Saves] worlds.create failed: " << error << "\n";
            return {sol::make_object(lua, sol::lua_nil), error};
        }
        std::cout << "[SAGE][Saves] Created world \"" << info.name << "\" (" << info.id << ", seed " << info.seed << ")\n";
        return {sol::make_object(lua, infoTable(lua, info, true)), ""};
    });

    // worlds.open(id): loads a saved world. Returns its info (with .game), or nil and an error.
    t.set_function("open", [s, isOpen, attach, writeInfo](sol::this_state ts, const std::string& id)
                               -> std::tuple<sol::object, std::string> {
        sol::state_view lua(ts);
        if (isOpen()) return {sol::make_object(lua, sol::lua_nil), "close the open world first (worlds.close())"};
        WorldInfo info;
        std::string error;
        if (!WorldSaves(s->root).read(id, info, error) || !attach(info, error)) {
            std::cerr << "[SAGE][Saves] worlds.open(\"" << id << "\") failed: " << error << "\n";
            return {sol::make_object(lua, sol::lua_nil), error};
        }
        writeInfo(error); // Updates lastPlayed
        std::cout << "[SAGE][Saves] Opened world \"" << info.name << "\" (" << info.id << ")\n";
        return {sol::make_object(lua, infoTable(lua, s->current, true)), ""};
    });

    // worlds.current(): the open world's info (with .game), or nil.
    t.set_function("current", [s, isOpen](sol::this_state ts) -> sol::object {
        sol::state_view lua(ts);
        if (!isOpen()) return sol::make_object(lua, sol::lua_nil);
        return sol::make_object(lua, infoTable(lua, s->current, true));
    });

    // worlds.save([gameData]): writes changed chunks (on a worker thread) and world.json.
    // gameData (a table) replaces the world's "game" data. Returns ok, error.
    t.set_function("save", [getWorld, s, isOpen, writeInfo](sol::optional<sol::table> game) -> std::tuple<bool, std::string> {
        if (!isOpen()) return {false, "no world is open"};
        if (game) s->current.game = toJson(*game);
        if (World* w = getWorld(); w && w->voxels()) w->voxels()->saveChanges();
        std::string error;
        if (!writeInfo(error)) {
            std::cerr << "[SAGE][Saves] Saving world.json failed: " << error << "\n";
            return {false, error};
        }
        return {true, ""};
    });

    // worlds.isSaving(): true while changed chunks are still being written.
    t.set_function("isSaving", [getWorld]() -> bool {
        World* w = getWorld();
        return w && w->voxels() && w->voxels()->isSaving();
    });

    // worlds.close(): finishes writing and detaches the save. The voxel world stays (as an
    // unsaved world) until the game creates or opens another. Call worlds.save() first.
    t.set_function("close", [getWorld, s, isOpen]() {
        if (!isOpen()) return;
        if (World* w = getWorld(); w && w->voxels()) {
            w->voxels()->saveChanges();
            w->voxels()->waitForSave();
            w->voxels()->setStore(nullptr);
        }
        s->store->flush();
        s->store.reset();
        s->open = false;
    });

    // worlds.delete(id): removes a saved world for good. Returns ok, error.
    t.set_function("delete", [s, isOpen](const std::string& id) -> std::tuple<bool, std::string> {
        if (isOpen() && s->current.id == id) return {false, "close the world before deleting it"};
        std::string error;
        if (!WorldSaves(s->root).remove(id, error)) return {false, error};
        std::cout << "[SAGE][Saves] Deleted world " << id << "\n";
        return {true, ""};
    });

    // worlds.rename(id, name): changes the name shown in the list (the folder keeps its id).
    t.set_function("rename", [s, isOpen](const std::string& id, const std::string& name) -> std::tuple<bool, std::string> {
        WorldSaves saves(s->root);
        WorldInfo info;
        std::string error;
        if (!saves.read(id, info, error)) return {false, error};
        info.name = name;
        if (isOpen() && s->current.id == id) s->current.name = name;
        if (!saves.write(info, error)) return {false, error};
        return {true, ""};
    });
}

} // namespace sage
