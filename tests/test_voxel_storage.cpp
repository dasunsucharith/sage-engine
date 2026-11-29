// Voxel block registry and palette chunk storage (ADR 0001, docs/voxels.md).
#include "test_helpers.h"

#include "sage/voxel/block_registry.h"
#include "sage/voxel/chunk.h"

#include <random>

using namespace sage;
using sage_test::TempDir;

TEST_CASE("block registry loads blocks, faces and textures from JSON") {
    BlockRegistry reg;
    std::string error;
    REQUIRE(reg.loadJson(R"({ "blocks": [
        { "name": "grass", "textures": { "top": "grass_top", "side": "grass_side", "bottom": "dirt" }, "bevel": 0.25 },
        { "name": "dirt" },
        { "name": "lamp", "texture": "lamp_glow", "emissive": 1.0, "roughness": 2.0, "sound": "crystal" }
    ] })", "test.json", error));
    CHECK(error.empty());
    CHECK(reg.size() == 4); // air + 3
    CHECK(reg.idOf("air") == kAirBlock);
    const BlockType& grass = reg.get(reg.idOf("grass"));
    CHECK(grass.bevel == doctest::Approx(0.25f));
    const auto& tex = reg.textureNames();
    CHECK(tex[grass.faceLayers[static_cast<int>(Face::PosY)]] == "grass_top");
    CHECK(tex[grass.faceLayers[static_cast<int>(Face::NegY)]] == "dirt");
    CHECK(tex[grass.faceLayers[static_cast<int>(Face::PosX)]] == "grass_side");
    // "dirt" block uses its own name as texture and shares the layer with grass's bottom.
    CHECK(reg.get(reg.idOf("dirt")).faceLayers[0] == grass.faceLayers[static_cast<int>(Face::NegY)]);
    CHECK(tex.size() == 4);
    CHECK(reg.get(reg.idOf("lamp")).roughness == doctest::Approx(1.0f)); // Clamped
    CHECK(reg.get(reg.idOf("lamp")).sound == "crystal");
    CHECK(reg.get(reg.idOf("dirt")).sound == "stone"); // Default sound group
    CHECK(reg.isOpaque(reg.idOf("dirt")));
    CHECK_FALSE(reg.isOpaque(kAirBlock));
    CHECK_FALSE(reg.isSolid(kAirBlock));
}

TEST_CASE("block registry reports clear errors") {
    BlockRegistry reg;
    std::string error;
    CHECK_FALSE(reg.loadJson("{ nope", "bad.json", error));
    CHECK(error.find("bad.json") != std::string::npos);
    CHECK_FALSE(reg.loadJson(R"({ "blocks": [ { "name": "a" }, { "name": "a" } ] })", "dup.json", error));
    CHECK(error.find("blocks[1]") != std::string::npos);
    CHECK_FALSE(reg.loadJson(R"({ "blocks": [ { "name": "b", "bevel": "round" } ] })", "type.json", error));
    CHECK(error.find("bevel") != std::string::npos);

    TempDir dir;
    dir.write("blocks/b.json", R"({ "blocks": [ { "name": "second" } ] })");
    dir.write("blocks/a.json", R"({ "blocks": [ { "name": "first" } ] })");
    BlockRegistry fromDir;
    REQUIRE(fromDir.loadDirectory(dir.path() / "blocks", error));
    CHECK(fromDir.idOf("first") == 1); // Files load in name order: stable IDs
    CHECK(fromDir.idOf("second") == 2);
}

TEST_CASE("palette storage grows, compacts and keeps every block") {
    PaletteStorage s(kAirBlock);
    CHECK(s.bitsPerEntry() == 0);
    CHECK(s.memoryBytes() < 16);

    s.set(5, 7);
    CHECK(s.bitsPerEntry() == 1);
    CHECK(s.get(5) == 7);
    CHECK(s.get(4) == kAirBlock);

    // Fill with random ids from a growing set and compare against a plain array.
    std::mt19937 rng(42);
    std::vector<BlockId> reference(kChunkVolume, kAirBlock);
    reference[5] = 7;
    for (int i = 0; i < 20000; ++i) {
        const int idx = static_cast<int>(rng() % kChunkVolume);
        const auto id = static_cast<BlockId>(rng() % 40); // Needs 8 bits
        s.set(idx, id);
        reference[static_cast<std::size_t>(idx)] = id;
    }
    CHECK(s.bitsPerEntry() == 8);
    bool same = true;
    for (int i = 0; i < kChunkVolume; ++i) same &= (s.get(i) == reference[static_cast<std::size_t>(i)]);
    CHECK(same);

    // Replace everything with 3 types: compact() shrinks the palette and the bit width.
    for (int i = 0; i < kChunkVolume; ++i) {
        const auto id = static_cast<BlockId>(i % 3);
        s.set(i, id);
        reference[static_cast<std::size_t>(i)] = id;
    }
    s.compact();
    CHECK(s.paletteSize() == 3);
    CHECK(s.bitsPerEntry() == 2);
    same = true;
    for (int i = 0; i < kChunkVolume; ++i) same &= (s.get(i) == reference[static_cast<std::size_t>(i)]);
    CHECK(same);

    for (int i = 0; i < kChunkVolume; ++i) s.set(i, 9);
    s.compact();
    CHECK(s.isUniform());
    CHECK(s.get(1234) == 9);
}

TEST_CASE("palette storage serializes and rejects corrupt data") {
    PaletteStorage a(kAirBlock);
    for (int i = 0; i < kChunkVolume; i += 3) a.set(i, static_cast<BlockId>(1 + (i % 5)));
    a.compact();
    std::vector<std::uint8_t> bytes;
    a.serialize(bytes);

    PaletteStorage b;
    std::size_t used = 0;
    REQUIRE(b.deserialize(bytes.data(), bytes.size(), used));
    CHECK(used == bytes.size());
    bool same = true;
    for (int i = 0; i < kChunkVolume; ++i) same &= (a.get(i) == b.get(i));
    CHECK(same);

    // Truncated data, a wrong version or an out-of-palette index must be rejected.
    CHECK_FALSE(b.deserialize(bytes.data(), bytes.size() - 1, used));
    std::vector<std::uint8_t> badVersion = bytes;
    badVersion[0] = 99;
    CHECK_FALSE(b.deserialize(badVersion.data(), badVersion.size(), used));
    std::vector<std::uint8_t> badIndex = bytes;
    badIndex.back() = 0xFF; // Points past the 6-entry palette
    CHECK_FALSE(b.deserialize(badIndex.data(), badIndex.size(), used));
    CHECK(b.get(3) == a.get(3)); // Unchanged after failures

    PaletteStorage uniform(4);
    bytes.clear();
    uniform.serialize(bytes);
    CHECK(bytes.size() < 16);
}

TEST_CASE("coordinate helpers floor negative positions correctly") {
    CHECK(floorDiv(-1, 32) == -1);
    CHECK(floorDiv(-32, 32) == -1);
    CHECK(floorDiv(-33, 32) == -2);
    CHECK(floorMod(-1, 32) == 31);
    const BlockPos p = blockAtWorld(-0.1f, 0.49f, 0.5f);
    CHECK(p.x == -1);
    CHECK(p.y == 0);
    CHECK(p.z == 1);
    const ChunkCoord c = chunkAtWorld(-0.1f, 16.0f, 15.99f);
    CHECK(c.x == -1);
    CHECK(c.y == 1);
    CHECK(c.z == 0);
}
