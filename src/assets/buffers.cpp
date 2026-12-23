#include "assets/d3d_buffer.h"

#include "assets/revision.h"

namespace
{
constexpr uint32_t kSizeBits = 0x3FFFFFC; // a vertex buffer's size is whole words

uint8_t* AtAddress(uint32_t address)
{
    return reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(address));
}

uint8_t* Offset(const uint8_t* data, void* baseAddress)
{
    return static_cast<uint8_t*>(baseAddress) + reinterpret_cast<uintptr_t>(data);
}

uint32_t FirstRevision(uint32_t usage)
{
    return usage & kD3dUsageCpuCached ? 0 : NextRevision();
}
} // namespace

// 0x827E2BD8
void Common_util_827E2BD8(uint32_t length, uint32_t usage, uint32_t, uint32_t baseOffset, D3DVertexBuffer* buffer)
{
    *buffer = {length & kSizeBits, AtAddress(baseOffset), usage, FirstRevision(usage)};
}

// 0x827E2C70
void Common_util_827E2C70(uint32_t length, uint32_t usage, uint32_t format, uint32_t, uint32_t baseOffset,
                          D3DIndexBuffer* buffer)
{
    const uint32_t indexSize = format == kD3dIndex32 ? sizeof(uint32_t) : sizeof(uint16_t);
    *buffer = {length, indexSize, AtAddress(baseOffset), usage, FirstRevision(usage)};
}

void XGOffsetResourceAddress(D3DVertexBuffer* buffer, void* baseAddress)
{
    buffer->data = Offset(buffer->data, baseAddress);
}

void XGOffsetResourceAddress(D3DIndexBuffer* buffer, void* baseAddress)
{
    buffer->data = Offset(buffer->data, baseAddress);
}
