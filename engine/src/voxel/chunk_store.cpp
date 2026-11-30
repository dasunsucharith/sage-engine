#include "sage/voxel/chunk_store.h"

#include "sage/voxel/block_registry.h"
#include "sage/voxel/chunk.h"

#include <zstd.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iostream>
#include <set>
#include <tuple>

namespace fs = std::filesystem;

namespace sage {

namespace {

constexpr char kMagic[4] = {'S', 'G', 'R', 'F'};
constexpr int kEntries = ChunkStore::kRegionChunks * ChunkStore::kRegionChunks * ChunkStore::kRegionChunks;
constexpr std::size_t kHeaderBytes = 12;
constexpr std::size_t kTableBytes = static_cast<std::size_t>(kEntries) * 12;
constexpr int kZstdLevel = 3; // Fast, and ~10x smaller than raw palette data for terrain

// "r.-1.0.3.sgr" -> (-1, 0, 3)
bool parseRegionName(const std::string& name, int& x, int& y, int& z) {
    if (name.size() < 10 || name.rfind("r.", 0) != 0 || name.substr(name.size() - 4) != ".sgr") return false;
    const std::string mid = name.substr(2, name.size() - 6);
    int v[3] = {0, 0, 0};
    std::size_t start = 0;
    for (int i = 0; i < 3; ++i) {
        const std::size_t dot = (i < 2) ? mid.find('.', start) : mid.size();
        if (dot == std::string::npos || dot == start) return false;
        try {
            std::size_t used = 0;
            v[i] = std::stoi(mid.substr(start, dot - start), &used);
            if (used != dot - start) return false;
        } catch (...) {
            return false;
        }
        start = dot + 1;
    }
    x = v[0];
    y = v[1];
    z = v[2];
    return true;
}

void putU16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xff));
    out.push_back(static_cast<std::uint8_t>(v >> 8));
}
void putU32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>((v >> (8 * i)) & 0xff));
}
std::uint32_t getU32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

bool compress(const std::vector<std::uint8_t>& raw, std::vector<std::uint8_t>& out) {
    out.resize(ZSTD_compressBound(raw.size()));
    const std::size_t n = ZSTD_compress(out.data(), out.size(), raw.data(), raw.size(), kZstdLevel);
    if (ZSTD_isError(n)) return false;
    out.resize(n);
    return true;
}

} // namespace

ChunkStore::ChunkStore(fs::path worldFolder) : m_folder(std::move(worldFolder)) {}

ChunkCoord ChunkStore::regionOf(const ChunkCoord& c) {
    return {floorDiv(c.x, kRegionChunks), floorDiv(c.y, kRegionChunks), floorDiv(c.z, kRegionChunks)};
}

int ChunkStore::indexInRegion(const ChunkCoord& c) {
    const int x = c.x - floorDiv(c.x, kRegionChunks) * kRegionChunks;
    const int y = c.y - floorDiv(c.y, kRegionChunks) * kRegionChunks;
    const int z = c.z - floorDiv(c.z, kRegionChunks) * kRegionChunks;
    return (y * kRegionChunks + z) * kRegionChunks + x;
}

fs::path ChunkStore::regionPath(const ChunkCoord& r) const {
    return m_folder / "regions" /
           ("r." + std::to_string(r.x) + "." + std::to_string(r.y) + "." + std::to_string(r.z) + ".sgr");
}

// ---------------------------------------------------------------------------------------
// Chunk payload
// ---------------------------------------------------------------------------------------

void ChunkStore::encode(const Chunk& chunk, const BlockRegistry& registry, std::vector<std::uint8_t>& out) {
    PaletteStorage storage = chunk.storage();
    storage.compact();
    out.clear();
    out.push_back(kChunkPayloadVersion);
    const auto& palette = storage.palette();
    putU16(out, static_cast<std::uint16_t>(palette.size()));
    for (BlockId id : palette) {
        const std::string& name = registry.get(id).name;
        const std::size_t len = std::min<std::size_t>(name.size(), 255);
        out.push_back(static_cast<std::uint8_t>(len));
        out.insert(out.end(), name.begin(), name.begin() + static_cast<std::ptrdiff_t>(len));
    }
    storage.serialize(out);
}

bool ChunkStore::decode(const std::uint8_t* data, std::size_t size, const BlockRegistry& registry, Chunk& chunk,
                        std::string& error) {
    std::size_t pos = 0;
    if (size < 3 || data[0] != kChunkPayloadVersion) {
        error = "unknown chunk format version";
        return false;
    }
    pos = 1;
    const std::size_t count = static_cast<std::size_t>(data[1]) | (static_cast<std::size_t>(data[2]) << 8);
    pos = 3;
    std::vector<std::string> names;
    names.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (pos >= size) {
            error = "palette names cut short";
            return false;
        }
        const std::size_t len = data[pos++];
        if (pos + len > size) {
            error = "palette names cut short";
            return false;
        }
        names.emplace_back(reinterpret_cast<const char*>(data + pos), len);
        pos += len;
    }
    PaletteStorage storage;
    std::size_t consumed = 0;
    if (!storage.deserialize(data + pos, size - pos, consumed) || storage.palette().size() != count) {
        error = "block data is damaged";
        return false;
    }
    std::vector<BlockId> ids;
    ids.reserve(count);
    for (const std::string& name : names) {
        if (registry.has(name)) {
            ids.push_back(registry.idOf(name));
        } else {
            std::cerr << "[SAGE][Saves] Chunk " << chunk.coord().x << "," << chunk.coord().y << "," << chunk.coord().z
                      << " uses block \"" << name << "\", which no longer exists: loading it as air\n";
            ids.push_back(kAirBlock);
        }
    }
    storage.remapPalette(ids);
    storage.compact();
    chunk.storage() = std::move(storage);
    return true;
}

// ---------------------------------------------------------------------------------------
// Staging and loading
// ---------------------------------------------------------------------------------------

void ChunkStore::stage(const ChunkCoord& coord, std::vector<std::uint8_t> payload) {
    std::lock_guard<std::mutex> lock(m_stageMutex);
    Staged& s = m_staged[coord];
    s.payload = std::move(payload);
    s.serial = m_nextSerial++;
}

std::size_t ChunkStore::stagedCount() const {
    std::lock_guard<std::mutex> lock(m_stageMutex);
    return m_staged.size();
}

ChunkStore::RegionIndex& ChunkStore::indexFor(const ChunkCoord& region) {
    RegionIndex& idx = m_indices[region];
    if (idx.loaded) return idx;
    idx.loaded = true;
    idx.entries.clear();
    const fs::path path = regionPath(region);
    std::ifstream in(path, std::ios::binary);
    if (!in) return idx; // No file: nothing saved in this region yet
    std::vector<std::uint8_t> head(kHeaderBytes + kTableBytes);
    in.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
    if (in.gcount() != static_cast<std::streamsize>(head.size()) || std::memcmp(head.data(), kMagic, 4) != 0 ||
        getU32(head.data() + 4) != kRegionVersion || getU32(head.data() + 8) != static_cast<std::uint32_t>(kEntries)) {
        std::cerr << "[SAGE][Saves] " << path.string()
                  << " is not a readable SAGE region file (damaged or from a newer version); its chunks will be generated again\n";
        return idx;
    }
    idx.entries.resize(kEntries);
    for (int i = 0; i < kEntries; ++i) {
        const std::uint8_t* e = head.data() + kHeaderBytes + static_cast<std::size_t>(i) * 12;
        idx.entries[static_cast<std::size_t>(i)] = {getU32(e), getU32(e + 4), getU32(e + 8)};
    }
    return idx;
}

bool ChunkStore::load(Chunk& chunk, const BlockRegistry& registry) {
    const ChunkCoord c = chunk.coord();
    std::vector<std::uint8_t> raw;
    {
        std::lock_guard<std::mutex> lock(m_stageMutex);
        const auto it = m_staged.find(c);
        if (it != m_staged.end()) raw = it->second.payload;
    }
    if (raw.empty()) {
        std::vector<std::uint8_t> packed;
        Entry entry;
        const ChunkCoord region = regionOf(c);
        {
            std::lock_guard<std::mutex> lock(m_fileMutex);
            RegionIndex& idx = indexFor(region);
            if (idx.entries.empty()) return false;
            entry = idx.entries[static_cast<std::size_t>(indexInRegion(c))];
            if (entry.size == 0) return false;
            std::ifstream in(regionPath(region), std::ios::binary);
            packed.resize(entry.size);
            in.seekg(entry.offset);
            in.read(reinterpret_cast<char*>(packed.data()), static_cast<std::streamsize>(entry.size));
            if (in.gcount() != static_cast<std::streamsize>(entry.size)) packed.clear();
        }
        raw.resize(entry.rawSize);
        const std::size_t n =
            packed.empty() ? 0 : ZSTD_decompress(raw.data(), raw.size(), packed.data(), packed.size());
        if (packed.empty() || ZSTD_isError(n) || n != entry.rawSize) {
            std::cerr << "[SAGE][Saves] Chunk " << c.x << "," << c.y << "," << c.z << " in "
                      << regionPath(region).string() << " is damaged; generating it again\n";
            return false;
        }
    }
    std::string error;
    if (!decode(raw.data(), raw.size(), registry, chunk, error)) {
        std::cerr << "[SAGE][Saves] Chunk " << c.x << "," << c.y << "," << c.z << ": " << error
                  << "; generating it again\n";
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------
// Writing
// ---------------------------------------------------------------------------------------

bool ChunkStore::writeRegion(const ChunkCoord& region, const std::map<int, std::vector<std::uint8_t>>& replace,
                             std::string& error) {
    const fs::path path = regionPath(region);
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);

    // Gather every chunk the region will hold: the old ones (still compressed) plus the new.
    std::vector<std::vector<std::uint8_t>> blobs(kEntries);
    std::vector<std::uint32_t> rawSizes(kEntries, 0);
    RegionIndex& idx = indexFor(region);
    if (!idx.entries.empty()) {
        std::ifstream in(path, std::ios::binary);
        for (int i = 0; i < kEntries; ++i) {
            const Entry& e = idx.entries[static_cast<std::size_t>(i)];
            if (e.size == 0 || replace.count(i)) continue;
            std::vector<std::uint8_t>& b = blobs[static_cast<std::size_t>(i)];
            b.resize(e.size);
            in.seekg(e.offset);
            in.read(reinterpret_cast<char*>(b.data()), static_cast<std::streamsize>(e.size));
            if (in.gcount() != static_cast<std::streamsize>(e.size)) {
                b.clear(); // Damaged: drop this chunk rather than copy garbage
            } else {
                rawSizes[static_cast<std::size_t>(i)] = e.rawSize;
            }
        }
    }
    for (const auto& [i, raw] : replace) {
        if (!compress(raw, blobs[static_cast<std::size_t>(i)])) {
            error = "compression failed";
            return false;
        }
        rawSizes[static_cast<std::size_t>(i)] = static_cast<std::uint32_t>(raw.size());
    }

    std::vector<std::uint8_t> out;
    out.insert(out.end(), kMagic, kMagic + 4);
    putU32(out, kRegionVersion);
    putU32(out, static_cast<std::uint32_t>(kEntries));
    std::uint32_t offset = static_cast<std::uint32_t>(kHeaderBytes + kTableBytes);
    for (int i = 0; i < kEntries; ++i) {
        const auto& b = blobs[static_cast<std::size_t>(i)];
        putU32(out, b.empty() ? 0u : offset);
        putU32(out, static_cast<std::uint32_t>(b.size()));
        putU32(out, b.empty() ? 0u : rawSizes[static_cast<std::size_t>(i)]);
        offset += static_cast<std::uint32_t>(b.size());
    }
    for (const auto& b : blobs) out.insert(out.end(), b.begin(), b.end());

    fs::path tmp = path;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) {
            error = "cannot write " + tmp.string();
            return false;
        }
        f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
        if (!f) {
            error = "disk full or write error in " + tmp.string();
            return false;
        }
    }
    fs::rename(tmp, path, ec); // Replaces the old file in one step
    if (ec) {
        error = "cannot replace " + path.string() + ": " + ec.message();
        return false;
    }
    idx.loaded = false; // Read the new table next time
    return true;
}

bool ChunkStore::flush(std::string* errorOut) {
    std::unordered_map<ChunkCoord, Staged, ChunkCoordHash> batch;
    {
        std::lock_guard<std::mutex> lock(m_stageMutex);
        batch = m_staged; // Copy: loads keep seeing these until they are on disk
    }
    if (batch.empty()) return true;
    std::map<std::tuple<int, int, int>, std::map<int, std::vector<std::uint8_t>>> byRegion;
    for (const auto& [c, s] : batch) {
        const ChunkCoord r = regionOf(c);
        byRegion[{r.x, r.y, r.z}][indexInRegion(c)] = s.payload;
    }
    bool ok = true;
    std::set<std::tuple<int, int, int>> written;
    {
        std::lock_guard<std::mutex> lock(m_fileMutex);
        for (const auto& [key, chunks] : byRegion) {
            const ChunkCoord r{std::get<0>(key), std::get<1>(key), std::get<2>(key)};
            std::string error;
            if (writeRegion(r, chunks, error)) {
                written.insert(key);
            } else {
                ok = false;
                std::cerr << "[SAGE][Saves] Could not save region " << regionPath(r).string() << ": " << error << "\n";
                if (errorOut) *errorOut = error;
            }
        }
    }
    std::lock_guard<std::mutex> lock(m_stageMutex);
    for (const auto& [c, s] : batch) {
        const ChunkCoord r = regionOf(c);
        if (!written.count({r.x, r.y, r.z})) continue;
        const auto it = m_staged.find(c);
        if (it != m_staged.end() && it->second.serial == s.serial) m_staged.erase(it); // Not changed since
    }
    return ok;
}

std::size_t ChunkStore::savedChunkCount() {
    std::set<std::tuple<int, int, int>> chunks;
    {
        std::lock_guard<std::mutex> lock(m_stageMutex);
        for (const auto& [c, s] : m_staged) chunks.insert({c.x, c.y, c.z});
    }
    std::error_code ec;
    std::lock_guard<std::mutex> lock(m_fileMutex);
    for (const auto& entry : fs::directory_iterator(m_folder / "regions", ec)) {
        int rx = 0, ry = 0, rz = 0;
        if (!parseRegionName(entry.path().filename().string(), rx, ry, rz)) continue;
        const RegionIndex& idx = indexFor({rx, ry, rz});
        for (int i = 0; i < static_cast<int>(idx.entries.size()); ++i) {
            if (idx.entries[static_cast<std::size_t>(i)].size == 0) continue;
            const int x = i % kRegionChunks, z = (i / kRegionChunks) % kRegionChunks, y = i / (kRegionChunks * kRegionChunks);
            chunks.insert({rx * kRegionChunks + x, ry * kRegionChunks + y, rz * kRegionChunks + z});
        }
    }
    return chunks.size();
}

} // namespace sage
