#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "sage/profiling/profiler.h"

namespace sage {

class World;
class VoxelWorld;
struct ChunkMeshUpdate;

struct ClearColor {
    float r = 0.06f;
    float g = 0.08f;
    float b = 0.12f;
    float a = 1.0f;
};

// The player's graphics settings. They are an upper limit: a game decides when it uses an
// effect (world.setBloom...), but an effect the player turned off stays off.
struct GraphicsOptions {
    bool shadows = true;
    bool ssao = true;
    bool ssr = true;
    bool bloom = true;
    bool godRays = true;
    bool fxaa = true;
    bool cloudShadows = true;
    float brightness = 1.0f; // Multiplies the scene's exposure
};

// Time spent in one render pass, e.g. "shadows", "opaque", "post".
using GpuPassTiming = TimingSample;

struct RendererInfo {
    std::string backendName;
    std::string gpuVendor;
    std::string gpuRenderer;
    std::string apiVersion;
};

// Backend-agnostic 3D graphics renderer interface.
// Starts with OpenGL 3.3 Core + glTF 2.0 (.glb) support and stays decoupled
// so Vulkan / DX12 backends can drop in cleanly later.
class Renderer {
public:
    virtual ~Renderer() = default;

    virtual bool initialize(int viewportWidth, int viewportHeight) = 0;
    virtual void shutdown() = 0;

    virtual void setAssetRoot(const std::filesystem::path& assetRoot) = 0;
    virtual void preloadModels(const World& world) = 0;
    virtual void onResize(int width, int height) = 0;
    virtual void beginFrame(const ClearColor& clearColor) = 0;
    virtual void renderWorld(const World& world, float timeSeconds) = 0;
    virtual void endFrame() = 0;
    // Voxel chunks: called once per frame (before renderWorld) with the meshes the voxel
    // world finished since last frame. The renderer uploads them and keeps drawing its GPU
    // copies until told otherwise. `voxels` null = no voxel world (drop everything).
    virtual void syncVoxels(const VoxelWorld* voxels, std::vector<ChunkMeshUpdate>& updates) {
        (void)voxels;
        (void)updates;
    }
    virtual void setGraphicsOptions(const GraphicsOptions& options) { (void)options; }
    // Global bevel strength for voxel block edges (graphics setting; 0 = flat, 1 = default).
    virtual void setVoxelBevelStrength(float strength) { (void)strength; }
    // Strength of block normal maps (graphics setting; 0 = flat, 1 = as authored).
    virtual void setVoxelNormalMapStrength(float strength) { (void)strength; }
    // Tiled point-light culling (on by default). Off = every pixel loops over every light;
    // the image is identical either way, so this exists for A/B performance comparison.
    virtual void setLightTileCulling(bool enabled) { (void)enabled; }
    // Like captureScreenshot, downscaled to at most maxWidth pixels wide (0 = full size);
    // a .jpg extension writes JPEG. Used by the remote-control/MCP screenshot tool.
    virtual bool captureScreenshotScaled(const std::filesystem::path& outputPath, int maxWidth) const {
        (void)maxWidth;
        return captureScreenshot(outputPath);
    }
    virtual bool captureScreenshot(const std::filesystem::path& outputPath) const {
        (void)outputPath;
        return false;
    }

    virtual RendererInfo info() const = 0;
    virtual std::size_t loadedModelCount() const = 0;
    virtual std::size_t grassInstanceCount() const { return 0; }
    virtual std::size_t lastCulledCount() const { return 0; }
    virtual std::size_t lastDrawCallCount() const { return 0; }
    virtual std::size_t lastInstancedBatchCount() const { return 0; }
    virtual std::size_t lastInstancedPropCount() const { return 0; }
    virtual std::size_t lastSavedDrawCalls() const { return 0; }

    // Per-pass GPU times of the most recently COMPLETED frame (typically 2-3 frames old,
    // because reading GPU timers immediately would stall the CPU). Empty when unsupported.
    virtual std::vector<GpuPassTiming> lastGpuPassTimings() const { return {}; }
    // Increments each time lastGpuPassTimings() holds a newly completed frame.
    virtual std::uint64_t gpuTimingFrameId() const { return 0; }
    // CPU time the renderer spent issuing each pass in the LAST renderWorld() call
    // (state changes, uniform uploads, draw-call submission). Available immediately.
    virtual std::vector<TimingSample> lastCpuPassTimings() const { return {}; }
};

// Creates the default OpenGL 3.3 Core 3D renderer backend.
std::unique_ptr<Renderer> createOpenGLRenderer();

} // namespace sage
