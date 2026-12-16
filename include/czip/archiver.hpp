#pragma once

#include "czip/binary_format.hpp"

#include <cstdint>
#include <filesystem>
#include <vector>

namespace czip {

struct ArchiveStats {
    std::size_t fileCount = 0;
    uint64_t totalOriginalBytes = 0;
    uint64_t totalCompressedBytes = 0;
    double elapsedSeconds = 0.0;

    [[nodiscard]] double spaceSavingsPercent() const noexcept {
        if (totalOriginalBytes == 0) {
            return 0.0;
        }
        return (1.0 - static_cast<double>(totalCompressedBytes) /
                      static_cast<double>(totalOriginalBytes)) * 100.0;
    }

    [[nodiscard]] double throughputMBps() const noexcept {
        if (elapsedSeconds <= 0.0) {
            return 0.0;
        }
        const double megabytes = static_cast<double>(totalOriginalBytes) / (1024.0 * 1024.0);
        return megabytes / elapsedSeconds;
    }
};

class Archiver {
public:
    // Compresses a single file or recursively packs a directory into a .czip archive.
    [[nodiscard]] static ArchiveStats compressPath(
        const std::filesystem::path& inputPath,
        const std::filesystem::path& archivePath,
        CodecMode mode = CodecMode::Auto
    );

    // Extracts all entries from a .czip archive into `outputDir` and verifies every CRC32.
    [[nodiscard]] static ArchiveStats decompressPath(
        const std::filesystem::path& archivePath,
        const std::filesystem::path& outputDir
    );

    // Reads entry metadata from a .czip archive without decompressing payloads.
    [[nodiscard]] static std::vector<FileEntry> inspectArchive(
        const std::filesystem::path& archivePath
    );
};

} // namespace czip