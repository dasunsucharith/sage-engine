#include "sage/voxel/voxel_world.h"

#include "sage/core/job_system.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <thread>

namespace sage {

namespace {

std::atomic<std::uint64_t> g_nextInstanceId{1};

using Clock = std::chrono::steady_clock;
double msSince(Clock::time_point t0) { return std::chrono::duration<double, std::milli>(Clock::now() - t0).count(); }

int dist2(const ChunkCoord& a, const ChunkCoord& b) {
    const int dx = a.x - b.x, dz = a.z - b.z;
    return dx * dx + dz * dz;
}

} // namespace

VoxelWorld::VoxelWorld(std::shared_ptr<const BlockRegistry> registry, std::unique_ptr<VoxelGenerator> generator,
                       VoxelWorldConfig config, JobSystem* jobs)
    : m_registry(std::move(registry)), m_generator(std::move(generator)), m_config(config), m_jobs(jobs),
      m_instanceId(g_nextInstanceId.fetch_add(1)) {
    m_config.viewDistance = std::clamp(m_config.viewDistance, 1, 48);
    if (m_config.maxChunkY < m_config.minChunkY) std::swap(m_config.minChunkY, m_config.maxChunkY);
    m_meshTable = VoxelMeshTable::fromRegistry(*m_registry);
}

VoxelWorld::~VoxelWorld() {
    // Jobs capture `this`: never let one outlive the world.
    while (m_jobsInFlight.load() > 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    // Never lose a player's changes: whatever wasn't saved yet is written now.
    if (m_store) {
        for (auto& [c, slot] : m_slots) {
            if (!slot.changed || !slot.chunk) continue;
            std::vector<std::uint8_t> payload;
            ChunkStore::encode(*slot.chunk, *m_registry, payload);
            m_store->stage(c, std::move(payload));
        }
        m_store->flush();
    }
}

std::size_t VoxelWorld::saveChanges() {
    if (!m_store) return 0;
    std::size_t staged = 0;
    for (auto& [c, slot] : m_slots) {
        if (!slot.changed || !slot.chunk) continue;
        std::vector<std::uint8_t> payload;
        ChunkStore::encode(*slot.chunk, *m_registry, payload); // Cheap copy on this thread...
        m_store->stage(c, std::move(payload));
        slot.changed = false;
        ++staged;
    }
    if (m_store->stagedCount() == 0) return 0;
    m_savesInFlight.fetch_add(1);
    std::shared_ptr<ChunkStore> store = m_store;
    runJob([this, store]() { // ...compression and disk writes on a worker
        store->flush();
        m_savesInFlight.fetch_sub(1);
    });
    return staged;
}

void VoxelWorld::waitForSave() const {
    while (m_savesInFlight.load() > 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

std::size_t VoxelWorld::changedChunkCount() const {
    std::size_t n = 0;
    for (const auto& [c, slot] : m_slots) n += slot.changed ? 1 : 0;
    return n;
}

void VoxelWorld::runJob(std::function<void()> job) {
    m_jobsInFlight.fetch_add(1);
    auto wrapped = [this, job = std::move(job)]() {
        job();
        m_jobsInFlight.fetch_sub(1);
    };
    if (m_jobs) {
        m_jobs->submit(std::move(wrapped));
    } else {
        wrapped();
    }
}

// ---------------------------------------------------------------------------------------
// Blocks
// ---------------------------------------------------------------------------------------

const Chunk* VoxelWorld::chunk(const ChunkCoord& c) const {
    const auto it = m_slots.find(c);
    return (it == m_slots.end()) ? nullptr : it->second.chunk.get();
}

bool VoxelWorld::isChunkLoaded(const ChunkCoord& c) const { return chunk(c) != nullptr; }

BlockId VoxelWorld::getBlock(const BlockPos& p) const {
    const Chunk* ch = chunk(chunkOf(p));
    if (!ch) return kAirBlock;
    const BlockPos l = localOf(p);
    return ch->get(l.x, l.y, l.z);
}

bool VoxelWorld::isSolidForCollision(const BlockPos& p) const {
    const ChunkCoord c = chunkOf(p);
    if (c.y < m_config.minChunkY) return true;   // Bedrock: below the generated world
    if (c.y > m_config.maxChunkY) return false;  // Open sky above it
    const Chunk* ch = chunk(c);
    if (!ch) return true;
    const BlockPos l = localOf(p);
    return m_registry->isSolid(ch->get(l.x, l.y, l.z));
}

bool VoxelWorld::setBlock(const BlockPos& p, BlockId id) {
    const auto it = m_slots.find(chunkOf(p));
    if (it == m_slots.end() || !it->second.chunk || !m_registry->isValid(id)) return false;
    const BlockPos l = localOf(p);
    if (it->second.chunk->get(l.x, l.y, l.z) == id) return true;
    it->second.chunk->set(l.x, l.y, l.z, id);
    it->second.changed = true;
    markDirtyAround(p);
    return true;
}

void VoxelWorld::markDirtyAround(const BlockPos& p) {
    // Every chunk whose padded copy (chunk + 1-block border) contains this block must re-mesh:
    // its own chunk, plus up to 7 neighbours when the block sits on an edge or corner.
    const BlockPos l = localOf(p);
    const ChunkCoord c = chunkOf(p);
    const int rx[2] = {l.x == 0 ? -1 : 0, l.x == kChunkSize - 1 ? 1 : 0};
    const int ry[2] = {l.y == 0 ? -1 : 0, l.y == kChunkSize - 1 ? 1 : 0};
    const int rz[2] = {l.z == 0 ? -1 : 0, l.z == kChunkSize - 1 ? 1 : 0};
    for (int dy = std::min(ry[0], 0); dy <= std::max(ry[1], 0); ++dy) {
        for (int dz = std::min(rz[0], 0); dz <= std::max(rz[1], 0); ++dz) {
            for (int dx = std::min(rx[0], 0); dx <= std::max(rx[1], 0); ++dx) {
                const ChunkCoord n{c.x + dx, c.y + dy, c.z + dz};
                auto it = m_slots.find(n);
                if (it == m_slots.end() || !it->second.chunk) continue;
                if (!it->second.meshDirty) {
                    it->second.meshDirty = true;
                    m_meshQueue.push_back(n);
                }
            }
        }
    }
}

void VoxelWorld::markNeighboursDirty(const ChunkCoord& c) {
    for (int dy = -1; dy <= 1; ++dy)
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                const ChunkCoord n{c.x + dx, c.y + dy, c.z + dz};
                auto it = m_slots.find(n);
                if (it == m_slots.end() || !it->second.chunk || it->second.meshDirty) continue;
                it->second.meshDirty = true;
                m_meshQueue.push_back(n);
            }
}

// ---------------------------------------------------------------------------------------
// Streaming
// ---------------------------------------------------------------------------------------

bool VoxelWorld::inMeshRange(const ChunkCoord& c) const {
    const int r = m_config.viewDistance;
    return c.y >= m_config.minChunkY && c.y <= m_config.maxChunkY && dist2(c, m_center) <= r * r;
}

bool VoxelWorld::inGenerateRange(const ChunkCoord& c) const {
    // One extra ring (and layer) so every meshed chunk has all 26 neighbours. sqrt(2) covers
    // the diagonal neighbours of the outermost meshed ring.
    const float r = static_cast<float>(m_config.viewDistance) + 1.5f;
    return c.y >= m_config.minChunkY - 1 && c.y <= m_config.maxChunkY + 1 && static_cast<float>(dist2(c, m_center)) <= r * r;
}

void VoxelWorld::setStreamingCenter(float x, float y, float z) {
    const ChunkCoord c = chunkAtWorld(x, y, z);
    if (!m_centerSet || c.x != m_center.x || c.z != m_center.z) {
        m_center = {c.x, 0, c.z};
        m_centerSet = true;
        m_wantedDirty = true;
    }
}

void VoxelWorld::setViewDistance(int chunks) {
    chunks = std::clamp(chunks, 1, 48);
    if (chunks == m_config.viewDistance) return;
    m_config.viewDistance = chunks;
    m_wantedDirty = true; // Load/unload on the next update()
}

void VoxelWorld::rebuildWantedList() {
    m_wanted.clear();
    const int r = m_config.viewDistance + 2;
    for (int y = m_config.minChunkY - 1; y <= m_config.maxChunkY + 1; ++y)
        for (int z = m_center.z - r; z <= m_center.z + r; ++z)
            for (int x = m_center.x - r; x <= m_center.x + r; ++x) {
                const ChunkCoord c{x, y, z};
                if (inGenerateRange(c) && m_slots.find(c) == m_slots.end()) m_wanted.push_back(c);
            }
    // Nearest last, so pop_back() hands out the closest chunk first. Within one column the
    // layers near the surface (y around 0..2) come first.
    const ChunkCoord center = m_center;
    std::sort(m_wanted.begin(), m_wanted.end(), [center](const ChunkCoord& a, const ChunkCoord& b) {
        const int da = dist2(a, center) * 4 + std::abs(a.y - 1);
        const int db = dist2(b, center) * 4 + std::abs(b.y - 1);
        return da > db;
    });
    m_wantedDirty = false;
}

void VoxelWorld::scheduleGeneration() {
    const int maxInFlight = m_config.maxJobsInFlight > 0
                                ? m_config.maxJobsInFlight
                                : static_cast<int>((m_jobs ? m_jobs->threadCount() : 1u) * 3u);
    while (!m_wanted.empty() && m_jobsInFlight.load() < maxInFlight) {
        const ChunkCoord c = m_wanted.back();
        m_wanted.pop_back();
        if (m_slots.count(c) || !inGenerateRange(c)) continue;
        m_slots[c].generating = true;
        const VoxelGenerator* gen = m_generator.get();
        ChunkStore* store = m_store.get();
        runJob([this, c, gen, store]() {
            const auto t0 = Clock::now();
            auto ch = std::make_unique<Chunk>(c);
            // A chunk the player changed comes from the save; every other one from the seed.
            if (!store || !store->load(*ch, *m_registry)) gen->generate(*ch);
            ch->storage().compact();
            GeneratedResult r{std::move(ch), msSince(t0)};
            std::lock_guard<std::mutex> lock(m_resultMutex);
            m_generated.push_back(std::move(r));
        });
    }
}

void VoxelWorld::integrateGenerated() {
    std::vector<GeneratedResult> done;
    {
        std::lock_guard<std::mutex> lock(m_resultMutex);
        done.swap(m_generated);
    }
    for (GeneratedResult& r : done) {
        const ChunkCoord c = r.chunk->coord();
        auto it = m_slots.find(c);
        if (it == m_slots.end() || !it->second.generating) continue; // Unloaded while generating
        it->second.generating = false;
        it->second.chunk = std::move(r.chunk);
        ++m_chunksGenerated;
        m_generateMsTotal += r.ms;
        markNeighboursDirty(c); // Its neighbours' borders (and AO) may change
    }
}

bool VoxelWorld::neighboursReady(const ChunkCoord& c) const {
    for (int dy = -1; dy <= 1; ++dy)
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                if (!chunk({c.x + dx, c.y + dy, c.z + dz})) return false;
            }
    return true;
}

void VoxelWorld::copyPadded(const ChunkCoord& c, std::vector<BlockId>& out) const {
    out.assign(static_cast<std::size_t>(kPaddedVolume), kAirBlock);
    const Chunk* n[3][3][3];
    for (int dy = -1; dy <= 1; ++dy)
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) n[dy + 1][dz + 1][dx + 1] = chunk({c.x + dx, c.y + dy, c.z + dz});

    for (int y = -1; y <= kChunkSize; ++y) {
        const int cy = (y < 0) ? 0 : (y >= kChunkSize ? 2 : 1);
        const int ly = (y < 0) ? kChunkSize - 1 : (y >= kChunkSize ? 0 : y);
        for (int z = -1; z <= kChunkSize; ++z) {
            const int cz = (z < 0) ? 0 : (z >= kChunkSize ? 2 : 1);
            const int lz = (z < 0) ? kChunkSize - 1 : (z >= kChunkSize ? 0 : z);
            for (int cx = 0; cx < 3; ++cx) {
                const Chunk* src = n[cy][cz][cx];
                if (!src) continue;
                const int xFrom = (cx == 0) ? -1 : (cx == 1 ? 0 : kChunkSize);
                const int xTo = (cx == 0) ? -1 : (cx == 1 ? kChunkSize - 1 : kChunkSize);
                if (src->storage().isUniform()) {
                    const BlockId id = src->storage().palette()[0];
                    if (id == kAirBlock) continue;
                    for (int x = xFrom; x <= xTo; ++x) out[static_cast<std::size_t>(paddedIndex(x, y, z))] = id;
                    continue;
                }
                for (int x = xFrom; x <= xTo; ++x) {
                    const int lx = (x < 0) ? kChunkSize - 1 : (x >= kChunkSize ? 0 : x);
                    out[static_cast<std::size_t>(paddedIndex(x, y, z))] = src->get(lx, ly, lz);
                }
            }
        }
    }
}

void VoxelWorld::queueMeshUpdate(ChunkMeshUpdate update) {
    const ChunkCoord c = update.coord;
    m_pendingUpdates[c] = std::move(update); // A newer mesh replaces one the renderer hasn't taken yet
}

void VoxelWorld::scheduleMeshing() {
    if (m_meshQueue.empty()) return;
    // Nearest chunks first: they matter most to the player.
    const ChunkCoord center = m_center;
    std::sort(m_meshQueue.begin(), m_meshQueue.end(), [center](const ChunkCoord& a, const ChunkCoord& b) {
        return dist2(a, center) > dist2(b, center);
    });
    const int maxInFlight = m_config.maxJobsInFlight > 0
                                ? m_config.maxJobsInFlight
                                : static_cast<int>((m_jobs ? m_jobs->threadCount() : 1u) * 3u);
    const auto t0 = Clock::now();
    std::vector<ChunkCoord> keep;
    while (!m_meshQueue.empty()) {
        if (m_jobsInFlight.load() >= maxInFlight || msSince(t0) > static_cast<double>(m_config.mainThreadBudgetMs)) break;
        const ChunkCoord c = m_meshQueue.back();
        m_meshQueue.pop_back();
        auto it = m_slots.find(c);
        if (it == m_slots.end() || !it->second.chunk || !it->second.meshDirty) continue;
        Slot& slot = it->second;
        if (!inMeshRange(c)) {
            slot.meshDirty = false; // Padding-only chunk: never drawn
            continue;
        }
        if (slot.meshInFlight || !neighboursReady(c)) {
            keep.push_back(c); // Try again later (still dirty)
            continue;
        }
        slot.meshDirty = false;
        const std::uint32_t revision = slot.chunk->revision();

        // Cheap cases that need no mesh job.
        bool trivial = slot.chunk->isEmpty();
        if (!trivial && slot.chunk->storage().isUniform() && m_registry->isOpaque(slot.chunk->storage().palette()[0])) {
            trivial = true; // Solid, opaque chunk: only visible if a face neighbour lets light in
            static constexpr int kFaces[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
            for (const auto& f : kFaces) {
                const Chunk* n = chunk({c.x + f[0], c.y + f[1], c.z + f[2]});
                if (!n || !n->storage().isUniform() || !m_registry->isOpaque(n->storage().palette()[0])) {
                    trivial = false;
                    break;
                }
            }
        }
        if (trivial) {
            slot.meshedRevision = revision;
            if (slot.hasGeometry) {
                slot.hasGeometry = false;
                slot.quads = 0;
                queueMeshUpdate({c, true, {}});
            }
            continue;
        }

        slot.meshInFlight = true;
        auto padded = std::make_shared<std::vector<BlockId>>();
        copyPadded(c, *padded);
        const VoxelMeshTable* table = &m_meshTable;
        runJob([this, c, revision, padded, table]() {
            const auto tm = Clock::now();
            MeshResult r;
            r.coord = c;
            r.revision = revision;
            buildChunkMesh(*padded, *table, r.mesh);
            r.ms = msSince(tm);
            std::lock_guard<std::mutex> lock(m_resultMutex);
            m_meshed.push_back(std::move(r));
        });
    }
    m_meshQueue.insert(m_meshQueue.end(), keep.begin(), keep.end());
}

void VoxelWorld::integrateMeshes() {
    std::vector<MeshResult> done;
    {
        std::lock_guard<std::mutex> lock(m_resultMutex);
        done.swap(m_meshed);
    }
    for (MeshResult& r : done) {
        auto it = m_slots.find(r.coord);
        if (it == m_slots.end() || !it->second.chunk) continue; // Unloaded meanwhile
        Slot& slot = it->second;
        slot.meshInFlight = false;
        ++m_chunksMeshed;
        m_meshMsTotal += r.ms;
        if (r.revision != slot.chunk->revision()) {
            // Edited while the job ran: this mesh is already out of date.
            if (!slot.meshDirty) {
                slot.meshDirty = true;
                m_meshQueue.push_back(r.coord);
            }
            continue;
        }
        slot.meshedRevision = r.revision;
        slot.quads = r.mesh.quadCount;
        const bool hasGeometry = r.mesh.quadCount > 0;
        if (hasGeometry || slot.hasGeometry) queueMeshUpdate({r.coord, !hasGeometry, std::move(r.mesh)});
        slot.hasGeometry = hasGeometry;
    }
}

void VoxelWorld::unloadFarChunks() {
    // Hysteresis: chunks unload 2 rings further out than they load, so walking back and
    // forth across a chunk border doesn't regenerate the same chunks over and over.
    const float r = static_cast<float>(m_config.viewDistance) + 3.5f;
    for (auto it = m_slots.begin(); it != m_slots.end();) {
        const ChunkCoord c = it->first;
        if (static_cast<float>(dist2(c, m_center)) > r * r && !it->second.meshInFlight) {
            if (it->second.hasGeometry) queueMeshUpdate({c, true, {}});
            if (it->second.changed && it->second.chunk && m_store) {
                // Keep the player's changes: staged now, written by the next saveChanges().
                std::vector<std::uint8_t> payload;
                ChunkStore::encode(*it->second.chunk, *m_registry, payload);
                m_store->stage(c, std::move(payload));
            }
            it = m_slots.erase(it); // A generation job still running for it is dropped on arrival
        } else {
            ++it;
        }
    }
}

void VoxelWorld::requeueUnmeshedInRange() {
    // Chunks in the outer ring are generated but not meshed (they only provide borders).
    // When the centre moves they may come into view with all neighbours already loaded, so
    // no neighbour arrival would ever mark them dirty: queue every such chunk here.
    for (auto& [c, slot] : m_slots) {
        if (!slot.chunk || slot.meshDirty || slot.meshInFlight) continue;
        if (slot.meshedRevision == slot.chunk->revision() || !inMeshRange(c)) continue;
        slot.meshDirty = true;
        m_meshQueue.push_back(c);
    }
}

void VoxelWorld::update() {
    if (!m_centerSet) setStreamingCenter(0.0f, 0.0f, 0.0f);
    integrateGenerated();
    integrateMeshes();
    if (m_wantedDirty) {
        unloadFarChunks();
        rebuildWantedList();
        requeueUnmeshedInRange();
    }
    scheduleGeneration();
    scheduleMeshing();
}

bool VoxelWorld::finishLoading(double timeoutSeconds) {
    const auto t0 = Clock::now();
    for (;;) {
        update();
        bool resultsWaiting = false;
        {
            std::lock_guard<std::mutex> lock(m_resultMutex);
            resultsWaiting = !m_generated.empty() || !m_meshed.empty();
        }
        const bool idle = m_wanted.empty() && m_jobsInFlight.load() == 0 && !resultsWaiting;
        bool anyDirty = false;
        for (const ChunkCoord& c : m_meshQueue) {
            auto it = m_slots.find(c);
            if (it != m_slots.end() && it->second.meshDirty && inMeshRange(c)) {
                anyDirty = true;
                break;
            }
        }
        if (idle && !anyDirty) return true;
        if (msSince(t0) > timeoutSeconds * 1000.0) return false;
        if (m_jobs) std::this_thread::sleep_for(std::chrono::microseconds(500));
    }
}

bool VoxelWorld::isAreaReady(float x, float y, float z) const {
    const ChunkCoord c = chunkAtWorld(x, y, z);
    return neighboursReady(c);
}

std::vector<ChunkMeshUpdate> VoxelWorld::takeMeshUpdates() {
    std::vector<ChunkMeshUpdate> out;
    out.reserve(m_pendingUpdates.size());
    for (auto& [c, u] : m_pendingUpdates) out.push_back(std::move(u));
    m_pendingUpdates.clear();
    return out;
}

// ---------------------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------------------

void VoxelWorld::submit(const VoxelCommand& command) {
    std::lock_guard<std::mutex> lock(m_commandMutex);
    m_commands.push_back(command);
}

void VoxelWorld::processCommands() {
    std::vector<VoxelCommand> cmds;
    {
        std::lock_guard<std::mutex> lock(m_commandMutex);
        cmds.swap(m_commands);
    }
    for (const VoxelCommand& c : cmds) applyCommand(c);
}

void VoxelWorld::applyCommand(const VoxelCommand& cmd) {
    VoxelEvent ev;
    ev.pos = cmd.pos;
    ev.requestId = cmd.requestId;
    const auto reject = [&](const char* code, const std::string& why) {
        ev.type = VoxelEvent::Type::Rejected;
        ev.reasonCode = code;
        ev.reason = why;
        m_events.push_back(ev);
    };
    if (!isChunkLoaded(chunkOf(cmd.pos))) return reject("not_loaded", "that part of the world isn't loaded");
    const BlockId current = getBlock(cmd.pos);
    ev.oldBlock = current;
    if (cmd.hasActor) {
        const float cx = (static_cast<float>(cmd.pos.x) + 0.5f) * kBlockSize - cmd.eyeX;
        const float cy = (static_cast<float>(cmd.pos.y) + 0.5f) * kBlockSize - cmd.eyeY;
        const float cz = (static_cast<float>(cmd.pos.z) + 0.5f) * kBlockSize - cmd.eyeZ;
        if (cx * cx + cy * cy + cz * cz > m_config.maxReach * m_config.maxReach) return reject("out_of_reach", "out of reach");
    }
    if (cmd.type == VoxelCommand::Type::Break) {
        if (current == kAirBlock) return reject("no_block", "there is no block there");
        setBlock(cmd.pos, kAirBlock);
        ev.newBlock = kAirBlock;
    } else {
        if (cmd.block == kAirBlock || !m_registry->isValid(cmd.block)) return reject("unknown_block", "unknown block type");
        if (m_registry->isSolid(current)) return reject("occupied", "that space is already filled");
        if (cmd.hasActor && m_registry->isSolid(cmd.block) && cmd.halfWidth > 0.0f) {
            const float bx0 = static_cast<float>(cmd.pos.x) * kBlockSize, bx1 = bx0 + kBlockSize;
            const float by0 = static_cast<float>(cmd.pos.y) * kBlockSize, by1 = by0 + kBlockSize;
            const float bz0 = static_cast<float>(cmd.pos.z) * kBlockSize, bz1 = bz0 + kBlockSize;
            const bool overlap = cmd.feetX + cmd.halfWidth > bx0 && cmd.feetX - cmd.halfWidth < bx1 &&
                                 cmd.feetY + cmd.height > by0 && cmd.feetY < by1 &&
                                 cmd.feetZ + cmd.halfWidth > bz0 && cmd.feetZ - cmd.halfWidth < bz1;
            if (overlap) return reject("player_inside", "you are standing there");
        }
        setBlock(cmd.pos, cmd.block);
        ev.newBlock = cmd.block;
    }
    ev.type = VoxelEvent::Type::BlockChanged;
    m_events.push_back(ev);
}

std::vector<VoxelEvent> VoxelWorld::drainEvents() {
    std::vector<VoxelEvent> out;
    out.swap(m_events);
    return out;
}

// ---------------------------------------------------------------------------------------
// Queries
// ---------------------------------------------------------------------------------------

VoxelRayHit VoxelWorld::raycast(float ox, float oy, float oz, float dx, float dy, float dz, float maxDistance) const {
    VoxelRayHit hit;
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len < 1e-6f || maxDistance <= 0.0f) return hit;
    dx /= len;
    dy /= len;
    dz /= len;
    // Walk the grid one block boundary at a time (Amanatides & Woo DDA), in block units.
    const float o[3] = {ox * kBlocksPerMetre, oy * kBlocksPerMetre, oz * kBlocksPerMetre};
    const float d[3] = {dx, dy, dz};
    int cell[3] = {static_cast<int>(std::floor(o[0])), static_cast<int>(std::floor(o[1])), static_cast<int>(std::floor(o[2]))};
    int step[3];
    float tMax[3];
    float tDelta[3];
    for (int i = 0; i < 3; ++i) {
        if (d[i] > 0.0f) {
            step[i] = 1;
            tDelta[i] = 1.0f / d[i];
            tMax[i] = (static_cast<float>(cell[i]) + 1.0f - o[i]) / d[i];
        } else if (d[i] < 0.0f) {
            step[i] = -1;
            tDelta[i] = -1.0f / d[i];
            tMax[i] = (o[i] - static_cast<float>(cell[i])) / -d[i];
        } else {
            step[i] = 0;
            tDelta[i] = 1e30f;
            tMax[i] = 1e30f;
        }
    }
    const float maxT = maxDistance * kBlocksPerMetre;
    float t = 0.0f;
    int lastAxis = -1;
    for (int guard = 0; guard < 4096 && t <= maxT; ++guard) {
        const BlockPos p{cell[0], cell[1], cell[2]};
        if (!isChunkLoaded(chunkOf(p))) return hit; // Unknown terrain: no hit
        const BlockId id = getBlock(p);
        if (id != kAirBlock && m_registry->isSolid(id) && lastAxis >= 0) {
            hit.hit = true;
            hit.block = p;
            hit.id = id;
            hit.distance = t * kBlockSize;
            hit.normal[lastAxis] = -step[lastAxis];
            hit.adjacent = {p.x + hit.normal[0], p.y + hit.normal[1], p.z + hit.normal[2]};
            return hit;
        }
        if (id != kAirBlock && m_registry->isSolid(id) && lastAxis < 0) {
            // Started inside a block: report it with an upward normal.
            hit.hit = true;
            hit.block = p;
            hit.id = id;
            hit.normal[1] = 1;
            hit.adjacent = {p.x, p.y + 1, p.z};
            return hit;
        }
        const int axis = (tMax[0] < tMax[1]) ? (tMax[0] < tMax[2] ? 0 : 2) : (tMax[1] < tMax[2] ? 1 : 2);
        t = tMax[axis];
        tMax[axis] += tDelta[axis];
        cell[axis] += step[axis];
        lastAxis = axis;
    }
    return hit;
}

bool VoxelWorld::boxOverlapsSolid(float minX, float minY, float minZ, float maxX, float maxY, float maxZ) const {
    constexpr float kEps = 1e-4f;
    const int x0 = static_cast<int>(std::floor(minX * kBlocksPerMetre + kEps));
    const int y0 = static_cast<int>(std::floor(minY * kBlocksPerMetre + kEps));
    const int z0 = static_cast<int>(std::floor(minZ * kBlocksPerMetre + kEps));
    const int x1 = static_cast<int>(std::floor(maxX * kBlocksPerMetre - kEps));
    const int y1 = static_cast<int>(std::floor(maxY * kBlocksPerMetre - kEps));
    const int z1 = static_cast<int>(std::floor(maxZ * kBlocksPerMetre - kEps));
    for (int y = y0; y <= y1; ++y)
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x)
                if (isSolidForCollision({x, y, z})) return true;
    return false;
}

VoxelMoveResult VoxelWorld::moveBox(float x, float y, float z, float hw, float height, float dx, float dy, float dz,
                                    float stepHeight) const {
    struct Box {
        float x, y, z;
    };
    const auto overlaps = [&](const Box& b) {
        return boxOverlapsSolid(b.x - hw, b.y, b.z - hw, b.x + hw, b.y + height, b.z + hw);
    };
    // Moves along one axis in steps shorter than a block (so fast falls can't tunnel), and
    // stops flush against the first solid block. Returns true if blocked.
    const auto sweep = [&](Box& b, int axis, float amount) -> bool {
        constexpr float kMaxStep = 0.2f;
        const int steps = std::max(1, static_cast<int>(std::ceil(std::fabs(amount) / kMaxStep)));
        const float inc = amount / static_cast<float>(steps);
        for (int i = 0; i < steps; ++i) {
            Box next = b;
            (axis == 0 ? next.x : axis == 1 ? next.y : next.z) += inc;
            if (!overlaps(next)) {
                b = next;
                continue;
            }
            // Snap flush to the block boundary in the direction of travel.
            float& coord = (axis == 0 ? next.x : axis == 1 ? next.y : next.z);
            const float lo = (axis == 1) ? 0.0f : hw;      // Box extent below/behind the coordinate
            const float hi = (axis == 1) ? height : hw;    // ...and above/ahead of it
            constexpr float kSkin = 1e-3f;
            if (inc > 0.0f) {
                const float face = std::floor((coord + hi) * kBlocksPerMetre) * kBlockSize;
                coord = face - hi - kSkin;
            } else {
                const float face = (std::floor((coord - lo) * kBlocksPerMetre) + 1.0f) * kBlockSize;
                coord = face + lo + kSkin;
            }
            if (!overlaps(next)) b = next; // Otherwise stay where we were (already touching)
            return true;
        }
        return false;
    };
    const auto grounded = [&](const Box& b) {
        return boxOverlapsSolid(b.x - hw, b.y - 0.02f, b.z - hw, b.x + hw, b.y, b.z + hw);
    };

    VoxelMoveResult res;
    Box start{x, y, z};
    const bool wasGrounded = grounded(start) && dy <= 0.0f;

    // Attempt 1: vertical, then X, then Z.
    Box a = start;
    const bool hitY = sweep(a, 1, dy);
    const bool hitX = sweep(a, 0, dx);
    const bool hitZ = sweep(a, 2, dz);
    res.x = a.x;
    res.y = a.y;
    res.z = a.z;
    res.hitX = hitX;
    res.hitZ = hitZ;
    res.hitFloor = hitY && dy < 0.0f;
    res.hitCeiling = hitY && dy > 0.0f;

    // Attempt 2 (auto step-up): if a grounded box bumped into a ledge, try lifting it first.
    if ((hitX || hitZ) && stepHeight > 0.0f && (wasGrounded || res.hitFloor)) {
        Box b = start;
        sweep(b, 1, std::max(dy, 0.0f));
        const float liftedFrom = b.y;
        sweep(b, 1, stepHeight);
        const bool bx = sweep(b, 0, dx);
        const bool bz = sweep(b, 2, dz);
        sweep(b, 1, -(b.y - liftedFrom) - 0.01f); // Settle back down onto the step
        const float movedA = (a.x - x) * (a.x - x) + (a.z - z) * (a.z - z);
        const float movedB = (b.x - x) * (b.x - x) + (b.z - z) * (b.z - z);
        if (movedB > movedA + 1e-6f && b.y - y <= stepHeight + 0.02f) {
            res.x = b.x;
            res.y = b.y;
            res.z = b.z;
            res.hitX = bx;
            res.hitZ = bz;
            res.hitFloor = true;
            res.hitCeiling = false;
            res.stepped = b.y > y + 1e-3f;
        }
    }
    res.onGround = grounded({res.x, res.y, res.z});
    return res;
}

float VoxelWorld::surfaceY(float x, float z) const {
    const BlockPos col = blockAtWorld(x, 0.0f, z);
    const int top = (m_config.maxChunkY + 1) * kChunkSize - 1;
    const int bottom = m_config.minChunkY * kChunkSize;
    bool anyLoaded = false;
    for (int by = top; by >= bottom; --by) {
        const BlockPos p{col.x, by, col.z};
        const ChunkCoord c = chunkOf(p);
        const Chunk* ch = chunk(c);
        if (!ch) {
            continue;
        }
        anyLoaded = true;
        if (ch->isEmpty()) {
            by = c.y * kChunkSize; // Skip the rest of an empty chunk
            continue;
        }
        const BlockPos l = localOf(p);
        if (m_registry->isSolid(ch->get(l.x, l.y, l.z))) return static_cast<float>(by + 1) * kBlockSize;
    }
    if (!anyLoaded) return static_cast<float>(m_generator->surfaceHeight(col.x, col.z) + 1) * kBlockSize;
    return static_cast<float>(bottom) * kBlockSize;
}

bool VoxelWorld::chunkHasMesh(const ChunkCoord& c) const {
    const auto it = m_slots.find(c);
    return it != m_slots.end() && it->second.chunk && it->second.hasGeometry;
}

VoxelStats VoxelWorld::stats() const {
    VoxelStats s;
    for (const auto& [c, slot] : m_slots) {
        if (!slot.chunk) continue;
        ++s.loadedChunks;
        s.memoryBytes += slot.chunk->storage().memoryBytes();
        if (slot.hasGeometry) {
            ++s.meshedChunks;
            s.totalQuads += slot.quads;
        }
    }
    s.pendingJobs = static_cast<std::size_t>(std::max(0, m_jobsInFlight.load()));
    s.queuedForGeneration = m_wanted.size();
    s.queuedForMeshing = m_meshQueue.size();
    s.chunksGenerated = m_chunksGenerated;
    s.chunksMeshed = m_chunksMeshed;
    s.avgGenerateMs = m_chunksGenerated ? m_generateMsTotal / static_cast<double>(m_chunksGenerated) : 0.0;
    s.avgMeshMs = m_chunksMeshed ? m_meshMsTotal / static_cast<double>(m_chunksMeshed) : 0.0;
    return s;
}

} // namespace sage
