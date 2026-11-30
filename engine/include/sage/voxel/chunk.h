#pragma once

// Chunk: 32 x 32 x 32 blocks (16 m cube) stored with a palette (ADR 0001).
//
// Instead of 2 bytes per block, a chunk keeps a small list of the block types it actually
// contains (the palette) and, per block, an index into that list packed into as few bits as
// possible: 0 bits when the whole chunk is one block type (all air, all stone), then 1, 2,
// 4, 8 or 16 bits as more types appear. A typical surface chunk with 5-10 block types uses
// 4 bits per block = 16 KB instead of 64 KB; an all-air chunk uses a few bytes.
//
// Chunks are plain data: no threads, no GPU. Serialization (serialize/deserialize) is the
// single format shared by saves and, later, networking (ADR 0003, ADR 0006).

#include "sage/voxel/voxel_types.h"

#include <cstdint>
#include <vector>

namespace sage {

class PaletteStorage {
public:
    explicit PaletteStorage(BlockId fill = kAirBlock);

    BlockId get(int index) const {
        if (m_bits == 0) return m_palette[0];
        const int perWord = 64 / m_bits;
        const std::uint64_t word = m_words[static_cast<std::size_t>(index / perWord)];
        const int shift = (index % perWord) * m_bits;
        return m_palette[static_cast<std::size_t>((word >> shift) & ((1ull << m_bits) - 1ull))];
    }
    void set(int index, BlockId id);
    void fill(BlockId id);

    // Rebuilds the palette with only the types still in use and the smallest bit width.
    void compact();

    int bitsPerEntry() const { return m_bits; }
    std::size_t paletteSize() const { return m_palette.size(); }
    const std::vector<BlockId>& palette() const { return m_palette; }
    bool isUniform() const { return m_bits == 0; }
    std::size_t memoryBytes() const { return m_palette.size() * sizeof(BlockId) + m_words.size() * sizeof(std::uint64_t); }

    // Binary format (little-endian): u8 version, u8 bits, u16 paletteCount, palette ids (u16 each),
    // u32 wordCount, words (u64 each). Call compact() first for the smallest output.
    void serialize(std::vector<std::uint8_t>& out) const;
    // Returns false on malformed input (the storage is left unchanged). `consumed` = bytes read.
    bool deserialize(const std::uint8_t* data, std::size_t size, std::size_t& consumed);
    // Replaces palette entry i with newIds[i] (same length as palette()). Saves store block
    // NAMES, so a loaded chunk's ids are translated to the current registry this way.
    // Duplicate ids are allowed (get() still works); compact() merges them.
    bool remapPalette(const std::vector<BlockId>& newIds);

private:
    int paletteIndexOf(BlockId id) const;
    void repack(int newBits);

    std::vector<BlockId> m_palette;      // Palette index -> block id
    std::vector<std::uint64_t> m_words;  // Packed palette indices (empty when m_bits == 0)
    int m_bits = 0;                      // 0, 1, 2, 4, 8 or 16
};

class Chunk {
public:
    explicit Chunk(ChunkCoord coord = {}, BlockId fill = kAirBlock) : m_coord(coord), m_blocks(fill) {}

    const ChunkCoord& coord() const { return m_coord; }

    BlockId get(int x, int y, int z) const { return m_blocks.get(localIndex(x, y, z)); }
    void set(int x, int y, int z, BlockId id) {
        m_blocks.set(localIndex(x, y, z), id);
        ++m_revision;
    }
    void fill(BlockId id) {
        m_blocks.fill(id);
        ++m_revision;
    }

    const PaletteStorage& storage() const { return m_blocks; }
    PaletteStorage& storage() { return m_blocks; }

    // Increases on every change; meshes remember the revision they were built from.
    std::uint32_t revision() const { return m_revision; }

    // True if every block is air (nothing to draw or collide with).
    bool isEmpty() const { return m_blocks.isUniform() && m_blocks.palette()[0] == kAirBlock; }

private:
    ChunkCoord m_coord;
    PaletteStorage m_blocks;
    std::uint32_t m_revision = 1;
};

} // namespace sage
