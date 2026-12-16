#include "czip/archiver.hpp"
#include "czip/bit_io.hpp"
#include "czip/crc32.hpp"
#include "czip/huffman.hpp"
#include "czip/lz77.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace czip {

namespace {

// Reads an entire binary file into memory.
[[nodiscard]] std::vector<std::byte> readFileBytes(const fs::path& filePath) {
    std::ifstream in(filePath, std::ios::binary | std::ios::ate);
    if (!in) {
        throw std::runtime_error("Failed to open input file: " + filePath.string());
    }

    const std::streamsize size = in.tellg();
    if (size < 0) {
        throw std::runtime_error("Failed to determine file size: " + filePath.string());
    }

    std::vector<std::byte> buffer(static_cast<std::size_t>(size));
    in.seekg(0, std::ios::beg);
    if (size > 0 && !in.read(reinterpret_cast<char*>(buffer.data()), size)) {
        throw std::runtime_error("Failed to read file bytes: " + filePath.string());
    }
    return buffer;
}

// Writes raw bytes to disk, creating parent directories if needed.
void writeFileBytes(const fs::path& filePath, std::span<const std::byte> data) {
    if (filePath.has_parent_path()) {
        fs::create_directories(filePath.parent_path());
    }

    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error("Failed to create output file: " + filePath.string());
    }
    if (!data.empty()) {
        out.write(reinterpret_cast<const char*>(data.data()),
                  static_cast<std::streamsize>(data.size()));
    }
    if (!out) {
        throw std::runtime_error("Failed while writing file: " + filePath.string());
    }
}

// Prevents "Zip-Slip" path traversal attacks (e.g., "../../evil.exe" inside a crafted archive).
[[nodiscard]] fs::path resolveSafeOutputPath(const fs::path& baseDir, const std::string& relPathStr) {
    if (relPathStr.empty()) {
        throw std::runtime_error("Corrupt archive: empty entry path");
    }

    const fs::path relPath(relPathStr);
    if (relPath.is_absolute() || relPath.has_root_name() || relPath.has_root_directory()) {
        throw std::runtime_error("Unsafe archive entry path (absolute path rejected): " + relPathStr);
    }

    for (const auto& part : relPath) {
        if (part == "..") {
            throw std::runtime_error("Unsafe archive entry path (parent traversal rejected): " + relPathStr);
        }
    }

    return baseDir / relPath;
}

struct CompressedResult {
    CodecMode actualMode = CodecMode::Store;
    uint64_t intermediateSize = 0;
    std::array<uint8_t, HuffmanCodec::kAlphabetSize> codeLengths{};
    std::vector<std::byte> payload;
};

[[nodiscard]] CompressedResult compressBuffer(std::span<const std::byte> raw, CodecMode requestedMode) {
    CompressedResult res;
    res.intermediateSize = raw.size();

    // Empty files or explicit Store mode store bytes directly.
    if (raw.empty() || requestedMode == CodecMode::Store) {
        res.actualMode = CodecMode::Store;
        res.payload.assign(raw.begin(), raw.end());
        return res;
    }

    if (requestedMode == CodecMode::HuffmanOnly) {
        BitWriter writer;
        res.codeLengths = HuffmanCodec::encode(raw, writer);
        const auto packed = writer.flush();
        res.actualMode = CodecMode::HuffmanOnly;
        res.payload.assign(packed.begin(), packed.end());
        return res;
    }

    // DeflateLite or Auto: run LZ77 -> packTokens -> Canonical Huffman.
    Lz77Compressor lz;
    const auto tokens = lz.encode(raw);
    const auto packedTokens = Lz77Compressor::packTokens(tokens);

    BitWriter writer;
    auto lengths = HuffmanCodec::encode(packedTokens, writer);
    const auto deflated = writer.flush();

    // In Auto mode, fall back to Store if compression did not shrink the payload.
    if (requestedMode == CodecMode::Auto && deflated.size() >= raw.size()) {
        res.actualMode = CodecMode::Store;
        res.intermediateSize = raw.size();
        res.codeLengths.fill(0);
        res.payload.assign(raw.begin(), raw.end());
        return res;
    }

    res.actualMode = CodecMode::DeflateLite;
    res.intermediateSize = packedTokens.size();
    res.codeLengths = lengths;
    res.payload.assign(deflated.begin(), deflated.end());
    return res;
}

[[nodiscard]] std::vector<std::byte> decompressBuffer(
    const FileEntry& entry,
    std::span<const std::byte> payload
) {
    if (entry.mode == CodecMode::Store) {
        if (payload.size() != entry.originalSize) {
            throw std::runtime_error("Corrupt Store entry size mismatch for: " + entry.relativePath);
        }
        return std::vector<std::byte>(payload.begin(), payload.end());
    }

    if (entry.mode == CodecMode::HuffmanOnly) {
        BitReader reader(payload);
        return HuffmanCodec::decode(reader, entry.codeLengths, entry.originalSize);
    }

    if (entry.mode == CodecMode::DeflateLite) {
        BitReader reader(payload);
        const auto packedTokens = HuffmanCodec::decode(reader, entry.codeLengths, entry.intermediateSize);
        const auto tokens = Lz77Compressor::unpackTokens(packedTokens);
        return Lz77Compressor::decode(tokens);
    }

    throw std::runtime_error("Unsupported codec mode in archive for: " + entry.relativePath);
}

void validateArchiveHeader(std::istream& in, uint64_t& outEntryCount) {
    std::array<char, 4> magic{};
    if (!in.read(magic.data(), 4) || magic != kArchiveMagic) {
        throw std::runtime_error("Invalid file: missing CZIP magic signature");
    }

    const uint8_t version = binary_io::readU8(in);
    if (version != kFormatVersion) {
        throw std::runtime_error("Unsupported .czip format version: " + std::to_string(version));
    }

    (void)binary_io::readU8(in);   // Reserved flags byte
    (void)binary_io::readU16LE(in); // Reserved 16-bit field
    outEntryCount = binary_io::readU64LE(in);
}

[[nodiscard]] FileEntry readEntryHeader(std::istream& in) {
    FileEntry entry;
    const uint16_t pathLen = binary_io::readU16LE(in);
    if (pathLen == 0) {
        throw std::runtime_error("Corrupt .czip archive: zero-length file path");
    }

    entry.relativePath.resize(pathLen);
    if (!in.read(entry.relativePath.data(), pathLen)) {
        throw std::runtime_error("Unexpected end of .czip archive while reading entry path");
    }

    entry.mode = static_cast<CodecMode>(binary_io::readU8(in));
    entry.originalSize = binary_io::readU64LE(in);
    entry.intermediateSize = binary_io::readU64LE(in);
    entry.compressedSize = binary_io::readU64LE(in);
    entry.crc32 = binary_io::readU32LE(in);

    if (!in.read(reinterpret_cast<char*>(entry.codeLengths.data()),
                 static_cast<std::streamsize>(entry.codeLengths.size()))) {
        throw std::runtime_error("Unexpected end of .czip archive while reading Huffman table");
    }

    return entry;
}

} // namespace

ArchiveStats Archiver::compressPath(
    const fs::path& inputPath,
    const fs::path& archivePath,
    CodecMode mode
) {
    const auto startTime = std::chrono::steady_clock::now();

    if (!fs::exists(inputPath)) {
        throw std::runtime_error("Input path does not exist: " + inputPath.string());
    }

    // Collect (diskPath, archiveRelativePath) pairs for either a single file or a directory tree.
    std::vector<std::pair<fs::path, std::string>> targets;
    if (fs::is_regular_file(inputPath)) {
        targets.emplace_back(inputPath, inputPath.filename().generic_string());
    } else if (fs::is_directory(inputPath)) {
        const fs::path cleanRoot = fs::weakly_canonical(inputPath);
        for (const auto& dirEntry : fs::recursive_directory_iterator(cleanRoot)) {
            if (dirEntry.is_regular_file()) {
                const fs::path rel = fs::relative(dirEntry.path(), cleanRoot);
                targets.emplace_back(dirEntry.path(), rel.generic_string());
            }
        }
        // Sort deterministically so archives are reproducible across operating systems.
        std::sort(targets.begin(), targets.end(), [](const auto& a, const auto& b) {
            return a.second < b.second;
        });
    } else {
        throw std::runtime_error("Input path must be a regular file or directory: " + inputPath.string());
    }

    if (archivePath.has_parent_path()) {
        fs::create_directories(archivePath.parent_path());
    }

    std::ofstream out(archivePath, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error("Failed to create archive file: " + archivePath.string());
    }

    // Write 16-byte archive header.
    out.write(kArchiveMagic.data(), 4);
    binary_io::writeU8(out, kFormatVersion);
    binary_io::writeU8(out, 0);    // Reserved
    binary_io::writeU16LE(out, 0); // Reserved
    binary_io::writeU64LE(out, targets.size());

    ArchiveStats stats;
    stats.fileCount = targets.size();

    for (const auto& [diskPath, relPath] : targets) {
        if (relPath.size() > 65535) {
            throw std::runtime_error("Entry path exceeds 65535 bytes: " + relPath);
        }

        const auto rawBytes = readFileBytes(diskPath);
        const uint32_t checksum = Crc32::compute(rawBytes);
        const auto compressed = compressBuffer(rawBytes, mode);

        // Write entry metadata.
        binary_io::writeU16LE(out, static_cast<uint16_t>(relPath.size()));
        out.write(relPath.data(), static_cast<std::streamsize>(relPath.size()));
        binary_io::writeU8(out, static_cast<uint8_t>(compressed.actualMode));
        binary_io::writeU64LE(out, rawBytes.size());
        binary_io::writeU64LE(out, compressed.intermediateSize);
        binary_io::writeU64LE(out, compressed.payload.size());
        binary_io::writeU32LE(out, checksum);
        out.write(reinterpret_cast<const char*>(compressed.codeLengths.data()),
                  static_cast<std::streamsize>(compressed.codeLengths.size()));

        // Write compressed payload.
        if (!compressed.payload.empty()) {
            out.write(reinterpret_cast<const char*>(compressed.payload.data()),
                      static_cast<std::streamsize>(compressed.payload.size()));
        }

        stats.totalOriginalBytes += rawBytes.size();
        stats.totalCompressedBytes += compressed.payload.size();
    }

    if (!out) {
        throw std::runtime_error("I/O error while finalizing archive: " + archivePath.string());
    }

    const auto endTime = std::chrono::steady_clock::now();
    stats.elapsedSeconds = std::chrono::duration<double>(endTime - startTime).count();
    return stats;
}

ArchiveStats Archiver::decompressPath(
    const fs::path& archivePath,
    const fs::path& outputDir
) {
    const auto startTime = std::chrono::steady_clock::now();

    std::ifstream in(archivePath, std::ios::binary);
    if (!in) {
        throw std::runtime_error("Failed to open archive: " + archivePath.string());
    }

    uint64_t entryCount = 0;
    validateArchiveHeader(in, entryCount);
    fs::create_directories(outputDir);

    ArchiveStats stats;
    stats.fileCount = static_cast<std::size_t>(entryCount);

    for (uint64_t i = 0; i < entryCount; ++i) {
        const FileEntry entry = readEntryHeader(in);
        const fs::path targetPath = resolveSafeOutputPath(outputDir, entry.relativePath);

        std::vector<std::byte> payload(static_cast<std::size_t>(entry.compressedSize));
        if (entry.compressedSize > 0 &&
            !in.read(reinterpret_cast<char*>(payload.data()),
                     static_cast<std::streamsize>(entry.compressedSize))) {
            throw std::runtime_error("Truncated payload in archive for: " + entry.relativePath);
        }

        const auto restored = decompressBuffer(entry, payload);
        if (restored.size() != entry.originalSize) {
            throw std::runtime_error("Restored byte count mismatch for: " + entry.relativePath);
        }

        const uint32_t actualCrc = Crc32::compute(restored);
        if (actualCrc != entry.crc32) {
            throw std::runtime_error("CRC32 integrity check FAILED for: " + entry.relativePath);
        }

        writeFileBytes(targetPath, restored);

        stats.totalOriginalBytes += restored.size();
        stats.totalCompressedBytes += payload.size();
    }

    const auto endTime = std::chrono::steady_clock::now();
    stats.elapsedSeconds = std::chrono::duration<double>(endTime - startTime).count();
    return stats;
}

std::vector<FileEntry> Archiver::inspectArchive(const fs::path& archivePath) {
    std::ifstream in(archivePath, std::ios::binary);
    if (!in) {
        throw std::runtime_error("Failed to open archive: " + archivePath.string());
    }

    uint64_t entryCount = 0;
    validateArchiveHeader(in, entryCount);

    std::vector<FileEntry> entries;
    entries.reserve(static_cast<std::size_t>(entryCount));

    for (uint64_t i = 0; i < entryCount; ++i) {
        FileEntry entry = readEntryHeader(in);

        // Seek directly past the compressed payload without reading or decompressing it.
        if (entry.compressedSize > 0) {
            in.seekg(static_cast<std::streamoff>(entry.compressedSize), std::ios::cur);
            if (!in) {
                throw std::runtime_error("Truncated archive while seeking past: " + entry.relativePath);
            }
        }

        entries.push_back(std::move(entry));
    }

    return entries;
}

} // namespace czip