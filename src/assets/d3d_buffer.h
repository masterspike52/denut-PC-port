#pragma once

#include <cstdint>

// The Xbox's D3DVertexBuffer and D3DIndexBuffer, 32 bytes each there and no more here: they're built in place, in
// models and in the game's own objects. The data stays in the low heap, where Caff_Address gives its address.
struct D3DVertexBuffer
{
    uint32_t size; // in bytes
    // In the order D3D11's formats have: 16-bit values are little-endian each, in the Xbox's order. The rest, bytes and
    // packed 10-bit values too, are 32-bit words with the values they had there (see D3DVertexShader_BindStream).
    uint8_t* data;
    uint32_t usage;
    uint32_t revision; // 0 when the data can change at any time, else its own and new with every change (assets/revision.h)
};
static_assert(sizeof(D3DVertexBuffer) <= 0x20);

struct D3DIndexBuffer
{
    uint32_t size;      // in bytes
    uint32_t indexSize; // 2 or 4 bytes
    uint8_t* data;
    uint32_t usage;
    uint32_t revision;
};
static_assert(sizeof(D3DIndexBuffer) <= 0x20);

constexpr uint32_t kD3dIndex16 = 1; // D3DFORMATs: 0x827E2C70 puts their top bit where the Xbox has "32-bit indices"
constexpr uint32_t kD3dIndex32 = 6;

constexpr uint32_t kD3dUsageCpuCached = 4; // D3DUSAGE_CPU_CACHED_MEMORY, which the game gives the buffers it rewrites

// Fill in a header; its data is at the base offset until XGOffsetResourceAddress moves it. In buffers.cpp.
void XGSetVertexBufferHeader(uint32_t length, uint32_t usage, uint32_t pool, uint32_t baseOffset,
                          D3DVertexBuffer* buffer); // 0x827E2BD8
void XGSetIndexBufferHeader(uint32_t length, uint32_t usage, uint32_t format, uint32_t pool, uint32_t baseOffset,
                          D3DIndexBuffer* buffer); // 0x827E2C70

// 0x821B8048, as libraries/d3d.h has it for textures: the data is at an offset from the address given.
void XGOffsetResourceAddress(D3DVertexBuffer* buffer, void* baseAddress);
void XGOffsetResourceAddress(D3DIndexBuffer* buffer, void* baseAddress);
