#pragma once

#include <cstdint>

// The Xbox's SHA-1 calls (XeCrypt).

struct XeCryptShaState // XECRYPT_SHA_STATE, 88 bytes
{
    uint8_t unk00[0x58];
};
void j_XeCryptShaInit(XeCryptShaState* state);                                       // 0x82C29CE0
void j_XeCryptShaUpdate(XeCryptShaState* state, const uint8_t* data, uint32_t size); // 0x82C29CE8
void XeCryptShaFinal_thunk(XeCryptShaState* state, uint8_t* digest);                 // 0x82C29CF0, 20 bytes
