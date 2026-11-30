#include "renderer/gl_voxel.h"

#include "sage/voxel/voxel_world.h"

#include <glm/gtc/type_ptr.hpp>

#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include <stb_image.h> // Implementation lives in gl_renderer.cpp
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <iostream>
#include <string>

namespace sage::render {

namespace {

// Worst case: a 3D checkerboard shows all 6 faces of half the blocks.
constexpr std::size_t kMaxQuadsPerChunk = static_cast<std::size_t>(kChunkVolume) / 2u * 6u;
constexpr int kDefaultTextureSize = 32;
// Bounding sphere of a 16 m chunk cube: half the diagonal.
const float kChunkRadius = kChunkWorldSize * 0.8660254f;

glm::vec3 chunkCenter(const glm::vec3& origin) { return origin + glm::vec3(kChunkWorldSize * 0.5f); }

} // namespace

void VoxelRenderer::fetchUniformLocations() {
    const GLuint p = m_program;
    m_loc.viewProj = gl::getUniformLocation(p, "uViewProj");
    m_loc.chunkOrigin = gl::getUniformLocation(p, "uChunkOrigin");
    m_loc.blockTextures = gl::getUniformLocation(p, "uBlockTextures");
    m_loc.blockNormals = gl::getUniformLocation(p, "uBlockNormals");
    m_loc.normalStrength = gl::getUniformLocation(p, "uNormalStrength");
    m_loc.bevelStrength = gl::getUniformLocation(p, "uBevelStrength");
    m_loc.highlight = gl::getUniformLocation(p, "uHighlight");
    m_loc.wetness = gl::getUniformLocation(p, "uWetness");
    m_loc.time = gl::getUniformLocation(p, "uTime");
    m_loc.cloudShadows = gl::getUniformLocation(p, "uCloudShadowsEnabled");
    m_loc.shadowsEnabled = gl::getUniformLocation(p, "uShadowsEnabled");
    m_loc.lvp[0] = gl::getUniformLocation(p, "uLightViewProj");
    m_loc.lvp[1] = gl::getUniformLocation(p, "uLightViewProjMid");
    m_loc.lvp[2] = gl::getUniformLocation(p, "uLightViewProjFar");
    m_loc.shadowMap[0] = gl::getUniformLocation(p, "uShadowMap");
    m_loc.shadowMap[1] = gl::getUniformLocation(p, "uShadowMapMid");
    m_loc.shadowMap[2] = gl::getUniformLocation(p, "uShadowMapFar");
    m_loc.shadowTexel = gl::getUniformLocation(p, "uShadowTexelSize");
    m_loc.cameraPos = gl::getUniformLocation(p, "uCameraPos");
    m_loc.sunDir = gl::getUniformLocation(p, "uSunDir");
    m_loc.sunColor = gl::getUniformLocation(p, "uSunColor");
    m_loc.skyZenith = gl::getUniformLocation(p, "uSkyZenith");
    m_loc.skyHorizon = gl::getUniformLocation(p, "uSkyHorizon");
    m_loc.groundAmbient = gl::getUniformLocation(p, "uGroundAmbient");
    m_loc.ambientIntensity = gl::getUniformLocation(p, "uAmbientIntensity");
    m_loc.fogStart = gl::getUniformLocation(p, "uFogStart");
    m_loc.fogEnd = gl::getUniformLocation(p, "uFogEnd");
    m_loc.pointCount = gl::getUniformLocation(p, "uPointLightCount");
    m_loc.pointPos = gl::getUniformLocation(p, "uPointLightPosRadius");
    m_loc.pointColor = gl::getUniformLocation(p, "uPointLightColorInt");
    m_loc.tileMask = gl::getUniformLocation(p, "uLightTileMask");
    m_loc.tilesEnabled = gl::getUniformLocation(p, "uLightTilesEnabled");
    m_loc.tileSize = gl::getUniformLocation(p, "uLightTileSize");
    m_loc.tilesY = gl::getUniformLocation(p, "uLightTilesY");
    m_loc.slices = gl::getUniformLocation(p, "uLightSlices");
    m_loc.cameraForward = gl::getUniformLocation(p, "uCameraForward");
    m_loc.clusterNear = gl::getUniformLocation(p, "uClusterNear");
    m_loc.clusterLogScale = gl::getUniformLocation(p, "uClusterLogScale");

    m_shadowLvp = gl::getUniformLocation(m_shadowProgram, "uLightViewProj");
    m_shadowOrigin = gl::getUniformLocation(m_shadowProgram, "uChunkOrigin");
}

void VoxelRenderer::destroyChunk(GpuChunk& c) {
    if (c.vbo) gl::deleteBuffers(1, &c.vbo);
    if (c.vao) gl::deleteVertexArrays(1, &c.vao);
    c = {};
}

void VoxelRenderer::clearChunks() {
    for (auto& [coord, c] : m_chunks) destroyChunk(c);
    m_chunks.clear();
    m_totalQuads = 0;
}

void VoxelRenderer::shutdown() {
    clearChunks();
    if (m_indexBuffer) gl::deleteBuffers(1, &m_indexBuffer);
    if (m_textureArray) glDeleteTextures(1, &m_textureArray);
    if (m_normalArray) glDeleteTextures(1, &m_normalArray);
    m_indexBuffer = 0;
    m_textureArray = 0;
    m_normalArray = 0;
    m_worldInstance = 0;
    // Programs are deleted by the renderer that built them.
}

void VoxelRenderer::ensureSharedIndexBuffer() {
    if (m_indexBuffer) return;
    std::vector<std::uint32_t> indices(kMaxQuadsPerChunk * 6u);
    for (std::size_t q = 0; q < kMaxQuadsPerChunk; ++q) {
        const auto b = static_cast<std::uint32_t>(q * 4u);
        const std::uint32_t pattern[6] = {b, b + 1, b + 2, b, b + 2, b + 3};
        std::copy(pattern, pattern + 6, indices.begin() + static_cast<std::ptrdiff_t>(q * 6u));
    }
    gl::genBuffers(1, &m_indexBuffer);
    gl::bindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_indexBuffer);
    gl::bufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size() * sizeof(std::uint32_t)), indices.data(),
                   GL_STATIC_DRAW);
    gl::bindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
}

// Loads <dir>/<name><suffix>.png for every texture name into one GL_TEXTURE_2D_ARRAY. All layers
// share the size of the first image found (others are resampled). `fallback` fills missing
// layers: (layer, x, y, rgba out). Returns the texture, or 0 if `required` is false and no
// file at all was found (the caller then uses a 1-layer flat texture).
static GLuint loadLayerArray(const std::vector<std::string>& names, const std::filesystem::path& dir, const char* suffix,
                             const std::function<void(std::size_t, int, int, unsigned char*)>& fallback,
                             std::vector<std::string>& missing, int& sizeOut) {
    struct Image {
        std::vector<unsigned char> rgba;
        int w = 0, h = 0;
    };
    const std::size_t layers = std::max<std::size_t>(names.size(), 1);
    std::vector<Image> images(layers);
    int size = 0;
    for (std::size_t i = 0; i < names.size(); ++i) {
        const std::filesystem::path file = dir / (names[i] + suffix + ".png");
        int w = 0, h = 0, n = 0;
        unsigned char* px = dir.empty() ? nullptr : stbi_load(file.string().c_str(), &w, &h, &n, 4);
        if (!px) {
            missing.push_back(names[i]);
            continue;
        }
        images[i].rgba.assign(px, px + static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
        images[i].w = w;
        images[i].h = h;
        stbi_image_free(px);
        if (size == 0) size = w;
    }
    if (size <= 0) size = 64;
    sizeOut = size;
    const std::size_t layerBytes = static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4u;
    std::vector<unsigned char> all(layerBytes * layers);
    for (std::size_t i = 0; i < layers; ++i) {
        unsigned char* dst = all.data() + layerBytes * i;
        const Image& img = images[i];
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                unsigned char* o = dst + (static_cast<std::size_t>(y) * static_cast<std::size_t>(size) + static_cast<std::size_t>(x)) * 4u;
                if (!img.rgba.empty()) {
                    const int sx = x * img.w / size;
                    const int sy = y * img.h / size;
                    const unsigned char* src = img.rgba.data() + (static_cast<std::size_t>(sy) * static_cast<std::size_t>(img.w) + static_cast<std::size_t>(sx)) * 4u;
                    std::copy(src, src + 4, o);
                } else {
                    fallback(i, x, y, o);
                }
            }
        }
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D_ARRAY, tex);
    gl::texImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, size, size, static_cast<GLsizei>(layers), 0, GL_RGBA, GL_UNSIGNED_BYTE,
                   all.data());
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    constexpr GLenum kTexMaxAniso = 0x84FE;
    constexpr GLenum kMaxTexMaxAniso = 0x84FF;
    float maxAniso = 1.0f;
    glGetFloatv(kMaxTexMaxAniso, &maxAniso);
    if (glGetError() == GL_NO_ERROR && maxAniso > 1.0f) glTexParameterf(GL_TEXTURE_2D_ARRAY, kTexMaxAniso, std::min(maxAniso, 8.0f));
    gl::generateMipmap(GL_TEXTURE_2D_ARRAY);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    return tex;
}

void VoxelRenderer::buildTextureArray(const VoxelWorld& voxels) {
    if (m_textureArray) glDeleteTextures(1, &m_textureArray);
    if (m_normalArray) glDeleteTextures(1, &m_normalArray);
    m_textureArray = m_normalArray = 0;
    const auto& names = voxels.registry().textureNames();
    const std::filesystem::path dir = voxels.config().textureDirectory;

    // Colour: missing textures become a placeholder colour with a faint checker.
    std::vector<std::string> missing;
    int size = 0;
    m_textureArray = loadLayerArray(names, dir, "", [](std::size_t i, int x, int y, unsigned char* o) {
        const unsigned char base = static_cast<unsigned char>(120 + (i * 37) % 100);
        const bool check = ((x / 8) + (y / 8)) % 2 == 0;
        o[0] = static_cast<unsigned char>(base + (check ? 20 : 0));
        o[1] = static_cast<unsigned char>(110 + (i * 59) % 110);
        o[2] = static_cast<unsigned char>(100 + (i * 83) % 120);
        o[3] = 255;
    }, missing, size);
    if (!missing.empty()) {
        std::cerr << "[SAGE][Voxel] " << missing.size() << " block texture(s) not found in " << dir.string()
                  << " (expected <name>.png; using placeholder colours):";
        for (const std::string& m : missing) std::cerr << " " << m;
        std::cerr << "\n";
    }

    // Normal maps (<name>_n.png) are optional: missing ones are flat (pointing straight out).
    std::vector<std::string> missingNormals;
    int normalSize = 0;
    m_normalArray = loadLayerArray(names, dir, "_n", [](std::size_t, int, int, unsigned char* o) {
        o[0] = 128;
        o[1] = 128;
        o[2] = 255;
        o[3] = 255;
    }, missingNormals, normalSize);
    const std::size_t withNormals = names.size() - std::min(names.size(), missingNormals.size());
    std::cout << "[SAGE][Voxel] Block textures: " << std::max<std::size_t>(names.size(), 1) << " layers of " << size << "x"
              << size << " px, " << withNormals << " with normal maps\n";
}

void VoxelRenderer::sync(const VoxelWorld* voxels, std::vector<ChunkMeshUpdate>& updates) {
    if (!voxels) {
        if (!m_chunks.empty() || m_worldInstance != 0) {
            clearChunks();
            m_worldInstance = 0;
        }
        return;
    }
    if (const auto& h = voxels->highlight()) {
        m_highlight = glm::vec4(static_cast<float>(h->x), static_cast<float>(h->y), static_cast<float>(h->z), 1.0f);
    } else {
        m_highlight.w = 0.0f;
    }
    if (voxels->instanceId() != m_worldInstance) {
        clearChunks(); // A new voxel world: nothing we hold belongs to it
        buildTextureArray(*voxels);
        m_worldInstance = voxels->instanceId();
    }
    ensureSharedIndexBuffer();
    for (ChunkMeshUpdate& u : updates) {
        auto it = m_chunks.find(u.coord);
        if (u.remove || u.mesh.quadCount == 0) {
            if (it != m_chunks.end()) {
                m_totalQuads -= it->second.quads;
                destroyChunk(it->second);
                m_chunks.erase(it);
            }
            continue;
        }
        if (it == m_chunks.end()) {
            GpuChunk c;
            gl::genVertexArrays(1, &c.vao);
            gl::genBuffers(1, &c.vbo);
            gl::bindVertexArray(c.vao);
            gl::bindBuffer(GL_ARRAY_BUFFER, c.vbo);
            gl::enableVertexAttribArray(0);
            gl::vertexAttribIPointer(0, 2, GL_UNSIGNED_INT, 2 * sizeof(std::uint32_t), nullptr);
            gl::bindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_indexBuffer); // Stored in the VAO
            gl::bindVertexArray(0);
            c.origin = glm::vec3(static_cast<float>(u.coord.x), static_cast<float>(u.coord.y), static_cast<float>(u.coord.z)) *
                       kChunkWorldSize;
            it = m_chunks.emplace(u.coord, c).first;
        } else {
            m_totalQuads -= it->second.quads;
        }
        GpuChunk& c = it->second;
        gl::bindBuffer(GL_ARRAY_BUFFER, c.vbo);
        gl::bufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(u.mesh.vertices.size() * sizeof(std::uint32_t)),
                       u.mesh.vertices.data(), GL_STATIC_DRAW);
        c.quads = std::min<std::uint32_t>(u.mesh.quadCount, static_cast<std::uint32_t>(kMaxQuadsPerChunk));
        m_totalQuads += c.quads;
    }
    gl::bindBuffer(GL_ARRAY_BUFFER, 0);
}

int VoxelRenderer::drawShadowCascade(const glm::mat4& lightViewProj, const glm::mat4& lightView, float radius, float nearZ,
                                     float farZ) {
    if (m_chunks.empty() || !m_shadowProgram) return 0;
    gl::useProgram(m_shadowProgram);
    gl::uniformMatrix4fv(m_shadowLvp, 1, GL_FALSE, glm::value_ptr(lightViewProj));
    int draws = 0;
    for (const auto& [coord, c] : m_chunks) {
        // Cull against the cascade's sun-aligned box using the chunk's bounding sphere.
        const glm::vec4 ls = lightView * glm::vec4(chunkCenter(c.origin), 1.0f);
        if (std::abs(ls.x) > radius + kChunkRadius || std::abs(ls.y) > radius + kChunkRadius ||
            -ls.z < nearZ - kChunkRadius || -ls.z > farZ + kChunkRadius) {
            continue;
        }
        gl::uniform3f(m_shadowOrigin, c.origin.x, c.origin.y, c.origin.z);
        gl::bindVertexArray(c.vao);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(c.quads * 6u), GL_UNSIGNED_INT, nullptr);
        ++draws;
    }
    gl::bindVertexArray(0);
    return draws;
}

int VoxelRenderer::drawOpaque(const VoxelLightingFrame& f, const glm::vec4 frustumPlanes[6], int& culled) {
    culled = 0;
    if (m_chunks.empty() || !m_program) return 0;

    // Visible chunks, nearest first: near terrain hides far terrain before it is shaded.
    m_drawList.clear();
    for (const auto& [coord, c] : m_chunks) {
        const glm::vec3 center = chunkCenter(c.origin);
        bool visible = true;
        for (int i = 0; i < 6; ++i) {
            if (glm::dot(glm::vec3(frustumPlanes[i]), center) + frustumPlanes[i].w < -kChunkRadius) {
                visible = false;
                break;
            }
        }
        if (!visible) {
            ++culled;
            continue;
        }
        const glm::vec3 d = center - f.cameraPos;
        m_drawList.emplace_back(glm::dot(d, d), &c);
    }
    std::sort(m_drawList.begin(), m_drawList.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    if (m_drawList.empty()) return 0;

    gl::useProgram(m_program);
    gl::uniformMatrix4fv(m_loc.viewProj, 1, GL_FALSE, glm::value_ptr(f.viewProj));
    gl::uniform1i(m_loc.blockTextures, kBlockTextureUnit);
    gl::uniform1i(m_loc.blockNormals, kBlockNormalUnit);
    gl::uniform1f(m_loc.normalStrength, m_normalStrength);
    gl::uniform1f(m_loc.bevelStrength, m_bevelStrength);
    gl::uniform4fv(m_loc.highlight, 1, glm::value_ptr(m_highlight));
    gl::uniform1f(m_loc.wetness, std::clamp(f.wetness, 0.0f, 1.0f));
    gl::uniform1f(m_loc.time, f.time);
    gl::uniform1i(m_loc.cloudShadows, f.cloudShadows ? 1 : 0);
    gl::uniform1i(m_loc.shadowsEnabled, f.shadows ? 1 : 0);
    for (int i = 0; i < 3; ++i) {
        gl::uniformMatrix4fv(m_loc.lvp[i], 1, GL_FALSE, glm::value_ptr(f.lightViewProj[i]));
        gl::uniform1i(m_loc.shadowMap[i], f.shadowUnits[i]);
    }
    gl::uniform1f(m_loc.shadowTexel, f.shadowTexelSize);
    gl::uniform3f(m_loc.cameraPos, f.cameraPos.x, f.cameraPos.y, f.cameraPos.z);
    gl::uniform3f(m_loc.sunDir, f.sunDir.x, f.sunDir.y, f.sunDir.z);
    gl::uniform3f(m_loc.sunColor, f.sunColor.x, f.sunColor.y, f.sunColor.z);
    gl::uniform3f(m_loc.skyZenith, f.skyZenith.x, f.skyZenith.y, f.skyZenith.z);
    gl::uniform3f(m_loc.skyHorizon, f.skyHorizon.x, f.skyHorizon.y, f.skyHorizon.z);
    gl::uniform3f(m_loc.groundAmbient, f.groundAmbient.x, f.groundAmbient.y, f.groundAmbient.z);
    gl::uniform1f(m_loc.ambientIntensity, f.ambientIntensity);
    gl::uniform1f(m_loc.fogStart, f.fogStart);
    gl::uniform1f(m_loc.fogEnd, f.fogEnd);
    gl::uniform1i(m_loc.pointCount, f.pointLightCount);
    if (f.pointLightCount > 0 && f.pointLightPosRadius && f.pointLightColorIntensity) {
        gl::uniform4fv(m_loc.pointPos, f.pointLightCount, &f.pointLightPosRadius[0].x);
        gl::uniform4fv(m_loc.pointColor, f.pointLightCount, &f.pointLightColorIntensity[0].x);
    }
    gl::uniform1i(m_loc.tilesEnabled, f.lightTiles ? 1 : 0);
    gl::uniform1i(m_loc.tileMask, f.lightTileUnit);
    gl::uniform1i(m_loc.tileSize, f.lightTileSize);
    gl::uniform1i(m_loc.tilesY, f.lightTilesY);
    gl::uniform1i(m_loc.slices, f.lightSlices);
    gl::uniform3f(m_loc.cameraForward, f.cameraForward.x, f.cameraForward.y, f.cameraForward.z);
    gl::uniform1f(m_loc.clusterNear, f.clusterNear);
    gl::uniform1f(m_loc.clusterLogScale, f.clusterLogScale);

    gl::activeTexture(GL_TEXTURE0 + kBlockTextureUnit);
    glBindTexture(GL_TEXTURE_2D_ARRAY, m_textureArray);
    gl::activeTexture(GL_TEXTURE0 + kBlockNormalUnit);
    glBindTexture(GL_TEXTURE_2D_ARRAY, m_normalArray);
    gl::activeTexture(GL_TEXTURE0);

    int draws = 0;
    for (const auto& item : m_drawList) {
        const GpuChunk& c = *item.second;
        gl::uniform3f(m_loc.chunkOrigin, c.origin.x, c.origin.y, c.origin.z);
        gl::bindVertexArray(c.vao);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(c.quads * 6u), GL_UNSIGNED_INT, nullptr);
        ++draws;
    }
    gl::bindVertexArray(0);
    return draws;
}

} // namespace sage::render
