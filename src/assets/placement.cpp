#include "assets/placement.h"

#include <algorithm>
#include <cstddef>
#include <cstring>

#include "assets/d3d_texture.h"
#include "assets/revision.h"
#include "platform/low_address.h"
#include "platform/low_heap.h"
#include "render/material.h"
#include "render/renderer.h"
#include "render/shader_library.h"

namespace assets
{
namespace
{
const render::Program* ProgramOf(const ShaderSlot& slot, const render::ShaderReference& reference)
{
    switch (slot.found)
    {
    case ShaderSlot::Found::ByName:
        return render::FindProgram(slot.name);
    case ShaderSlot::Found::ByMaterial:
    {
        render::MaterialData material;
        if (reference.dataBytes != sizeof(material))
            return nullptr;
        std::memcpy(&material, reference.Data(), sizeof(material));
        const render::Program* const program = render::FindMaterialProgram(material);
        render::HurryPixelShader(*program);
        return program;
    }
    case ShaderSlot::Found::ByVertexAsset:
        return render::FindAssetProgram(slot.asset, true);
    case ShaderSlot::Found::ByPixelAsset:
        return render::FindAssetProgram(slot.asset, false);
    }
    return nullptr;
}

// A texture has whole pointers, of which the pointer slots are only the low halves. Only textures have revision slots.
void WidenPointers(uint8_t* texture)
{
    for (const size_t at : {offsetof(D3DTexture, data), offsetof(D3DTexture, mips)})
    {
        uint32_t address;
        std::memcpy(&address, texture + at, sizeof(address));
        const uint8_t* const pointer = platform::LowPointer(address);
        std::memcpy(texture + at, &pointer, sizeof(pointer));
    }
}
} // namespace

bool Settle(uint8_t* block, std::span<const uint32_t> pointers, std::span<const uint32_t> revisions,
            std::span<const ShaderSlot> shaders)
{
    const uint32_t base = platform::LowAddress(block);
    for (const uint32_t slot : pointers)
    {
        uint32_t value;
        std::memcpy(&value, block + slot, sizeof(value));
        value += base;
        std::memcpy(block + slot, &value, sizeof(value));
    }
    for (const uint32_t slot : revisions)
    {
        const uint32_t revision = NextRevision();
        std::memcpy(block + slot, &revision, sizeof(revision));
        if constexpr (platform::kLowRangeStart != 0)
            WidenPointers(block + slot - offsetof(D3DTexture, revision));
    }
    for (const ShaderSlot& slot : shaders)
    {
        auto* const reference = reinterpret_cast<render::ShaderReference*>(block + slot.at);
        reference->program = ProgramOf(slot, *reference);
        if (!reference->program)
            return false;
    }
    return true;
}

bool Place(const BuiltAsset& asset, LoadedAsset* out)
{
    const RecordBlob& blob = asset.blob;
    auto* const block =
        static_cast<uint8_t*>(platform::low_heap::Alloc(std::max<size_t>(blob.bytes.size(), 1), asset.alignment));
    if (!block)
        return false;
    std::memcpy(block, blob.bytes.data(), blob.bytes.size());
    if (!Settle(block, blob.pointers, blob.revisions, blob.shaders))
    {
        platform::low_heap::Free(block);
        return false;
    }
    *out = {block, asset.size, asset.gpuSize};
    return true;
}
} // namespace assets
