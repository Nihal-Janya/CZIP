# CZIP — Lossless DEFLATE-Style File Compressor & Archiver

![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?style=flat&logo=cplusplus)
![Dependencies](https://img.shields.io/badge/Dependencies-Zero%20(STL%20Only)-brightgreen?style=flat)

**CZIP** is a standalone, lossless file compression and archiving utility built from scratch in **Modern C++20**. Built without third-party compression libraries (`zlib`, `zstd`, or `libarchive`), CZIP operates directly on raw binary byte streams to pack individual files or recursive directory trees into a custom `.czip` binary archive and restore them bit-for-bit intact.

Under the hood, the engine pairs a **32 KB hash-chained LZ77** sliding-window matcher with **Canonical Huffman Coding** and verifies every payload using a compile-time `constexpr` **IEEE 802.3 CRC32** checksum.

---

## Key Features

- **Zero External Dependencies:** The entire engine and test suite use only the C++20 Standard Library (`<bit>`, `<span>`, `<filesystem>`, `<chrono>`, `<queue>`, `<array>`).
- **DEFLATE-Lite Pipeline:** Compresses repeated byte sequences via LZ77 `(distance, length)` back-references and reduces statistical skew via Canonical Huffman entropy coding (15-bit Kraft-compliant length cap, tree-less O(1) canonical decoding).
- **Automatic High-Entropy Fallback:** Switches to `Mode 0 (Store)` for already-compressed or incompressible inputs (such as `.jpg`, `.png`, `.mp4`, or `.zip`) so archives do not inflate.
- **Bit-Exact Integrity Verification:** Computes CRC32 checksums on input and validates restored bytes during extraction, rejecting corrupted archives.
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
│       ├── bit_io.hpp          # [Done] BitWriter & BitReader over byte streams
│       ├── crc32.hpp           # [Done] Constexpr IEEE 802.3 CRC32 calculator
│       ├── huffman.hpp         # [Done] Canonical Huffman tree builder, encoder & decoder
│       ├── lz77.hpp            # [Next] 32 KB hash-chained sliding-window matcher
│       ├── binary_format.hpp   # [Planned] .czip header structs, magic bytes & mode enums
│       └── archiver.hpp        # [Planned] Multi-file & directory archive orchestrator
├── src/
│   ├── bit_io.cpp              # [Done]
│   ├── crc32.cpp               # [Done]
│   ├── huffman.cpp             # [Done]
│   ├── lz77.cpp                # [Next]
│   ├── archiver.cpp            # [Planned]
│   └── main.cpp                # [Planned] CLI entry point & throughput benchmark reporter
├── tests/
│   ├── test_1.cpp              # [Done] Step 1 unit tests (CRC32 & BitWriter/BitReader)
│   ├── test_2.cpp              # [Done] Step 2 unit tests (Canonical Huffman & 15-bit cap)
│   ├── test_3.cpp              # [Next] Step 3 unit tests (LZ77 sliding-window matcher)
│   └── test_roundtrip.cpp      # [Planned] Full file/folder round-trips & corruption checks
└── benchmarks/
    └── corpus_runner.cpp       # [Planned] Canterbury Corpus & custom workload profiler
```

---

## Getting Started

### Prerequisites
A **C++20-compliant compiler**:
- **GCC** `11+` (Linux, macOS, or Windows MinGW)
- **Clang** `14+`
- **MSVC** `19.30+` (Visual Studio 2022)

### Clone & Setup

```powershell
git clone [https://github.com/](https://github.com/)<your-username>/czip.git
cd czip
mkdir build
```

### Run Unit Tests

**Step 1 — CRC32 & Bit I/O (`tests/test_1.cpp`):**
```powershell
g++ -std=c++20 -O2 -Wall -Wextra -Wpedantic -Iinclude src/crc32.cpp src/bit_io.cpp tests/test_1.cpp -o build/test_1.exe
.\build\test_1.exe
```

**Step 2 — Canonical Huffman Codec (`tests/test_2.cpp`):**
```powershell
g++ -std=c++20 -O2 -Wall -Wextra -Wpedantic -Iinclude src/crc32.cpp src/bit_io.cpp src/huffman.cpp tests/test_2.cpp -o build/test_2.exe
.\build\test_2.exe
```

**MSVC (Windows Developer Command Prompt):**
```bat
cl /std:c++20 /O2 /W4 /EHsc /Iinclude src\crc32.cpp src\bit_io.cpp src\huffman.cpp tests\test_2.cpp /Fe:build\test_2.exe
build\test_2.exe
```

### Build Full CLI Executable (Once Step 4 is Complete)

```powershell
g++ -std=c++20 -O3 -Wall -Wextra -Wpedantic -Iinclude src/archiver.cpp src/bit_io.cpp src/crc32.cpp src/huffman.cpp src/lz77.cpp src/main.cpp -o build/czip.exe
```

---

## CLI Usage (Target Interface)

### Compress a Single File or Directory

```powershell
# Automatic mode (uses DeflateLite, falls back to Store if incompressible)
.\build\czip.exe compress .\data\logs.csv logs.czip

# Compress an entire folder recursively with explicit DEFLATE-Lite mode
.\build\czip.exe compress .\src project_src.czip --mode deflate

# Compress using Canonical Huffman only (for comparison benchmarks)
.\build\czip.exe compress .\alice29.txt alice_huff.czip --mode huffman
```

### Decompress & Verify Integrity

```powershell
# Extract to a target file or output directory and verify CRC32 checksums
.\build\czip.exe decompress project_src.czip .\restored_src
```

### Inspect an Archive Without Extracting

```powershell
# List contained files, codec modes, ratios, space savings, and CRC32 values
.\build\czip.exe info project_src.czip
```

---

## Supported Inputs & Expected Behavior

CZIP reads every file as an opaque sequence of raw bytes (`std::span<const std::byte>`), making it format-agnostic:

| File Category | Examples | Expected Compression Behavior |
| :--- | :--- | :--- |
| **Source Code, Logs & Text** | `.cpp`, `.h`, `.py`, `.html`, `.json`, `.csv`, `.log`, `.txt` | **~50% – 75% size reduction** (`2.0x – 4.0x` ratio) via LZ77 + Huffman |
| **Uncompressed Raw Binaries** | `.bmp`, `.wav`, raw telemetry dumps | **~20% – 50% size reduction** (`1.25x – 2.0x` ratio) |
| **Already-Compressed / High Entropy** | `.jpg`, `.png`, `.mp4`, `.zip`, `.pdf` | Automatic **`Mode 0 (Store)`** fallback; stored raw with CRC32 |

---

## Benchmarks & Evaluation

Benchmarks are evaluated against the standard **Canterbury Corpus** (`2,810,784 bytes` across 11 files) plus mixed C++/CSV/PNG workloads once Step 4 is complete:

```powershell
g++ -std=c++20 -O3 -Iinclude src/archiver.cpp src/bit_io.cpp src/crc32.cpp src/huffman.cpp src/lz77.cpp benchmarks/corpus_runner.cpp -o build/corpus_runner.exe
.\build\corpus_runner.exe .\benchmarks\canterbury\
```

| Dataset File | Category | Original Size | Huffman-Only | DeflateLite (LZ77+Huff) | Space Saved | Integrity |
| :--- | :--- | ---: | ---: | ---: | ---: | :---: |
| `alice29.txt` | English prose | 152,089 B | *TBD* | *TBD* | *TBD* | `CRC32 OK` |
| `fields.c` | C source code | 11,150 B | *TBD* | *TBD* | *TBD* | `CRC32 OK` |
| `cp.html` | HTML markup | 24,603 B | *TBD* | *TBD* | *TBD* | `CRC32 OK` |
| `kennedy.xls` | Spreadsheet | 1,029,744 B | *TBD* | *TBD* | *TBD* | `CRC32 OK` |
| `sum` | SPARC binary | 38,240 B | *TBD* | *TBD* | *TBD* | `CRC32 OK` |

---

## Development Roadmap

- [x] Project specification, `.czip` binary framing design, and modular C++20 layout
- [x] **Step 1 (Foundation):** `BitWriter`, `BitReader`, and compile-time `constexpr` `Crc32` with verified unit tests (`tests/test_1.cpp`)
- [x] **Step 2 (Entropy Coding):** `HuffmanCodec` (Canonical Huffman tree builder, 15-bit Kraft length limiter, tree-less decoder) with verified unit tests (`tests/test_2.cpp`)
- [ ] **Step 3 (Dictionary Matching):** `Lz77Compressor` (32 KB hash-chained sliding-window matcher)
- [ ] **Step 4 (Archiver & CLI):** `.czip` binary header framing, recursive `std::filesystem` archiver, `Store` fallback, CLI (`compress`, `decompress`, `info`), and Canterbury Corpus benchmarks