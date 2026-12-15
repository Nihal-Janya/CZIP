#include "czip/huffman.hpp"

#include <algorithm>
#include <queue>
#include <stdexcept>
#include <utility>

namespace czip {

namespace {

// Tree node stored inside a flat std::vector arena (no raw `new`/`delete` pointers).
struct TreeNode {
    uint64_t freq = 0;
    int32_t symbol = -1; // 0..255 for leaves, -1 for internal parent nodes
    int32_t left = -1;   // Index into the `nodes` vector
    int32_t right = -1;
};

// Comparator for std::priority_queue so the smallest frequency sits on top (min-heap).
struct MinNodeCompare {
    const std::vector<TreeNode>* nodes = nullptr;

    bool operator()(int32_t a, int32_t b) const noexcept {
        if ((*nodes)[a].freq != (*nodes)[b].freq) {
            return (*nodes)[a].freq > (*nodes)[b].freq;
        }
        return a > b; // Deterministic tie-breaking across all platforms
    }
};

// Ensures no Huffman code exceeds kMaxCodeBits (15) while preserving Kraft's inequality:
// sum(2^(-length_i)) <= 1  <=>  sum(2^(15 - length_i)) <= 2^15.
void enforceMaxCodeLength(
    std::array<uint32_t, HuffmanCodec::kAlphabetSize>& depths,
    std::span<const uint64_t, HuffmanCodec::kAlphabetSize> freqs
) {
    constexpr uint32_t kMaxBits = HuffmanCodec::kMaxCodeBits;
    constexpr uint32_t kTarget = 1u << kMaxBits;

    uint32_t kraft = 0;
    for (std::size_t sym = 0; sym < HuffmanCodec::kAlphabetSize; ++sym) {
        if (depths[sym] > 0) {
            if (depths[sym] > kMaxBits) {
                depths[sym] = kMaxBits;
            }
            kraft += (1u << (kMaxBits - depths[sym]));
        }
    }

    // Step 1: Clamping deep codes down to 15 increases `kraft` above kTarget (oversubscribed).
    // Lengthen other symbols by 1 bit until `kraft <= kTarget`.
    while (kraft > kTarget) {
        std::size_t bestSym = HuffmanCodec::kAlphabetSize;
        for (std::size_t sym = 0; sym < HuffmanCodec::kAlphabetSize; ++sym) {
            if (depths[sym] > 0 && depths[sym] < kMaxBits) {
                if (bestSym == HuffmanCodec::kAlphabetSize ||
                    depths[sym] > depths[bestSym] ||
                    (depths[sym] == depths[bestSym] && freqs[sym] < freqs[bestSym])) {
                    bestSym = sym;
                }
            }
        }
        ++depths[bestSym];
        kraft -= (1u << (kMaxBits - depths[bestSym]));
    }

    // Step 2: If lengthening undershot (`kraft < kTarget`), reclaim spare prefix space
    // by shortening the most frequent symbols where possible.
    if (kraft < kTarget) {
        std::vector<std::size_t> active;
        active.reserve(HuffmanCodec::kAlphabetSize);
        for (std::size_t sym = 0; sym < HuffmanCodec::kAlphabetSize; ++sym) {
            if (depths[sym] > 0) {
                active.push_back(sym);
            }
        }
        std::sort(active.begin(), active.end(), [&](std::size_t a, std::size_t b) {
            return freqs[a] > freqs[b];
        });

        bool improved = true;
        while (kraft < kTarget && improved) {
            improved = false;
            for (std::size_t sym : active) {
                if (depths[sym] > 1) {
                    const uint32_t delta = 1u << (kMaxBits - depths[sym]);
                    if (kraft + delta <= kTarget) {
                        --depths[sym];
                        kraft += delta;
                        improved = true;
                    }
                }
            }
        }
    }
}

} // namespace

std::array<uint8_t, HuffmanCodec::kAlphabetSize> HuffmanCodec::buildCodeLengths(
    std::span<const uint64_t, kAlphabetSize> freqs
) {
    std::array<uint8_t, kAlphabetSize> result{};

    // 1. Create a leaf node for every byte value that actually appears in the input.
    std::vector<TreeNode> nodes;
    nodes.reserve(kAlphabetSize * 2);

    std::vector<int32_t> heapStorage;
    heapStorage.reserve(kAlphabetSize);

    for (std::size_t sym = 0; sym < kAlphabetSize; ++sym) {
        if (freqs[sym] > 0) {
            const int32_t idx = static_cast<int32_t>(nodes.size());
            nodes.push_back(TreeNode{freqs[sym], static_cast<int32_t>(sym), -1, -1});
            heapStorage.push_back(idx);
        }
    }

    // Edge case 1: Empty input -> all code lengths remain 0.
    if (nodes.empty()) {
        return result;
    }

    // Edge case 2: Only 1 unique symbol (e.g., "AAAAA") -> give it a 1-bit code (`0`).
    if (nodes.size() == 1) {
        result[static_cast<std::size_t>(nodes[0].symbol)] = 1;
        return result;
    }

    // 2. Repeatedly merge the two lowest-frequency nodes until 1 root remains.
    std::priority_queue<int32_t, std::vector<int32_t>, MinNodeCompare> pq(
        MinNodeCompare{&nodes},
        std::move(heapStorage)
    );

    while (pq.size() > 1) {
        const int32_t leftIdx = pq.top();
        pq.pop();
        const int32_t rightIdx = pq.top();
        pq.pop();

        const int32_t parentIdx = static_cast<int32_t>(nodes.size());
        nodes.push_back(TreeNode{
            nodes[leftIdx].freq + nodes[rightIdx].freq,
            -1,
            leftIdx,
            rightIdx
        });
        pq.push(parentIdx);
    }

    // 3. Walk the tree iteratively to measure the depth (bit length) of every leaf.
    std::array<uint32_t, kAlphabetSize> depths{};
    bool needsLimiting = false;

    std::vector<std::pair<int32_t, uint32_t>> stack;
    stack.emplace_back(pq.top(), 0u);

    while (!stack.empty()) {
        const auto [nodeIdx, depth] = stack.back();
        stack.pop_back();

        const TreeNode& node = nodes[nodeIdx];
        if (node.symbol >= 0) {
            depths[static_cast<std::size_t>(node.symbol)] = depth;
            if (depth > kMaxCodeBits) {
                needsLimiting = true;
            }
        } else {
            stack.emplace_back(node.left, depth + 1);
            stack.emplace_back(node.right, depth + 1);
        }
    }

    // 4. Cap any over-deep branch at 15 bits (rare, only on heavily skewed distributions).
    if (needsLimiting) {
        enforceMaxCodeLength(depths, freqs);
    }

    for (std::size_t sym = 0; sym < kAlphabetSize; ++sym) {
        result[sym] = static_cast<uint8_t>(depths[sym]);
    }
    return result;
}

std::array<uint32_t, HuffmanCodec::kAlphabetSize> HuffmanCodec::buildCanonicalCodes(
    std::span<const uint8_t, kAlphabetSize> lengths
) {
    // Count how many symbols exist at each bit length (1..15).
    std::array<uint32_t, kMaxCodeBits + 1> blCount{};
    for (uint8_t len : lengths) {
        if (len > kMaxCodeBits) {
            throw std::runtime_error("HuffmanCodec: code length exceeds kMaxCodeBits");
        }
        if (len > 0) {
            ++blCount[len];
        }
    }

    // Compute the starting numerical code for each bit length.
    std::array<uint32_t, kMaxCodeBits + 1> nextCode{};
    uint32_t code = 0;
    for (std::size_t bits = 1; bits <= kMaxCodeBits; ++bits) {
        code = (code + blCount[bits - 1]) << 1;
        nextCode[bits] = code;
    }

    // Assign consecutive codes in ascending symbol order (0..255).
    std::array<uint32_t, kAlphabetSize> codes{};
    for (std::size_t sym = 0; sym < kAlphabetSize; ++sym) {
        const uint8_t len = lengths[sym];
        if (len > 0) {
            codes[sym] = nextCode[len]++;
        }
    }
    return codes;
}

std::array<uint8_t, HuffmanCodec::kAlphabetSize> HuffmanCodec::encode(
    std::span<const std::byte> data,
    BitWriter& writer
) {
    if (data.empty()) {
        return {};
    }

    // Pass 1: Count frequency of every byte value (0..255).
    std::array<uint64_t, kAlphabetSize> freqs{};
    for (std::byte b : data) {
        ++freqs[std::to_integer<uint8_t>(b)];
    }

    // Pass 2: Compute code lengths and canonical bit patterns.
    const auto codeLengths = buildCodeLengths(freqs);
    const auto codes = buildCanonicalCodes(codeLengths);

    // Pass 3: Write each input byte's variable-length code into the BitWriter.
    for (std::byte b : data) {
        const uint8_t sym = std::to_integer<uint8_t>(b);
        writer.writeBits(codes[sym], codeLengths[sym]);
    }

    return codeLengths;
}

std::vector<std::byte> HuffmanCodec::decode(
    BitReader& reader,
    std::span<const uint8_t, kAlphabetSize> codeLengths,
    uint64_t outSize
) {
    if (outSize == 0) {
        return {};
    }

    // 1. Validate code lengths and count symbols per bit length.
    std::array<uint16_t, kMaxCodeBits + 1> count{};
    uint32_t kraftSum = 0;
    std::size_t activeSymbols = 0;

    for (uint8_t len : codeLengths) {
        if (len > kMaxCodeBits) {
            throw std::runtime_error("HuffmanCodec::decode: corrupt header (length > 15)");
        }
        if (len > 0) {
            ++count[len];
            ++activeSymbols;
            kraftSum += (1u << (kMaxCodeBits - len));
        }
    }

    if (activeSymbols == 0) {
        throw std::runtime_error("HuffmanCodec::decode: empty code table for non-empty output");
    }
    if (kraftSum > (1u << kMaxCodeBits)) {
        throw std::runtime_error("HuffmanCodec::decode: invalid oversubscribed Huffman table");
    }

    // 2. Build the sorted symbol list ordered by (codeLength ASC, symbolValue ASC).
    std::array<uint16_t, kMaxCodeBits + 1> offsets{};
    uint16_t runningOffset = 0;
    for (std::size_t len = 1; len <= kMaxCodeBits; ++len) {
        offsets[len] = runningOffset;
        runningOffset = static_cast<uint16_t>(runningOffset + count[len]);
    }

    std::array<uint8_t, kAlphabetSize> symbols{};
    for (std::size_t sym = 0; sym < kAlphabetSize; ++sym) {
        const uint8_t len = codeLengths[sym];
        if (len > 0) {
            symbols[offsets[len]++] = static_cast<uint8_t>(sym);
        }
    }

    // 3. Decode `outSize` symbols directly from the canonical math (no pointer tree needed).
    std::vector<std::byte> output;
    output.reserve(static_cast<std::size_t>(outSize));

    for (uint64_t i = 0; i < outSize; ++i) {
        int32_t code = 0;   // Bits accumulated so far for the current symbol
        int32_t first = 0;  // First canonical code at the current bit length
        int32_t index = 0;  // Start index in `symbols[]` for the current bit length
        bool matched = false;

        for (std::size_t len = 1; len <= kMaxCodeBits; ++len) {
            code = (code << 1) | static_cast<int32_t>(reader.readBit());
            const int32_t cnt = static_cast<int32_t>(count[len]);

            // If `code` falls inside [first, first + cnt - 1], we found the exact symbol!
            if (code - cnt < first) {
                const uint8_t sym = symbols[static_cast<std::size_t>(index + (code - first))];
                output.push_back(static_cast<std::byte>(sym));
                matched = true;
                break;
            }

            index += cnt;
            first = (first + cnt) << 1;
        }

        if (!matched) {
            throw std::runtime_error("HuffmanCodec::decode: invalid bit sequence in stream");
        }
    }

    return output;
}

} // namespace czip