#pragma once

// ChunkStore: the saved chunks of one world, in region files (ADR 0006, docs/saves.md).
//
//  * Only chunks a player CHANGED are stored; everything else is generated again from the
//    seed. A region file holds up to 16 x 16 x 16 chunks (256 m on each side):
//        <world folder>/regions/r.<X>.<Y>.<Z>.sgr
//  * Region file (little-endian):  "SGRF"  u32 version (1)  u32 entries (4096)
//        then 4096 x { u32 offset, u32 compressedSize, u32 rawSize }  (0 = no chunk)
//        then the zstd-compressed chunk payloads.
//  * Chunk payload v1:  u8 version  u16 paletteCount  { u8 nameLength, name }...  then the
//    PaletteStorage bytes (chunk.h). Block NAMES are stored, not ids, so adding, removing or
//    reordering block types in JSON never corrupts a save. Unknown names load as air (logged).
//  * Writing is crash-safe: a region is written to a .tmp file which then replaces the old
//    one, so an interrupted save leaves the previous version readable.
//  * Thread-safe: worker threads load chunks while another thread flushes.
//
// Headless (tests/test_world_saves.cpp).

#include "sage/voxel/voxel_types.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace sage {

class BlockRegistry;
class Chunk;

class ChunkStore {
public:
    static constexpr int kRegionChunks = 16;   // Chunks per region side
    static constexpr std::uint32_t kRegionVersion = 1;
    static constexpr std::uint8_t kChunkPayloadVersion = 1;

    explicit ChunkStore(std::filesystem::path worldFolder);

    const std::filesystem::path& folder() const { return m_folder; }

    // Chunk <-> payload bytes (uncompressed). decode() fills `chunk` and returns false (with
    // `error`) on malformed data, leaving the chunk unchanged.
    static void encode(const Chunk& chunk, const BlockRegistry& registry, std::vector<std::uint8_t>& out);
    static bool decode(const std::uint8_t* data, std::size_t size, const BlockRegistry& registry, Chunk& chunk,
                       std::string& error);

    // Fills `chunk` (whose coord() says which one) if it was saved. Checks staged chunks
    // first, then the region file. Safe from any thread.
    bool load(Chunk& chunk, const BlockRegistry& registry);
    // Remembers a chunk's payload until the next flush() (the chunk may be unloaded now).
    void stage(const ChunkCoord& coord, std::vector<std::uint8_t> payload);
    std::size_t stagedCount() const;
    // Writes every staged chunk into its region file. Returns false (with `error`) if a
    // region could not be written; those chunks stay staged for the next try.
    bool flush(std::string* error = nullptr);
    // Number of chunks saved on disk + staged (for tests and stats).
    std::size_t savedChunkCount();

    static ChunkCoord regionOf(const ChunkCoord& c);
    std::filesystem::path regionPath(const ChunkCoord& region) const;

private:
    struct Entry {
        std::uint32_t offset = 0, size = 0, rawSize = 0;
    };
    struct RegionIndex {
        bool loaded = false;
        std::vector<Entry> entries; // kRegionChunks^3, empty if the file doesn't exist
    };
    static int indexInRegion(const ChunkCoord& c);
    RegionIndex& indexFor(const ChunkCoord& region); // m_fileMutex held
    bool writeRegion(const ChunkCoord& region, const std::map<int, std::vector<std::uint8_t>>& replace,
                     std::string& error); // m_fileMutex held; payloads already compressed

    struct Staged {
        std::vector<std::uint8_t> payload;
        std::uint64_t serial = 0; // Lets flush() keep a chunk that was staged again meanwhile
    };

    std::filesystem::path m_folder;
    mutable std::mutex m_stageMutex; // m_staged, m_nextSerial
    std::mutex m_fileMutex;          // Region files and m_indices (readers and the writer)
    std::unordered_map<ChunkCoord, Staged, ChunkCoordHash> m_staged;
    std::uint64_t m_nextSerial = 1;
    std::unordered_map<ChunkCoord, RegionIndex, ChunkCoordHash> m_indices;
};

} // namespace sage
