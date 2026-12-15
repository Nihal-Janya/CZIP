#pragma once

#include <array>
#include <cstdint>
#include <cstddef>
#include <span>

namespace czip {
    namespace detail {
        constexpr std::array<uint32_t, 256> makeCrc32Table() noexcept {
        std::array<uint32_t, 256> table{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t crc = i;
            for (int bit = 0; bit < 8; ++bit) {
                crc = (crc & 1u) ? (0xEDB88320u ^ (crc >> 1)) : (crc >> 1);
            }
            table[i] = crc;
        }
        return table;
    }

}

    class Crc32 {
        public:
            [[nodiscard]] static uint32_t compute(std::span<const std::byte> data) noexcept;
        private:
            static constexpr std::array<uint32_t, 256> kTable = detail::makeCrc32Table();
    };
}