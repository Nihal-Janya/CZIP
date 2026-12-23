#include "czip/bit_io.hpp"
#include "czip/crc32.hpp"
#include "czip/huffman.hpp"
#include "czip/lz77.hpp"

#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <stdexcept>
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

std::vector<std::byte> toBytes(std::string_view text) {
    std::vector<std::byte> out(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        out[i] = static_cast<std::byte>(static_cast<unsigned char>(text[i]));
    }
    return out;
}

void verifyLz77RoundTrip(const czip::Lz77Compressor& lz, std::span<const std::byte> input, const char* label) {
    const uint32_t originalCrc = czip::Crc32::compute(input);

    const auto tokens = lz.encode(input);
    const auto packed = czip::Lz77Compressor::packTokens(tokens);
    const auto unpackedTokens = czip::Lz77Compressor::unpackTokens(packed);
    const auto restored = czip::Lz77Compressor::decode(unpackedTokens);

    const bool exactMatch = (restored.size() == input.size()) &&
                            (czip::Crc32::compute(restored) == originalCrc);
    expect(exactMatch, label);
}

} // namespace

int main() {
    czip::Lz77Compressor lz;

    // 1. Empty & tiny inputs (< kMinMatchLen)
    verifyLz77RoundTrip(lz, {}, "LZ77 round-trip: empty buffer (0 bytes)");
    verifyLz77RoundTrip(lz, toBytes("AB"), "LZ77 round-trip: 2-byte input (< min match)");

    // 2. Overlapping run-length match (distance = 1, length > distance)
    const auto runBytes = toBytes(std::string(1000, 'A'));
    const auto runTokens = lz.encode(runBytes);
    expect(runTokens.size() <= 6, "1000x 'A' collapses into <= 6 LZ77 tokens (overlapping matches)");
    verifyLz77RoundTrip(lz, runBytes, "LZ77 round-trip: 1000x 'A' overlapping expansion");

    // 3. Repeating multi-byte pattern
    std::string pattern;
    for (int i = 0; i < 200; ++i) {
        pattern += "ABCD1234";
    }
    verifyLz77RoundTrip(lz, toBytes(pattern), "LZ77 round-trip: repeating 8-byte pattern");

    // 4. Sliding-window wraparound stress test (> 45 KB to wrap past the 32 KB window)
    std::vector<std::byte> bigData;
    bigData.reserve(46000);
    uint32_t state = 0x12345678u;
    for (std::size_t i = 0; i < 46000; ++i) {
        // Mix deterministic pseudo-random bytes with periodic repeated chunks
        if (i % 500 < 40) {
            bigData.push_back(static_cast<std::byte>("CZIP_SLIDING_WINDOW_TEST_SEQUENCE_123456"[i % 40]));
        } else {
            state = state * 1664525u + 1013904223u;
            bigData.push_back(static_cast<std::byte>((state >> 24) & 0xFFu));
        }
    }
    verifyLz77RoundTrip(lz, bigData, "LZ77 round-trip: 46 KB buffer (wraps past 32 KB window)");

    // 5. Negative test: corrupt match distance past output size must throw
    bool caughtCorrupt = false;
    try {
        const std::vector<czip::Lz77Token> bad = {
            czip::Lz77Token{false, 'X', 0, 0},
            czip::Lz77Token{true, 0, 5, 3} // Distance 5 when only 1 byte exists!
        };
        (void)czip::Lz77Compressor::decode(bad);
    } catch (const std::runtime_error&) {
        caughtCorrupt = true;
    }
    expect(caughtCorrupt, "LZ77 decoder rejects out-of-bounds match distance");

    // 6. Full DEFLATE-Lite Preview (LZ77 + Canonical Huffman) vs. Huffman-Only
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
    const uint32_t docCrc = czip::Crc32::compute(docBytes);

    // Baseline: Step 2 Huffman-Only
    czip::BitWriter huffOnlyWriter;
    (void)czip::HuffmanCodec::encode(docBytes, huffOnlyWriter);
    const std::size_t huffOnlySize = huffOnlyWriter.flush().size();

    // Stage 3: DEFLATE-Lite (LZ77 -> packTokens -> Huffman)
    const auto docTokens = lz.encode(docBytes);
    const auto packedTokens = czip::Lz77Compressor::packTokens(docTokens);

    czip::BitWriter deflateWriter;
    const auto deflateLengths = czip::HuffmanCodec::encode(packedTokens, deflateWriter);
    const auto deflatePayload = deflateWriter.flush();

    // Full reverse decode: Huffman -> unpackTokens -> LZ77
    czip::BitReader deflateReader(deflatePayload);
    const auto restoredPacked = czip::HuffmanCodec::decode(deflateReader, deflateLengths, packedTokens.size());
    const auto restoredTokens = czip::Lz77Compressor::unpackTokens(restoredPacked);
    const auto restoredDoc = czip::Lz77Compressor::decode(restoredTokens);

    expect(restoredDoc.size() == docBytes.size() && czip::Crc32::compute(restoredDoc) == docCrc,
           "Full DEFLATE-Lite pipeline (LZ77 + Huffman) restores ~11 KB text bit-for-bit");

    const double huffSavings = (1.0 - static_cast<double>(huffOnlySize) / docBytes.size()) * 100.0;
    const double deflateSavings = (1.0 - static_cast<double>(deflatePayload.size()) / docBytes.size()) * 100.0;

    std::cout << "\n--- Step 3 Compression Showdown (~11 KB Text) ---\n"
              << "Original size:      " << docBytes.size() << " bytes\n"
              << "Huffman-Only:       " << huffOnlySize << " bytes ("
              << std::fixed << std::setprecision(1) << huffSavings << "% saved)\n"
              << "LZ77 Packed Only:   " << packedTokens.size() << " bytes\n"
              << "DEFLATE-Lite Total: " << deflatePayload.size() << " bytes ("
              << deflateSavings << "% saved!)\n"
              << "\nAll Step 3 tests passed!\n";
    return 0;
}