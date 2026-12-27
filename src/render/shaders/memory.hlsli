#ifndef DENUT_MEMORY_HLSLI
#define DENUT_MEMORY_HLSLI

// What a vertex shader writes for the game to read back or for later draws to use.

// Writes an element of the stream that a constant describes: its first element in y, its format in z, its size in w.
void Export(RWByteAddressBuffer memory, float4 stream, uint element, float4 value)
{
    const uint index = (asuint(stream.y) & 0x7FFFFF) + element;
    if (index >= (asuint(stream.w) & 0x7FFFFF))
        return;

    const uint4 halves = f32tof16(value);
    const uint4 bytes = uint4(saturate(value) * 255.0 + 0.5);
    switch (asuint(stream.z) >> 8 & 0x3F)
    {
    case 38: // four floats
        memory.Store4(index * 16, asuint(value));
        break;
    case 37: // two
        memory.Store2(index * 8, asuint(value.xy));
        break;
    case 36:
        memory.Store(index * 4, asuint(value.x));
        break;
    case 32: // four halves
        // Byte order 1 keeps the halves in their order, and the others swap each pair.
        memory.Store2(index * 8, (asuint(stream.z) & 7) == 1 ? halves.xz | halves.yw << 16 : halves.yw | halves.xz << 16);
        break;
    case 6: // four bytes from 0 to 1
        memory.Store(index * 4, bytes.x | bytes.y << 8 | bytes.z << 16 | bytes.w << 24);
        break;
    }
}

#endif
