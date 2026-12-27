#pragma once

#include <cstdint>
#include <span>

#include "assets/codec.h"
#include "assets/loader.h"

namespace assets
{
// An asset as the game holds it: one block of the low heap that starts with its record, whatever else it needs after.
struct LoadedAsset
{
    void* address = nullptr;
    uint32_t size = 0;    // the bytes the Xbox's asset had in .data
    uint32_t gpuSize = 0; // and in .gpu
};

// Makes a record's bytes in the low heap ready to use where they are, as RecordBlob says; false without a shader.
bool Settle(uint8_t* block, std::span<const uint32_t> pointers, std::span<const uint32_t> revisions,
            std::span<const ShaderSlot> shaders);
// Copies a built asset into the low heap. Its address is null without the memory for it.
bool Place(const BuiltAsset& asset, LoadedAsset* out);
} // namespace assets
