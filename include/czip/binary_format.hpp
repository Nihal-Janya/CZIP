#pragma once

#include "czip/huffman.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <istream>
#include <stdexcept>
#include <string>

namespace czip {

inline constexpr std::array<char, 4> kArchiveMagic = {'C', 'Z', 'I', 'P'};
inline constexpr uint8_t kFormatVersion = 1;

enum class CodecMode : uint8_t {
    Store = 0,       // Raw uncompressed bytes (used for high-entropy / already-compressed files)
    HuffmanOnly = 1, // Canonical Huffman coding only
    DeflateLite = 2, // LZ77 sliding-window + Canonical Huffman coding
    Auto = 3         // Selects DeflateLite, automatically falling back to Store if larger
};

[[nodiscard]] inline const char* toString(CodecMode mode) noexcept {
    switch (mode) {
        case CodecMode::Store:       return "Store";
        case CodecMode::HuffmanOnly: return "Huffman";
        case CodecMode::DeflateLite: return "DeflateLite";
        case CodecMode::Auto:        return "Auto";
    }
    return "Unknown";
}

// Metadata stored for each file inside a .czip archive.
struct FileEntry {
    std::string relativePath;
    CodecMode mode = CodecMode::Store;
    uint64_t originalSize = 0;
    uint64_t intermediateSize = 0; // Packed LZ77 byte count for DeflateLite; equals originalSize otherwise
    uint64_t compressedSize = 0;   // Payload byte count stored on disk
    uint32_t crc32 = 0;
    std::array<uint8_t, HuffmanCodec::kAlphabetSize> codeLengths{};
};

// Explicit little-endian binary stream helpers (portable across compilers and architectures).
namespace binary_io {

inline void writeU8(std::ostream& out, uint8_t val) {
    out.put(static_cast<char>(val));
}

inline void writeU16LE(std::ostream& out, uint16_t val) {
    out.put(static_cast<char>(val & 0xFFu));
    out.put(static_cast<char>((val >> 8) & 0xFFu));
}

inline void writeU32LE(std::ostream& out, uint32_t val) {
    for (int i = 0; i < 4; ++i) {
        out.put(static_cast<char>((val >> (i * 8)) & 0xFFu));
    }
}

inline void writeU64LE(std::ostream& out, uint64_t val) {
    for (int i = 0; i < 8; ++i) {
        out.put(static_cast<char>((val >> (i * 8)) & 0xFFu));
    }
}

[[nodiscard]] inline uint8_t readU8(std::istream& in) {
    char c = 0;
    if (!in.get(c)) {
        throw std::runtime_error("Unexpected end of .czip archive while reading uint8");
    }
    return static_cast<uint8_t>(static_cast<unsigned char>(c));
}

[[nodiscard]] inline uint16_t readU16LE(std::istream& in) {
    const uint16_t b0 = readU8(in);
    const uint16_t b1 = readU8(in);
    return static_cast<uint16_t>(b0 | (b1 << 8));
}

[[nodiscard]] inline uint32_t readU32LE(std::istream& in) {
    uint32_t val = 0;
    for (int i = 0; i < 4; ++i) {
        val |= (static_cast<uint32_t>(readU8(in)) << (i * 8));
    }
    return val;
}

[[nodiscard]] inline uint64_t readU64LE(std::istream& in) {
    uint64_t val = 0;
    for (int i = 0; i < 8; ++i) {
        val |= (static_cast<uint64_t>(readU8(in)) << (i * 8));
    }
    return val;
}

} // namespace binary_io

} // namespace czip