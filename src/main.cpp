#include "czip/archiver.hpp"

#include <exception>
#include <iomanip>
#include <iostream>
#include <string>
#include <string_view>

namespace {

void printUsage() {
    std::cout
        << "CZIP - Lossless DEFLATE-Style File Compressor & Archiver (C++20)\n\n"
        << "Usage:\n"
        << "  czip compress <input_path> <archive.czip> [--mode auto|deflate|huffman|store]\n"
        << "  czip decompress <archive.czip> <output_dir>\n"
        << "  czip info <archive.czip>\n";
}

[[nodiscard]] czip::CodecMode parseMode(std::string_view flag) {
    if (flag == "auto")    return czip::CodecMode::Auto;
    if (flag == "deflate") return czip::CodecMode::DeflateLite;
    if (flag == "huffman") return czip::CodecMode::HuffmanOnly;
    if (flag == "store")   return czip::CodecMode::Store;
    throw std::invalid_argument("Unknown mode '" + std::string(flag) +
                                "' (expected auto, deflate, huffman, or store)");
}

void printStats(std::string_view action, const czip::ArchiveStats& stats) {
    std::cout << std::fixed << std::setprecision(2)
              << action << " " << stats.fileCount << " file(s)\n"
              << "  Original size:   " << stats.totalOriginalBytes << " bytes\n"
              << "  Compressed size: " << stats.totalCompressedBytes << " bytes (payloads)\n"
              << "  Space saved:     " << stats.spaceSavingsPercent() << "%\n"
              << "  Time elapsed:    " << (stats.elapsedSeconds * 1000.0) << " ms ("
              << stats.throughputMBps() << " MB/s)\n";
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc < 2) {
        printUsage();
        return 1;
    }

    const std::string_view command = argv[1];

    try {
        if (command == "compress") {
            if (argc != 4 && argc != 6) {
                printUsage();
                return 1;
            }

            czip::CodecMode mode = czip::CodecMode::Auto;
            if (argc == 6) {
                if (std::string_view(argv[4]) != "--mode") {
                    printUsage();
                    return 1;
                }
                mode = parseMode(argv[5]);
            }

            const auto stats = czip::Archiver::compressPath(argv[2], argv[3], mode);
            printStats("Compressed", stats);
            return 0;
        }

        if (command == "decompress") {
            if (argc != 4) {
                printUsage();
                return 1;
            }

            const auto stats = czip::Archiver::decompressPath(argv[2], argv[3]);
            printStats("Decompressed & verified", stats);
            return 0;
        }

        if (command == "info") {
            if (argc != 3) {
                printUsage();
                return 1;
            }

            const auto entries = czip::Archiver::inspectArchive(argv[2]);
            std::cout << "Archive: " << argv[2] << " (" << entries.size() << " file(s))\n\n"
                      << std::left << std::setw(13) << "Mode"
                      << std::right << std::setw(12) << "Original"
                      << std::setw(12) << "Compressed"
                      << std::setw(9) << "Saved"
                      << "  " << std::left << std::setw(10) << "CRC32"
                      << "Path\n"
                      << std::string(72, '-') << '\n';

            uint64_t totalOrig = 0;
            uint64_t totalComp = 0;

            for (const auto& e : entries) {
                totalOrig += e.originalSize;
                totalComp += e.compressedSize;
                const double saved = (e.originalSize == 0)
                    ? 0.0
                    : (1.0 - static_cast<double>(e.compressedSize) /
                             static_cast<double>(e.originalSize)) * 100.0;

                std::cout << std::left << std::setw(13) << czip::toString(e.mode)
                          << std::right << std::setw(12) << e.originalSize
                          << std::setw(12) << e.compressedSize
                          << std::setw(8) << std::fixed << std::setprecision(1) << saved << "%"
                          << "  " << std::hex << std::uppercase << std::setfill('0')
                          << std::setw(8) << e.crc32
                          << std::dec << std::setfill(' ') << "  "
                          << e.relativePath << '\n';
            }

            const double totalSaved = (totalOrig == 0)
                ? 0.0
                : (1.0 - static_cast<double>(totalComp) / static_cast<double>(totalOrig)) * 100.0;

            std::cout << std::string(72, '-') << '\n'
                      << "Total: " << totalOrig << " B -> " << totalComp << " B ("
                      << std::fixed << std::setprecision(1) << totalSaved << "% saved)\n";
            return 0;
        }

        printUsage();
        return 1;
    } catch (const std::exception& ex) {
        std::cerr << "[ERROR] " << ex.what() << '\n';
        return 1;
    }
}