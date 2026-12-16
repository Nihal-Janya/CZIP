#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace czip {

// Represents either a single raw byte (literal) or a back-reference match.
struct Lz77Token {
    bool isMatch = false;
    uint8_t literal = 0;
    uint16_t distance = 0; // How many bytes back in history (1 .. windowSize)
    uint16_t length = 0;   // How many bytes to copy (3 .. 258)
};

class Lz77Compressor {
public:
    static constexpr std::size_t kDefaultWindowSize = 32768; // 32 KB sliding window (DEFLATE standard)
    static constexpr std::size_t kMinMatchLen = 3;
    static constexpr std::size_t kMaxMatchLen = 258;         // Fits (length - 3) in 1 byte (0..255)

    explicit Lz77Compressor(
        std::size_t windowSize = kDefaultWindowSize,
        std::size_t maxMatchLen = kMaxMatchLen
    );

    // Scans raw bytes and emits a sequence of literal and (distance, length) match tokens.
    [[nodiscard]] std::vector<Lz77Token> encode(std::span<const std::byte> input) const;

    // Reconstructs the exact original byte stream from LZ77 tokens.
    [[nodiscard]] static std::vector<std::byte> decode(std::span<const Lz77Token> tokens);

    // Serializes tokens into a compact flag-byte stream ready to feed into HuffmanCodec.
    [[nodiscard]] static std::vector<std::byte> packTokens(std::span<const Lz77Token> tokens);

    // Deserializes a packed flag-byte stream back into Lz77Token objects.
    [[nodiscard]] static std::vector<Lz77Token> unpackTokens(std::span<const std::byte> packed);

private:
    std::size_t windowSize_;
    std::size_t maxMatchLen_;
};

} // namespace czip