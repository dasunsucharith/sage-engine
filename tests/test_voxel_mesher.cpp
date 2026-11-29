// Greedy chunk mesher: face culling, merging and ambient occlusion (KB 033).
#include "test_helpers.h"

#include "sage/voxel/block_registry.h"
#include "sage/voxel/chunk_mesher.h"

#include <set>

using namespace sage;

namespace {

BlockRegistry makeRegistry() {
    BlockRegistry reg;
    std::string error;
    REQUIRE(reg.loadJson(R"({ "blocks": [ { "name": "stone" }, { "name": "dirt" } ] })", "mesher.json", error));
    return reg;
}

std::vector<BlockId> emptyPadded() { return std::vector<BlockId>(kPaddedVolume, kAirBlock); }

void put(std::vector<BlockId>& p, int x, int y, int z, BlockId id) { p[static_cast<std::size_t>(paddedIndex(x, y, z))] = id; }

} // namespace

TEST_CASE("a single block makes 6 quads with open AO") {
    const BlockRegistry reg = makeRegistry();
    const VoxelMeshTable table = VoxelMeshTable::fromRegistry(reg);
    auto padded = emptyPadded();
    put(padded, 3, 4, 5, reg.idOf("stone"));
    ChunkMeshData mesh;
    buildChunkMesh(padded, table, mesh);
    CHECK(mesh.quadCount == 6);
    CHECK(mesh.vertices.size() == 6 * 4 * 2);
    std::set<int> faces;
    for (std::size_t v = 0; v < mesh.vertices.size(); v += 2) {
        const std::uint32_t w0 = mesh.vertices[v];
        faces.insert(voxel_vertex::face(w0));
        CHECK(voxel_vertex::ao(w0) == 3);
        CHECK(voxel_vertex::x(w0) >= 3);
        CHECK(voxel_vertex::x(w0) <= 4);
        CHECK(voxel_vertex::y(w0) >= 4);
        CHECK(voxel_vertex::y(w0) <= 5);
    }
    CHECK(faces.size() == 6);
}

TEST_CASE("greedy meshing merges a flat floor into one quad per side") {
    const BlockRegistry reg = makeRegistry();
    const VoxelMeshTable table = VoxelMeshTable::fromRegistry(reg);
    auto padded = emptyPadded();
    for (int z = 0; z < kChunkSize; ++z)
        for (int x = 0; x < kChunkSize; ++x) put(padded, x, 0, z, reg.idOf("stone"));
    ChunkMeshData greedy;
    buildChunkMesh(padded, table, greedy, true);
    CHECK(greedy.quadCount == 6); // Top, bottom and 4 sides of a 32x1x32 slab

    ChunkMeshData naive;
    buildChunkMesh(padded, table, naive, false);
    CHECK(naive.quadCount == 32 * 32 * 2 + 32 * 4);
}

TEST_CASE("faces between solid blocks and against neighbour chunks are culled") {
    const BlockRegistry reg = makeRegistry();
    const VoxelMeshTable table = VoxelMeshTable::fromRegistry(reg);
    const BlockId stone = reg.idOf("stone");
    auto padded = emptyPadded();
    put(padded, 0, 0, 0, stone);
    put(padded, 1, 0, 0, stone);   // Shares a face with the first block
    put(padded, -1, 0, 0, stone);  // A neighbour chunk's block hides the -X face
    ChunkMeshData mesh;
    buildChunkMesh(padded, table, mesh);
    // Two blocks merged: top, bottom, +z, -z merged per pair (4) + the +X end = 5. -X is hidden.
    CHECK(mesh.quadCount == 5);

    // Different block types never merge.
    put(padded, 1, 0, 0, reg.idOf("dirt"));
    buildChunkMesh(padded, table, mesh);
    CHECK(mesh.quadCount == 9);
}

TEST_CASE("ambient occlusion darkens the corner next to a wall") {
    const BlockRegistry reg = makeRegistry();
    const VoxelMeshTable table = VoxelMeshTable::fromRegistry(reg);
    const BlockId stone = reg.idOf("stone");
    auto padded = emptyPadded();
    put(padded, 5, 0, 5, stone); // Floor block
    put(padded, 6, 1, 5, stone); // Wall block standing on the +X side, one level up
    ChunkMeshData mesh;
    buildChunkMesh(padded, table, mesh);
    // Find the floor block's top face (face PosY at y = 1, x 5..6, z 5..6).
    int darkCorners = 0, openCorners = 0;
    for (std::size_t v = 0; v < mesh.vertices.size(); v += 2) {
        const std::uint32_t w0 = mesh.vertices[v];
        if (voxel_vertex::face(w0) != static_cast<int>(Face::PosY) || voxel_vertex::y(w0) != 1) continue;
        if (voxel_vertex::x(w0) == 6) {
            CHECK(voxel_vertex::ao(w0) == 2); // One side neighbour (the wall) touches this corner
            ++darkCorners;
        } else {
            CHECK(voxel_vertex::ao(w0) == 3);
            ++openCorners;
        }
    }
    CHECK(darkCorners == 2);
    CHECK(openCorners == 2);
}

TEST_CASE("an all-air chunk produces no mesh") {
    const BlockRegistry reg = makeRegistry();
    const VoxelMeshTable table = VoxelMeshTable::fromRegistry(reg);
    auto padded = emptyPadded();
    put(padded, -1, 3, 3, reg.idOf("stone")); // Only padding is solid
    ChunkMeshData mesh;
    buildChunkMesh(padded, table, mesh);
    CHECK(mesh.quadCount == 0);
    CHECK(mesh.vertices.empty());
}

TEST_CASE("every quad is a proper rectangle whose two triangles face outward") {
    const BlockRegistry reg = makeRegistry();
    const VoxelMeshTable table = VoxelMeshTable::fromRegistry(reg);
    // Random hilly blocks so every AO pattern and quad flip shows up.
    auto padded = emptyPadded();
    std::uint32_t seed = 12345;
    const auto rnd = [&seed]() { seed = seed * 1664525u + 1013904223u; return seed >> 8; };
    for (int z = -1; z <= kChunkSize; ++z)
        for (int x = -1; x <= kChunkSize; ++x) {
            const int h = 4 + static_cast<int>(rnd() % 6);
            for (int y = -1; y <= h; ++y) put(padded, x, y, z, reg.idOf("stone"));
            if (rnd() % 7 == 0) put(padded, x, h + 2, z, reg.idOf("dirt")); // Floating blocks
        }
    ChunkMeshData mesh;
    buildChunkMesh(padded, table, mesh);
    REQUIRE(mesh.quadCount > 100);
    int bad = 0;
    for (std::uint32_t q = 0; q < mesh.quadCount; ++q) {
        int p[4][3];
        int face = 0;
        for (int k = 0; k < 4; ++k) {
            const std::uint32_t w0 = mesh.vertices[(q * 4 + static_cast<std::uint32_t>(k)) * 2];
            p[k][0] = voxel_vertex::x(w0);
            p[k][1] = voxel_vertex::y(w0);
            p[k][2] = voxel_vertex::z(w0);
            face = voxel_vertex::face(w0);
        }
        const int* n = kFaceNormals[face];
        // Triangles (0,1,2) and (0,2,3): cross products must point along the face normal.
        const auto triangleFacing = [&](int a, int b, int c) {
            const int e1[3] = {p[b][0] - p[a][0], p[b][1] - p[a][1], p[b][2] - p[a][2]};
            const int e2[3] = {p[c][0] - p[a][0], p[c][1] - p[a][1], p[c][2] - p[a][2]};
            const int cr[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
            return cr[0] * n[0] + cr[1] * n[1] + cr[2] * n[2];
        };
        if (triangleFacing(0, 1, 2) <= 0 || triangleFacing(0, 2, 3) <= 0) ++bad;
    }
    CHECK(bad == 0);
}
