#pragma once

#include <cstdint>

// zlib, for the replay recordings. The game's DeflateInit2, Deflate and inflateInit2 take only the stream.

using ZAllocFn = void* (*)(void* opaque, uint32_t items, uint32_t size);
using ZFreeFn = void (*)(void* opaque, void* address);
struct ZStream // z_stream
{
    const uint8_t* nextIn;
    uint32_t availIn;
    uint32_t totalIn;
    uint8_t* nextOut;
    uint32_t availOut;
    uint32_t totalOut;
    const char* msg;
    void* state;
    ZAllocFn zalloc;
    ZFreeFn zfree;
    void* opaque;
    int32_t dataType;
    uint32_t adler;
    uint32_t reserved;
};
int32_t Zlib_DeflateInit2(ZStream* stream); // 0x823BC330
int32_t Zlib_Deflate(ZStream* stream);      // 0x823BC6B8
int32_t Zlib_DeflateEnd(ZStream* stream);   // 0x823BCA18
int32_t inflateInit2_(ZStream* stream);     // 0x823BF078
int32_t inflate(ZStream* stream);           // 0x823BF180
int32_t inflateReset(ZStream* stream);      // 0x823BEFA8
