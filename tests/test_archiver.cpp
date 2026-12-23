#include "czip/archiver.hpp"
#include "czip/crc32.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

void expect(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "[FAIL] " << message << '\n';
        std::exit(1);
    }
    std::cout << "[PASS] " << message << '\n';
}

void writeTextFile(const fs::path& p, const std::string& content) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

void writeBinaryFile(const fs::path& p, const std::vector<uint8_t>& bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

[[nodiscard]] std::vector<std::byte> readAll(const fs::path& p) {
    std::ifstream in(p, std::ios::binary | std::ios::ate);
    const auto sz = in.tellg();
    std::vector<std::byte> out(static_cast<std::size_t>(sz));
    in.seekg(0, std::ios::beg);
    if (sz > 0) {
        in.read(reinterpret_cast<char*>(out.data()), sz);
    }
    return out;
}

} // namespace

int main() {
    const fs::path sandbox = fs::temp_directory_path() / "czip_step4_test";
    fs::remove_all(sandbox);

    const fs::path srcDir = sandbox / "sample_project";
    const fs::path archivePath = sandbox / "project.czip";
    const fs::path outDir = sandbox / "restored";

    // 1. Create a realistic mixed workspace: nested source files, empty file, and high-entropy binary.
    std::string repeatedCode;
    for (int i = 0; i < 60; ++i) {
        repeatedCode += "int computeValue(int x) { return (x * 42) + 7; }\n";
    }
    writeTextFile(srcDir / "src" / "math.cpp", repeatedCode);
    writeTextFile(srcDir / "docs" / "notes.txt", "CZIP multi-directory round-trip test.\n");
    writeTextFile(srcDir / "empty.txt", "");

    // Pseudo-random incompressible 2 KB buffer -> should trigger Mode 0 (Store) fallback in Auto mode.
    std::vector<uint8_t> randomData(2048);
    uint32_t seed = 0x9E3779B9u;
    for (std::size_t i = 0; i < randomData.size(); ++i) {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        randomData[i] = static_cast<uint8_t>(seed & 0xFFu);
    }
    writeBinaryFile(srcDir / "assets" / "noise.bin", randomData);

    // 2. Compress the entire directory tree in Auto mode.
    const auto compStats = czip::Archiver::compressPath(srcDir, archivePath, czip::CodecMode::Auto);
    expect(compStats.fileCount == 4, "Archiver discovers all 4 files recursively");

    // 3. Inspect archive metadata without extracting.
    const auto entries = czip::Archiver::inspectArchive(archivePath);
    expect(entries.size() == 4, "inspectArchive reads all 4 entry headers");

    bool sawDeflate = false;
    bool sawStoreFallback = false;
    for (const auto& e : entries) {
        if (e.relativePath == "src/math.cpp" && e.mode == czip::CodecMode::DeflateLite) {
            sawDeflate = true;
        }
        if (e.relativePath == "assets/noise.bin" && e.mode == czip::CodecMode::Store) {
            sawStoreFallback = true;
        }
    }
    expect(sawDeflate, "Repetitive source file uses DeflateLite mode");
    expect(sawStoreFallback, "High-entropy binary automatically falls back to Store mode");

    // 4. Decompress & compare every restored file against the original.
    const auto decompStats = czip::Archiver::decompressPath(archivePath, outDir);
    expect(decompStats.fileCount == 4, "Archiver extracts all 4 files");

    for (const auto& rel : {"src/math.cpp", "docs/notes.txt", "empty.txt", "assets/noise.bin"}) {
        const auto orig = readAll(srcDir / rel);
        const auto rest = readAll(outDir / rel);
        const bool match = (orig.size() == rest.size()) &&
                           (czip::Crc32::compute(orig) == czip::Crc32::compute(rest));
        expect(match, (std::string("Bit-exact restoration verified: ") + rel).c_str());
    }

    // 5. Negative test: flip 1 byte near the end of the archive and confirm CRC32/stream catches it.
    {
        std::fstream corruptFile(archivePath, std::ios::binary | std::ios::in | std::ios::out);
        corruptFile.seekg(-3, std::ios::end);
        char b = 0;
        corruptFile.get(b);
        corruptFile.seekp(-3, std::ios::end);
        corruptFile.put(static_cast<char>(b ^ 0xFF));
    }

    bool caughtCorruption = false;
    try {
        (void)czip::Archiver::decompressPath(archivePath, sandbox / "corrupt_out");
    } catch (const std::runtime_error&) {
        caughtCorruption = true;
    }
    expect(caughtCorruption, "Decompressor rejects tampered .czip archive");

    fs::remove_all(sandbox);
    std::cout << "\nAll Step 4 integration tests passed!\n";
    return 0;
}