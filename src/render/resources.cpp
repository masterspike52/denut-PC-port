#include "render/resources.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "assets/asset_data.h"
#include "assets/d3d_buffer.h"
#include "assets/d3d_texture.h"
#include "assets/gpu_data.h"
#include "assets/revision.h"
#include "core/caff.h"
#include "game/model_instance.h"
#include "game/render_passes.h"
#include "libraries/d3d.h"
#include "platform/low_heap.h"
#include "render/draw_queue.h"
#include "render/formats.h"
#include "render/renderer.h"
#include "render/shader_library.h"
#include "render/texture_memory.h"

namespace render
{
namespace
{
constexpr size_t kHeaderAlignment = 16;
constexpr size_t kBufferAlignment = 256;
constexpr size_t kTextureAlignment = 4096;
constexpr uint32_t kEndStream = 0xFF;
constexpr uint32_t kCommandBufferMagic = 0x500009;
constexpr uint32_t kPixelCodeOffset = 0x28;
constexpr uint32_t kVertexCodeOffset = 0x368;
constexpr uint32_t kSurfaceType = 4; // D3DRTYPE_SURFACE

// Something the game made and counts its references to. All that isn't in here belongs to an asset or to the game itself.
struct Created
{
    void* data = nullptr; // a block of its own, or null
    uint32_t references = 1;
};

struct Locked
{
    uint32_t type;
    uint32_t slice;
    uint32_t level;
};

struct Resources
{
    std::mutex mutex;
    std::unordered_map<const void*, Created> created;
    std::unordered_map<const void*, std::vector<Locked>> locked; // to write, until the next unlock
    std::map<std::string, D3DVertexDeclaration*> declarations;   // by their elements' bytes, and never freed
};

Resources& All()
{
    static Resources resources;
    return resources;
}

template <typename T>
T* MakeResource(void* data)
{
    void* const block = platform::low_heap::Alloc(sizeof(T), kHeaderAlignment);
    if (!block)
    {
        platform::low_heap::Free(data);
        return nullptr;
    }
    T* const resource = new (block) T{};
    Resources& resources = All();
    const std::lock_guard lock(resources.mutex);
    resources.created[resource] = {data, 1};
    return resource;
}

uint8_t* MakeData(size_t size, size_t alignment)
{
    auto* const data = static_cast<uint8_t*>(platform::low_heap::Alloc(std::max<size_t>(size, 1), alignment));
    if (data)
        std::memset(data, 0, size);
    return data;
}

const ShaderReference& ReferenceOf(const void* microcode)
{
    static constexpr ShaderReference kNone{};
    const uint32_t address = static_cast<const D3DShaderCode*>(microcode)->shaderAddress;
    return address ? *reinterpret_cast<const ShaderReference*>(Caff_Pointer(address)) : kNone;
}

void NoteLock(const void* resource, const Locked& what)
{
    Resources& resources = All();
    const std::lock_guard lock(resources.mutex);
    std::vector<Locked>& locked = resources.locked[resource];
    const auto same = [&](const Locked& other)
    { return other.type == what.type && other.slice == what.slice && other.level == what.level; };
    if (std::none_of(locked.begin(), locked.end(), same))
        locked.push_back(what);
}

// The level's first byte, its memory having what the GPU last drew there; null when there's no such level.
uint8_t* LockLevel(D3DTexture* texture, uint32_t slice, uint32_t level, uint32_t flags, TextureLevel* layout)
{
    if (!GetTextureLevel(*texture, slice, level, layout))
        return nullptr;
    if (texture->d3dFormat)
        ReadBackTexture(*texture, slice, level, (flags & kLockReadOnly) != 0);
    else if (!(flags & kLockReadOnly))
        WaitForDraws();
    assets::AssetData_Keep(layout->data);
    if (!(flags & kLockReadOnly))
        NoteLock(texture, {TextureTypeOf(*texture), slice, level});
    return layout->data;
}

void LockRect(D3DTexture* texture, uint32_t slice, uint32_t level, D3DLockedRect* locked, const D3DRect* rect,
              uint32_t flags)
{
    TextureLevel layout = {};
    uint8_t* data = LockLevel(texture, slice, level, flags, &layout);
    FormatInfo format = {};
    if (data && rect && GetFormatInfo(TextureFormatOf(*texture), &format))
        data += static_cast<uint32_t>(rect->y1) / format.blockHeight * size_t{layout.rowPitch} +
                static_cast<uint32_t>(rect->x1) / format.blockWidth * size_t{format.bytesPerBlock};
    locked->pitch = static_cast<int32_t>(layout.rowPitch);
    locked->bits = data;
}

void Unlock(void* resource)
{
    std::vector<Locked> written;
    {
        Resources& resources = All();
        const std::lock_guard lock(resources.mutex);
        const auto found = resources.locked.find(resource);
        if (found == resources.locked.end())
            return;
        written = std::move(found->second);
        resources.locked.erase(found);
    }
    for (const Locked& what : written)
    {
        if (what.type == kLockVertexBuffer)
        {
            auto* const buffer = static_cast<D3DVertexBuffer*>(resource);
            buffer->revision = buffer->revision ? NextRevision() : 0;
        }
        else if (what.type == kLockIndexBuffer)
        {
            auto* const buffer = static_cast<D3DIndexBuffer*>(resource);
            buffer->revision = buffer->revision ? NextRevision() : 0;
        }
        else
        {
            auto* const texture = static_cast<D3DTexture*>(resource);
            if (texture->d3dFormat)
                TextureWritten(*texture, what.slice, what.level);
            else
                texture->revision = NextRevision();
        }
    }
}

uint32_t SamplesOf(uint32_t multiSample)
{
    return 1u << std::min(multiSample, 3u); // the Xbox has no more than four
}
} // namespace
} // namespace render

using namespace render;

// 0x821D7DB0
void D3DResource_AddRef(void* resource)
{
    if (!resource)
        return;
    Resources& resources = All();
    const std::lock_guard lock(resources.mutex);
    const auto found = resources.created.find(resource);
    if (found != resources.created.end())
        ++found->second.references;
}

// 0x821D7C20
void D3DResource_Release(void* resource)
{
    if (!resource)
        return;
    Resources& resources = All();
    std::unique_lock lock(resources.mutex);
    const auto found = resources.created.find(resource);
    if (found == resources.created.end())
    {
        lock.unlock();
        auto* const commands = static_cast<RenderCommandBuffer*>(resource);
        if (commands->magic == kCommandBufferMagic && !--commands->references)
            ForgetCommands(commands);
        return;
    }
    if (--found->second.references)
        return;
    void* const data = found->second.data;
    resources.created.erase(found);
    resources.locked.erase(resource);
    lock.unlock();
    if (data) // there may be draws with it to do yet, which have copies of the resource itself
        PostJob([data] { platform::low_heap::Free(data); });
    platform::low_heap::Free(resource);
}

// 0x82BC33F0. Nothing in a model is counted: its headers go with it, and declarations and programs are shared for good.
void D3DResource_Release_wrapper_wrapper(const ModelAsset_10_54*)
{
}

// 0x8263D520
D3DVertexBuffer* D3DDevice_CreateVertexBuffer(uint32_t length, uint32_t usage, uint32_t)
{
    uint8_t* const data = MakeData(length, kBufferAlignment);
    auto* const buffer = data ? MakeResource<D3DVertexBuffer>(data) : nullptr;
    if (buffer) // the game keeps the pointer it locks and writes through it later, so the data can always change
        *buffer = {length, data, usage, 0};
    return buffer;
}

// 0x8263D648
D3DIndexBuffer* D3DDevice_CreateIndexBuffer(uint32_t length, uint32_t usage, uint32_t format, uint32_t)
{
    uint8_t* const data = MakeData(length, kBufferAlignment);
    auto* const buffer = data ? MakeResource<D3DIndexBuffer>(data) : nullptr;
    if (buffer)
        *buffer = {length, format == kD3dIndex16 ? 2u : 4u, data, usage, 0};
    return buffer;
}

// 0x8263EA68
D3DTexture* D3DDevice_CreateTexture(uint32_t width, uint32_t height, uint32_t depth, uint32_t levels, uint32_t,
                                    uint32_t format, uint32_t, uint32_t type)
{
    constexpr uint32_t kCubeFaces = 6;
    if (type == kTypeTexture)
        depth = 1;
    else if (type == kTypeCubeTexture)
        depth = kCubeFaces;
    D3DTexture header = {};
    uint32_t baseSize = 0;
    uint32_t mipSize = 0;
    MakeTextureHeader(type, width, height, depth, levels, format, 0, 0xFFFFFFFF, 0, &header, &baseSize, &mipSize);
    if (!baseSize)
        return nullptr;
    uint8_t* const data = MakeData(size_t{baseSize} + mipSize, kTextureAlignment);
    auto* const texture = data ? MakeResource<D3DTexture>(data) : nullptr;
    if (!texture)
        return nullptr;
    *texture = header;
    XGOffsetResourceAddress(static_cast<void*>(texture), data);
    return texture;
}

// 0x8263EB88
D3DSurface* D3DDevice_CreateSurface(uint32_t width, uint32_t height, uint32_t format, uint32_t multiSample,
                                    const D3DSurfaceParameters* parameters)
{
    auto* const surface = MakeResource<D3DSurface>(nullptr);
    if (surface)
        *surface = {kSurfaceMagic, {width, height, format, SamplesOf(multiSample), parameters ? parameters->base : 0}};
    return surface;
}

// 0x821D7E28. The game only asks these surfaces for their size.
D3DSurface* D3DTexture_GetSurfaceLevel(D3DTexture* texture, uint32_t level)
{
    auto* const surface = MakeResource<D3DSurface>(nullptr);
    if (surface)
        *surface = {kSurfaceMagic,
                    {std::max<uint32_t>(texture->width >> level, 1), std::max<uint32_t>(texture->height >> level, 1),
                     TextureFormatOf(*texture), 1, 0}};
    return surface;
}

// 0x821D77C0. Klungo's arcade games ask it for the front buffer's description, which is a texture.
void D3DSurface_GetDesc(D3DSurface* surface, D3DSurfaceDesc* desc)
{
    if (surface->magic != kSurfaceMagic)
    {
        D3DTexture_GetLevelDesc(reinterpret_cast<D3DTexture*>(surface), 0, desc);
        return;
    }
    *desc = {};
    desc->format = surface->info.format;
    desc->type = kSurfaceType;
    desc->multiSampleType = static_cast<uint32_t>(std::countr_zero(surface->info.samples));
    desc->width = surface->info.width;
    desc->height = surface->info.height;
}

// 0x826379A0
D3DVertexDeclaration* D3DDevice_CreateVertexDeclaration(const void* elements)
{
    const auto* const list = static_cast<const D3DVertexElement*>(elements);
    uint32_t count = 0;
    while (count < kMaxDeclarationElements && (list[count].stream & 0xFF) != kEndStream)
        ++count;
    const std::string key(static_cast<const char*>(elements), count * sizeof(D3DVertexElement));

    Resources& resources = All();
    const std::lock_guard lock(resources.mutex);
    D3DVertexDeclaration*& declaration = resources.declarations[key];
    if (!declaration)
    {
        void* const block = platform::low_heap::Alloc(sizeof(D3DVertexDeclaration), kHeaderAlignment);
        if (!block)
            return nullptr;
        declaration = new (block) D3DVertexDeclaration{kDeclarationMagic, count, {}};
        std::copy_n(list, count, declaration->elements);
    }
    return declaration;
}

// 0x826377C0
D3DVertexShader* D3DDevice_CreateVertexShader(const void* microcode)
{
    auto* const shader = MakeResource<D3DVertexShader>(nullptr);
    if (shader)
        *shader = {kVertexShaderMagic, ReferenceOf(microcode).program, nullptr, nullptr, {}};
    return shader;
}

// 0x826375D8
D3DPixelShader* D3DDevice_CreatePixelShader(const void* microcode)
{
    auto* const shader = MakeResource<D3DPixelShader>(nullptr);
    if (shader)
        *shader = {kPixelShaderMagic, ReferenceOf(microcode).program, nullptr};
    return shader;
}

// 0x826375A0
void D3DPixelShader_Init(void* shader, const void*)
{
    const ShaderReference& reference = ReferenceOf(static_cast<uint8_t*>(shader) + kPixelCodeOffset);
    new (shader) D3DPixelShader{kPixelShaderMagic, reference.program, reference.Data()};
}

// 0x826376C8
void D3DVertexShader_Init(void* shader, const void*)
{
    const ShaderReference& reference = ReferenceOf(static_cast<uint8_t*>(shader) + kVertexCodeOffset);
    new (shader) D3DVertexShader{kVertexShaderMagic, reference.program, reference.Data(), nullptr, {}};
}

// 0x8263FBD0
void D3DVertexShader_Bind(D3DVertexShader* shader, D3DVertexDeclaration* declaration, const uint32_t* strides)
{
    if (!shader || !declaration)
        return;
    shader->declaration = declaration;
    for (const D3DVertexElement& element : std::span(declaration->elements, declaration->count))
    {
        if (element.stream < kMaxStreams)
            shader->strides[element.stream] = static_cast<uint16_t>(strides[element.stream]);
    }
}

// 0x8263D060. The place in the buffer, its base address and size come from the caller, and the buffer has them too.
void* D3DResource_Lock(void* resource, uint32_t type, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t flags,
                       uint32_t)
{
    uint8_t* const data = type == kLockIndexBuffer ? static_cast<D3DIndexBuffer*>(resource)->data
                                                   : static_cast<D3DVertexBuffer*>(resource)->data;
    assets::AssetData_Keep(data);
    if (flags & kLockReadOnly)
    {
        ReadBackExport(data);
        return data;
    }
    WaitForDraws(); // as they read the data when they're done
    NoteLock(resource, {type, 0, 0});
    return data;
}

// 0x8263D360
void D3DResource_Unlock(void* resource, uint32_t, uint32_t)
{
    Unlock(resource);
}

// 0x8263E420
void* World_util_8263E420(D3DTexture* texture, uint32_t slice, uint32_t level, uint32_t flags, void** bits,
                          uint32_t* rowPitch, uint32_t* slicePitch, uint32_t* offset)
{
    TextureLevel layout = {};
    uint8_t* const data = LockLevel(texture, slice, level, flags, &layout);
    if (bits)
        *bits = data;
    if (rowPitch)
        *rowPitch = layout.rowPitch;
    if (slicePitch)
        *slicePitch = layout.slicePitch ? layout.slicePitch : layout.rowPitch * layout.rows;
    if (offset)
        *offset = 0;
    return data;
}

// 0x8263EA50
void D3DTexture_LockRect(D3DTexture* texture, uint32_t level, D3DLockedRect* locked, const D3DRect* rect,
                         uint32_t flags)
{
    LockRect(texture, 0, level, locked, rect, flags);
}

// 0x8263E958
void TextureResource_util(D3DTexture* texture, uint32_t face, uint32_t level, D3DLockedRect* locked,
                          const D3DRect* rect, uint32_t flags)
{
    LockRect(texture, face, level, locked, rect, flags);
}

// 0x8263E888
void Common_util_8263E888(D3DTexture* texture, uint32_t)
{
    Unlock(texture);
}

// The GPU's addresses are the CPU's here.
uint32_t D3D_GpuAddress(const void* address)
{
    return Caff_Address(address);
}
