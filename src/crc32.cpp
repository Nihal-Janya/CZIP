#include "czip/crc32.hpp"

namespace czip {

uint32_t Crc32::compute(std::span<const std::byte> data) noexcept {
    uint32_t crc = 0xFFFFFFFFu;

    for (std::byte b : data) {
        const uint8_t byteVal = std::to_integer<uint8_t>(b);
        const uint8_t index = static_cast<uint8_t>((crc ^ byteVal) & 0xFFu);
        crc = (crc >> 8) ^ kTable[index];
    }

    return crc ^ 0xFFFFFFFFu;
}

}