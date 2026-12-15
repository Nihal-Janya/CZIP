#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace czip {

// Packs arbitrary-width bit fields (1 to 32 bits) into a contiguous byte vector (MSB-first).
class BitWriter {
public:
    // Appends the lowest `numBits` of `value` into the bitstream.
    void writeBits(uint32_t value, uint8_t numBits);

    // Pads any remaining partial byte with 0 bits on the right and returns the packed bytes.
    [[nodiscard]] std::span<const std::byte> flush();

    // Returns the number of complete bytes written so far.
    [[nodiscard]] std::size_t sizeBytes() const noexcept { return buffer_.size(); }

private:
    std::vector<std::byte> buffer_;
    uint64_t accumulator_ = 0;
    uint8_t bitCount_ = 0; // Always between 0 and 7 after writeBits()
};

// Unpacks arbitrary-width bit fields (1 to 32 bits) from a byte span (MSB-first).
class BitReader {
public:
    explicit BitReader(std::span<const std::byte> data) noexcept;

    // Reads the next `numBits` from the bitstream (throws if past end of data).
    [[nodiscard]] uint32_t readBits(uint8_t numBits);

    // Convenience helper to read a single bit (0 or 1).
    [[nodiscard]] uint32_t readBit() { return readBits(1); }

    // True if at least one unread bit remains in the buffer or accumulator.
    [[nodiscard]] bool hasMore() const noexcept;

private:
    std::span<const std::byte> data_;
    std::size_t bytePos_ = 0;
    uint64_t accumulator_ = 0;
    uint8_t bitCount_ = 0;
};

} // namespace czip