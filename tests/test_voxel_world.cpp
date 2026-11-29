// VoxelWorld: generation, streaming, commands/events, raycasts and box collision.
#include "test_helpers.h"

#include "sage/core/job_system.h"
#include "sage/voxel/voxel_world.h"
#include "sage/world/scene_loader.h"
#include "sage/world/world.h"

#include <atomic>
#include <map>

using namespace sage;
using sage_test::near;
using sage_test::TempDir;

namespace {

std::shared_ptr<BlockRegistry> testRegistry() {
    auto reg = std::make_shared<BlockRegistry>();
    std::string error;
    REQUIRE(reg->loadJson(R"({ "blocks": [
        { "name": "grass" }, { "name": "dirt" }, { "name": "stone" }, { "name": "sand" },
        { "name": "snow" }, { "name": "oak_log" }, { "name": "oak_leaves" }, { "name": "planks" }
    ] })", "world_test.json", error));
    return reg;
}

// A small flat world: surface at block y = 7 (top face at 4.0 m).
std::unique_ptr<VoxelWorld> flatWorld(JobSystem* jobs = nullptr, int viewDistance = 2) {
    auto reg = testRegistry();
    std::string error;
    auto gen = createFlatGenerator(8, *reg, error);
    REQUIRE(gen);
    VoxelWorldConfig cfg;
    cfg.viewDistance = viewDistance;
    cfg.minChunkY = -1;
    cfg.maxChunkY = 1;
    auto w = std::make_unique<VoxelWorld>(reg, std::move(gen), cfg, jobs);
    w->setStreamingCenter(0.0f, 0.0f, 0.0f);
    REQUIRE(w->finishLoading(20.0));
    return w;
}

} // namespace

TEST_CASE("hills generator is deterministic and independent of generation order") {
    auto reg = testRegistry();
    std::string error;
    HillsGeneratorSettings hs;
    hs.seed = 99;
    auto gen = createHillsGenerator(hs, *reg, error);
    REQUIRE(gen);
    const auto hashChunk = [](const Chunk& c) {
        std::uint64_t h = 1469598103934665603ull;
        for (int i = 0; i < kChunkVolume; ++i) h = (h ^ c.storage().get(i)) * 1099511628211ull;
        return h;
    };
    std::map<int, std::uint64_t> first;
    for (int i = 0; i < 6; ++i) {
        Chunk c({i - 3, 0, 2});
        gen->generate(c);
        first[i] = hashChunk(c);
    }
    for (int i = 5; i >= 0; --i) { // Reverse order, fresh generator: same blocks
        auto gen2 = createHillsGenerator(hs, *reg, error);
        Chunk c({i - 3, 0, 2});
        gen2->generate(c);
        CHECK(hashChunk(c) == first[i]);
    }
    // A different seed gives different terrain.
    hs.seed = 100;
    auto other = createHillsGenerator(hs, *reg, error);
    int differentColumns = 0;
    for (int x = 0; x < 64; ++x) differentColumns += (other->surfaceHeight(x * 7, 40) != gen->surfaceHeight(x * 7, 40)) ? 1 : 0;
    CHECK(differentColumns > 32);
    // Some chunks contain the surface (not all air or all stone).
    int mixedChunks = 0;
    for (int y = -1; y <= 3; ++y) {
        Chunk c({0, y, 2});
        gen->generate(c);
        mixedChunks += c.storage().isUniform() ? 0 : 1;
    }
    CHECK(mixedChunks >= 1);
    // A missing block name is reported.
    hs.logBlock = "no_such_block";
    CHECK_FALSE(createHillsGenerator(hs, *reg, error));
    CHECK(error.find("no_such_block") != std::string::npos);
}

TEST_CASE("streaming generates and meshes the area around the centre") {
    auto w = flatWorld();
    const VoxelStats s = w->stats();
    CHECK(s.loadedChunks > 0);
    CHECK(s.meshedChunks > 0);
    CHECK(w->isAreaReady(0.0f, 2.0f, 0.0f));
    CHECK(w->getBlock({0, 7, 0}) == w->registry().idOf("grass"));
    CHECK(w->getBlock({0, 8, 0}) == kAirBlock);
    CHECK(near(w->surfaceY(1.0f, 1.0f), 4.0f));

    // The first batch of mesh updates covers the surface chunks; none are removals.
    const auto updates = w->takeMeshUpdates();
    CHECK(!updates.empty());
    std::size_t quads = 0;
    for (const auto& u : updates) {
        CHECK_FALSE(u.remove);
        quads += u.mesh.quadCount;
    }
    CHECK(quads == s.totalQuads);
    CHECK(w->takeMeshUpdates().empty()); // Taken once

    // Moving the centre far away unloads the old chunks and loads new ones.
    w->setStreamingCenter(400.0f, 0.0f, 0.0f);
    REQUIRE(w->finishLoading(20.0));
    CHECK_FALSE(w->isChunkLoaded({0, 0, 0}));
    CHECK(w->isChunkLoaded(chunkAtWorld(400.0f, 0.0f, 0.0f)));
    bool sawRemoval = false;
    for (const auto& u : w->takeMeshUpdates()) sawRemoval |= u.remove;
    CHECK(sawRemoval);
}

TEST_CASE("background generation with worker threads matches immediate generation") {
    JobSystem jobs(4);
    auto threaded = flatWorld(&jobs, 3);
    auto immediate = flatWorld(nullptr, 3);
    CHECK(threaded->stats().loadedChunks == immediate->stats().loadedChunks);
    CHECK(threaded->stats().totalQuads == immediate->stats().totalQuads);
    CHECK(threaded->stats().chunksGenerated == immediate->stats().chunksGenerated);
}

TEST_CASE("job system runs every job and waits for them") {
    JobSystem jobs(3);
    std::atomic<int> sum{0};
    for (int i = 1; i <= 200; ++i) jobs.submit([&sum, i] { sum += i; });
    jobs.waitIdle();
    CHECK(sum.load() == 200 * 201 / 2);
    CHECK(jobs.pendingCount() == 0);
}

TEST_CASE("break and place go through validated commands and produce events") {
    auto w = flatWorld();
    w->takeMeshUpdates();
    const BlockId planks = w->registry().idOf("planks");

    VoxelCommand brk;
    brk.type = VoxelCommand::Type::Break;
    brk.pos = {2, 7, 2};
    brk.requestId = 1;
    w->submit(brk);
    CHECK(w->getBlock({2, 7, 2}) != kAirBlock); // Nothing happens until the tick
    w->processCommands();
    CHECK(w->getBlock({2, 7, 2}) == kAirBlock);

    VoxelCommand place;
    place.type = VoxelCommand::Type::Place;
    place.pos = {2, 8, 2};
    place.block = planks;
    place.requestId = 2;
    w->submit(place);

    VoxelCommand farAway = place; // Out of reach of an actor standing at the origin
    farAway.pos = {40, 8, 0};
    farAway.requestId = 3;
    farAway.hasActor = true;
    farAway.eyeY = 5.6f;
    w->submit(farAway);

    VoxelCommand inside = place; // Would trap the actor inside the block
    inside.pos = {0, 8, 0};
    inside.requestId = 4;
    inside.hasActor = true;
    inside.eyeY = 5.6f;
    inside.feetX = 0.2f;
    inside.feetY = 4.0f;
    inside.feetZ = 0.2f;
    inside.halfWidth = 0.3f;
    inside.height = 1.8f;
    w->submit(inside);

    VoxelCommand breakAir = brk; // Already broken
    breakAir.requestId = 5;
    w->submit(breakAir);
    w->processCommands();

    const auto events = w->drainEvents();
    REQUIRE(events.size() == 5);
    CHECK(events[0].type == VoxelEvent::Type::BlockChanged);
    CHECK(events[0].newBlock == kAirBlock);
    CHECK(events[1].type == VoxelEvent::Type::BlockChanged);
    CHECK(events[1].newBlock == planks);
    CHECK(events[2].type == VoxelEvent::Type::Rejected);
    CHECK(events[2].reason == "out of reach");
    CHECK(events[3].type == VoxelEvent::Type::Rejected);
    CHECK(events[3].reason == "you are standing there");
    CHECK(events[4].type == VoxelEvent::Type::Rejected);
    CHECK(w->getBlock({2, 8, 2}) == planks);
    CHECK(w->drainEvents().empty());

    // The edit re-meshes only the affected chunk.
    w->update();
    REQUIRE(w->finishLoading(5.0));
    const auto updates = w->takeMeshUpdates();
    REQUIRE(updates.size() == 1);
    CHECK(updates[0].coord == ChunkCoord{0, 0, 0});
}

TEST_CASE("editing a block on a chunk border re-meshes the neighbour too") {
    auto w = flatWorld();
    w->takeMeshUpdates();
    REQUIRE(w->setBlock({0, 7, 5}, kAirBlock)); // x = 0: borders chunk x = -1
    REQUIRE(w->finishLoading(5.0));
    std::vector<ChunkCoord> coords;
    for (const auto& u : w->takeMeshUpdates()) coords.push_back(u.coord);
    CHECK(coords.size() == 2);
    CHECK(std::find(coords.begin(), coords.end(), ChunkCoord{-1, 0, 0}) != coords.end());
}

TEST_CASE("voxel raycast finds the first solid block and its face") {
    auto w = flatWorld();
    // Straight down from above the surface (top face at y = 4 m).
    VoxelRayHit hit = w->raycast(1.1f, 10.0f, 1.1f, 0.0f, -1.0f, 0.0f, 20.0f);
    REQUIRE(hit.hit);
    CHECK(hit.block == BlockPos{2, 7, 2});
    CHECK(hit.normal[1] == 1);
    CHECK(hit.adjacent == BlockPos{2, 8, 2});
    CHECK(near(hit.distance, 6.0f, 1e-3f));
    // Too short to reach the ground.
    CHECK_FALSE(w->raycast(1.1f, 10.0f, 1.1f, 0.0f, -1.0f, 0.0f, 5.0f).hit);
    // Sideways into a wall.
    REQUIRE(w->setBlock({6, 8, 2}, w->registry().idOf("stone")));
    hit = w->raycast(1.1f, 4.2f, 1.1f, 1.0f, 0.0f, 0.0f, 10.0f);
    REQUIRE(hit.hit);
    CHECK(hit.block == BlockPos{6, 8, 2});
    CHECK(hit.normal[0] == -1);
    CHECK(near(hit.distance, 3.0f - 1.1f, 1e-3f));
}

TEST_CASE("box collision lands on the ground, slides along walls and climbs one-block steps") {
    auto w = flatWorld();
    const float hw = 0.3f, h = 1.8f;

    // Falling from 1 m above the surface lands flush on it, even with a huge step (no tunnelling).
    VoxelMoveResult r = w->moveBox(1.0f, 5.0f, 1.0f, hw, h, 0.0f, -3.0f, 0.0f, 0.0f);
    CHECK(r.hitFloor);
    CHECK(r.onGround);
    CHECK(near(r.y, 4.0f, 0.01f));

    // A 2-block (1 m) wall at x = 3.0 .. 3.5 m: walking into it stops at the wall, Z still moves.
    const BlockId stone = w->registry().idOf("stone");
    for (int z = -4; z <= 8; ++z) {
        REQUIRE(w->setBlock({6, 8, z}, stone));
        REQUIRE(w->setBlock({6, 9, z}, stone));
    }
    r = w->moveBox(2.0f, 4.0f, 1.0f, hw, h, 2.0f, -0.01f, 0.5f, 0.55f);
    CHECK(r.hitX);
    CHECK(near(r.x, 3.0f - hw, 0.01f));
    CHECK(near(r.z, 1.5f, 0.01f));
    CHECK_FALSE(r.stepped); // 1 m is too tall for a 0.55 m step

    // A single block (0.5 m) ledge is climbed automatically when stepping is allowed...
    REQUIRE(w->setBlock({4, 8, -6}, stone));
    r = w->moveBox(1.5f, 4.0f, -2.75f, hw, h, 0.8f, -0.01f, 0.0f, 0.55f);
    CHECK(r.stepped);
    CHECK(near(r.y, 4.5f, 0.02f));
    CHECK(r.x > 2.0f);
    // ...but not without it.
    r = w->moveBox(1.5f, 4.0f, -2.75f, hw, h, 0.8f, -0.01f, 0.0f, 0.0f);
    CHECK_FALSE(r.stepped);
    CHECK(near(r.x, 2.0f - hw, 0.01f));

    // Jumping into a ceiling stops at it.
    REQUIRE(w->setBlock({-4, 12, -4}, stone)); // Ceiling bottom at 6.0 m
    r = w->moveBox(-1.75f, 4.0f, -1.75f, hw, h, 0.0f, 1.0f, 0.0f, 0.0f);
    CHECK(r.hitCeiling);
    CHECK(near(r.y + h, 6.0f, 0.01f));
}

TEST_CASE("scene JSON creates a voxel world and keeps it across an identical reload") {
    TempDir dir;
    dir.write("resources/g/blocks/blocks.json", R"({ "blocks": [ { "name": "grass" }, { "name": "dirt" }, { "name": "stone" } ] })");
    const auto scene = dir.write("scenes/v.json", R"({
        "name": "voxel test",
        "voxel": { "blocks": "resources/g/blocks", "viewDistance": 2, "generator": { "type": "flat", "height": 6 } },
        "entities": []
    })");
    World world;
    REQUIRE(SceneLoader::loadFromFile(scene, world));
    REQUIRE(world.voxels() != nullptr);
    const std::uint64_t id = world.voxels()->instanceId();
    REQUIRE(SceneLoader::loadFromFile(scene, world));
    CHECK(world.voxels()->instanceId() == id); // Same settings: same world, edits kept

    const auto bad = dir.write("scenes/bad.json", R"({ "voxel": { "blocks": "resources/missing" }, "entities": [] })");
    SceneLoader::loadFromFile(bad, world);
    CHECK(world.voxels() == nullptr); // Clear error in the log, voxel world disabled

    const auto none = dir.write("scenes/none.json", R"({ "entities": [] })");
    REQUIRE(SceneLoader::loadFromFile(scene, world));
    REQUIRE(SceneLoader::loadFromFile(none, world));
    CHECK(world.voxels() == nullptr);
}

TEST_CASE("walking away and back never leaves loaded chunks without a mesh") {
    // Regression: chunks generated in the outer (padding) ring were marked "no mesh needed".
    // When the player later walked toward them and all their neighbours already existed,
    // nothing re-requested a mesh, leaving holes the player could stand on but not see.
    auto reg = testRegistry();
    std::string error;
    HillsGeneratorSettings hs;
    hs.seed = 7;
    VoxelWorldConfig cfg;
    cfg.viewDistance = 3;
    cfg.minChunkY = -1;
    cfg.maxChunkY = 2;
    VoxelWorld w(reg, createHillsGenerator(hs, *reg, error), cfg, nullptr);
    const float path[][2] = {{0, 0}, {40, 0}, {40, 40}, {0, 40}, {-20, 10}, {0, 0}, {16, 0}, {32, 0}, {16, 0}};
    for (const auto& p : path) {
        w.setStreamingCenter(p[0], 0.0f, p[1]);
        REQUIRE(w.finishLoading(20.0));
        w.takeMeshUpdates();
    }
    // Compare with a world that loaded the final spot directly.
    VoxelWorld fresh(reg, createHillsGenerator(hs, *reg, error), cfg, nullptr);
    fresh.setStreamingCenter(16.0f, 0.0f, 0.0f);
    REQUIRE(fresh.finishLoading(20.0));
    int missing = 0;
    for (int y = cfg.minChunkY; y <= cfg.maxChunkY; ++y)
        for (int z = -4; z <= 4; ++z)
            for (int x = -3; x <= 5; ++x) {
                const ChunkCoord c{x, y, z};
                const int dx = x - 1, dz = z; // Centre chunk is x = 1 (16 m)
                if (dx * dx + dz * dz > cfg.viewDistance * cfg.viewDistance) continue;
                if (fresh.chunkHasMesh(c) && !w.chunkHasMesh(c)) ++missing;
            }
    CHECK(missing == 0);
    CHECK(w.stats().totalQuads >= fresh.stats().totalQuads);
}
