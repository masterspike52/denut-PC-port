#include "assets/d3d_buffer.h"

#include "assets/revision.h"
#include "platform/low_address.h"

namespace
{
constexpr uint32_t kSizeBits = 0x3FFFFFC; // a vertex buffer's size is whole words

// The buffers that XGOffsetResourceAddress moves are all made at 0.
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
void XGSetVertexBufferHeader(uint32_t length, uint32_t usage, uint32_t, uint32_t baseOffset, D3DVertexBuffer* buffer)
{
    *buffer = {length & kSizeBits, platform::LowPointer(baseOffset), usage, FirstRevision(usage)};
}

// 0x827E2C70
void XGSetIndexBufferHeader(uint32_t length, uint32_t usage, uint32_t format, uint32_t, uint32_t baseOffset,
                          D3DIndexBuffer* buffer)
{
    const uint32_t indexSize = format == kD3dIndex32 ? sizeof(uint32_t) : sizeof(uint16_t);
    *buffer = {length, indexSize, platform::LowPointer(baseOffset), usage, FirstRevision(usage)};
}

void XGOffsetResourceAddress(D3DVertexBuffer* buffer, void* baseAddress)
{
    buffer->data = Offset(buffer->data, baseAddress);
}

void XGOffsetResourceAddress(D3DIndexBuffer* buffer, void* baseAddress)
{
    buffer->data = Offset(buffer->data, baseAddress);
}
