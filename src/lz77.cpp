#include "czip/lz77.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace czip {

namespace {

constexpr uint32_t kHashBits = 15;
constexpr std::size_t kHashSize = std::size_t{1} << kHashBits; // 32,768 buckets
constexpr std::size_t kMaxChainSteps = 64;                     // Caps worst-case search per byte
constexpr std::size_t kNoPos = std::numeric_limits<std::size_t>::max();

// Knuth multiplicative hash over 3 consecutive bytes -> bucket index in [0, 32767].
[[nodiscard]] uint32_t hash3(std::span<const std::byte> input, std::size_t pos) noexcept {
    const uint32_t b0 = std::to_integer<uint8_t>(input[pos]);
    const uint32_t b1 = std::to_integer<uint8_t>(input[pos + 1]);
    const uint32_t b2 = std::to_integer<uint8_t>(input[pos + 2]);
    const uint32_t combined = (b0 << 16) | (b1 << 8) | b2;
    return (combined * 2654435761u) >> (32u - kHashBits);
}

} // namespace

Lz77Compressor::Lz77Compressor(std::size_t windowSize, std::size_t maxMatchLen)
    : windowSize_(windowSize), maxMatchLen_(maxMatchLen) {
    if (windowSize_ == 0 || windowSize_ > 65535) {
        throw std::invalid_argument("Lz77Compressor: windowSize must be in [1, 65535]");
    }
    if (maxMatchLen_ < kMinMatchLen || maxMatchLen_ > kMaxMatchLen) {
        throw std::invalid_argument("Lz77Compressor: maxMatchLen must be in [3, 258]");
    }
}

std::vector<Lz77Token> Lz77Compressor::encode(std::span<const std::byte> input) const {
    std::vector<Lz77Token> tokens;
    if (input.empty()) {
        return tokens;
    }

    // `head[h]` = most recent input position whose 3-byte prefix hashed to `h`.
    // `prev[p % windowSize_]` = older position with the same hash (circular linked list).
    std::vector<std::size_t> head(kHashSize, kNoPos);
    std::vector<std::size_t> prev(windowSize_, kNoPos);

    auto insertPosition = [&](std::size_t p) {
        if (p + kMinMatchLen <= input.size()) {
            const uint32_t h = hash3(input, p);
            prev[p % windowSize_] = head[h];
            head[h] = p;
        }
    };

    std::size_t pos = 0;
    while (pos < input.size()) {
        std::size_t bestLen = kMinMatchLen - 1; // Only accept matches strictly longer than 2 bytes
        std::size_t bestDist = 0;

        // 1. Search existing hash chain BEFORE inserting `pos` so we don't overwrite `prev[pos % windowSize_]`.
        if (pos + kMinMatchLen <= input.size()) {
            const uint32_t h = hash3(input, pos);
            std::size_t candidate = head[h];
            std::size_t steps = 0;
            const std::size_t maxLen = std::min(maxMatchLen_, input.size() - pos);

            while (candidate != kNoPos && steps < kMaxChainSteps) {
                const std::size_t dist = pos - candidate;
                if (dist == 0 || dist > windowSize_) {
                    break; // Older entries in the chain are even further away -> stop early
                }

                // Fast rejection: only scan from byte 0 if the candidate can beat `bestLen`.
                if (input[candidate + bestLen] == input[pos + bestLen]) {
                    std::size_t matchLen = 0;
                    while (matchLen < maxLen &&
                           input[candidate + matchLen] == input[pos + matchLen]) {
                        ++matchLen;
                    }
                    if (matchLen > bestLen) {
                        bestLen = matchLen;
                        bestDist = dist;
                        if (bestLen == maxLen) {
                            break; // Reached maximum possible match length
                        }
                    }
                }

                const std::size_t nextCandidate = prev[candidate % windowSize_];
                if (nextCandidate >= candidate) {
                    break; // Safety guard against stale/wrapped slots
                }
                candidate = nextCandidate;
                ++steps;
            }
        }

        // 2. Emit either a (distance, length) match or a single literal byte.
        if (bestLen >= kMinMatchLen) {
            tokens.push_back(Lz77Token{
                true,
                0,
                static_cast<uint16_t>(bestDist),
                static_cast<uint16_t>(bestLen)
            });

            // Index `pos` and every intermediate byte inside the matched slice for future lookups.
            for (std::size_t i = 0; i < bestLen; ++i) {
                insertPosition(pos + i);
            }
            pos += bestLen;
        } else {
            tokens.push_back(Lz77Token{
                false,
                std::to_integer<uint8_t>(input[pos]),
                0,
                0
            });
            insertPosition(pos);
            ++pos;
        }
    }

    return tokens;
}

std::vector<std::byte> Lz77Compressor::decode(std::span<const Lz77Token> tokens) {
    std::vector<std::byte> output;

    for (const Lz77Token& token : tokens) {
        if (!token.isMatch) {
            output.push_back(static_cast<std::byte>(token.literal));
            continue;
        }

        if (token.distance == 0 || token.distance > output.size()) {
            throw std::runtime_error("Lz77Compressor::decode: match distance out of bounds");
        }
        if (token.length < kMinMatchLen) {
            throw std::runtime_error("Lz77Compressor::decode: invalid match length");
        }

        // Copy 1 byte at a time so overlapping matches (e.g., distance=1, length=20)
        // naturally repeat the newly appended bytes (run-length expansion).
        for (uint16_t i = 0; i < token.length; ++i) {
            const std::byte copied = output[output.size() - token.distance];
            output.push_back(copied);
        }
    }

    return output;
}

std::vector<std::byte> Lz77Compressor::packTokens(std::span<const Lz77Token> tokens) {
    std::vector<std::byte> packed;
    packed.reserve(tokens.size() * 2);

    std::size_t i = 0;
    while (i < tokens.size()) {
        // Group up to 8 tokens behind 1 flag byte (bit k = 0 for literal, 1 for match).
        const std::size_t flagIdx = packed.size();
        packed.push_back(std::byte{0});
        uint8_t flags = 0;

        for (uint8_t bit = 0; bit < 8 && i < tokens.size(); ++bit, ++i) {
            const Lz77Token& tok = tokens[i];
            if (!tok.isMatch) {
                packed.push_back(static_cast<std::byte>(tok.literal));
            } else {
                if (tok.distance == 0 || tok.length < kMinMatchLen || tok.length > kMaxMatchLen) {
                    throw std::invalid_argument("Lz77Compressor::packTokens: token values out of range");
                }
                flags |= static_cast<uint8_t>(1u << bit);

                // Store (distance - 1) as 2 little-endian bytes and (length - 3) as 1 byte.
                const uint16_t distMinus1 = static_cast<uint16_t>(tok.distance - 1u);
                const uint8_t lenMinus3 = static_cast<uint8_t>(tok.length - kMinMatchLen);

                packed.push_back(static_cast<std::byte>(distMinus1 & 0xFFu));
                packed.push_back(static_cast<std::byte>((distMinus1 >> 8) & 0xFFu));
                packed.push_back(static_cast<std::byte>(lenMinus3));
            }
        }

        packed[flagIdx] = static_cast<std::byte>(flags);
    }

    return packed;
}

std::vector<Lz77Token> Lz77Compressor::unpackTokens(std::span<const std::byte> packed) {
    std::vector<Lz77Token> tokens;
    std::size_t pos = 0;

    while (pos < packed.size()) {
        const uint8_t flags = std::to_integer<uint8_t>(packed[pos++]);
        if (pos >= packed.size()) {
            throw std::runtime_error("Lz77Compressor::unpackTokens: dangling flag byte");
        }

        for (uint8_t bit = 0; bit < 8 && pos < packed.size(); ++bit) {
            const bool isMatch = ((flags >> bit) & 1u) != 0;
            if (!isMatch) {
                tokens.push_back(Lz77Token{
                    false,
                    std::to_integer<uint8_t>(packed[pos++]),
                    0,
                    0
                });
            } else {
                if (pos + 3 > packed.size()) {
                    throw std::runtime_error("Lz77Compressor::unpackTokens: truncated match token");
                }
                const uint16_t lo = std::to_integer<uint8_t>(packed[pos++]);
                const uint16_t hi = std::to_integer<uint8_t>(packed[pos++]);
                const uint16_t distMinus1 = static_cast<uint16_t>(lo | (hi << 8));
                if (distMinus1 == 0xFFFFu) {
                    throw std::runtime_error("Lz77Compressor::unpackTokens: invalid distance");
                }
                const uint8_t lenMinus3 = std::to_integer<uint8_t>(packed[pos++]);

                tokens.push_back(Lz77Token{
                    true,
                    0,
                    static_cast<uint16_t>(distMinus1 + 1u),
                    static_cast<uint16_t>(static_cast<uint16_t>(lenMinus3) + kMinMatchLen)
                });
            }
        }
    }

    return tokens;
}

} // namespace czip