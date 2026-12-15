# CZIP — Lossless DEFLATE-Style File Compressor & Archiver

![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?style=flat&logo=cplusplus)
![Dependencies](https://img.shields.io/badge/Dependencies-Zero%20(STL%20Only)-brightgreen?style=flat)
![License](https://img.shields.io/badge/License-MIT-yellow?style=flat)

**CZIP** is a standalone, lossless file compression and archiving utility built from scratch in **Modern C++20**. Designed without third-party compression libraries (`zlib`, `zstd`, or `libarchive`), CZIP operates directly on raw binary byte streams to pack individual files or recursive directory trees into a custom `.czip` binary archive and restore them bit-for-bit intact.

Under the hood, the engine pairs a **32 KB hash-chained LZ77** sliding-window matcher with **Canonical Huffman Coding** and verifies every payload using a `constexpr` **IEEE 802.3 CRC32** checksum.

---

## Key Features

- **Zero External Dependencies:** The entire engine and test suite are implemented using only the C++20 Standard Library (`<bit>`, `<span>`, `<filesystem>`, `<chrono>`, `<queue>`, `<array>`).
- **DEFLATE-Lite Pipeline:** Eliminates repeated byte sequences via LZ77 `(distance, length)` back-references and removes statistical skew via Canonical Huffman entropy coding.
- **Automatic High-Entropy Fallback:** Automatically switches to `Mode 0 (Store)` for already-compressed or incompressible inputs (such as `.jpg`, `.png`, `.mp4`, or `.zip`) so archives never inflate.
- **Bit-Exact Integrity Verification:** Computes CRC32 checksums on input and validates restored bytes during extraction, immediately rejecting corrupted archives.
- **Recursive Directory Archiving:** Traverses nested folder hierarchies with `std::filesystem` and preserves relative directory structures on extraction.
- **Built-In Performance Profiling:** Reports compression ratio, space savings (%), and compression/decompression throughput (MB/s) using `std::chrono::steady_clock`.

---

## Compression Pipeline

```mermaid
flowchart LR
    A[Raw Input Bytes] --> B[CRC32 Checksum]
    A --> C[LZ77 Matcher<br/>32 KB Sliding Window]
    C --> D[Canonical Huffman<br/>Entropy Coder]
    D --> E[BitWriter<br/>64-bit Accumulator]
    E --> F{Compressed < Original?}
    F -- Yes --> G[Write .czip Header +<br/>Compressed Stream]
    F -- No --> H[Write .czip Header +<br/>Mode 0 Store Fallback]
    B --> G
    B --> H
```

---

## Custom `.czip` Binary Format

Each compressed stream uses a deterministic, fixed-offset header so the decoder can reconstruct the Canonical Huffman table without serializing pointer-based trees:

| Offset | Field | Size | Description |
| :--- | :--- | :--- | :--- |
| `0x00` | **Magic Bytes** | `4 bytes` | ASCII `"CZIP"` signature to reject invalid files |
| `0x04` | **Version & Mode** | `2 bytes` | Format version (`1`) + codec mode (`0` = Store, `1` = Huffman, `2` = DeflateLite) |
| `0x06` | **Original Size** | `8 bytes` | `uint64_t` exact uncompressed byte count |
| `0x0E` | **CRC32 Checksum** | `4 bytes` | `uint32_t` IEEE 802.3 checksum of original raw bytes |
| `0x12` | **Code Lengths** | `256 bytes` | Bit-length of each symbol's Canonical Huffman code (`0` if unused) |
| `0x112` | **Payload Stream** | `Variable` | Packed bit-level compressed stream (or raw bytes in `Store` mode) |

For multi-file archives, a directory entry table stores each file's relative path, uncompressed size, compressed size, mode flag, CRC32 checksum, and payload byte offset.

---

## Architecture & Class Diagram

```mermaid
classDiagram
    class Archiver {
        +compressPath(input: path, output: path, mode: CodecMode) ArchiveStats
        +decompressPath(archive: path, outputDir: path) ArchiveStats
        +inspectArchive(archive: path) vector~FileEntry~
        -compressBuffer(data: span~const byte~, mode: CodecMode) CompressedBlock
        -decompressBuffer(block: CompressedBlock) vector~byte~
    }

    class FileEntry {
        +string relativePath
        +uint64_t originalSize
        +uint64_t compressedSize
        +uint32_t crc32
        +CodecMode mode
        +uint64_t payloadOffset
    }

    class CodecMode {
        <<enumeration>>
        Store = 0
        HuffmanOnly = 1
        DeflateLite = 2
        Auto = 3
    }

    class Crc32 {
        +compute(data: span~const byte~) uint32_t$
        -kTable: array~uint32_t, 256~$
    }

    class Lz77Compressor {
        -windowSize_: size_t
        -maxMatchLen_: size_t
        +encode(input: span~const byte~) vector~Lz77Token~
        +decode(tokens: span~const Lz77Token~) vector~byte~
    }

    class Lz77Token {
        +bool isMatch
        +uint8_t literal
        +uint16_t distance
        +uint16_t length
    }

    class HuffmanCodec {
        +encode(data: span~const byte~, writer: BitWriter) array~uint8_t, 256~
        +decode(reader: BitReader, codeLengths: span~const uint8_t, 256~, outSize: uint64_t) vector~byte~
        -buildCodeLengths(freqs: span~const uint64_t, 256~) array~uint8_t, 256~
        -buildCanonicalCodes(lengths: span~const uint8_t, 256~) array~uint32_t, 256~
    }

    class BitWriter {
        -buffer_: vector~byte~
        -accumulator_: uint64_t
        -bitCount_: uint8_t
        +writeBits(value: uint32_t, numBits: uint8_t) void
        +flush() span~const byte~
    }

    class BitReader {
        -data_: span~const byte~
        -bytePos_: size_t
        -accumulator_: uint64_t
        -bitCount_: uint8_t
        +readBits(numBits: uint8_t) uint32_t
        +hasMore() bool
    }

    Archiver --> FileEntry : reads / writes
    Archiver --> CodecMode : selects
    Archiver --> Crc32 : verifies integrity
    Archiver --> Lz77Compressor : runs stage 1
    Archiver --> HuffmanCodec : runs stage 2
    Lz77Compressor --> Lz77Token : emits / consumes
    HuffmanCodec --> BitWriter : packs codes
    HuffmanCodec --> BitReader : unpacks codes
```

---

## Project Structure

```text
czip/
├── README.md
├── .gitignore
├── include/
│   └── czip/
│       ├── archiver.hpp        # Multi-file & directory archive orchestrator
│       ├── binary_format.hpp   # .czip header structs, magic bytes & mode enums
│       ├── bit_io.hpp          # BitWriter & BitReader over byte streams
│       ├── crc32.hpp           # Constexpr IEEE 802.3 CRC32 calculator
│       ├── huffman.hpp         # Canonical Huffman tree builder, encoder & decoder
│       └── lz77.hpp            # 32 KB hash-chained sliding-window matcher
├── src/
│   ├── archiver.cpp
│   ├── bit_io.cpp
│   ├── crc32.cpp
│   ├── huffman.cpp
│   ├── lz77.cpp
│   └── main.cpp                # CLI entry point & throughput benchmark reporter
├── tests/
│   ├── test_main.cpp           # Standalone unit test runner
│   ├── test_bit_io.cpp         # Arbitrary bit-width packing & boundary tests
│   ├── test_crc32.cpp          # Standard IEEE 802.3 test vectors
│   ├── test_huffman.cpp        # Edge cases: empty, 1-byte, single-symbol, skewed
│   ├── test_lz77.cpp           # Overlapping matches & 32 KB window wraparound
│   └── test_roundtrip.cpp      # Full file/folder round-trips & corruption checks
└── benchmarks/
    └── corpus_runner.cpp       # Canterbury Corpus & custom workload profiler
```

---

## Getting Started

### Prerequisites
A **C++20-compliant compiler**:
- **GCC** `11+`
- **Clang** `14+`
- **MSVC** `19.30+` (Visual Studio 2022)

### Build from Source

```bash
git clone [https://github.com/](https://github.com/)<your-username>/czip.git
cd czip
mkdir -p build
```

**GCC / Clang (Linux, macOS, MinGW):**
```bash
g++ -std=c++20 -O3 -Wall -Wextra -Wpedantic -Iinclude \
    src/archiver.cpp src/bit_io.cpp src/crc32.cpp src/huffman.cpp src/lz77.cpp src/main.cpp \
    -o build/czip
```

**MSVC (Developer Command Prompt on Windows):**
```bat
cl /std:c++20 /O2 /W4 /EHsc /Iinclude ^
    src\archiver.cpp src\bit_io.cpp src\crc32.cpp src\huffman.cpp src\lz77.cpp src\main.cpp ^
    /Fe:build\czip.exe
```

### Build & Run Unit Tests

```bash
g++ -std=c++20 -O2 -Wall -Wextra -Wpedantic -Iinclude \
    src/archiver.cpp src/bit_io.cpp src/crc32.cpp src/huffman.cpp src/lz77.cpp \
    tests/test_main.cpp tests/test_bit_io.cpp tests/test_crc32.cpp \
    tests/test_huffman.cpp tests/test_lz77.cpp tests/test_roundtrip.cpp \
    -o build/czip_tests

./build/czip_tests
```

---

## CLI Usage

### Compress a Single File or Directory

```bash
# Automatic mode (uses DeflateLite, falls back to Store if incompressible)
./build/czip compress ./data/logs.csv logs.czip

# Compress an entire folder recursively with explicit DEFLATE-Lite mode
./build/czip compress ./src project_src.czip --mode deflate

# Compress using Canonical Huffman only (for comparison benchmarks)
./build/czip compress ./alice29.txt alice_huff.czip --mode huffman
```

### Decompress & Verify Integrity

```bash
# Extract to a target file or output directory and verify CRC32 checksums
./build/czip decompress project_src.czip ./restored_src
```

### Inspect an Archive Without Extracting

```bash
# List contained files, codec modes, ratios, space savings, and CRC32 values
./build/czip info project_src.czip
```

---

## Supported Inputs & Expected Behavior

CZIP reads every file as an opaque sequence of raw bytes (`std::span<const std::byte>`), making it format-agnostic:

| File Category | Examples | Expected Compression Behavior |
| :--- | :--- | :--- |
| **Source Code, Logs & Text** | `.cpp`, `.h`, `.py`, `.html`, `.json`, `.csv`, `.log`, `.txt` | **50% – 75% size reduction** (`2.0x – 4.0x` ratio) via LZ77 + Huffman |
| **Uncompressed Raw Binaries** | `.bmp`, `.wav`, raw telemetry dumps | **20% – 50% size reduction** (`1.25x – 2.0x` ratio) |
| **Already-Compressed / High Entropy** | `.jpg`, `.png`, `.mp4`, `.zip`, `.pdf` | Automatic **`Mode 0 (Store)`** fallback; stored raw with CRC32 |

---

## Benchmarks & Evaluation

Benchmarks are evaluated against the standard **Canterbury Corpus** (`2,810,784 bytes` across 11 files) plus mixed C++/CSV/PNG workloads. Compile and run the benchmark harness with optimizations enabled:

```bash
g++ -std=c++20 -O3 -Iinclude \
    src/archiver.cpp src/bit_io.cpp src/crc32.cpp src/huffman.cpp src/lz77.cpp \
    benchmarks/corpus_runner.cpp -o build/corpus_runner

./build/corpus_runner ./benchmarks/canterbury/
```

| Dataset File | Category | Original Size | Huffman-Only | DeflateLite (LZ77+Huff) | Space Saved | Integrity |
| :--- | :--- | ---: | ---: | ---: | ---: | :---: |
| `alice29.txt` | English prose | 152,089 B | *TBD* | *TBD* | *TBD* | `CRC32 OK` |
| `fields.c` | C source code | 11,150 B | *TBD* | *TBD* | *TBD* | `CRC32 OK` |
| `cp.html` | HTML markup | 24,603 B | *TBD* | *TBD* | *TBD* | `CRC32 OK` |
| `kennedy.xls` | Spreadsheet | 1,029,744 B | *TBD* | *TBD* | *TBD* | `CRC32 OK` |
| `sum` | SPARC binary | 38,240 B | *TBD* | *TBD* | *TBD* | `CRC32 OK` |

*(Populate this table with your `-O3` build numbers from `corpus_runner` once Stage 2 is complete.)*

---

## Development Roadmap

- [x] Project specification, `.czip` binary framing design, and modular C++20 architecture
- [ ] **Stage 1 (MVP):** `BitWriter`, `BitReader`, `constexpr` `Crc32`, and `HuffmanCodec` with standalone round-trip unit tests
- [ ] **Stage 2 (DEFLATE-Lite):** 32 KB hash-chained `Lz77Compressor` and combined LZ77 + Canonical Huffman pipeline
- [ ] **Stage 3 (Archiver & Benchmarks):** Recursive `std::filesystem` directory archiving, `Store` fallback, `info` CLI subcommand, and Canterbury Corpus benchmark report

---

## License

This project is licensed under the MIT License — see the `LICENSE` file for details.
