#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstring>

#include "core/sha1.h"

namespace
{
constexpr uint32_t kBlockBytes = 64;
constexpr uint32_t kLengthOffset = 56; // where the last block has the message's length in bits

struct Sha1
{
    uint32_t count; // of bytes so far
    uint32_t state[5];
    uint8_t block[kBlockBytes];
};
static_assert(sizeof(Sha1) == sizeof(XeCryptShaState));

uint32_t LoadBig(const uint8_t* bytes)
{
    return (uint32_t{bytes[0]} << 24) | (uint32_t{bytes[1]} << 16) | (uint32_t{bytes[2]} << 8) | bytes[3];
}

void StoreBig(uint8_t* bytes, uint32_t value)
{
    for (int32_t i = 0; i < 4; ++i)
        bytes[i] = static_cast<uint8_t>(value >> (24 - 8 * i));
}

void HashBlock(uint32_t (&state)[5], const uint8_t* block)
{
    uint32_t words[80];
    for (uint32_t i = 0; i < 16; ++i)
        words[i] = LoadBig(block + 4 * i);
    for (uint32_t i = 16; i < 80; ++i)
        words[i] = std::rotl(words[i - 3] ^ words[i - 8] ^ words[i - 14] ^ words[i - 16], 1);

    uint32_t a = state[0];
    uint32_t b = state[1];
    uint32_t c = state[2];
    uint32_t d = state[3];
    uint32_t e = state[4];
    for (uint32_t i = 0; i < 80; ++i)
    {
        uint32_t mixed;
        if (i < 20)
            mixed = ((b & c) | (~b & d)) + 0x5A827999;
        else if (i < 40)
            mixed = (b ^ c ^ d) + 0x6ED9EBA1;
        else if (i < 60)
            mixed = ((b & c) | (b & d) | (c & d)) + 0x8F1BBCDC;
        else
            mixed = (b ^ c ^ d) + 0xCA62C1D6;
        const uint32_t next = std::rotl(a, 5) + mixed + e + words[i];
        e = d;
        d = c;
        c = std::rotl(b, 30);
        b = a;
        a = next;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
}

void Add(Sha1& sha, const uint8_t* data, uint32_t size)
{
    while (size)
    {
        const uint32_t used = sha.count % kBlockBytes;
        const uint32_t taken = std::min(size, kBlockBytes - used);
        std::memcpy(sha.block + used, data, taken);
        sha.count += taken;
        data += taken;
        size -= taken;
        if (used + taken == kBlockBytes)
            HashBlock(sha.state, sha.block);
    }
}
} // namespace

// 0x82C29CE0
void j_XeCryptShaInit(XeCryptShaState* state)
{
    const Sha1 sha = {0, {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0}, {}};
    std::memcpy(state, &sha, sizeof(sha));
}

// 0x82C29CE8
void j_XeCryptShaUpdate(XeCryptShaState* state, const uint8_t* data, uint32_t size)
{
    Sha1 sha;
    std::memcpy(&sha, state, sizeof(sha));
    Add(sha, data, size);
    std::memcpy(state, &sha, sizeof(sha));
}

// 0x82C29CF0
void XeCryptShaFinal_thunk(XeCryptShaState* state, uint8_t* digest)
{
    constexpr uint8_t kPadding[kBlockBytes] = {0x80};
    Sha1 sha;
    std::memcpy(&sha, state, sizeof(sha));
    uint8_t length[8];
    StoreBig(length, sha.count >> 29);
    StoreBig(length + 4, sha.count << 3);
    const uint32_t used = sha.count % kBlockBytes;
    Add(sha, kPadding, (used < kLengthOffset ? kLengthOffset : kLengthOffset + kBlockBytes) - used);
    Add(sha, length, sizeof(length));
    for (uint32_t i = 0; i < 5; ++i)
        StoreBig(digest + 4 * i, sha.state[i]);
    std::memcpy(state, &sha, sizeof(sha));
}
