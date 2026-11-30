#include "sage/voxel/chunk.h"

#include <algorithm>
#include <cstring>

namespace sage {

namespace {

int bitsForPaletteSize(std::size_t n) {
    if (n <= 1) return 0;
    if (n <= 2) return 1;
    if (n <= 4) return 2;
    if (n <= 16) return 4;
    if (n <= 256) return 8;
    return 16;
}

std::size_t wordsFor(int bits) {
    if (bits == 0) return 0;
    const int perWord = 64 / bits;
    return static_cast<std::size_t>((kChunkVolume + perWord - 1) / perWord);
}

void putU16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFF));
    out.push_back(static_cast<std::uint8_t>(v >> 8));
}
void putU32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>((v >> (8 * i)) & 0xFF));
}
void putU64(std::vector<std::uint8_t>& out, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>((v >> (8 * i)) & 0xFF));
}
std::uint64_t readLE(const std::uint8_t* p, int bytes) {
    std::uint64_t v = 0;
    for (int i = 0; i < bytes; ++i) v |= static_cast<std::uint64_t>(p[i]) << (8 * i);
    return v;
}

constexpr std::uint8_t kFormatVersion = 1;

} // namespace

PaletteStorage::PaletteStorage(BlockId fill) { this->fill(fill); }

void PaletteStorage::fill(BlockId id) {
    m_palette.assign(1, id);
    m_words.clear();
    m_bits = 0;
}

int PaletteStorage::paletteIndexOf(BlockId id) const {
    // Palettes are small (usually < 16 entries), so a linear scan beats a hash map here.
    for (std::size_t i = 0; i < m_palette.size(); ++i) {
        if (m_palette[i] == id) return static_cast<int>(i);
    }
    return -1;
}

void PaletteStorage::repack(int newBits) {
    std::vector<std::uint64_t> words(wordsFor(newBits), 0ull);
    if (newBits > 0) {
        const int perWord = 64 / newBits;
        for (int i = 0; i < kChunkVolume; ++i) {
            std::uint64_t pi = 0;
            if (m_bits > 0) {
                const int oldPer = 64 / m_bits;
                pi = (m_words[static_cast<std::size_t>(i / oldPer)] >> ((i % oldPer) * m_bits)) & ((1ull << m_bits) - 1ull);
            }
            words[static_cast<std::size_t>(i / perWord)] |= pi << ((i % perWord) * newBits);
        }
    }
    m_words = std::move(words);
    m_bits = newBits;
}

void PaletteStorage::set(int index, BlockId id) {
    int pi = paletteIndexOf(id);
    if (pi < 0) {
        m_palette.push_back(id);
        pi = static_cast<int>(m_palette.size() - 1);
        const int needed = bitsForPaletteSize(m_palette.size());
        if (needed != m_bits) repack(needed); // Grows 0 -> 1 -> 2 -> 4 -> 8 -> 16 bits
    }
    if (m_bits == 0) return; // Uniform and id is the only type: nothing to store
    const int perWord = 64 / m_bits;
    const std::size_t w = static_cast<std::size_t>(index / perWord);
    const int shift = (index % perWord) * m_bits;
    const std::uint64_t mask = ((1ull << m_bits) - 1ull) << shift;
    m_words[w] = (m_words[w] & ~mask) | (static_cast<std::uint64_t>(pi) << shift);
}

void PaletteStorage::compact() {
    if (m_bits == 0) return;
    std::vector<std::uint32_t> counts(m_palette.size(), 0u);
    for (int i = 0; i < kChunkVolume; ++i) {
        const int perWord = 64 / m_bits;
        const auto pi = (m_words[static_cast<std::size_t>(i / perWord)] >> ((i % perWord) * m_bits)) & ((1ull << m_bits) - 1ull);
        ++counts[static_cast<std::size_t>(pi)];
    }
    std::vector<int> remap(m_palette.size(), -1);
    std::vector<BlockId> palette;
    for (std::size_t i = 0; i < m_palette.size(); ++i) {
        if (counts[i] == 0) continue;
        // The same id twice (possible after remapPalette) collapses into one entry.
        const auto same = std::find(palette.begin(), palette.end(), m_palette[i]);
        if (same != palette.end()) {
            remap[i] = static_cast<int>(same - palette.begin());
            continue;
        }
        remap[i] = static_cast<int>(palette.size());
        palette.push_back(m_palette[i]);
    }
    if (palette.size() == m_palette.size()) return; // Nothing unused
    if (palette.size() == 1) {
        fill(palette[0]);
        return;
    }
    const int newBits = bitsForPaletteSize(palette.size());
    std::vector<std::uint64_t> words(wordsFor(newBits), 0ull);
    const int oldPer = 64 / m_bits;
    const int newPer = 64 / newBits;
    for (int i = 0; i < kChunkVolume; ++i) {
        const auto pi = (m_words[static_cast<std::size_t>(i / oldPer)] >> ((i % oldPer) * m_bits)) & ((1ull << m_bits) - 1ull);
        words[static_cast<std::size_t>(i / newPer)] |= static_cast<std::uint64_t>(remap[static_cast<std::size_t>(pi)]) << ((i % newPer) * newBits);
    }
    m_palette = std::move(palette);
    m_words = std::move(words);
    m_bits = newBits;
}

bool PaletteStorage::remapPalette(const std::vector<BlockId>& newIds) {
    if (newIds.size() != m_palette.size()) return false;
    m_palette = newIds;
    return true;
}

void PaletteStorage::serialize(std::vector<std::uint8_t>& out) const {
    out.push_back(kFormatVersion);
    out.push_back(static_cast<std::uint8_t>(m_bits));
    putU16(out, static_cast<std::uint16_t>(m_palette.size()));
    for (BlockId id : m_palette) putU16(out, id);
    putU32(out, static_cast<std::uint32_t>(m_words.size()));
    for (std::uint64_t w : m_words) putU64(out, w);
}

bool PaletteStorage::deserialize(const std::uint8_t* data, std::size_t size, std::size_t& consumed) {
    std::size_t pos = 0;
    const auto need = [&](std::size_t n) { return pos + n <= size; };
    if (!need(4) || data[0] != kFormatVersion) return false;
    const int bits = data[1];
    const auto count = static_cast<std::size_t>(readLE(data + 2, 2));
    pos = 4;
    const bool validWidth = bits == 0 || bits == 1 || bits == 2 || bits == 4 || bits == 8 || bits == 16;
    if (!validWidth || bits < bitsForPaletteSize(count)) {
        return false; // Unknown bit width, or too narrow to index the palette
    }
    if (count == 0 || !need(count * 2 + 4)) return false;
    std::vector<BlockId> palette(count);
    for (std::size_t i = 0; i < count; ++i, pos += 2) palette[i] = static_cast<BlockId>(readLE(data + pos, 2));
    const auto wordCount = static_cast<std::size_t>(readLE(data + pos, 4));
    pos += 4;
    if (wordCount != wordsFor(bits) || !need(wordCount * 8)) return false;
    std::vector<std::uint64_t> words(wordCount);
    for (std::size_t i = 0; i < wordCount; ++i, pos += 8) words[i] = readLE(data + pos, 8);
    // Every packed index must point inside the palette.
    if (bits > 0) {
        const int perWord = 64 / bits;
        for (int i = 0; i < kChunkVolume; ++i) {
            const auto pi = (words[static_cast<std::size_t>(i / perWord)] >> ((i % perWord) * bits)) & ((1ull << bits) - 1ull);
            if (pi >= count) return false;
        }
    }
    m_palette = std::move(palette);
    m_words = std::move(words);
    m_bits = bits;
    consumed = pos;
    return true;
}

} // namespace sage
