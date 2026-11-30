#pragma once

// VoxelWorld: the authoritative block world (the "simulation" half of ADR 0003).
//
// What it does, once per frame on the main thread (update()):
//   1. Streaming: asks worker threads to GENERATE chunks near the streaming centre (nearest
//      first) and drops chunks that are far away.
//   2. Meshing: when a chunk and all 26 neighbours exist, copies it (plus a 1-block border)
//      and asks a worker to build its mesh. Edits re-mesh only the chunks they touch.
//   3. Hands finished meshes to the client side (takeMeshUpdates()), which uploads them.
//
// Gameplay never edits blocks behind the simulation's back: clients SUBMIT commands
// (break / place), the simulation validates and applies them in processCommands() during the
// fixed tick, and reports the result as events. In single-player this is an in-memory queue;
// later the same commands and events travel over the network.
//
// Everything here is headless (no GPU), so it is covered by tests/test_voxel_*.cpp.

#include "sage/voxel/block_registry.h"
#include "sage/voxel/chunk.h"
#include "sage/voxel/chunk_mesher.h"
#include "sage/voxel/chunk_store.h"
#include "sage/voxel/voxel_generator.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace sage {

class JobSystem;

struct VoxelWorldConfig {
    int viewDistance = 8;        // Horizontal radius, in chunks, that gets meshed and drawn (8 = 128 m)
    int minChunkY = -2;          // Lowest chunk layer that is generated (-2 = from -32 m)
    int maxChunkY = 4;           // Highest chunk layer (4 = up to +80 m)
    int maxJobsInFlight = 0;     // 0 = 3 per worker thread
    float mainThreadBudgetMs = 2.0f; // Time update() may spend copying chunks for meshing per frame
    float maxReach = 6.0f;       // Metres: furthest block a break/place command may target
    std::string textureDirectory; // Folder with one <texture name>.png per block texture (for renderers)
};

// --- Commands (client -> simulation) and events (simulation -> client) ---
struct VoxelCommand {
    enum class Type : std::uint8_t { Break, Place };
    Type type = Type::Break;
    BlockPos pos{};
    BlockId block = kAirBlock;       // Place only
    std::uint32_t requestId = 0;     // Echoed back in the event
    // Optional actor, for validation: eye position (reach check) and body box (no placing
    // a block inside yourself). hasActor = false skips both checks (server tools, tests).
    bool hasActor = false;
    float eyeX = 0, eyeY = 0, eyeZ = 0;
    float feetX = 0, feetY = 0, feetZ = 0, halfWidth = 0, height = 0;
};

struct VoxelEvent {
    enum class Type : std::uint8_t { BlockChanged, Rejected };
    Type type = Type::BlockChanged;
    BlockPos pos{};
    BlockId oldBlock = kAirBlock;
    BlockId newBlock = kAirBlock;
    std::uint32_t requestId = 0;
    std::string reason;     // Rejected only: why, in plain (English) words
    std::string reasonCode; // Rejected only: stable id for translations ("not_loaded", "out_of_reach"...)
};

// --- Mesh hand-off (simulation -> client renderer) ---
struct ChunkMeshUpdate {
    ChunkCoord coord{};
    bool remove = false;   // true: the chunk has no geometry any more (or was unloaded)
    ChunkMeshData mesh;
};

// --- Queries ---
struct VoxelRayHit {
    bool hit = false;
    BlockPos block{};      // The block that was hit
    BlockPos adjacent{};   // The empty block in front of the hit face (where a placed block goes)
    int normal[3] = {0, 0, 0};
    float distance = 0.0f; // Metres from the ray origin
    BlockId id = kAirBlock;
};

struct VoxelMoveResult {
    float x = 0, y = 0, z = 0; // New feet position (metres)
    bool onGround = false;     // Standing on something after the move
    bool hitX = false, hitZ = false, hitFloor = false, hitCeiling = false;
    bool stepped = false;      // Climbed a step this move (smooth the camera!)
};

struct VoxelStats {
    std::size_t loadedChunks = 0;
    std::size_t meshedChunks = 0;   // Chunks with at least one quad
    std::size_t totalQuads = 0;
    std::size_t pendingJobs = 0;
    std::size_t queuedForGeneration = 0;
    std::size_t queuedForMeshing = 0;
    double avgGenerateMs = 0.0;     // Worker-thread time per chunk
    double avgMeshMs = 0.0;
    std::uint64_t chunksGenerated = 0;
    std::uint64_t chunksMeshed = 0;
    std::size_t memoryBytes = 0;    // Block storage only
};

class VoxelWorld {
public:
    // `jobs` may be null: all work then runs immediately on the calling thread (tests).
    VoxelWorld(std::shared_ptr<const BlockRegistry> registry, std::unique_ptr<VoxelGenerator> generator,
               VoxelWorldConfig config, JobSystem* jobs);
    ~VoxelWorld(); // Waits for this world's background jobs to finish
    VoxelWorld(const VoxelWorld&) = delete;
    VoxelWorld& operator=(const VoxelWorld&) = delete;

    const BlockRegistry& registry() const { return *m_registry; }
    const VoxelGenerator& generator() const { return *m_generator; }
    const VoxelWorldConfig& config() const { return m_config; }
    // Unique per VoxelWorld instance: renderers drop their GPU chunks when it changes.
    std::uint64_t instanceId() const { return m_instanceId; }

    // ---- Blocks (authoritative; server side) ----
    BlockId getBlock(const BlockPos& p) const;        // Air if the chunk isn't loaded
    bool setBlock(const BlockPos& p, BlockId id);     // false if the chunk isn't loaded
    bool isChunkLoaded(const ChunkCoord& c) const;
    const Chunk* chunk(const ChunkCoord& c) const;
    // Collision treats not-yet-loaded chunks as solid, so nothing falls out of the world
    // while it streams in.
    bool isSolidForCollision(const BlockPos& p) const;

    // ---- Streaming (main thread, once per frame) ----
    void setStreamingCenter(float x, float y, float z);
    // Changes the drawn radius (chunks) at runtime, e.g. from the render distance setting.
    void setViewDistance(int chunks);
    void update();
    // Runs update() and waits for workers until everything around the centre is generated
    // and meshed (loading screens, tests, benchmarks). Returns false on timeout.
    bool finishLoading(double timeoutSeconds = 30.0);
    // True if the chunk containing this point and its neighbours are generated.
    bool isAreaReady(float x, float y, float z) const;

    // ---- Commands and events ----
    void submit(const VoxelCommand& command);
    void processCommands();                 // Fixed tick: validate + apply queued commands
    std::vector<VoxelEvent> drainEvents();  // Everything that happened since the last call

    // ---- Meshes for the renderer ----
    std::vector<ChunkMeshUpdate> takeMeshUpdates();

    // ---- Queries (metres) ----
    VoxelRayHit raycast(float ox, float oy, float oz, float dx, float dy, float dz, float maxDistance) const;
    // Moves an upright box (feet at x,y,z; halfWidth on X/Z; height on Y) by (dx,dy,dz),
    // sliding along walls. stepHeight > 0 lets a grounded box climb ledges up to that height.
    VoxelMoveResult moveBox(float x, float y, float z, float halfWidth, float height, float dx, float dy, float dz,
                            float stepHeight) const;
    bool boxOverlapsSolid(float minX, float minY, float minZ, float maxX, float maxY, float maxZ) const;
    // Top of the highest solid block in this column (metres). Uses the generator if unloaded.
    float surfaceY(float x, float z) const;

    VoxelStats stats() const;
    // True if the chunk is loaded and its current blocks have a mesh with geometry.
    bool chunkHasMesh(const ChunkCoord& c) const;

    // The block a game wants outlined, usually the one under the crosshair. The voxel
    // shader draws the outline on the block's visible faces (depth-correct, no extra pass).
    void setHighlight(std::optional<BlockPos> block) { m_highlight = block; }
    const std::optional<BlockPos>& highlight() const { return m_highlight; }

    // ---- Saving (ADR 0006, docs/saves.md) ----
    // With a store, chunks are loaded from it before being generated, and chunks a player
    // changed are kept: staged when they unload, written by saveChanges(), and flushed
    // when the world is destroyed. Set it before the first update().
    void setStore(std::shared_ptr<ChunkStore> store) { m_store = std::move(store); }
    ChunkStore* store() const { return m_store.get(); }
    // Stages every changed loaded chunk, then writes them on a worker thread. Returns how
    // many chunks were staged. waitForSave() blocks until the write finished.
    std::size_t saveChanges();
    bool isSaving() const { return m_savesInFlight.load() > 0; }
    void waitForSave() const;
    std::size_t changedChunkCount() const;

private:
    std::optional<BlockPos> m_highlight;
    struct Slot {
        std::unique_ptr<Chunk> chunk;   // null while generating
        bool generating = false;
        bool meshDirty = false;
        bool meshInFlight = false;
        bool hasGeometry = false;
        bool changed = false;           // Edited since it was loaded/saved (needs saving)
        std::uint32_t meshedRevision = 0;
        std::size_t quads = 0;
    };
    struct GeneratedResult {
        std::unique_ptr<Chunk> chunk;
        double ms = 0.0;
    };
    struct MeshResult {
        ChunkCoord coord{};
        std::uint32_t revision = 0;
        ChunkMeshData mesh;
        double ms = 0.0;
    };

    void runJob(std::function<void()> job);
    void rebuildWantedList();
    void scheduleGeneration();
    void integrateGenerated();
    void scheduleMeshing();
    void integrateMeshes();
    void unloadFarChunks();
    void requeueUnmeshedInRange();
    void markDirtyAround(const BlockPos& p);
    void markNeighboursDirty(const ChunkCoord& c);
    bool neighboursReady(const ChunkCoord& c) const;
    void copyPadded(const ChunkCoord& c, std::vector<BlockId>& out) const;
    bool inMeshRange(const ChunkCoord& c) const;
    bool inGenerateRange(const ChunkCoord& c) const;
    void queueMeshUpdate(ChunkMeshUpdate update);
    void applyCommand(const VoxelCommand& cmd);

    std::shared_ptr<const BlockRegistry> m_registry;
    std::unique_ptr<VoxelGenerator> m_generator;
    std::shared_ptr<ChunkStore> m_store;
    std::atomic<int> m_savesInFlight{0};
    VoxelMeshTable m_meshTable;
    VoxelWorldConfig m_config;
    JobSystem* m_jobs = nullptr;
    std::uint64_t m_instanceId = 0;

    std::unordered_map<ChunkCoord, Slot, ChunkCoordHash> m_slots;
    ChunkCoord m_center{};
    bool m_centerSet = false;
    bool m_wantedDirty = true;
    std::vector<ChunkCoord> m_wanted;       // Chunks to generate, nearest last (pop_back)
    std::vector<ChunkCoord> m_meshQueue;    // Dirty chunks waiting for a mesh job

    // Results from worker threads (guarded by m_resultMutex).
    mutable std::mutex m_resultMutex;
    std::vector<GeneratedResult> m_generated;
    std::vector<MeshResult> m_meshed;
    std::atomic<int> m_jobsInFlight{0};

    std::unordered_map<ChunkCoord, ChunkMeshUpdate, ChunkCoordHash> m_pendingUpdates;

    std::mutex m_commandMutex; // submit() may be called from a future network thread
    std::vector<VoxelCommand> m_commands;
    std::vector<VoxelEvent> m_events;

    std::uint64_t m_chunksGenerated = 0, m_chunksMeshed = 0;
    double m_generateMsTotal = 0.0, m_meshMsTotal = 0.0;
};

} // namespace sage
