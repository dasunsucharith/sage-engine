#include "sage/voxel/chunk_mesher.h"

#include "sage/voxel/block_registry.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace sage {

VoxelMeshTable VoxelMeshTable::fromRegistry(const BlockRegistry& registry) {
    VoxelMeshTable t;
    const std::size_t n = registry.size();
    t.opaque.resize(n, 0);
    t.faceBits.resize(n * 6, 0);
    for (std::size_t id = 0; id < n; ++id) {
        const BlockType& b = registry.get(static_cast<BlockId>(id));
        t.opaque[id] = b.opaque ? 1 : 0;
        const auto bevel = static_cast<std::uint32_t>(std::lround(std::clamp(b.bevel, 0.0f, 1.0f) * 15.0f));
        const auto rough = static_cast<std::uint32_t>(std::lround(std::clamp(b.roughness, 0.0f, 1.0f) * 255.0f));
        const auto emissive = static_cast<std::uint32_t>(std::lround(std::clamp(b.emissive, 0.0f, 1.0f) * 15.0f));
        for (int f = 0; f < 6; ++f) {
            const std::uint32_t layer = std::min<std::uint32_t>(b.faceLayers[static_cast<std::size_t>(f)], 4095u);
            t.faceBits[id * 6 + static_cast<std::size_t>(f)] = layer | (bevel << 12) | (rough << 16) | (emissive << 24);
        }
    }
    return t;
}

namespace {

// Ambient occlusion of one face corner from its two side neighbours and the diagonal one.
inline int cornerAo(bool side1, bool side2, bool corner) {
    if (side1 && side2) return 0;
    return 3 - (static_cast<int>(side1) + static_cast<int>(side2) + static_cast<int>(corner));
}

} // namespace

void buildChunkMesh(const std::vector<BlockId>& padded, const VoxelMeshTable& table, ChunkMeshData& out, bool greedy) {
    out.vertices.clear();
    out.quadCount = 0;
    if (padded.size() != static_cast<std::size_t>(kPaddedVolume)) return;

    // One opacity byte per padded block, looked up with plain index arithmetic in the hot
    // loop below (the mesher spends most of its time asking "is that neighbour opaque?").
    std::array<std::uint8_t, kPaddedVolume> opaque;
    bool anySolid = false;
    for (std::size_t i = 0; i < static_cast<std::size_t>(kPaddedVolume); ++i) {
        const BlockId id = padded[i];
        opaque[i] = (id < table.opaque.size() && table.opaque[id] != 0) ? 1 : 0;
    }
    for (int y = 0; y < kChunkSize && !anySolid; ++y)
        for (int z = 0; z < kChunkSize && !anySolid; ++z)
            for (int x = 0; x < kChunkSize; ++x)
                if (padded[static_cast<std::size_t>(paddedIndex(x, y, z))] != kAirBlock) { anySolid = true; break; }
    if (!anySolid) return; // Quick exit: a chunk of pure air has nothing to draw

    // Face key: 0 = no face; otherwise (blockId + 1) | (ao corners << 16). Faces merge only if
    // their keys match, so a merged quad never mixes blocks or blurs AO incorrectly.
    std::array<std::uint32_t, kChunkSize * kChunkSize> mask{};
    // Distance in the padded array between neighbours along x, y and z.
    constexpr int kStride[3] = {1, kPaddedSize * kPaddedSize, kPaddedSize};

    for (int face = 0; face < 6; ++face) {
        const int d = face / 2;              // Axis of the normal: 0 = x, 1 = y, 2 = z
        const int sign = (face % 2 == 0) ? 1 : -1;
        const int ua = (d + 1) % 3;          // In-plane axes, chosen so that u x v = +normal axis
        const int va = (d + 2) % 3;
        const int sd = kStride[d] * sign, su = kStride[ua], sv = kStride[va];

        for (int slice = 0; slice < kChunkSize; ++slice) {
            // 1) Build the mask of visible faces in this slice.
            for (int v = 0; v < kChunkSize; ++v) {
                int p[3];
                p[d] = slice;
                p[ua] = 0;
                p[va] = v;
                int idx = paddedIndex(p[0], p[1], p[2]);
                for (int u = 0; u < kChunkSize; ++u, idx += su) {
                    const BlockId id = padded[static_cast<std::size_t>(idx)];
                    std::uint32_t key = 0;
                    if (id != kAirBlock) {
                        const int front = idx + sd; // The block in front of this face
                        const bool selfOpaque = opaque[static_cast<std::size_t>(idx)] != 0;
                        const bool frontOpaque = opaque[static_cast<std::size_t>(front)] != 0;
                        const bool visible = selfOpaque ? !frontOpaque : (!frontOpaque && padded[static_cast<std::size_t>(front)] != id);
                        if (visible) {
                            // AO corners in the order (-u,-v), (+u,-v), (+u,+v), (-u,+v), sampled in
                            // the layer in front of the face.
                            const auto o = [&](int offset) { return opaque[static_cast<std::size_t>(front + offset)] != 0; };
                            const bool uN = o(-su), uP = o(su), vN = o(-sv), vP = o(sv);
                            const int a0 = cornerAo(uN, vN, o(-su - sv));
                            const int a1 = cornerAo(uP, vN, o(su - sv));
                            const int a2 = cornerAo(uP, vP, o(su + sv));
                            const int a3 = cornerAo(uN, vP, o(-su + sv));
                            const std::uint32_t aoBits = static_cast<std::uint32_t>(a0) | (static_cast<std::uint32_t>(a1) << 2) |
                                                         (static_cast<std::uint32_t>(a2) << 4) | (static_cast<std::uint32_t>(a3) << 6);
                            key = (static_cast<std::uint32_t>(id) + 1u) | (aoBits << 16);
                        }
                    }
                    mask[static_cast<std::size_t>(u + v * kChunkSize)] = key;
                }
            }

            // 2) Cover the mask with rectangles of equal keys and emit one quad each.
            for (int v = 0; v < kChunkSize; ++v) {
                for (int u = 0; u < kChunkSize;) {
                    const std::uint32_t key = mask[static_cast<std::size_t>(u + v * kChunkSize)];
                    if (key == 0) {
                        ++u;
                        continue;
                    }
                    int w = 1;
                    int h = 1;
                    if (greedy) {
                        while (u + w < kChunkSize && mask[static_cast<std::size_t>(u + w + v * kChunkSize)] == key) ++w;
                        bool grow = true;
                        while (v + h < kChunkSize && grow) {
                            for (int k = 0; k < w; ++k) {
                                if (mask[static_cast<std::size_t>(u + k + (v + h) * kChunkSize)] != key) {
                                    grow = false;
                                    break;
                                }
                            }
                            if (grow) ++h;
                        }
                    }
                    for (int dv = 0; dv < h; ++dv)
                        for (int du = 0; du < w; ++du) mask[static_cast<std::size_t>(u + du + (v + dv) * kChunkSize)] = 0;

                    const BlockId id = static_cast<BlockId>((key & 0xFFFFu) - 1u);
                    const std::uint32_t aoBits = key >> 16;
                    int ao[4];
                    for (int c = 0; c < 4; ++c) ao[c] = static_cast<int>((aoBits >> (c * 2)) & 3u);

                    // Corner positions on the face plane (block units, 0..32).
                    const int plane = slice + (sign > 0 ? 1 : 0);
                    const int cu[4] = {u, u + w, u + w, u};
                    const int cv[4] = {v, v, v + h, v + h};
                    int order[4] = {0, 1, 2, 3};
                    if (sign < 0) { // Reverse the winding so the quad faces -normal
                        order[1] = 3;
                        order[3] = 1;
                    }
                    // Split along the diagonal that keeps AO symmetric (no "streaks" across a quad).
                    const int a0 = ao[order[0]], a1 = ao[order[1]], a2 = ao[order[2]], a3 = ao[order[3]];
                    int rot[4] = {order[0], order[1], order[2], order[3]};
                    if (a0 + a2 < a1 + a3) {
                        rot[0] = order[1];
                        rot[1] = order[2];
                        rot[2] = order[3];
                        rot[3] = order[0];
                    }
                    const std::uint32_t material = table.faceBits[static_cast<std::size_t>(id) * 6 + static_cast<std::size_t>(face)];
                    for (int k = 0; k < 4; ++k) {
                        const int c = rot[k];
                        int pos[3];
                        pos[d] = plane;
                        pos[ua] = cu[c];
                        pos[va] = cv[c];
                        out.vertices.push_back(voxel_vertex::pack0(pos[0], pos[1], pos[2], face, ao[c]));
                        out.vertices.push_back(material);
                    }
                    ++out.quadCount;
                    u += w;
                }
            }
        }
    }
}

} // namespace sage
