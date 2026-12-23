# CZIP — Lossless DEFLATE-Style File Compressor & Archiver

![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?style=flat&logo=cplusplus)
![Dependencies](https://img.shields.io/badge/Dependencies-Zero%20(STL%20Only)-brightgreen?style=flat)
![CI](https://github.com/<your-username>/czip/actions/workflows/ci.yml/badge.svg)
![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)

**CZIP** is a standalone, lossless command-line file compression and archiving utility written from scratch in **Modern C++20**. Built without third-party compression libraries (`zlib`, `zstd`, or `libarchive`), CZIP operates directly on raw binary byte streams to pack individual files or recursive directory trees into a portable `.czip` binary archive and restore them bit-for-bit intact.

Under the hood, the engine pairs a **32 KB hash-chained LZ77** sliding-window matcher with **Canonical Huffman Coding** (15-bit Kraft-compliant length cap) and validates every extracted payload against a compile-time `constexpr` **IEEE 802.3 CRC32** checksum.

---

## Key Features

- **Zero External Dependencies:** Built strictly on the C++20 Standard Library (`<bit>`, `<span>`, `<filesystem>`, `<chrono>`, `<queue>`, `<array>`).
- **DEFLATE-Lite Pipeline:** Eliminates repeated byte sequences via 32 KB LZ77 `(distance, length)` back-references, followed by Canonical Huffman entropy coding with bounded canonical decoding ($L_{\max} = 15$).
- **Automatic High-Entropy Fallback:** In `auto` mode, switches to `Mode 0 (Store)` for already-compressed or incompressible inputs (`.jpg`, `.png`, `.mp4`, `.zip`) so archives do not inflate.
- **Bit-Exact Integrity & Security:** Verifies every extracted file against its stored CRC32 checksum and rejects Zip-Slip path traversal (`..` or absolute paths) during extraction.
- **Recursive Directory Archiving:** Packs nested folder hierarchies deterministically via `std::filesystem` with normalized `/` path separators for cross-platform extraction.
- **Built-In Profiling:** Measures compression ratio, space savings (%), elapsed time (ms), and throughput (MB/s) using `std::chrono::steady_clock`.

---

## Quick Demo

<!-- Replace the sample terminal output below with actual output from running czip on your machine -->
```text
$ czip compress ./src build/src_backup.czip
[CZIP] Packed 6 files | 48.2 KB -> 14.9 KB (69.1% saved, 3.23x) in 4.1 ms (11.8 MB/s)

$ czip info build/src_backup.czip
Mode         Original    Compressed   Saved    CRC32       Path
DeflateLite  12480 B     3612 B       71.1%    0x8A1F4C02  archiver.cpp
DeflateLite  9840 B      2944 B       70.1%    0x3E7B11D9  huffman.cpp
...

$ czip decompress build/src_backup.czip build/restored_src
[CZIP] Extracted 6 files | All CRC32 checksums verified OK in 1.8 ms (26.8 MB/s)
```

---

## Benchmarks

<!-- Run czip against the Canterbury or Silesia corpus and populate real numbers + your CPU/compiler -->
*Measured on `<Your CPU>` (`-O3`, C++20). Comparison against `gzip -6` on standard corpus files:*

| File | Category | Original Size | `czip (huffman)` | `czip (deflate)` | `czip` Enc / Dec (MB/s) | `gzip -6` |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: |
| `alice29.txt` | English prose | 152 KB | *TBD* | *TBD* | *TBD* | *TBD* |
| `fields.c` | C source code | 11 KB | *TBD* | *TBD* | *TBD* | *TBD* |
| `kennedy.xls` | Binary spreadsheet | 1.0 MB | *TBD* | *TBD* | *TBD* | *TBD* |
| `sample.jpg` | High-entropy media | *TBD* | Store fallback | Store fallback | *TBD* | *TBD* |

---

## Compression Pipeline

```mermaid
flowchart LR
    A[Raw Input Bytes] --> B[CRC32 Checksum]
    A --> C[LZ77 Matcher<br/>32 KB Sliding Window]
    C --> D[Flag-Byte Token Packer]
    D --> E[Canonical Huffman<br/>Entropy Coder]
    E --> F[BitWriter<br/>64-bit Accumulator]
    F --> G{Compressed < Original?}
    G -- Yes --> H[Write .czip Entry +<br/>DeflateLite Payload]
    G -- No --> I[Write .czip Entry +<br/>Mode 0 Store Fallback]
    B --> H
    B --> I
```

---

## Custom `.czip` Binary Format

All multi-byte integers are serialized explicitly in **little-endian** byte order for portability across compilers and architectures.

### 1. Archive Header (`16 bytes`)

| Offset | Field | Size | Description |
| :--- | :--- | :--- | :--- |
| `0x00` | **Magic Bytes** | `4 bytes` | ASCII `"CZIP"` signature to reject invalid files |
| `0x04` | **Format Version** | `1 byte` | Format version (`1`) |
| `0x05` | **Reserved** | `3 bytes` | Reserved flags/padding (`0`) |
| `0x08` | **Entry Count** | `8 bytes` | `uint64_t` number of file entries in the archive |

### 2. File Entry Layout (Repeated `Entry Count` Times)

| Field | Size | Description |
| :--- | :--- | :--- |
| **Path Length** | `2 bytes` | `uint16_t` byte length of the relative path |
| **Relative Path** | `Variable` | Forward-slash (`/`) normalized relative file path |
| **Codec Mode** | `1 byte` | `0` = Store, `1` = HuffmanOnly, `2` = DeflateLite |
| **Original Size** | `8 bytes` | `uint64_t` exact uncompressed byte count |
| **Intermediate Size** | `8 bytes` | `uint64_t` packed LZ77 byte count (`originalSize` for non-DeflateLite) |
| **Compressed Size** | `8 bytes` | `uint64_t` payload byte count stored on disk |
| **CRC32 Checksum** | `4 bytes` | `uint32_t` IEEE 802.3 checksum of original raw bytes |
| **Code Lengths** | `256 bytes` | Bit-length of each symbol's Canonical Huffman code (`0` if unused) |
| **Payload Stream** | `Variable` | Packed bit-level compressed stream (or raw bytes in `Store` mode) |

---

## Architecture & Class Diagram

```mermaid
classDiagram
    class Archiver {
        +compressPath(input: path, archive: path, mode: CodecMode)$ ArchiveStats
        +decompressPath(archive: path, outputDir: path)$ ArchiveStats
        +inspectArchive(archive: path)$ vector~FileEntry~
    }

    class ArchiveStats {
        +size_t fileCount
        +uint64_t totalOriginalBytes
        +uint64_t totalCompressedBytes
        +double elapsedSeconds
        +spaceSavingsPercent() double
        +throughputMBps() double
    }

    class FileEntry {
        +string relativePath
        +CodecMode mode
        +uint64_t originalSize
        +uint64_t intermediateSize
        +uint64_t compressedSize
        +uint32_t crc32
        +array~uint8_t, 256~ codeLengths
    }

    class CodecMode {
        <<enumeration>>
        Store = 0
        HuffmanOnly = 1
        DeflateLite = 2
        Auto = 3
    }

    class Crc32 {
        +compute(data: span~const byte~)$ uint32_t
        -kTable: array~uint32_t, 256~$
    }

    class Lz77Compressor {
        -windowSize_: size_t
        -maxMatchLen_: size_t
        +encode(input: span~const byte~) vector~Lz77Token~
        +decode(tokens: span~const Lz77Token~)$ vector~byte~
        +packTokens(tokens: span~const Lz77Token~)$ vector~byte~
        +unpackTokens(packed: span~const byte~)$ vector~Lz77Token~
    }

    class Lz77Token {
        +bool isMatch
        +uint8_t literal
        +uint16_t distance
        +uint16_t length
    }

    class HuffmanCodec {
        +encode(data: span~const byte~, writer: BitWriter)$ array~uint8_t, 256~
        +decode(reader: BitReader, codeLengths: span~const uint8_t, 256~, outSize: uint64_t)$ vector~byte~
        -buildCodeLengths(freqs: span~const uint64_t, 256~)$ array~uint8_t, 256~
        -buildCanonicalCodes(lengths: span~const uint8_t, 256~)$ array~uint32_t, 256~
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
        +readBit() uint32_t
        +hasMore() bool
    }

    Archiver --> ArchiveStats : returns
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
├── CMakeLists.txt
├── LICENSE
├── README.md
├── .github/workflows/ci.yml
├── include/czip/
│   ├── bit_io.hpp          # BitWriter & BitReader (MSB-first 64-bit accumulator)
│   ├── crc32.hpp           # Compile-time constexpr IEEE 802.3 CRC32
│   ├── huffman.hpp         # Canonical Huffman encoder & bounded decoder
│   ├── lz77.hpp            # 32 KB hash-chained sliding-window matcher & token packer
│   ├── binary_format.hpp   # .czip framing constants, FileEntry, CodecMode & LE I/O
│   └── archiver.hpp        # Multi-file & recursive directory archive orchestrator
├── src/
│   ├── bit_io.cpp
│   ├── crc32.cpp
│   ├── huffman.cpp
│   ├── lz77.cpp
│   ├── archiver.cpp
│   └── main.cpp            # CLI entry point (compress, decompress, info)
└── tests/
    ├── test_bit_io_crc32.cpp   # CRC32 test vectors & BitWriter/BitReader edge cases
    ├── test_huffman.cpp        # Canonical Huffman edge cases & 15-bit length cap
    ├── test_lz77.cpp           # LZ77 wraparound, overlapping matches & DeflateLite
    └── test_archiver.cpp       # Recursive archiving, Store fallback & tamper detection
```

---

## Build & Test

### Prerequisites
- A **C++20** compiler: **GCC 11+**, **Clang 14+**, or **MSVC 19.30+ (VS 2022)**
- **CMake 3.20+**

### Build and Run Tests (CMake + CTest)

```bash
git clone [https://github.com/](https://github.com/)<your-username>/czip.git
cd czip

cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

<details>
<summary>Alternative: Manual single-command build without CMake</summary>

```bash
mkdir -p build
g++ -std=c++20 -O3 -Wall -Wextra -Wpedantic -Iinclude \
    src/crc32.cpp src/bit_io.cpp src/huffman.cpp src/lz77.cpp src/archiver.cpp src/main.cpp \
    -o build/czip
```

</details>

<details>
<summary>Optional: Add <code>czip</code> to your system PATH</summary>

**Windows (PowerShell — from repo root):**
```powershell
$binDir = (Resolve-Path .\build).Path
$userPath = [Environment]::GetEnvironmentVariable("Path", "User")
if ($userPath -notlike "*$binDir*") {
    $newPath = if ([string]::IsNullOrWhiteSpace($userPath)) { $binDir } else { "$($userPath.TrimEnd(';'));$binDir" }
    [Environment]::SetEnvironmentVariable("Path", $newPath, "User")
}
$env:Path += ";$binDir"
Get-Command czip
```

**Linux / macOS:**
```bash
echo "export PATH=\"$PWD/build:\$PATH\"" >> ~/.bashrc
source ~/.bashrc
```

</details>

---

## CLI Usage

### Compress a File or Directory

```bash
# Automatic mode (DeflateLite with automatic Store fallback if incompressible)
czip compress ./src build/src_backup.czip

# Explicit DEFLATE-Lite mode
czip compress ./src build/src_deflate.czip --mode deflate

# Canonical Huffman only (useful for ratio comparisons)
czip compress ./README.md build/readme_huff.czip --mode huffman

# Store uncompressed with CRC32 verification only
czip compress ./assets build/assets_store.czip --mode store
```

### Inspect an Archive Without Extracting

```bash
czip info build/src_backup.czip
```

### Decompress & Verify Integrity

```bash
czip decompress build/src_backup.czip build/restored_src
```

---

## Design Trade-offs & Current Limitations

- **In-memory buffering:** Files are currently loaded into memory per entry before encoding/decoding; chunked streaming I/O is planned for multi-GB files.
- **Single-threaded execution:** Compression runs on a single thread; block-level parallelism is on the v2 roadmap.
- **Store-mode header overhead:** Entry headers currently serialize the fixed 256-byte Huffman code-length table even in `Mode 0 (Store)`.
- **Metadata scope:** Preserves relative directory hierarchy and bit-exact file payloads, but does not preserve POSIX permissions, timestamps, or symlinks.

---

## Roadmap

- [ ] **Format v2:** Omit the 256-byte code-length table on `Mode 0 (Store)` entries to cut incompressible overhead.
- [ ] **Streaming I/O:** Chunked block compression to handle files larger than available RAM with bounded memory usage.
- [ ] **LZ77 Lazy Matching:** One-byte lookahead matching for tighter compression ratios closer to `zlib -6`.
- [ ] **Multi-threaded Block Compression:** Parallelize independent chunks/files using a C++20 worker thread pool.
- [ ] **Fuzz Testing:** Add `libFuzzer` targets for `BitReader`, `HuffmanCodec::decode`, and `Archiver::decompressPath` to harden against malformed archives.

---

## License

Released under the [MIT License](LICENSE).