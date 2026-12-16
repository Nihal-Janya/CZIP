#include "czip/bit_io.hpp"
#include "czip/crc32.hpp"
#include "czip/huffman.hpp"

#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

void expect(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "[FAIL] " << message << '\n';
        std::exit(1);
    }
    std::cout << "[PASS] " << message << '\n';
}

// Helper: encodes `input`, decodes it back, and verifies bit-exact CRC32 + byte match.
std::size_t verifyRoundTrip(std::span<const std::byte> input, const char* label) {
    const uint32_t originalCrc = czip::Crc32::compute(input);

    czip::BitWriter writer;
    const auto codeLengths = czip::HuffmanCodec::encode(input, writer);
    const auto compressed = writer.flush();

    czip::BitReader reader(compressed);
    const auto restored = czip::HuffmanCodec::decode(reader, codeLengths, input.size());

    const bool sameSize = (restored.size() == input.size());
    const bool sameCrc = (czip::Crc32::compute(restored) == originalCrc);
    bool sameBytes = sameSize;
    for (std::size_t i = 0; sameBytes && i < input.size(); ++i) {
        if (restored[i] != input[i]) {
            sameBytes = false;
        }
    }

    expect(sameSize && sameCrc && sameBytes, label);
    return compressed.size();
}

std::vector<std::byte> toBytes(std::string_view text) {
    std::vector<std::byte> out(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        out[i] = static_cast<std::byte>(static_cast<unsigned char>(text[i]));
    }
    return out;
}

} // namespace

int main() {
    // 1. Empty input
    verifyRoundTrip({}, "Huffman round-trip: empty buffer (0 bytes)");

    // 2. Single byte
    const auto oneByte = toBytes("Z");
    verifyRoundTrip(oneByte, "Huffman round-trip: single byte");

    // 3. Single repeated symbol (tests the 1-symbol edge case -> 1 bit per byte = 8x shrink!)
    const auto repeated = toBytes(std::string(1000, 'A'));
    const std::size_t repCompressed = verifyRoundTrip(repeated, "Huffman round-trip: 1000x 'A'");
    expect(repCompressed == 125, "1000x 'A' compresses to exactly 125 bytes (1 bit/byte)");

    // 4. All 256 possible binary byte values (0x00 .. 0xFF)
    std::vector<std::byte> allBytes(256);
    for (std::size_t i = 0; i < 256; ++i) {
        allBytes[i] = static_cast<std::byte>(i);
    }
    verifyRoundTrip(allBytes, "Huffman round-trip: all 256 binary byte values");

    // 5. Fibonacci frequency stress test (forces raw tree depth = 17 -> triggers 15-bit limiter!)
    std::vector<std::byte> fibInput;
    uint64_t f0 = 1, f1 = 1;
    for (int sym = 0; sym < 18; ++sym) {
        for (uint64_t k = 0; k < f0; ++k) {
            fibInput.push_back(static_cast<std::byte>(sym));
        }
        const uint64_t next = f0 + f1;
        f0 = f1;
        f1 = next;
    }
    verifyRoundTrip(fibInput, "Huffman round-trip: Fibonacci distribution (15-bit length cap)");

    // 6. Real text compression measurement
    const std::string paragraph =
        "Canonical Huffman coding assigns shorter bit sequences to frequent bytes "
        "and longer bit sequences to rare bytes. Because canonical codes depend only "
        "on symbol bit lengths, CZIP stores a compact 256-byte length table instead "
        "of serializing a full pointer-based binary tree.\n";
    std::string document;
    for (int i = 0; i < 40; ++i) {
        document += paragraph;
    }

    const auto docBytes = toBytes(document);
    const std::size_t docCompressed = verifyRoundTrip(docBytes, "Huffman round-trip: ~11 KB English text");
    const double savings = (1.0 - static_cast<double>(docCompressed) / static_cast<double>(docBytes.size())) * 100.0;

    std::cout << "\n--- Step 2 Compression Preview ---\n"
              << "Original size:   " << docBytes.size() << " bytes\n"
              << "Compressed size: " << docCompressed << " bytes (payload only)\n"
              << "Space saved:     " << std::fixed << std::setprecision(1) << savings << "%\n"
              << "\nAll Step 2 tests passed!\n";
    return 0;
}