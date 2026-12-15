#include "czip/bit_io.hpp"

#include <stdexcept>

namespace czip {

// --- BitWriter ---

void BitWriter::writeBits(uint32_t value, uint8_t numBits) {
    if (numBits == 0) {
        return;
    }
    if (numBits > 32) {
        throw std::invalid_argument("BitWriter::writeBits: numBits cannot exceed 32");
    }

    // Keep only the lowest `numBits` of `value` so stray upper bits never corrupt the stream.
    const uint64_t mask = (numBits == 32) ? 0xFFFFFFFFull : ((1ull << numBits) - 1ull);
    const uint64_t cleanValue = static_cast<uint64_t>(value) & mask;

    // Shift existing bits left to make room, then place the new bits at the right end.
    accumulator_ = (accumulator_ << numBits) | cleanValue;
    bitCount_ = static_cast<uint8_t>(bitCount_ + numBits);

    // Drain every complete 8-bit chunk from the top (most significant side).
    while (bitCount_ >= 8) {
        bitCount_ = static_cast<uint8_t>(bitCount_ - 8);
        const uint8_t byteVal = static_cast<uint8_t>((accumulator_ >> bitCount_) & 0xFFu);
        buffer_.push_back(static_cast<std::byte>(byteVal));
    }

    // Clear already-emitted upper bits so `accumulator_` holds only leftover bits.
    accumulator_ = (bitCount_ == 0) ? 0ull : (accumulator_ & ((1ull << bitCount_) - 1ull));
}

std::span<const std::byte> BitWriter::flush() {
    if (bitCount_ > 0) {
        // Shift remaining bits to the top of the final byte (zero-padding on the right).
        const uint8_t byteVal = static_cast<uint8_t>((accumulator_ << (8 - bitCount_)) & 0xFFu);
        buffer_.push_back(static_cast<std::byte>(byteVal));
        accumulator_ = 0;
        bitCount_ = 0;
    }
    return std::span<const std::byte>(buffer_);
}

// --- BitReader ---

BitReader::BitReader(std::span<const std::byte> data) noexcept : data_(data) {}

uint32_t BitReader::readBits(uint8_t numBits) {
    if (numBits == 0) {
        return 0;
    }
    if (numBits > 32) {
        throw std::invalid_argument("BitReader::readBits: numBits cannot exceed 32");
    }

    // Pull full bytes from input until `accumulator_` has at least `numBits` ready.
    while (bitCount_ < numBits) {
        if (bytePos_ >= data_.size()) {
            throw std::out_of_range("BitReader::readBits: unexpected end of bitstream");
        }
        const uint8_t nextByte = std::to_integer<uint8_t>(data_[bytePos_++]);
        accumulator_ = (accumulator_ << 8) | nextByte;
        bitCount_ = static_cast<uint8_t>(bitCount_ + 8);
    }

    // Extract the top `numBits` from the accumulator.
    bitCount_ = static_cast<uint8_t>(bitCount_ - numBits);
    const uint64_t mask = (numBits == 32) ? 0xFFFFFFFFull : ((1ull << numBits) - 1ull);
    const uint32_t result = static_cast<uint32_t>((accumulator_ >> bitCount_) & mask);

    // Keep only the unread lower bits.
    accumulator_ = (bitCount_ == 0) ? 0ull : (accumulator_ & ((1ull << bitCount_) - 1ull));
    return result;
}

bool BitReader::hasMore() const noexcept {
    return (bytePos_ < data_.size()) || (bitCount_ > 0);
}

} 