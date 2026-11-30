#pragma once

// OpenGL drawing of voxel chunks (ADR 0001, KB 034). Owned by the OpenGL renderer.
//
//  * Keeps one VAO/VBO per chunk that has geometry, uploaded from the ChunkMeshUpdates the
//    VoxelWorld hands over each frame (VoxelWorld itself never touches OpenGL).
//  * All block textures live in one GL_TEXTURE_2D_ARRAY, so every chunk is ONE draw call.
//  * Every quad uses the same 0,1,2, 0,2,3 index pattern, so one shared index buffer serves
//    all chunks.

#include "renderer/gl_functions.h"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "sage/voxel/voxel_types.h"

namespace sage {

class VoxelWorld;
struct ChunkMeshUpdate;

namespace render {

// Everything the shared lighting model (engine/shaders/lighting.glsl) needs for one frame.
struct VoxelLightingFrame {
    glm::mat4 viewProj{1.0f};
    glm::vec3 cameraPos{0.0f};
    glm::vec3 sunDir{0.0f, 1.0f, 0.0f};
    glm::vec3 sunColor{1.0f};
    glm::vec3 skyZenith{0.3f, 0.5f, 0.9f};
    glm::vec3 skyHorizon{0.7f, 0.8f, 0.9f};
    glm::vec3 groundAmbient{0.2f};
    float ambientIntensity = 1.0f;
    float fogStart = 100.0f;
    float fogEnd = 400.0f;
    float time = 0.0f;
    float wetness = 0.0f;
    bool cloudShadows = false;

    bool shadows = false;
    glm::mat4 lightViewProj[3]{glm::mat4(1.0f), glm::mat4(1.0f), glm::mat4(1.0f)};
    float shadowTexelSize = 1.0f / 2048.0f;
    int shadowUnits[3] = {1, 3, 6}; // Texture units the renderer bound the cascades to

    int pointLightCount = 0;
    const glm::vec4* pointLightPosRadius = nullptr;
    const glm::vec4* pointLightColorIntensity = nullptr;
    bool lightTiles = false;
    int lightTileUnit = 8;
    int lightTileSize = 32;
    int lightTilesY = 1;
    int lightSlices = 1;
    glm::vec3 cameraForward{0.0f, 0.0f, 1.0f};
    float clusterNear = 0.1f;
    float clusterLogScale = 1.0f;
};

class VoxelRenderer {
public:
    static constexpr int kBlockTextureUnit = 9;
    static constexpr int kBlockNormalUnit = 10;

    // Program handles are filled in by the renderer's shader builder (hot reload aware).
    GLuint& program() { return m_program; }
    GLuint& shadowProgram() { return m_shadowProgram; }
    void fetchUniformLocations();

    void shutdown();

    // Uploads new meshes; drops everything if the voxel world was replaced or removed.
    void sync(const VoxelWorld* voxels, std::vector<ChunkMeshUpdate>& updates);
    bool empty() const { return m_chunks.empty(); }

    // Draws all chunks overlapping a shadow cascade (shadow FBO and depth state already set).
    // Returns the number of draw calls.
    int drawShadowCascade(const glm::mat4& lightViewProj, const glm::mat4& lightView, float radius, float nearZ,
                          float farZ);
    // Draws visible chunks front-to-back with full lighting. Returns draw calls; `culled`
    // receives the number of chunks skipped by frustum culling.
    int drawOpaque(const VoxelLightingFrame& frame, const glm::vec4 frustumPlanes[6], int& culled);

    void setBevelStrength(float s) { m_bevelStrength = s; }
    void setNormalMapStrength(float s) { m_normalStrength = s; }
    std::size_t chunkCount() const { return m_chunks.size(); }
    std::size_t quadCount() const { return m_totalQuads; }

private:
    struct GpuChunk {
        GLuint vao = 0;
        GLuint vbo = 0;
        std::uint32_t quads = 0;
        glm::vec3 origin{0.0f};
    };

    void ensureSharedIndexBuffer();
    void buildTextureArray(const VoxelWorld& voxels);
    void destroyChunk(GpuChunk& c);
    void clearChunks();

    std::unordered_map<ChunkCoord, GpuChunk, ChunkCoordHash> m_chunks;
    std::vector<std::pair<float, const GpuChunk*>> m_drawList;
    std::size_t m_totalQuads = 0;
    std::uint64_t m_worldInstance = 0;
    GLuint m_indexBuffer = 0;
    GLuint m_textureArray = 0;
    GLuint m_normalArray = 0;    // <name>_n.png normal maps (flat where missing)
    float m_normalStrength = 1.0f;
    float m_bevelStrength = 1.0f;
    glm::vec4 m_highlight{0.0f, 0.0f, 0.0f, 0.0f}; // xyz = block, w = 1 when outlined (VoxelWorld::highlight)

    GLuint m_program = 0;
    GLuint m_shadowProgram = 0;
    struct Loc {
        GLint viewProj = -1, chunkOrigin = -1, blockTextures = -1, blockNormals = -1, normalStrength = -1, bevelStrength = -1, wetness = -1, time = -1,
              cloudShadows = -1, shadowsEnabled = -1, lvp[3] = {-1, -1, -1}, shadowMap[3] = {-1, -1, -1},
              shadowTexel = -1, cameraPos = -1, sunDir = -1, sunColor = -1, skyZenith = -1, skyHorizon = -1,
              groundAmbient = -1, ambientIntensity = -1, fogStart = -1, fogEnd = -1, pointCount = -1, pointPos = -1,
              pointColor = -1, tileMask = -1, tilesEnabled = -1, tileSize = -1, tilesY = -1, slices = -1,
              cameraForward = -1, clusterNear = -1, clusterLogScale = -1, highlight = -1;
    } m_loc;
    GLint m_shadowLvp = -1;
    GLint m_shadowOrigin = -1;
};

} // namespace render
} // namespace sage
