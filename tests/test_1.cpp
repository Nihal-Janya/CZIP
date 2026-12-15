#include "czip/bit_io.hpp"
#include "czip/crc32.hpp"

#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {

void expect(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "[FAIL] " << message << '\n';
        std::exit(1);
    }
    std::cout << "[PASS] " << message << '\n';
}

void testCrc32() {
    // 1. Official IEEE 802.3 standard test vector: "123456789" must equal 0xCBF43926
    const std::string_view sample = "123456789";
    const auto bytes = std::as_bytes(std::span{sample.data(), sample.size()});
    expect(czip::Crc32::compute(bytes) == 0xCBF43926u, "CRC32 matches IEEE 802.3 vector (123456789)");

    // 2. Empty input must produce 0x00000000
    const std::span<const std::byte> empty{};
    expect(czip::Crc32::compute(empty) == 0x00000000u, "CRC32 of empty buffer is 0");

    // 3. Flipping a single character must change the checksum
    const std::string_view mutated = "123456788";
    const auto mutatedBytes = std::as_bytes(std::span{mutated.data(), mutated.size()});
    expect(czip::Crc32::compute(mutatedBytes) != 0xCBF43926u, "CRC32 detects 1-bit corruption");
}

void testBitIo() {
    czip::BitWriter writer;

    // Pack odd bit widths across byte boundaries
    writer.writeBits(0b101u, 3);         // 3 bits
    writer.writeBits(0b11001u, 5);       // +5 = 8 bits -> 0xB9
    writer.writeBits(0xABCDEu, 20);      // 20-bit value spanning 3 bytes
    writer.writeBits(0b1u, 1);           // 1 bit
    writer.writeBits(0xDEADBEEFu, 32);   // Full 32-bit value
    writer.writeBits(0b11u, 2);          // 2 leftover bits (will be zero-padded on flush)

    const auto packed = writer.flush();
    // Total bits written = 3 + 5 + 20 + 1 + 32 + 2 = 63 bits -> 8 bytes
    expect(packed.size() == 8, "BitWriter packs 63 bits into exactly 8 bytes");
    expect(std::to_integer<uint8_t>(packed[0]) == 0xB9u, "First packed byte equals 0xB9");

    // Read everything back in the exact same widths
    czip::BitReader reader(packed);
    expect(reader.readBits(3) == 0b101u, "BitReader reads 3-bit value");
    expect(reader.readBits(5) == 0b11001u, "BitReader reads 5-bit value");
    expect(reader.readBits(20) == 0xABCDEu, "BitReader reads 20-bit cross-byte value");
    expect(reader.readBit() == 1u, "BitReader reads 1-bit value");
    expect(reader.readBits(32) == 0xDEADBEEFu, "BitReader reads full 32-bit value");
    expect(reader.readBits(2) == 0b11u, "BitReader reads final 2 bits");
}

} // namespace

int main() {
    testCrc32();
    testBitIo();
    std::cout << "\nAll Step 1 tests passed!\n";
    return 0;
}