// Saved worlds: chunk payloads, region files, crash safety, world.json and VoxelWorld
// round trips (ADR 0006, docs/saves.md).
#include "test_helpers.h"

#include "sage/audio/audio_engine.h"
#include "sage/physics/physics_world.h"
#include "sage/platform/input.h"
#include "sage/scripting/lua_engine.h"
#include "sage/voxel/chunk_store.h"
#include "sage/voxel/voxel_world.h"
#include "sage/voxel/world_saves.h"
#include "sage/world/scene_loader.h"
#include "sage/world/world.h"

#include <fstream>

using namespace sage;
using sage_test::TempDir;

namespace {

std::shared_ptr<BlockRegistry> registryFrom(const char* blocksJson) {
    auto reg = std::make_shared<BlockRegistry>();
    std::string error;
    REQUIRE(reg->loadJson(blocksJson, "saves_test.json", error));
    return reg;
}

std::shared_ptr<BlockRegistry> testRegistry() {
    return registryFrom(R"({ "blocks": [ { "name": "grass" }, { "name": "dirt" }, { "name": "stone" }, { "name": "planks" } ] })");
}

std::uint64_t hashChunk(const Chunk& c) {
    std::uint64_t h = 1469598103934665603ull;
    for (int i = 0; i < kChunkVolume; ++i) h = (h ^ c.storage().get(i)) * 1099511628211ull;
    return h;
}

std::unique_ptr<VoxelWorld> flatWorld(std::shared_ptr<BlockRegistry> reg, std::shared_ptr<ChunkStore> store) {
    std::string error;
    auto gen = createFlatGenerator(8, *reg, error);
    REQUIRE(gen);
    VoxelWorldConfig cfg;
    cfg.viewDistance = 2;
    cfg.minChunkY = -1;
    cfg.maxChunkY = 1;
    auto w = std::make_unique<VoxelWorld>(reg, std::move(gen), cfg, nullptr);
    w->setStore(std::move(store));
    w->setStreamingCenter(0.0f, 0.0f, 0.0f);
    REQUIRE(w->finishLoading(20.0));
    return w;
}

} // namespace

TEST_CASE("chunk payloads store block names, so registry changes never corrupt a save") {
    auto reg = testRegistry();
    Chunk c({1, 0, -2});
    const BlockId stone = reg->idOf("stone"), planks = reg->idOf("planks");
    for (int x = 0; x < kChunkSize; ++x) c.set(x, 3, 5, stone);
    c.set(7, 7, 7, planks);
    std::vector<std::uint8_t> payload;
    ChunkStore::encode(c, *reg, payload);

    // Same registry: identical blocks.
    Chunk back({1, 0, -2});
    std::string error;
    REQUIRE(ChunkStore::decode(payload.data(), payload.size(), *reg, back, error));
    CHECK(hashChunk(back) == hashChunk(c));

    // A later version of the game reordered the blocks and removed "planks".
    auto changed = registryFrom(R"({ "blocks": [ { "name": "stone" }, { "name": "moss" }, { "name": "grass" } ] })");
    Chunk moved({1, 0, -2});
    REQUIRE(ChunkStore::decode(payload.data(), payload.size(), *changed, moved, error));
    CHECK(moved.get(4, 3, 5) == changed->idOf("stone"));
    CHECK(moved.get(7, 7, 7) == kAirBlock); // Gone from the game: air, with a log line
    CHECK(moved.get(0, 0, 0) == kAirBlock);

    // Damaged data is refused, not half-loaded.
    std::vector<std::uint8_t> cut(payload.begin(), payload.begin() + static_cast<std::ptrdiff_t>(payload.size() / 2));
    Chunk bad({1, 0, -2});
    CHECK_FALSE(ChunkStore::decode(cut.data(), cut.size(), *reg, bad, error));
}

TEST_CASE("region files round-trip chunks across regions, including negative coordinates") {
    TempDir dir;
    auto reg = testRegistry();
    const std::vector<ChunkCoord> coords = {{0, 0, 0}, {15, 1, 15}, {16, 0, 0}, {-1, -1, -1}, {-17, 2, 33}};
    std::map<std::tuple<int, int, int>, std::uint64_t> hashes;
    {
        ChunkStore store(dir.path() / "w");
        int n = 1;
        for (const ChunkCoord& cc : coords) {
            Chunk c(cc);
            c.set(n % kChunkSize, 1, 2, reg->idOf("planks"));
            c.set(3, n % kChunkSize, 4, reg->idOf("dirt"));
            ++n;
            hashes[{cc.x, cc.y, cc.z}] = hashChunk(c);
            std::vector<std::uint8_t> payload;
            ChunkStore::encode(c, *reg, payload);
            store.stage(cc, std::move(payload));
        }
        REQUIRE(store.flush());
        CHECK(store.stagedCount() == 0);
        CHECK(ChunkStore::regionOf({-1, -1, -1}).x == -1);
        CHECK(ChunkStore::regionOf({-17, 2, 33}).x == -2);
        CHECK(ChunkStore::regionOf({16, 0, 0}).x == 1);
    }
    ChunkStore reopened(dir.path() / "w"); // A fresh store reads only what is on disk
    CHECK(reopened.savedChunkCount() == coords.size());
    for (const ChunkCoord& cc : coords) {
        Chunk c(cc);
        REQUIRE(reopened.load(c, *reg));
        CHECK(hashChunk(c) == hashes[{cc.x, cc.y, cc.z}]);
    }
    Chunk never({5, 5, 5});
    CHECK_FALSE(reopened.load(never, *reg));

    // Saving one chunk again keeps its region's other chunks.
    Chunk again({15, 1, 15});
    again.set(0, 0, 0, reg->idOf("stone"));
    std::vector<std::uint8_t> payload;
    ChunkStore::encode(again, *reg, payload);
    reopened.stage({15, 1, 15}, payload);
    REQUIRE(reopened.flush());
    Chunk first({0, 0, 0});
    REQUIRE(reopened.load(first, *reg));
    CHECK(hashChunk(first) == hashes[{0, 0, 0}]);
    Chunk changed({15, 1, 15});
    REQUIRE(reopened.load(changed, *reg));
    CHECK(changed.get(0, 0, 0) == reg->idOf("stone"));
}

TEST_CASE("an interrupted or damaged save never breaks loading") {
    TempDir dir;
    auto reg = testRegistry();
    ChunkStore store(dir.path() / "w");
    Chunk c({2, 0, 3});
    c.set(1, 1, 1, reg->idOf("stone"));
    std::vector<std::uint8_t> payload;
    ChunkStore::encode(c, *reg, payload);
    store.stage({2, 0, 3}, payload);
    REQUIRE(store.flush());

    // A crash while writing leaves a half-written .tmp next to the region: ignored.
    const auto region = store.regionPath(ChunkStore::regionOf({2, 0, 3}));
    { std::ofstream(region.string() + ".tmp", std::ios::binary) << "half a region"; }
    ChunkStore afterCrash(dir.path() / "w");
    Chunk loaded({2, 0, 3});
    REQUIRE(afterCrash.load(loaded, *reg));
    CHECK(loaded.get(1, 1, 1) == reg->idOf("stone"));

    // A damaged region file: its chunks are generated again (logged), nothing crashes.
    { std::ofstream(region, std::ios::binary | std::ios::trunc) << "not a region file at all"; }
    ChunkStore damaged(dir.path() / "w");
    Chunk again({2, 0, 3});
    CHECK_FALSE(damaged.load(again, *reg));
}

TEST_CASE("world.json: create, list, read, write and delete worlds") {
    TempDir dir;
    WorldSaves saves(dir.path() / "worlds");
    CHECK(WorldSaves::idFromName("My World!") == "my-world");
    CHECK(WorldSaves::idFromName("  ") == "world");
    CHECK_FALSE(WorldSaves::isValidId("../escape"));

    WorldInfo a, b;
    std::string error;
    REQUIRE(saves.create("My World!", 42, a, error));
    REQUIRE(saves.create("My World", 7, b, error));
    CHECK(a.id == "my-world");
    CHECK(b.id == "my-world-2"); // Same name: a new folder, never the old world

    b.lastPlayed = a.lastPlayed + 10;
    b.game = {{"player", {{"x", 1.5}, {"y", 20}}}};
    REQUIRE(saves.write(b, error));
    const auto list = saves.list();
    REQUIRE(list.size() == 2);
    CHECK(list[0].id == "my-world-2"); // Most recently played first
    WorldInfo read;
    REQUIRE(saves.read("my-world-2", read, error));
    CHECK(read.seed == 7);
    CHECK(read.game["player"]["y"] == 20);

    CHECK_FALSE(saves.remove("../..", error));
    REQUIRE(saves.remove("my-world", error));
    CHECK(saves.list().size() == 1);
}

TEST_CASE("a voxel world keeps the player's changes across sessions") {
    TempDir dir;
    auto reg = testRegistry();
    const BlockPos placed{3, 8, -5};   // On top of the flat ground
    const BlockPos dug{10, 7, 10};     // A grass block removed
    {
        auto store = std::make_shared<ChunkStore>(dir.path() / "w");
        auto world = flatWorld(reg, store);
        REQUIRE(world->setBlock(placed, reg->idOf("planks")));
        REQUIRE(world->setBlock(dug, kAirBlock));
        CHECK(world->changedChunkCount() >= 1);
        CHECK(world->saveChanges() >= 1);
        world->waitForSave();
        CHECK(world->changedChunkCount() == 0);
        CHECK(store->savedChunkCount() >= 1);
    }
    {
        // Next session: the same folder gives back the edits; untouched chunks regenerate.
        auto world = flatWorld(reg, std::make_shared<ChunkStore>(dir.path() / "w"));
        CHECK(world->getBlock(placed) == reg->idOf("planks"));
        CHECK(world->getBlock(dug) == kAirBlock);
        CHECK(world->getBlock({0, 7, 0}) == reg->idOf("grass"));
        // A change that is never explicitly saved is still written when the world closes.
        REQUIRE(world->setBlock({1, 8, 1}, reg->idOf("stone")));
    }
    auto world = flatWorld(reg, std::make_shared<ChunkStore>(dir.path() / "w"));
    CHECK(world->getBlock({1, 8, 1}) == reg->idOf("stone"));
    CHECK(world->getBlock(placed) == reg->idOf("planks"));
}

TEST_CASE("changes in chunks that stream out are kept until they come back") {
    TempDir dir;
    auto reg = testRegistry();
    auto store = std::make_shared<ChunkStore>(dir.path() / "w");
    auto world = flatWorld(reg, store);
    const BlockPos p{2, 8, 2};
    REQUIRE(world->setBlock(p, reg->idOf("planks")));
    world->setStreamingCenter(400.0f, 0.0f, 0.0f); // Walk far away: the chunk unloads
    REQUIRE(world->finishLoading(20.0));
    CHECK_FALSE(world->isChunkLoaded({0, 0, 0}));
    CHECK(store->stagedCount() >= 1);              // Staged, not lost
    world->setStreamingCenter(0.0f, 0.0f, 0.0f);   // And back
    REQUIRE(world->finishLoading(20.0));
    CHECK(world->getBlock(p) == reg->idOf("planks"));
}

TEST_CASE("worlds.* in Lua: create, save, list, reopen and delete a world") {
    TempDir dir;
    dir.write("resources/g/blocks/blocks.json", R"({ "blocks": [ { "name": "grass" }, { "name": "dirt" }, { "name": "stone" } ] })");
    const auto scene = dir.write("scenes/v.json", R"({ "name": "saves test",
        "voxel": { "blocks": "resources/g/blocks", "viewDistance": 2, "minChunkY": -1, "maxChunkY": 1,
                   "generator": { "type": "flat", "height": 6 } }, "entities": [] })");
    dir.write("resources/game/manifest.json", R"({ "name": "game", "scripts": ["main.lua"] })");
    dir.write("resources/game/main.lua", "function onStart() end\n");

    World world;
    PhysicsWorld physics;
    AudioEngine audio;
    InputState input;
    REQUIRE(physics.initialize());
    audio.initialize(true);
    LuaEngine lua;
    lua.setWorldsFolder(dir.path() / "worlds");
    LuaHostCallbacks cb;
    cb.getTimeSeconds = []() { return 0.0; };
    cb.getRealTimeSeconds = []() { return 0.0; };
    cb.beforeResourcesStart = [&]() { SceneLoader::loadFromFile(scene, world); };
    REQUIRE(lua.initialize(dir.path() / "resources", world, physics, audio, input, std::move(cb)));
    const auto run = [&](const std::string& code) {
        std::string out;
        REQUIRE(lua.runSnippet(code, out, "game"));
        return out;
    };
    const auto load = [&]() {
        REQUIRE(world.voxels());
        world.voxels()->setStreamingCenter(0.0f, 0.0f, 0.0f);
        REQUIRE(world.voxels()->finishLoading(20.0));
    };

    CHECK(run("local w, e = worlds.create('Test World', 'Aethel'); return w.id .. '|' .. w.seed")
              .find("test-world|3770452102") != std::string::npos);
    load();
    CHECK(run("return tostring(voxel.setBlock(1, 6, 1, 'stone'))").find("true") != std::string::npos);
    CHECK(run("return tostring(worlds.save({ player = { x = 1.5, name = 'pip' }, flags = { 'a', 'b' } }))")
              .find("true") != std::string::npos);
    run("worlds.close()");
    CHECK(run("local l = worlds.list(); return #l .. '|' .. l[1].name").find("1|Test World") != std::string::npos);
    CHECK(run("return tostring(worlds.current())").find("nil") != std::string::npos);

    // Reopen: same seed, the edit and the game data come back.
    CHECK(run("local w = worlds.open('test-world'); return w.game.player.name .. '|' .. w.game.flags[2] .. '|' .. w.game.player.x")
              .find("pip|b|1.5") != std::string::npos);
    load();
    CHECK(world.voxels()->getBlock({1, 6, 1}) == world.voxels()->registry().idOf("stone"));
    CHECK(run("local ok, e = worlds.delete('test-world'); return tostring(ok)").find("false") != std::string::npos);
    run("worlds.close()");
    CHECK(run("local ok, e = worlds.delete('test-world'); return tostring(ok) .. #worlds.list()").find("true0") != std::string::npos);

    lua.shutdown();
    audio.shutdown();
    physics.shutdown();
}
