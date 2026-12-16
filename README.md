# CZIP — Lossless DEFLATE-Style File Compressor & Archiver

![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?style=flat&logo=cplusplus)
![Dependencies](https://img.shields.io/badge/Dependencies-Zero%20(STL%20Only)-brightgreen?style=flat)

**CZIP** is a standalone, lossless command-line file compression and archiving utility built from scratch in **Modern C++20**. Built without third-party compression libraries (`zlib`, `zstd`, or `libarchive`), CZIP operates directly on raw binary byte streams to pack individual files or recursive directory trees into a custom `.czip` binary archive and restore them bit-for-bit intact.

Under the hood, the engine pairs a **32 KB hash-chained LZ77** sliding-window matcher with **Canonical Huffman Coding** and verifies every extracted payload using a compile-time `constexpr` **IEEE 802.3 CRC32** checksum.

---

## Key Features

- **Zero External Dependencies:** The entire engine, CLI, and test suite use only the C++20 Standard Library (`<bit>`, `<span>`, `<filesystem>`, `<chrono>`, `<queue>`, `<array>`).
- **DEFLATE-Lite Pipeline:** Eliminates repeated byte sequences via 32 KB LZ77 `(distance, length)` back-references and removes statistical skew via Canonical Huffman coding (15-bit Kraft-compliant length cap, tree-less O(1) decoding).
- **Automatic High-Entropy Fallback:** In `auto` mode, switches to `Mode 0 (Store)` for already-compressed or incompressible inputs (such as `.jpg`, `.png`, `.mp4`, or `.zip`) so archives never inflate.
- **Bit-Exact Integrity & Security:** Verifies every extracted file against its stored CRC32 checksum and blocks Zip-Slip path traversal (`..` or absolute paths) during extraction.
- **Recursive Directory Archiving:** Packs nested folder hierarchies deterministically via `std::filesystem` using normalized `/` path separators for cross-platform extraction.
- **Built-In Profiling:** Reports compression ratio, space savings (%), elapsed time (ms), and throughput (MB/s) using `std::chrono::steady_clock`.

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

All multi-byte integers are serialized explicitly in **little-endian** byte order for portability across compilers and operating systems.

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
├── README.md
├── .gitignore
├── include/
│   └── czip/
│       ├── bit_io.hpp          # BitWriter & BitReader (MSB-first 64-bit accumulator)
│       ├── crc32.hpp           # Compile-time constexpr IEEE 802.3 CRC32 calculator
│       ├── huffman.hpp         # Canonical Huffman encoder & tree-less decoder
│       ├── lz77.hpp            # 32 KB hash-chained sliding-window matcher & token packer
│       ├── binary_format.hpp   # .czip archive constants, FileEntry, CodecMode & LE I/O
│       └── archiver.hpp        # Multi-file & recursive directory archive orchestrator
├── src/
│   ├── bit_io.cpp
│   ├── crc32.cpp
│   ├── huffman.cpp
│   ├── lz77.cpp
│   ├── archiver.cpp
│   └── main.cpp                # CLI entry point (compress, decompress, info)
└── tests/
    ├── test_1.cpp              # Step 1: CRC32 test vectors & BitWriter/BitReader
    ├── test_2.cpp              # Step 2: Canonical Huffman edge cases & 15-bit length cap
    ├── test_3.cpp              # Step 3: LZ77 wraparound, overlaps & DEFLATE-Lite showdown
    └── test_4.cpp              # Step 4: Recursive archiver, Store fallback & tamper detection
```

---

## Getting Started

### Prerequisites
A **C++20-compliant compiler**:
- **GCC** `11+` (Linux, macOS, or Windows MinGW)
- **Clang** `14+`
- **MSVC** `19.30+` (Visual Studio 2022)

### 1. Clone & Create Build Directory

**Windows (PowerShell):**
```powershell
git clone [https://github.com/](https://github.com/)<your-username>/czip.git
cd czip
mkdir build -Force
```

**Linux / macOS:**
```bash
git clone [https://github.com/](https://github.com/)<your-username>/czip.git
cd czip
mkdir -p build
```

---

### 2. Compile the Main `czip` Executable

**Windows (PowerShell with MinGW `g++`):**
```powershell
g++ -std=c++20 -O3 -Wall -Wextra -Wpedantic -Iinclude src/crc32.cpp src/bit_io.cpp src/huffman.cpp src/lz77.cpp src/archiver.cpp src/main.cpp -o build/czip.exe
```

**Windows (MSVC Developer Command Prompt):**
```bat
cl /std:c++20 /O2 /W4 /EHsc /Iinclude src\crc32.cpp src\bit_io.cpp src\huffman.cpp src\lz77.cpp src\archiver.cpp src\main.cpp /Fe:build\czip.exe
```

**Linux / macOS (`g++` or `clang++`):**
```bash
g++ -std=c++20 -O3 -Wall -Wextra -Wpedantic -Iinclude \
    src/crc32.cpp src/bit_io.cpp src/huffman.cpp src/lz77.cpp src/archiver.cpp src/main.cpp \
    -o build/czip
```

---

### 3. Add `czip` to Your System `PATH` (Run Globally as `czip`)

Adding the `build/` directory to your `PATH` lets you run `czip` from any directory without typing `.\build\czip.exe`.

#### Windows — PowerShell (Recommended)

Run from the project root directory:

```powershell
# 1. Permanently append the local build/ folder to your Windows User PATH
$binDir = (Resolve-Path .\build).Path
$userPath = [Environment]::GetEnvironmentVariable("Path", "User")
if ($userPath -notlike "*$binDir*") {
    $newPath = if ([string]::IsNullOrWhiteSpace($userPath)) { $binDir } else { "$($userPath.TrimEnd(';'));$binDir" }
    [Environment]::SetEnvironmentVariable("Path", $newPath, "User")
}

# 2. Refresh PATH in the current PowerShell session (new terminals load it automatically)
$env:Path += ";$binDir"

# 3. Verify
Get-Command czip
```

#### Windows — Settings GUI (Alternative)

1. Press the **Windows key**, search for **`Edit environment variables for your account`**, and press **Enter**.
2. Under **User variables**, select **`Path`** and click **Edit**.
3. Click **New**, paste the full path to your `build` folder (for example, `D:\Projects\C++\czip\build`), and click **OK**.
4. Restart your terminal or VS Code and run `czip` to confirm.

#### Linux / macOS

Add the `build` directory to your shell profile (`~/.bashrc` or `~/.zshrc`), then reload it:

```bash
echo "export PATH=\"$PWD/build:\$PATH\"" >> ~/.bashrc
source ~/.bashrc
```

---

### 4. Compile & Run Unit and Integration Tests

Run from the project root directory (replace `.exe` and `.\build\` with `./build/` on Linux/macOS):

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

**Step 3 — LZ77 Matcher & DEFLATE-Lite Pipeline (`tests/test_3.cpp`):**
```powershell
g++ -std=c++20 -O2 -Wall -Wextra -Wpedantic -Iinclude src/crc32.cpp src/bit_io.cpp src/huffman.cpp src/lz77.cpp tests/test_3.cpp -o build/test_3.exe
.\build\test_3.exe
```

**Step 4 — Recursive Archiver, Store Fallback & Corruption Rejection (`tests/test_4.cpp`):**
```powershell
g++ -std=c++20 -O2 -Wall -Wextra -Wpedantic -Iinclude src/crc32.cpp src/bit_io.cpp src/huffman.cpp src/lz77.cpp src/archiver.cpp tests/test_4.cpp -o build/test_4.exe
.\build\test_4.exe
```

---

## CLI Usage

*(If you did not add `build/` to `PATH`, replace `czip` with `.\build\czip.exe` on Windows or `./build/czip` on Linux/macOS.)*

### Compress a File or Directory

```powershell
# Automatic mode (uses DeflateLite, falls back to Store if incompressible)
czip compress .\src build\src_backup.czip

# Compress with explicit DEFLATE-Lite mode
czip compress .\src build\src_deflate.czip --mode deflate

# Compress using Canonical Huffman only (useful for ratio comparisons)
czip compress .\README.md build\readme_huff.czip --mode huffman

# Store uncompressed with CRC32 checksums only
czip compress .\assets build\assets_store.czip --mode store
```

### Inspect an Archive Without Extracting

```powershell
# Display codec mode, original/compressed sizes, space saved (%), and CRC32 for each entry
czip info build\src_backup.czip
```

### Decompress & Verify Integrity

```powershell
# Extract all files preserving directory structure and verify every CRC32 checksum
czip decompress build\src_backup.czip build\restored_src
```

---

## Supported Inputs & Expected Behavior

CZIP treats every file as an opaque sequence of raw bytes (`std::span<const std::byte>`), making it format-agnostic:

| File Category | Examples | Expected Compression Behavior |
| :--- | :--- | :--- |
| **Source Code, Logs & Text** | `.cpp`, `.hpp`, `.py`, `.html`, `.json`, `.csv`, `.log`, `.txt` | **~50% – 75%+ size reduction** (`2.0x – 4.0x+` ratio) via LZ77 + Huffman |
| **Uncompressed Raw Binaries** | `.bmp`, `.wav`, raw telemetry dumps | **~20% – 50% size reduction** (`1.25x – 2.0x` ratio) |
| **Already-Compressed / High Entropy** | `.jpg`, `.png`, `.mp4`, `.zip`, `.pdf` | Automatic **`Mode 0 (Store)`** fallback in `auto` mode; stored raw with CRC32 |

---

## Development Roadmap

- [x] Project specification, `.czip` binary framing design, and modular C++20 layout
- [x] **Step 1 (Foundation):** `BitWriter`, `BitReader`, and compile-time `constexpr` `Crc32` (`tests/test_1.cpp`)
- [x] **Step 2 (Entropy Coding):** `HuffmanCodec` with 15-bit Kraft length limiter and tree-less canonical decoding (`tests/test_2.cpp`)
- [x] **Step 3 (Dictionary Matching):** 32 KB hash-chained `Lz77Compressor` and flag-byte token packing (`tests/test_3.cpp`)
- [x] **Step 4 (Archiver & CLI):** Portable little-endian `.czip` framing, recursive `std::filesystem` `Archiver`, `Store` fallback, Zip-Slip validation, and `czip` CLI (`tests/test_4.cpp`)