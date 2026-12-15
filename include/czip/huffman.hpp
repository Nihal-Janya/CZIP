#pragma once

#include "czip/bit_io.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace czip {

class HuffmanCodec {
public:
    static constexpr std::size_t kAlphabetSize = 256;
    static constexpr uint8_t kMaxCodeBits = 15; // Matches standard DEFLATE (RFC 1951)

    // Encodes raw bytes into `writer` and returns the 256-byte Canonical code-length table
    // that must be saved in the .czip header for decoding.
    [[nodiscard]] static std::array<uint8_t, kAlphabetSize> encode(
        std::span<const std::byte> data,
        BitWriter& writer
    );

    // Decodes exactly `outSize` bytes from `reader` using the 256-byte code-length table.
    [[nodiscard]] static std::vector<std::byte> decode(
        BitReader& reader,
        std::span<const uint8_t, kAlphabetSize> codeLengths,
        uint64_t outSize
    );

private:
    // Builds a Huffman tree from byte frequencies and returns code lengths (capped at kMaxCodeBits).
    [[nodiscard]] static std::array<uint8_t, kAlphabetSize> buildCodeLengths(
        std::span<const uint64_t, kAlphabetSize> freqs
    );

    // Deterministically assigns canonical bit patterns from code lengths.
    [[nodiscard]] static std::array<uint32_t, kAlphabetSize> buildCanonicalCodes(
        std::span<const uint8_t, kAlphabetSize> lengths
    );
};

} // namespace czip