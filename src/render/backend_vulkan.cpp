#include "render/backend.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstring>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/string_util.h"
#include "render/command_recorder.h"
#include "render/d3d_values.h"
#include "render/formats.h"
#include "render/helpers.h"
#include "render/picture_device_vulkan.h"
#include "render/pipeline_workers.h"
#include "render/shader_code.h"
#include "render/slot_map.h"
#include "render/spare_blocks.h"
#include "render/vulkan_bindings.h"
#include "render/vulkan_objects.h"
#include "render/vulkan_shader.h"
#include "render/vulkan_states.h"
#include "render/work_clock.h"

namespace render::vulkan
{
namespace
{
using Commands = CommandStream<Recording*>;

constexpr uint32_t kFramesInFlight = 3;
constexpr uint32_t kDrawsPerPart = 128; // recorded by one thread, while others do the parts before and after
constexpr uint32_t kProcessorsPerHelper = 4; // that puts draws together
constexpr uint32_t kMostHelpers = 3;

constexpr uint32_t kUploadBlockSize = 8u << 20;
constexpr uint32_t kConstantRange = 4096; // of the game's 256 registers, which is what shaders see of a constant buffer
constexpr size_t kMostIdleSlices = 2; // blocks with slices of the caller's, which stay buffers
constexpr uint64_t kMaxPendingStaging = 256ull << 20; // written between submits before the backend submits by itself
constexpr uint32_t kZerosSize = 65536;                // the most a constant buffer can hold
constexpr uint32_t kBufferSizeStep = 256;
constexpr uint32_t kTexelAlignment = 48; // a multiple of every format's size

constexpr uint32_t kViewKindCount = static_cast<uint32_t>(ViewKind::StencilMultisample) + 1;
constexpr uint32_t kSetsPerPool = 256;
constexpr uint32_t kMostSetTextures = 38; // that one of the sets has, the pixel shader's
constexpr uint32_t kMostSetSamplers = kMaxSamplerSlot;

// Destroyed models keep their places for a while.
constexpr uint32_t kModelPlaces = kMostModels + kMostModels / 10;
constexpr uint32_t kModelsPerBlock = 64; // of upload memory for their constants, and of descriptor sets
constexpr uint32_t kModelConstantBytes = kMostVertexModelConstants + kMostPixelModelConstants;
static_assert(kModelConstantBytes % kConstantAlignment == 0 && kMostVertexModelConstants % kConstantAlignment == 0);

// What a list may have done with buffers, and what the next may do with them without having to look.
constexpr VkPipelineStageFlags2 kBufferStages = VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT |
                                                VK_PIPELINE_STAGE_2_PRE_RASTERIZATION_SHADERS_BIT |
                                                VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;

template <typename T>
constexpr T AlignUp(T value, T alignment)
{
    return (value + alignment - 1) / alignment * alignment;
}

constexpr uint32_t LevelSize(uint32_t size, uint32_t level)
{
    return std::max(1u, size >> level);
}

constexpr bool Holds(uint32_t state, uint32_t need)
{
    return (state & need) == need;
}

bool Fail(std::string* why, const char* what)
{
    if (why)
        *why = std::string("Vulkan: ") + what;
    return false;
}

struct ShaderView
{
    ViewKind kind;
    uint32_t firstLevel;
    uint32_t components;
    VkImageView view;
};

struct Texture
{
    TextureDesc desc;
    std::shared_ptr<ImageObject> object;
    HeapPlace place;
    VkImage image = VK_NULL_HANDLE;
    uint32_t layers = 1; // also for a volume

    uint32_t state = kNoState;
    std::vector<uint32_t> mixed; // of each subresource, while they differ
    uint64_t copied = 0;         // a bit for each subresource copied to since the last barrier

    std::vector<ShaderView> views;
    TargetView target; // of level 0, for colour or depth

    std::unique_ptr<Texture> shadow; // what draws read when they also write the texture
    uint64_t targetDraw = 0;         // the last draws that had it as a target, and that filled the shadow
    uint64_t shadowDraw = 0;
    bool isModels = false; // models read it without looking at its state

    std::unique_ptr<Texture> saved;  // as it was when a picture began
    uint64_t picture = 0;            // the last one it was used in, and its place in pictureTextures_
    size_t pictureIndex = 0;
    std::atomic<uint64_t> readIn{0}; // the last picture that read it

    uint32_t SubresourceCount() const { return desc.levels * layers; }

    uint32_t Subresource(uint32_t slice, uint32_t level) const
    {
        return level + (desc.kind == TextureKind::Volume ? 0 : slice) * desc.levels;
    }

    bool Has(uint32_t slice, uint32_t level) const
    {
        if (level >= desc.levels)
            return false;
        return slice < (desc.kind == TextureKind::Volume ? LevelSize(desc.depth, level) : layers);
    }

    ImageShape Shape() const
    {
        const bool isVolume = desc.kind == TextureKind::Volume;
        const uint32_t height = desc.kind == TextureKind::Line ? 1 : desc.height;
        return {{desc.width, height, isVolume ? desc.depth : 1}, desc.levels, layers, AspectsOf(desc.format)};
    }
};

VkImageSubresourceRange WholeOf(const ImageShape& shape)
{
    return {shape.aspects, 0, shape.levels, 0, shape.layers};
}

VkImageSubresourceRange PartOf(const ImageShape& shape, uint32_t subresource)
{
    return {shape.aspects, subresource % shape.levels, 1, subresource / shape.levels, 1};
}

// The state only counts for the list it was set in, as each begins behind all that the ones before it do with buffers.
struct alignas(uint64_t) BufferUse
{
    uint32_t list; // the lowest bits of its serial
    uint32_t state : 31;
    uint32_t promoted : 1;
};
static_assert(sizeof(BufferUse) == sizeof(uint64_t));

struct Buffer
{
    std::shared_ptr<BufferObject> object;
    HeapPlace place;
    VkBuffer handle = VK_NULL_HANDLE;
    uint32_t size = 0;
    bool fixed = false;  // always readable, never written by the GPU's draws
    bool upload = false; // one of those that's for uploads

    // What the CPU writes, when object is the GPU's own copy, and the range of it that draws read since the last submit.
    std::shared_ptr<BufferObject> source;
    std::atomic<uint32_t> readFrom{UINT32_MAX};
    std::atomic<uint32_t> readTo{0};

    std::atomic<BufferUse> use{BufferUse{}};
    uint32_t copiedFrom = 0; // the range copied to since the last barrier
    uint32_t copiedTo = 0;

    std::unique_ptr<Buffer> shadow; // what draws read when they also write the buffer
    uint64_t memoryDraw = 0;        // the last draws that write it, and that it had its barrier for
    uint64_t barrierDraw = 0;

    std::unique_ptr<Buffer> saved; // as it was when a picture began
    uint64_t savedIn = 0;          // the last picture that saved it
};

struct TextureStates
{
    uint32_t state;
    std::vector<uint32_t> mixed;

    explicit TextureStates(const Texture& texture) : state(texture.state), mixed(texture.mixed) {}
};

// A texture that changes in the picture being made.
struct PictureTexture
{
    Texture* texture; // null once it's destroyed
    VkImage image;
    ImageShape shape;
    TextureStates start;
    TextureStates end;
    bool isWritten = false;
    VkImage saved = VK_NULL_HANDLE; // what to put back in it before the picture is drawn again
};

struct PendingRead
{
    std::shared_ptr<BufferObject> memory;
    uint64_t fence;
    uint32_t rowBytes;
    uint32_t rows; // 1 for a buffer
};

struct Shader
{
    Stage stage;
    std::span<const uint8_t> code;
    ShaderInterface declares;
    bool isReflected = false; // else that isn't set yet, see ReflectOnce
};

struct UploadBlock
{
    std::shared_ptr<BufferObject> object;
    std::shared_ptr<BufferObject> local; // the GPU's own copy, for a block of models' constants
    uint32_t size = 0;
    uint32_t used = 0;
    BufferId id = BufferId::None; // once it has slices of the caller's
    uint64_t fence = 0;
};

struct UploadArena
{
    std::unique_ptr<UploadBlock> current;
    std::vector<std::unique_ptr<UploadBlock>> full;
    std::deque<std::unique_ptr<UploadBlock>> busy; // in the order of their fences
    std::vector<std::unique_ptr<UploadBlock>> idle; // those with an id
};

struct UploadSpace
{
    UploadBlock* block;
    uint32_t offset;
};

// What a pipeline is made from. The rest of a PipelineState is set next to it.
struct PipelineKey
{
    ShaderId vertex;
    ShaderId pixel;
    LayoutId layout;
    BlendTarget blend[kMaxTargets];
    Format targets[kMaxTargets];
    Format depthTarget;
    uint32_t samples;
    VkPrimitiveTopology topology; // of its kind
    uint32_t fill;
    uint32_t alphaToCoverage;
    uint32_t instanced;
};

// Those of a descriptor set. Only what's in filled means anything.
struct ImageSet
{
    uint64_t filled = 0;
    std::array<VkDescriptorImageInfo, 64> images;

    void Set(uint32_t binding, const VkDescriptorImageInfo& image)
    {
        images[binding] = image;
        filled |= 1ull << binding;
    }

    bool Has(const ImageSet& wanted) const
    {
        if (wanted.filled & ~filled)
            return false;
        for (uint64_t left = wanted.filled; left; left &= left - 1)
        {
            const auto binding = static_cast<size_t>(std::countr_zero(left));
            if (images[binding].imageView != wanted.images[binding].imageView ||
                images[binding].sampler != wanted.images[binding].sampler)
                return false;
        }
        return true;
    }

    void Take(const ImageSet& other)
    {
        filled = other.filled;
        for (uint64_t left = filled; left; left &= left - 1)
        {
            const auto binding = static_cast<size_t>(std::countr_zero(left));
            images[binding] = other.images[binding];
        }
    }
};

struct BufferBinding
{
    uint64_t binding;
    VkDescriptorBufferInfo info;
};

struct IndexBinding
{
    VkBuffer buffer;
    VkDeviceSize offset;
    VkDeviceSize size;
    uint64_t type; // a VkIndexType
};

struct VertexBinding
{
    VkBuffer buffer;
    VkDeviceSize offset;
    VkDeviceSize size;
    VkDeviceSize stride;
};

// A part of a model with all that its draws need, so that they only have to name it.
struct Model
{
    uint32_t place; // of its set and constants
    VkDescriptorBufferInfo vertices;
    IndexBinding indices;
    VkDescriptorBufferInfo vertexConstants;
    VkDescriptorBufferInfo pixelConstants; // without a buffer when draws bring them
    VkDescriptorSet images;
    ShaderId pixel[2];
    bool hasGeneral;
};

struct BoundSet
{
    ImageSet images; // of the one that was made last
    VkDescriptorSet made = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE; // that's bound, which may be a model's
};

// What the command buffer has set. No resource or pipeline in it can go away before the list has finished.
struct Bound
{
    bool started = false; // whether a draw has set all of it but the vertex buffers
    bool hasVertexBuffers = false;
    VkPipeline pipeline = VK_NULL_HANDLE;
    RasterState raster{};
    Targets targets;
    Viewport viewport{};
    Rect scissor{};
    std::array<float, 4> blendFactor{};
    uint32_t stencilRef = 0;
    std::array<VertexBinding, kMaxVertexBuffers> vertexBuffers{};
    IndexBinding indices{};
    uint32_t knownBuffers = 0; // a bit for each that's set
    std::array<VkDescriptorBufferInfo, kBufferCount> buffers{};
    std::array<BoundSet, kDescriptorSetCount> sets;
};

// The buffers that aren't bound yet.
struct BufferChanges
{
    uint32_t count = 0;
    std::array<BufferBinding, kBufferCount> buffers;

    void Want(Bound& bound, uint32_t binding, const VkDescriptorBufferInfo& info)
    {
        VkDescriptorBufferInfo& now = bound.buffers[binding];
        if ((bound.knownBuffers >> binding & 1) && now.buffer == info.buffer && now.offset == info.offset &&
            now.range == info.range)
            return;
        now = info;
        bound.knownBuffers |= 1u << binding;
        buffers[count++] = {binding, info};
    }
};

// A part of the list whose draws are put together apart from it, while others do the same. It doesn't change any
// resource: what those need goes ahead of it.
struct ListPart
{
    Commands commands;
    std::vector<Texture*> textures; // to be readable by shaders
    std::vector<std::pair<Buffer*, uint32_t>> buffers;
    uint32_t draws = 0;
    uint32_t drawsLeftOut = 0;
    bool failed = false; // it has a draw that can only be done in the list itself
};

bool IsArrayed(TextureKind kind)
{
    return kind == TextureKind::Array || kind == TextureKind::Cube;
}

bool Fits(const TextureDesc& desc, ViewKind view)
{
    const bool twoDimensional = desc.kind != TextureKind::Volume && desc.kind != TextureKind::Line;
    const bool multisampled = desc.samples > 1;
    switch (view)
    {
    case ViewKind::Flat:
    case ViewKind::Array:
        return twoDimensional && !multisampled;
    case ViewKind::Volume:
        return desc.kind == TextureKind::Volume;
    case ViewKind::Cube:
        return desc.kind == TextureKind::Cube;
    case ViewKind::Multisample:
        return twoDimensional && multisampled;
    case ViewKind::Line:
        return desc.kind == TextureKind::Line;
    case ViewKind::Stencil:
        return desc.format == kDepthFormat && twoDimensional && !multisampled;
    case ViewKind::StencilMultisample:
        return desc.format == kDepthFormat && twoDimensional && multisampled;
    }
    return false;
}

VkComponentSwizzle SwizzleOf(uint32_t component, const VkComponentMapping& own)
{
    const VkComponentSwizzle swizzles[] = {own.r, own.g, own.b, own.a, VK_COMPONENT_SWIZZLE_ZERO, VK_COMPONENT_SWIZZLE_ONE};
    return swizzles[std::min<size_t>(component, std::size(swizzles) - 1)];
}

VkImageViewCreateInfo ViewInfoOf(const Texture& texture, ViewKind kind, uint32_t firstLevel, uint32_t components)
{
    VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    info.image = texture.image;
    info.format = FormatOf(texture.desc.format);
    info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, firstLevel, texture.desc.levels - firstLevel, 0, 1};
    info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    info.components = {VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A};
    if (kind == ViewKind::Volume)
        info.viewType = VK_IMAGE_VIEW_TYPE_3D;
    else if (kind == ViewKind::Line)
        info.viewType = VK_IMAGE_VIEW_TYPE_1D;
    else if (kind == ViewKind::Cube || kind == ViewKind::Array)
    {
        info.viewType = kind == ViewKind::Cube ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        info.subresourceRange.layerCount = texture.layers;
    }
    if (kind == ViewKind::Stencil || kind == ViewKind::StencilMultisample)
    {
        info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_STENCIL_BIT;
        info.components = {VK_COMPONENT_SWIZZLE_ZERO, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_ZERO,
                           VK_COMPONENT_SWIZZLE_ONE};
    }
    else if (texture.desc.format == kDepthFormat)
    {
        info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        info.components = {VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_ZERO, VK_COMPONENT_SWIZZLE_ZERO,
                           VK_COMPONENT_SWIZZLE_ONE};
    }
    const VkComponentMapping own = info.components;
    if (components)
        info.components = {SwizzleOf(UnpackComponent(components, 0), own), SwizzleOf(UnpackComponent(components, 1), own),
                           SwizzleOf(UnpackComponent(components, 2), own), SwizzleOf(UnpackComponent(components, 3), own)};
    return info;
}

VkDescriptorImageInfo SampledImage(const Texture& texture, VkImageView view)
{
    return {VK_NULL_HANDLE, view, LayoutOf(kSampled, texture.desc.format == kDepthFormat)};
}

SamplerState DefaultSampler()
{
    SamplerState state = {};
    state.filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    std::fill(std::begin(state.address), std::end(state.address), static_cast<uint8_t>(D3D11_TEXTURE_ADDRESS_CLAMP));
    state.maxLevel = UINT8_MAX;
    return state;
}

bool WritesDepthOrStencil(const PipelineState& state)
{
    return (state.depthEnable && state.depthWrite) || (state.stencilEnable && state.stencilWriteMask);
}

RasterState RasterOf(const PipelineState& state, bool hasDepth, bool cutsStrips)
{
    constexpr StencilFace kKeeps = {D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP,
                                    D3D11_COMPARISON_ALWAYS};
    RasterState raster{};
    raster.topology = TopologyOf(state.topology);
    raster.cull = CullOf(state.cull);
    raster.depthBias = state.depthBias;
    raster.slopeDepthBias = state.slopeDepthBias;
    raster.cutsStrips = cutsStrips;
    raster.depthCompare = VK_COMPARE_OP_ALWAYS;
    raster.front = raster.back = kKeeps;
    if (hasDepth && state.depthEnable)
    {
        raster.testsDepth = 1;
        raster.writesDepth = state.depthWrite ? 1 : 0;
        raster.depthCompare = CompareOf(state.depthFunc);
    }
    if (hasDepth && state.stencilEnable)
    {
        raster.testsStencil = 1;
        raster.stencilReadMask = state.stencilReadMask;
        raster.stencilWriteMask = state.stencilWriteMask;
        raster.front = state.front;
        raster.back = state.back;
    }
    return raster;
}

// Nothing would be drawn.
bool IsEmpty(const DrawCall& draw)
{
    return draw.scissor.right <= std::max(draw.scissor.left, 0) || draw.scissor.bottom <= std::max(draw.scissor.top, 0) ||
           !(draw.viewport.width > 0.0f) || !(draw.viewport.height > 0.0f);
}

// Most pixel shaders are only drawn with by models, which don't need it. Any thread can call this.
Shader* ReflectOnce(Shader* shader)
{
    if (!shader)
        return nullptr;
    const std::atomic_ref<bool> isReflected(shader->isReflected);
    if (isReflected.load(std::memory_order_acquire))
        return shader;
    static std::mutex mutex;
    const std::lock_guard lock(mutex);
    if (!isReflected.load(std::memory_order_relaxed))
    {
        const ShaderCodeUse use(shader->code);
        shader->declares = ReadShaderInterface(shader->code);
    }
    isReflected.store(true, std::memory_order_release);
    return shader;
}

struct SetPlace
{
    uint32_t set; // kBufferSet for none
    uint32_t binding;
};

SetPlace TexturePlace(Stage stage, uint32_t slot)
{
    if (stage == Stage::Vertex && slot < kVertexTextureCount)
        return {kVertexSet, slot};
    if (stage != Stage::Pixel || slot >= kPixelTextureCount)
        return {kBufferSet, 0};
    return slot - kFirstSharedSlot < kSharedSlots ? SetPlace{kPixelSharedSet, slot - kFirstSharedSlot}
                                                  : SetPlace{kPixelSet, slot};
}

SetPlace SamplerPlace(Stage stage, uint32_t slot)
{
    if (slot >= kMaxSamplerSlot)
        return {kBufferSet, 0};
    if (stage == Stage::Vertex)
        return {kVertexSet, kVertexSamplers + slot};
    return slot < kFirstSharedSlot ? SetPlace{kPixelSet, kPixelSamplers + slot}
                                   : SetPlace{kPixelSharedSet, kSharedSamplers + slot - kFirstSharedSlot};
}

constexpr uint32_t FirstSampler(uint32_t set)
{
    return set == kVertexSet ? kVertexSamplers : set == kPixelSet ? kPixelSamplers : kSharedSamplers;
}

// All bindings of a set of textures and samplers.
constexpr uint64_t BindingsOf(uint32_t set)
{
    const auto bits = [](uint32_t first, uint32_t count) { return ((1ull << count) - 1) << first; };
    if (set == kVertexSet)
        return bits(0, kVertexTextureCount) | bits(kVertexSamplers, kMaxSamplerSlot);
    if (set == kPixelSet)
        return (bits(0, kPixelTextureCount) & ~bits(kFirstSharedSlot, kSharedSlots)) |
               bits(kPixelSamplers, kPixelSamplerCount);
    return bits(0, kSharedSlots) | bits(kSharedSamplers, kSharedSlots);
}
static_assert(std::popcount(BindingsOf(kPixelSet)) == kMostSetTextures + kPixelSamplerCount);

constexpr VkDescriptorType BufferTypeOf(uint32_t binding)
{
    return kRawBuffers >> binding & 1 || binding == kModelVertices ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
                                                                   : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
}

void PushBuffers(VkCommandBuffer commands, VkPipelineLayout layout, const BufferBinding* buffers, uint32_t count)
{
    std::array<VkWriteDescriptorSet, kBufferCount> writes;
    for (uint32_t i = 0; i < count; ++i)
    {
        const auto binding = static_cast<uint32_t>(buffers[i].binding);
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                     nullptr,
                     VK_NULL_HANDLE,
                     binding,
                     0,
                     1,
                     BufferTypeOf(binding),
                     nullptr,
                     &buffers[i].info,
                     nullptr};
    }
    vkCmdPushDescriptorSet(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, kBufferSet, count, writes.data());
}

class VulkanBackend final : public Backend
{
public:
    VulkanBackend() = default;
    VulkanBackend(const VulkanBackend&) = delete;
    VulkanBackend& operator=(const VulkanBackend&) = delete;
    ~VulkanBackend() override;

    bool Init(void* window, uint32_t width, uint32_t height, std::string* why);

    bool CanDrawTo(Format format) override;
    TextureId CreateTexture(const TextureDesc& desc) override;
    void DestroyTexture(TextureId texture) override;
    BufferId CreateBuffer(uint32_t size) override;
    BufferId CreateFixedBuffer(uint32_t size) override;
    void DestroyBuffer(BufferId buffer) override;
    ShaderCode TakesCode() const override { return ShaderCode::Spirv; }
    ShaderId CreateShader(Stage stage, std::span<const uint8_t> bytecode) override;
    void DestroyShader(ShaderId shader) override;
    LayoutId CreateLayout(std::span<const LayoutElement> elements, ShaderId shader) override;
    void WarmPixelShaders(ShaderId vertex, std::span<const std::span<const uint8_t>> pixels,
                          uint32_t firstCount) override;
    void HurryPixelShader(std::span<const uint8_t> bytecode, bool isSure) override
    {
        pipelineWorkers_.Hurry(bytecode, isSure);
    }
    void WarmPipeline(const PipelineState& state) override;
    void SetLoads(bool loads) override { pipelineWorkers_.SetLoads(loads); }
    bool KeepsModels() const override { return true; }
    ModelId CreateModel(const ModelDesc& desc) override;
    void DestroyModel(ModelId model) override;

    void WriteTexture(TextureId texture, uint32_t slice, uint32_t level, const void* data, uint32_t rowPitch,
                      uint32_t slicePitch) override;
    void WriteBuffer(BufferId buffer, uint32_t offset, const void* data, uint32_t size) override;
    void FillBuffer(BufferId buffer, uint32_t offset, const void* data, uint32_t size) override;
    BufferSlice Upload(UploadKind kind, const void* data, uint32_t size) override;
    MappedBuffer CreateMappedBuffer(uint32_t size) override;
    uint64_t LastSubmit() const override { return lastFence_; }
    bool HasFinished(uint64_t submit) const override { return IsComplete(submit); }

    bool ReadTexture(TextureId texture, uint32_t slice, uint32_t level, void* out, uint32_t rowPitch) override;
    bool ReadBuffer(BufferId buffer, uint32_t offset, void* out, uint32_t size) override;
    ReadId BeginReadTexture(TextureId texture) override;
    ReadId BeginReadBuffer(BufferId buffer, uint32_t offset, uint32_t size) override;
    ReadState FinishRead(ReadId read, bool wait, void* out, uint32_t rowPitch) override;
    void DropRead(ReadId read) override;

    void CopyTexture(TextureId dest, uint32_t destSlice, uint32_t destLevel, uint32_t destX, uint32_t destY,
                     TextureId source, uint32_t sourceSlice, uint32_t sourceLevel, const Rect& rect) override;
    void ResolveTexture(TextureId dest, TextureId source) override;

    void ClearColor(TextureId target, const float (&color)[4]) override;
    void ClearDepth(TextureId target, bool clearDepth, bool clearStencil, float depth, uint8_t stencil) override;
    void Discard(TextureId target) override;

    void Draw(const DrawCall& draw) override { MakeDraw(maker_, draw); }
    void DrawParts(const DrawTargets& targets, uint32_t count, const PartCalls& calls) override;
    uint32_t TakeDrawsLeftOut() override;

    void Submit() override;
    void WaitIdle() override;
    bool ShowsPicturesBetween() const override { return true; }
    void BeginPicture(int64_t time) override;
    uint64_t PicturesShown() const override { return recorder_.Pictures().ShownCount(); }
    CardTimes TakeCardTimes() override { return pictureDevice_.TakeTimes(); }

    TextureId BackBuffer() override { return image_; }
    void BackBufferSize(uint32_t* width, uint32_t* height) override;
    void Present(uint32_t syncInterval, int64_t showAt) override;
    bool ShowsLater() const override { return true; }
    void Resize(uint32_t width, uint32_t height) override;

private:
    using Pipeline = render::Pipeline<OwnedPipeline>;
    struct PipelineJob
    {
        PipelineKey key;
        std::array<std::span<const uint8_t>, kStageCount> code;
        std::vector<ShaderInterface::Input> inputs;
        std::vector<LayoutElement> layout;
        bool isModel = false; // whose reads never go past what it has
    };
    using PipelineMap = std::unordered_map<PipelineKey, Pipeline, BytesHash<PipelineKey>, BytesEqual<PipelineKey>>;
    using SamplerMap =
        std::unordered_map<SamplerState, OwnedSampler, BytesHash<SamplerState>, BytesEqual<SamplerState>>;

    enum class BufferKind
    {
        Local, // the graphics card's
        Upload,
        Readback,
    };

    // The pipelines that models are drawn with, found by their states' index here and their pixel shader. Ready ones only.
    struct ModelPipelines
    {
        std::vector<PipelineKey> states;
        std::unordered_map<uint64_t, VkPipeline> pipelines;
    };

    // What a model needs set for it, for those that need the same to come in a row.
    struct ModelOrder
    {
        ShaderId pixel;
        uint32_t index; // in the DrawCall
    };

    struct FoundTargets
    {
        uint32_t count = 0; // up to the last there is
        std::array<Texture*, kMaxTargets> colors{};
        Texture* depth = nullptr;
    };

    // What a thread puts draws together with.
    struct Maker
    {
        ListPart* part = nullptr; // or null for the list itself, which only one thread at a time can go on with
        std::array<const Texture*, kMaxTargets + 1> partTargets{};
        Bound bound;
        const PipelineMap::value_type* lastPipeline = nullptr; // a ready one
        ModelPipelines models;
        std::vector<ModelOrder> modelOrder;
        OwnedPool pool; // for its descriptor sets
        uint32_t setsLeft = 0;
        std::vector<OwnedPool> fullPools; // since the last submit

        bool IsPartTarget(const Texture* texture) const
        {
            return std::find(partTargets.begin(), partTargets.end(), texture) != partTargets.end();
        }
    };

    struct Fenced
    {
        uint64_t fence;
        std::shared_ptr<void> object;
        HeapPool* pool;
        HeapPlace place;
    };

    // A new image for zeros.
    struct Blank
    {
        VkImage image;
        VkImageSubresourceRange range;
    };

    bool CreateLayouts();
    bool CreateMemory();
    bool CreateImage(uint32_t width, uint32_t height);

    OwnedMemory AllocateMemory(VkDeviceSize size, uint32_t type, const void* next = nullptr) const;
    std::shared_ptr<BufferObject> CreateBufferObject(BufferKind kind, VkDeviceSize size) const;
    std::unique_ptr<Buffer> MakeBuffer(uint32_t size);
    std::unique_ptr<Texture> MakeTexture(const TextureDesc& desc);
    bool CreateTargetView(Texture& texture) const;
    OwnedPool MakePool(uint32_t sets) const;

    // command is called with the recording, on another thread. The resources it uses stay until the list has finished.
    template <typename Command>
    void Record(const Command& command)
    {
        recorded_ = true;
        recorder_.Next().Add(command);
    }
    Commands& CommandsOf(Maker& maker) { return maker.part ? maker.part->commands : recorder_.Next(); }
    Commands& Ahead(); // of the list, for copies to what nothing reads yet
    void EndAhead();
    void OpenList();
    void OpenPart();
    void Flush();
    void Signal();
    bool IsComplete(uint64_t fence) const;
    void WaitFor(uint64_t fence); // without which nothing goes on, so no picture is shown any longer
    void WaitUntilComplete(uint64_t fence) const;
    uint64_t UseFence() const;
    void Collect();
    void Retire(std::shared_ptr<void> object, HeapPool* pool = nullptr, const HeapPlace& place = {});
    void RetireTexture(Texture& texture);
    void RetireBuffer(Buffer& buffer);

    std::unique_ptr<UploadBlock> MakeUploadBlock(uint32_t size) const;
    BufferId AddUploadBuffer(const UploadBlock& block);
    void NoteUploadRead(Buffer& buffer, uint32_t from, uint32_t to) const; // on several threads at once
    void CopyUploads();
    UploadSpace AllocateUpload(UploadArena& arena, uint32_t size, uint32_t alignment);
    static void RetireUploads(UploadArena& arena, uint64_t fence);
    void ReclaimUploads(UploadArena& arena);
    UploadSpace AllocateStaging(uint64_t size, uint32_t alignment);

    void Transition(const Texture& texture, const VkImageSubresourceRange& range, uint32_t before, uint32_t after);
    void Transition(uint32_t before, uint32_t after); // of buffers
    void FlushBarriers();
    void UseTexture(Texture& texture, uint32_t need);
    void UseSubresource(Texture& texture, uint32_t subresource, uint32_t need);
    void UseBuffer(Buffer& buffer, uint32_t need);
    bool ReadWithoutBarrier(Buffer& buffer, uint32_t need) const; // on several threads at once
    void PrepareTextureCopy(Texture& texture, uint32_t subresource);
    void PrepareBufferCopy(Buffer& buffer, uint32_t offset, uint32_t size);
    void CopyBufferPart(VkBuffer dest, uint64_t destOffset, VkBuffer source, uint64_t sourceOffset, uint64_t size);
    void CopyWhole(const Texture& dest, const Texture& source);
    std::shared_ptr<BufferObject> CopyForReading(Texture& texture, uint32_t slice, uint32_t level, uint32_t* rowBytes,
                                                 uint32_t* rows);
    std::shared_ptr<BufferObject> CopyForReading(Buffer& buffer, uint32_t offset, uint32_t size);

    Texture* RefreshShadow(Texture& texture);

    // For a picture to be drawn again, all has to be as it was at first. These come before the change they're for.
    PictureTexture& NoteInPicture(Texture& texture);
    void NoteWrite(Texture& texture, bool isWhole); // so that nothing of what was in it is left
    void NoteWrite(Buffer& buffer);
    void NoteRead(Texture& texture) const; // on several threads at once
    PictureDevice::Loop MakeLoop();

    // Those with a maker are for a draw being put together. In a part they only look at what several threads use, and
    // set failed when that isn't enough; what they give then isn't to be used.
    bool MakeDraw(Maker& maker, const DrawCall& draw); // false when it failed
    void EndTogether();
    bool MakeModelDraws(Maker& maker, const DrawCall& draw);
    FoundTargets FindTargets(const DrawCall& draw) const;
    void TakeTargets(Maker& maker, const FoundTargets& targets) const;
    void SetTargets(Maker& maker, const DrawCall& draw, const FoundTargets& targets, bool depthRead, bool cutsStrips);
    void BindShared(Maker& maker, const DrawCall& draw);
    VkPipeline FindModelPipeline(Maker& maker, const DrawCall& draw, uint32_t states, ShaderId pixel, bool hasGeneral);
    static uint32_t FindModelStates(ModelPipelines& models, const PipelineKey& key);
    void OrderModels(const DrawCall& draw, std::vector<ModelOrder>* order) const;
    void ReturnStrayed();
    VkImageView ViewOf(Maker& maker, Texture& texture, const TextureBinding& binding);
    PipelineKey KeyOf(const PipelineState& state, const FoundTargets& targets) const;
    VkPipeline FindPipeline(Maker& maker, const PipelineKey& key, bool waits, bool isReplaceable, bool* isComing);
    std::optional<PipelineJob> MakePipelineJob(const PipelineKey& key) const;
    OwnedPipeline MakePipeline(const PipelineJob& job) const; // on any thread, like the next
    void WarmPixelShader(std::span<const uint8_t> pixel) const;

    VkSampler FindSampler(Maker& maker, SamplerState state);
    Buffer* PrepareRead(Maker& maker, const BufferSlice& slice, uint32_t need, uint32_t* size);
    VkDescriptorBufferInfo ConstantsOf(Maker& maker, const BufferSlice& slice);
    VkDescriptorBufferInfo RawOf(Maker& maker, const BufferSlice& slice); // without a buffer when there's nothing
    VkDescriptorSet AllocateSet(Maker& maker, uint32_t set);
    void FillImages(VkDescriptorSet set, uint32_t kind, const ImageSet& images) const;
    void BindImages(Maker& maker, uint32_t set, const ImageSet& images);

    Device device_; // goes last
    OwnedSemaphore fence_;
    mutable std::atomic<uint64_t> done_{0}; // its value when it was last asked for
    uint64_t lastFence_ = 0;                // the last one signalled
    uint64_t nextFence_ = 1;

    std::array<OwnedSetLayout, kDescriptorSetCount> setLayouts_;
    OwnedLayout layout_;
    OwnedCache pipelineCache_;
    uint32_t bufferMemory_ = 0; // the types of memory
    uint32_t textureMemory_ = 0;

    // "The list" is all that's recorded between two submits, in as many command buffers as it takes.
    PictureDevice pictureDevice_;
    CommandRecorder<PictureDevice> recorder_;
    uint64_t listSerial_ = 0;
    uint64_t drawSerial_ = 0;
    uint32_t partDraws_ = 0; // in the present command buffer
    bool recorded_ = false;  // whether the list has anything worth submitting
    bool hasAhead_ = false;
    std::vector<VkImageMemoryBarrier2> barriers_; // empty between calls, like the next
    VkMemoryBarrier2 memoryBarrier_{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    std::vector<VkImageMemoryBarrier2> newImages_; // since the last submit
    std::vector<Blank> blanks_;

    Maker maker_; // the list's own
    std::vector<std::unique_ptr<Maker>> partMakers_; // of the thread that calls and its helpers
    std::vector<ListPart> parts_;                    // kept for their memory
    std::unique_ptr<Helpers> helpers_;

    TextureId image_ = TextureId::None; // copied to the window's each time it's shown
    uint64_t picture_ = 0;
    bool isInPicture_ = false;
    uint32_t pictureList_ = 0; // the lowest bits of its first list's serial
    std::vector<PictureTexture> pictureTextures_;
    std::vector<PictureDevice::Loop::Buffer> pictureBuffers_;
    std::array<uint64_t, kFramesInFlight> frameFences_{};
    uint32_t frame_ = 0;

    HeapPool bufferHeaps_;
    HeapPool textureHeaps_;
    std::deque<Fenced> graveyard_;

    SlotMap<TextureId, Texture> textures_;
    SlotMap<BufferId, Buffer> buffers_;
    SlotMap<ShaderId, Shader> shaders_;
    SlotMap<ReadId, PendingRead> reads_;
    SlotMap<ModelId, Model> models_;
    std::vector<uint32_t> modelPlaces_;                     // given back
    uint32_t modelPlacesUsed_ = 0;                          // ever
    std::deque<std::pair<uint64_t, uint32_t>> modelGraves_; // places with the fence that frees them
    std::vector<std::unique_ptr<UploadBlock>> modelBlocks_;
    std::vector<OwnedPool> modelPools_;
    std::vector<VkDescriptorSet> modelSets_; // by place
    std::vector<Texture*> strayed_; // models' textures that have gone to a state they can't be read in
    std::vector<std::vector<LayoutElement>> layouts_;
    PipelineMap pipelines_;
    SamplerMap samplers_;
    uint32_t drawsLeftOut_ = 0;
    bool canDrawTogether_ = false;           // whether the last picture with DrawCall::together's had all their pipelines
    std::atomic<bool> hasTogether_{false};   // this one has any
    std::atomic<bool> lacksTogether_{false}; // and not all of their pipelines

    std::mutex poolMutex_; // for the next while parts are being made
    std::vector<OwnedPool> idlePools_;
    std::deque<std::pair<uint64_t, OwnedPool>> busyPools_; // in the order of their fences

    Shader warmVertex_{}; // doesn't change once the workers read it
    PipelineWorkers<OwnedPipeline, PipelineJob> pipelineWorkers_;

    std::vector<Buffer*> uploads_; // that the GPU has copies of
    UploadArena slices_;  // the caller's, until Submit
    UploadArena staging_; // copied from, until the list is submitted
    SpareBlocks<UploadBlock> spareBlocks_;
    uint64_t stagingPending_ = 0;
    std::shared_ptr<BufferObject> zeros_;
};

VulkanBackend::~VulkanBackend()
{
    pipelineWorkers_.Stop();
    if (recorder_.IsStarted())
        VulkanBackend::WaitIdle();
    recorder_.Stop();
    if (device_.Get() && vkDeviceWaitIdle)
        vkDeviceWaitIdle(device_.Get());
}

// Every shader has the same sets, see vulkan_bindings.h, so nothing has to be bound again for another pipeline.
bool VulkanBackend::CreateLayouts()
{
    const auto make = [&](uint32_t set, std::span<const VkDescriptorSetLayoutBinding> bindings)
    {
        const std::vector<VkDescriptorBindingFlags> flags(bindings.size(), VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT);
        VkDescriptorSetLayoutBindingFlagsCreateInfo flagsInfo{
            VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO};
        flagsInfo.bindingCount = static_cast<uint32_t>(flags.size());
        flagsInfo.pBindingFlags = flags.data();
        VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        info.pNext = &flagsInfo;
        info.flags = set == kBufferSet ? VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT : 0;
        info.bindingCount = static_cast<uint32_t>(bindings.size());
        info.pBindings = bindings.data();
        VkDescriptorSetLayout layout = VK_NULL_HANDLE;
        vkCreateDescriptorSetLayout(device_.Get(), &info, nullptr, &layout);
        setLayouts_[set] = {device_.Get(), layout};
        return layout != VK_NULL_HANDLE;
    };

    std::vector<VkDescriptorSetLayoutBinding> bindings;
    for (uint32_t i = 0; i < kBufferCount; ++i)
    {
        VkShaderStageFlags stages = VK_SHADER_STAGE_VERTEX_BIT;
        if (i >= kPixelConstants && i < kPixelConstants + kConstantSlots)
            stages = VK_SHADER_STAGE_FRAGMENT_BIT;
        bindings.push_back({i, BufferTypeOf(i), 1, stages, nullptr});
    }
    if (!make(kBufferSet, bindings))
        return false;
    std::array<VkDescriptorSetLayout, kDescriptorSetCount> layouts = {setLayouts_[kBufferSet].Get()};
    for (const uint32_t set : {kVertexSet, kPixelSet, kPixelSharedSet})
    {
        bindings.clear();
        for (uint64_t left = BindingsOf(set); left; left &= left - 1)
        {
            const auto binding = static_cast<uint32_t>(std::countr_zero(left));
            bindings.push_back({binding,
                                binding < FirstSampler(set) ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLER, 1,
                                set == kVertexSet ? VkShaderStageFlags{VK_SHADER_STAGE_VERTEX_BIT}
                                                  : VkShaderStageFlags{VK_SHADER_STAGE_FRAGMENT_BIT},
                                nullptr});
        }
        if (!make(set, bindings))
            return false;
        layouts[set] = setLayouts_[set].Get();
    }

    VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    info.setLayoutCount = static_cast<uint32_t>(layouts.size());
    info.pSetLayouts = layouts.data();
    VkPipelineLayout layout = VK_NULL_HANDLE;
    if (vkCreatePipelineLayout(device_.Get(), &info, nullptr, &layout) != VK_SUCCESS)
        return false;
    layout_ = {device_.Get(), layout};
    const VkPipelineCacheCreateInfo cacheInfo{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    VkPipelineCache cache = VK_NULL_HANDLE;
    vkCreatePipelineCache(device_.Get(), &cacheInfo, nullptr, &cache); // it goes without one too
    pipelineCache_ = {device_.Get(), cache};
    return true;
}

// The pools' types of memory are those of a buffer and of a texture like most.
bool VulkanBackend::CreateMemory()
{
    zeros_ = CreateBufferObject(BufferKind::Local, kZerosSize);
    if (!zeros_)
        return false;
    VkMemoryRequirements need{};
    vkGetBufferMemoryRequirements(device_.Get(), zeros_->buffer.Get(), &need);
    bufferMemory_ = device_.MemoryType(need.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
    info.extent = {64, 64, 1};
    info.mipLevels = info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VkImage image = VK_NULL_HANDLE;
    if (vkCreateImage(device_.Get(), &info, nullptr, &image) != VK_SUCCESS)
        return false;
    vkGetImageMemoryRequirements(device_.Get(), image, &need);
    vkDestroyImage(device_.Get(), image, nullptr);
    textureMemory_ = device_.MemoryType(need.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (bufferMemory_ == UINT32_MAX || textureMemory_ == UINT32_MAX)
        return false;
    bufferHeaps_.Init([this] { return AllocateMemory(HeapPool::kBlockSize, bufferMemory_); });
    textureHeaps_.Init([this] { return AllocateMemory(HeapPool::kBlockSize, textureMemory_); });

    spareBlocks_.Start([this] { return MakeUploadBlock(kUploadBlockSize); });
    return true;
}

bool VulkanBackend::Init(void* window, uint32_t width, uint32_t height, std::string* why)
{
    if (!device_.Init(window, why))
        return false;
    VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
    type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    const VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &type};
    VkSemaphore fence = VK_NULL_HANDLE;
    if (vkCreateSemaphore(device_.Get(), &info, nullptr, &fence) != VK_SUCCESS)
        return Fail(why, "no fence");
    fence_ = {device_.Get(), fence};
    if (!CreateLayouts())
        return Fail(why, "no layout for the shaders");
    if (!CreateMemory())
        return Fail(why, "no memory on the graphics card");
    pipelineWorkers_.Init([this](const PipelineJob& job) { return MakePipeline(job); },
                          [this](std::span<const uint8_t> pixel) { WarmPixelShader(pixel); });

    helpers_ = std::make_unique<Helpers>(
        std::clamp(std::thread::hardware_concurrency() / kProcessorsPerHelper, 1u, kMostHelpers));
    for (uint32_t i = 0; i < helpers_->WorkerCount(); ++i)
        partMakers_.push_back(std::make_unique<Maker>());
    if (!pictureDevice_.Start(device_, window, fence) ||
        !recorder_.Start(pictureDevice_, [this] { pipelineWorkers_.NotePicture(); }))
        return Fail(why, "no way to show pictures in the window");
    OpenList();
    Ahead().Add([zeros = zeros_->buffer.Get()](Recording* recording, const std::byte*)
                { vkCmdFillBuffer(recording->Apart(), zeros, 0, VK_WHOLE_SIZE, 0); });
    if (!FindSampler(maker_, DefaultSampler()) || !CreateImage(width, height))
        return Fail(why, "no image for the window");
    return true;
}

bool VulkanBackend::CreateImage(uint32_t width, uint32_t height)
{
    image_ = CreateTexture({kBackBufferFormat, TextureKind::Flat, width, height, 1, 1, 1, true});
    return image_ != TextureId::None;
}

OwnedMemory VulkanBackend::AllocateMemory(VkDeviceSize size, uint32_t type, const void* next) const
{
    VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, next};
    info.allocationSize = size;
    info.memoryTypeIndex = type;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    if (type == UINT32_MAX || vkAllocateMemory(device_.Get(), &info, nullptr, &memory) != VK_SUCCESS)
        return {};
    return {device_.Get(), memory};
}

VkBuffer CreateBufferHandle(VkDevice device, VkDeviceSize size)
{
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = size;
    info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
                 VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    VkBuffer buffer = VK_NULL_HANDLE;
    vkCreateBuffer(device, &info, nullptr, &buffer);
    return buffer;
}

std::shared_ptr<BufferObject> VulkanBackend::CreateBufferObject(BufferKind kind, VkDeviceSize size) const
{
    constexpr VkMemoryPropertyFlags kMapped = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    const VkDevice device = device_.Get();
    auto object = std::make_shared<BufferObject>();
    object->buffer = {device, CreateBufferHandle(device, size)};
    if (!object->buffer)
        return nullptr;
    VkMemoryRequirements need{};
    vkGetBufferMemoryRequirements(device, object->buffer.Get(), &need);
    const bool isLocal = kind == BufferKind::Local;
    object->memory = AllocateMemory(
        need.size, device_.MemoryType(need.memoryTypeBits, isLocal ? VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT : kMapped,
                                      kind == BufferKind::Readback ? VK_MEMORY_PROPERTY_HOST_CACHED_BIT : 0));
    void* mapped = nullptr;
    if (!object->memory || vkBindBufferMemory(device, object->buffer.Get(), object->memory.Get(), 0) != VK_SUCCESS ||
        (!isLocal && vkMapMemory(device, object->memory.Get(), 0, VK_WHOLE_SIZE, 0, &mapped) != VK_SUCCESS))
        return nullptr;
    object->mapped = static_cast<std::byte*>(mapped);
    return object;
}

std::unique_ptr<Buffer> VulkanBackend::MakeBuffer(uint32_t size)
{
    const uint64_t bytes = AlignUp<uint64_t>(std::max(size, 1u), kBufferSizeStep);
    auto object = std::make_shared<BufferObject>();
    object->buffer = {device_.Get(), CreateBufferHandle(device_.Get(), bytes)};
    if (!object->buffer)
        return nullptr;
    auto buffer = std::make_unique<Buffer>();
    VkMemoryRequirements need{};
    vkGetBufferMemoryRequirements(device_.Get(), object->buffer.Get(), &need);
    buffer->place = bufferHeaps_.Allocate(need.size, need.alignment);
    const HeapPlace place = buffer->place;
    if (place.block)
        vkBindBufferMemory(device_.Get(), object->buffer.Get(), place.block->heap.Get(), place.offset);
    else
        object = CreateBufferObject(BufferKind::Local, bytes);
    if (!object)
        return nullptr;
    buffer->handle = object->buffer.Get();
    buffer->object = std::move(object);
    buffer->size = size;
    return buffer;
}

std::unique_ptr<Texture> VulkanBackend::MakeTexture(const TextureDesc& desc)
{
    if (!desc.width || !desc.height || !desc.depth || !desc.levels)
        return nullptr;
    const VkDevice device = device_.Get();
    const bool isDepth = desc.format == kDepthFormat;
    const bool isTarget = isDepth || desc.target || desc.samples > 1;
    const VkFormatFeatureFlags needed =
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | (isDepth    ? VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT
                                               : isTarget ? VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT
                                                          : 0);
    VkFormatProperties support{};
    vkGetPhysicalDeviceFormatProperties(device_.Card(), FormatOf(desc.format), &support);
    if (FormatOf(desc.format) == VK_FORMAT_UNDEFINED || !Holds(support.optimalTilingFeatures, needed))
        return nullptr;

    auto texture = std::make_unique<Texture>();
    texture->desc = desc;
    texture->desc.samples = SamplesOf(desc.samples, device_.Limits());
    texture->layers = IsArrayed(desc.kind) ? desc.depth : 1;
    const ImageShape shape = texture->Shape();

    const bool isVolume = desc.kind == TextureKind::Volume;
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.flags = desc.kind == TextureKind::Cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT
                 : isVolume && isTarget         ? VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT
                                                : 0;
    info.imageType = isVolume                          ? VK_IMAGE_TYPE_3D
                     : desc.kind == TextureKind::Line ? VK_IMAGE_TYPE_1D
                                                       : VK_IMAGE_TYPE_2D;
    info.format = FormatOf(desc.format);
    info.extent = shape.extent;
    info.mipLevels = shape.levels;
    info.arrayLayers = shape.layers;
    info.samples = static_cast<VkSampleCountFlagBits>(texture->desc.samples);
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (isTarget)
        info.usage |= isDepth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    VkImage image = VK_NULL_HANDLE;
    if (vkCreateImage(device, &info, nullptr, &image) != VK_SUCCESS)
        return nullptr;
    texture->object = std::make_shared<ImageObject>();
    texture->object->image = {device, image};
    texture->image = image;

    VkMemoryRequirements need{};
    vkGetImageMemoryRequirements(device, image, &need);
    if (!isTarget && (need.memoryTypeBits >> textureMemory_ & 1))
        texture->place = textureHeaps_.Allocate(need.size, need.alignment);
    VkDeviceMemory memory = texture->place.block ? texture->place.block->heap.Get() : VK_NULL_HANDLE;
    if (!memory)
    {
        VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
        dedicated.image = image;
        texture->object->memory = AllocateMemory(
            need.size, device_.MemoryType(need.memoryTypeBits, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT), &dedicated);
        memory = texture->object->memory.Get();
    }
    if (!memory || vkBindImageMemory(device, image, memory, texture->place.offset) != VK_SUCCESS ||
        (isTarget && !CreateTargetView(*texture)))
    {
        textureHeaps_.Free(texture->place);
        return nullptr;
    }

    // Only targets start with zeros, as everything else is written whole before it's read.
    newImages_.push_back(ImageBarrier(image, WholeOf(shape), kNoState, kCopyDest));
    if (isTarget)
        blanks_.push_back({image, WholeOf(shape)});
    texture->state = kCopyDest;
    recorded_ = true;
    return texture;
}

bool VulkanBackend::CreateTargetView(Texture& texture) const
{
    const bool isVolume = texture.desc.kind == TextureKind::Volume;
    const uint32_t layers = isVolume ? texture.desc.depth : texture.layers;
    VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    info.image = texture.image;
    info.viewType = isVolume || IsArrayed(texture.desc.kind)     ? VK_IMAGE_VIEW_TYPE_2D_ARRAY
                    : texture.desc.kind == TextureKind::Line ? VK_IMAGE_VIEW_TYPE_1D
                                                                 : VK_IMAGE_VIEW_TYPE_2D;
    info.format = FormatOf(texture.desc.format);
    info.subresourceRange = {AspectsOf(texture.desc.format), 0, 1, 0, layers};
    VkImageView view = VK_NULL_HANDLE;
    if (vkCreateImageView(device_.Get(), &info, nullptr, &view) != VK_SUCCESS)
        return false;
    texture.object->views.emplace_back(device_.Get(), view);
    texture.target = {view, texture.desc.width, texture.Shape().extent.height, layers, 0};
    return true;
}

OwnedPool VulkanBackend::MakePool(uint32_t sets) const
{
    const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, sets * kMostSetTextures},
                                          {VK_DESCRIPTOR_TYPE_SAMPLER, sets * kMostSetSamplers}};
    VkDescriptorPoolCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    info.maxSets = sets;
    info.poolSizeCount = static_cast<uint32_t>(std::size(sizes));
    info.pPoolSizes = sizes;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    vkCreateDescriptorPool(device_.Get(), &info, nullptr, &pool);
    return {device_.Get(), pool};
}

Commands& VulkanBackend::Ahead()
{
    hasAhead_ = true;
    return recorder_.Ahead();
}

void VulkanBackend::EndAhead()
{
    if (!newImages_.empty())
    {
        const size_t bytes = newImages_.size() * sizeof(VkImageMemoryBarrier2);
        std::byte* const copy = Ahead().Add(
            [count = newImages_.size()](Recording* recording, const std::byte* images)
            {
                AddBarriers(recording->Apart(), {reinterpret_cast<const VkImageMemoryBarrier2*>(images), count}, nullptr);
            },
            bytes);
        std::memcpy(copy, newImages_.data(), bytes);
        newImages_.clear();
    }
    for (const Blank& blank : blanks_)
    {
        Ahead().Add(
            [blank](Recording* recording, const std::byte*)
            {
                constexpr VkImageLayout kLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                constexpr VkClearColorValue kNoColor{};
                constexpr VkClearDepthStencilValue kNoDepth{};
                if (blank.range.aspectMask & VK_IMAGE_ASPECT_COLOR_BIT)
                    vkCmdClearColorImage(recording->Apart(), blank.image, kLayout, &kNoColor, 1, &blank.range);
                else
                    vkCmdClearDepthStencilImage(recording->Apart(), blank.image, kLayout, &kNoDepth, 1, &blank.range);
            });
    }
    blanks_.clear();
    CopyUploads();
    if (!std::exchange(hasAhead_, false))
        return;
    recorder_.Ahead().Add(
        [](Recording* recording, const std::byte*)
        {
            VkMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
            barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
            barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            barrier.dstStageMask = kBufferStages | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
            barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
            AddBarriers(recording->Apart(), {}, &barrier);
        });
}

void VulkanBackend::OpenList()
{
    ++listSerial_;
    OpenPart();
    Record(
        [](Recording* recording, const std::byte*)
        {
            VkMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
            barrier.srcStageMask = kBufferStages;
            barrier.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT;
            barrier.dstStageMask = kBufferStages | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
            barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
            AddBarriers(recording->Apart(), {}, &barrier);
        });
    recorded_ = false;
}

// Goes on in another command buffer. The resources' states carry over, as both go to the queue together.
void VulkanBackend::OpenPart()
{
    recorder_.EndPart();
    partDraws_ = 0;
    maker_.bound = {};
    Record(
        [layout = layout_.Get(), left = pictureDevice_.LeftBuffer()](Recording* recording, const std::byte*)
        {
            const BufferBinding binding = {kPictureConstants, {left, 0, VK_WHOLE_SIZE}};
            PushBuffers(recording->State(), layout, &binding, 1);
            constexpr VkBuffer kNoBuffer = VK_NULL_HANDLE; // as a stride has to be set, also for draws that have none
            constexpr VkDeviceSize kNothing = 0;
            vkCmdBindVertexBuffers2(recording->State(), 0, 1, &kNoBuffer, &kNothing, nullptr, &kNothing);
        });
}

// Hands the list to the GPU but, unlike Submit, leaves the caller's upload slices usable.
void VulkanBackend::Flush()
{
    if (!recorded_)
        return;
    EndAhead();
    recorder_.Submit(nextFence_);
    lastFence_ = nextFence_++;

    const auto retirePools = [this](Maker& maker)
    {
        for (OwnedPool& pool : maker.fullPools)
            busyPools_.emplace_back(lastFence_, std::move(pool));
        maker.fullPools.clear();
    };
    retirePools(maker_);
    for (const std::unique_ptr<Maker>& maker : partMakers_)
        retirePools(*maker);
    RetireUploads(staging_, lastFence_);
    stagingPending_ = 0;
    OpenList();
    Collect();
}

void VulkanBackend::Signal()
{
    recorder_.Signal(nextFence_);
    lastFence_ = nextFence_++;
}

bool VulkanBackend::IsComplete(uint64_t fence) const
{
    if (done_.load(std::memory_order_relaxed) >= fence)
        return true;
    const uint64_t done = pictureDevice_.DoneValue();
    done_.store(done, std::memory_order_relaxed);
    return done >= fence;
}

void VulkanBackend::WaitFor(uint64_t fence)
{
    if (!IsComplete(fence))
        recorder_.Hurry(fence);
    WaitUntilComplete(fence);
}

void VulkanBackend::WaitUntilComplete(uint64_t fence) const
{
    const Waiting waiting;
    if (!IsComplete(fence))
        pictureDevice_.WaitForValue(fence);
}

// The fence after which nothing given to the backend so far is in use.
uint64_t VulkanBackend::UseFence() const
{
    return recorded_ ? nextFence_ : lastFence_;
}

void VulkanBackend::Collect()
{
    for (; !graveyard_.empty() && IsComplete(graveyard_.front().fence); graveyard_.pop_front())
    {
        Fenced& dead = graveyard_.front();
        dead.object.reset();
        if (dead.pool)
            dead.pool->Free(dead.place);
    }
    for (; !modelGraves_.empty() && IsComplete(modelGraves_.front().first); modelGraves_.pop_front())
        modelPlaces_.push_back(modelGraves_.front().second);
    for (; !busyPools_.empty() && IsComplete(busyPools_.front().first); busyPools_.pop_front())
    {
        vkResetDescriptorPool(device_.Get(), busyPools_.front().second.Get(), 0);
        idlePools_.push_back(std::move(busyPools_.front().second));
    }
    ReclaimUploads(slices_);
    ReclaimUploads(staging_);
}

void VulkanBackend::Retire(std::shared_ptr<void> object, HeapPool* pool, const HeapPlace& place)
{
    if (object)
        graveyard_.push_back({UseFence(), std::move(object), pool, place});
}

void VulkanBackend::RetireTexture(Texture& texture)
{
    if (isInPicture_ && texture.picture == picture_)
    {
        PictureTexture& noted = pictureTextures_[texture.pictureIndex];
        noted.end = TextureStates(texture);
        noted.texture = nullptr;
    }
    Retire(std::move(texture.object), &textureHeaps_, texture.place);
    texture.views.clear();
    if (texture.shadow)
        RetireTexture(*texture.shadow);
    if (texture.saved)
        RetireTexture(*texture.saved);
}

void VulkanBackend::RetireBuffer(Buffer& buffer)
{
    Retire(std::move(buffer.object), &bufferHeaps_, buffer.place);
    Retire(std::move(buffer.source), nullptr, {});
    if (buffer.shadow)
        RetireBuffer(*buffer.shadow);
    if (buffer.saved)
        RetireBuffer(*buffer.saved);
}

std::unique_ptr<UploadBlock> VulkanBackend::MakeUploadBlock(uint32_t size) const
{
    auto block = std::make_unique<UploadBlock>();
    // Shaders see more constants than they may have been given, so the last ones have room after them.
    block->object = CreateBufferObject(BufferKind::Upload, uint64_t{size} + kConstantRange);
    block->size = size;
    return block->object ? std::move(block) : nullptr;
}

void VulkanBackend::NoteUploadRead(Buffer& buffer, uint32_t from, uint32_t to) const
{
    uint32_t before = buffer.readFrom.load(std::memory_order_relaxed);
    while (from < before && !buffer.readFrom.compare_exchange_weak(before, from, std::memory_order_relaxed))
    {
    }
    before = buffer.readTo.load(std::memory_order_relaxed);
    while (to > before && !buffer.readTo.compare_exchange_weak(before, to, std::memory_order_relaxed))
    {
    }
}

// Over the bus once, however often a picture reads it. What's copied again is as it was, as long as anything reads it.
void VulkanBackend::CopyUploads()
{
    for (Buffer* const buffer : uploads_)
    {
        const uint32_t to = buffer->readTo.exchange(0, std::memory_order_relaxed);
        const uint32_t from = buffer->readFrom.exchange(UINT32_MAX, std::memory_order_relaxed);
        if (from >= to)
            continue;
        Ahead().Add([dest = buffer->handle, source = buffer->source->buffer.Get(),
                     region = VkBufferCopy{from, from, to - from}](Recording* recording, const std::byte*)
                    { vkCmdCopyBuffer(recording->Apart(), source, dest, 1, &region); });
    }
}

UploadSpace VulkanBackend::AllocateUpload(UploadArena& arena, uint32_t size, uint32_t alignment)
{
    if (arena.current)
    {
        const uint32_t offset = AlignUp(arena.current->used, alignment);
        if (static_cast<uint64_t>(offset) + size <= arena.current->size)
        {
            arena.current->used = offset + size;
            return {arena.current.get(), offset};
        }
    }

    // Something big gets a block of its own, so that the rest of the current one isn't wasted.
    if (size > kUploadBlockSize / 2)
    {
        std::unique_ptr<UploadBlock> block = MakeUploadBlock(size);
        if (!block)
            return {};
        block->used = size;
        arena.full.push_back(std::move(block));
        return {arena.full.back().get(), 0};
    }

    if (arena.current)
        arena.full.push_back(std::move(arena.current));
    if (arena.idle.empty())
        arena.current = spareBlocks_.Take();
    else
    {
        arena.current = std::move(arena.idle.back());
        arena.idle.pop_back();
    }
    if (!arena.current)
        return {};
    arena.current->used = size;
    return {arena.current.get(), 0};
}

// The current block stays: what comes next goes behind what the GPU reads.
void VulkanBackend::RetireUploads(UploadArena& arena, uint64_t fence)
{
    for (std::unique_ptr<UploadBlock>& block : arena.full)
    {
        block->fence = fence;
        arena.busy.push_back(std::move(block));
    }
    arena.full.clear();
}

void VulkanBackend::ReclaimUploads(UploadArena& arena)
{
    while (!arena.busy.empty() && IsComplete(arena.busy.front()->fence))
    {
        std::unique_ptr<UploadBlock> block = std::move(arena.busy.front());
        arena.busy.pop_front();
        block->used = 0;
        if (block->size == kUploadBlockSize && block->id == BufferId::None)
            spareBlocks_.Give(std::move(block));
        else if (block->size == kUploadBlockSize && arena.idle.size() < kMostIdleSlices)
            arena.idle.push_back(std::move(block));
        else if (const std::unique_ptr<Buffer> removed = buffers_.Remove(block->id))
            std::erase(uploads_, removed.get());
    }
}

// Call it before recording, since it may submit what there is to keep the memory for copies in bounds.
UploadSpace VulkanBackend::AllocateStaging(uint64_t size, uint32_t alignment)
{
    if (size > UINT32_MAX - alignment)
        return {};
    if (stagingPending_ + size > kMaxPendingStaging)
        Flush();
    stagingPending_ += size;
    return AllocateUpload(staging_, static_cast<uint32_t>(size), alignment);
}

void VulkanBackend::Transition(const Texture& texture, const VkImageSubresourceRange& range, uint32_t before,
                               uint32_t after)
{
    barriers_.push_back(ImageBarrier(texture.image, range, before, after));
}

void VulkanBackend::Transition(uint32_t before, uint32_t after)
{
    const Access from = AccessOf(before);
    const Access to = AccessOf(after);
    memoryBarrier_.srcStageMask |= from.stages;
    memoryBarrier_.srcAccessMask |= from.access;
    memoryBarrier_.dstStageMask |= to.stages;
    memoryBarrier_.dstAccessMask |= to.access;
}

void VulkanBackend::FlushBarriers()
{
    if (barriers_.empty() && !memoryBarrier_.srcStageMask)
        return;
    recorded_ = true;
    const size_t bytes = barriers_.size() * sizeof(VkImageMemoryBarrier2);
    std::byte* const copy = recorder_.Next().Add(
        [count = barriers_.size(), memory = memoryBarrier_](Recording* recording, const std::byte* images)
        {
            AddBarriers(recording->Apart(), {reinterpret_cast<const VkImageMemoryBarrier2*>(images), count},
                        memory.srcStageMask ? &memory : nullptr);
        },
        bytes);
    if (bytes)
        std::memcpy(copy, barriers_.data(), bytes);
    barriers_.clear();
    memoryBarrier_ = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
}

void VulkanBackend::UseTexture(Texture& texture, uint32_t need)
{
    if (texture.mixed.empty() && Holds(texture.state, need))
        return;
    if (isInPicture_)
        NoteInPicture(texture);
    const ImageShape shape = texture.Shape();
    if (texture.mixed.empty())
        Transition(texture, WholeOf(shape), texture.state, need);
    else
    {
        for (uint32_t i = 0; i < texture.mixed.size(); ++i)
        {
            if (texture.mixed[i] != need)
                Transition(texture, PartOf(shape, i), texture.mixed[i], need);
        }
        texture.mixed.clear();
    }
    if (texture.isModels && !Holds(need, kSampled))
        strayed_.push_back(&texture);
    texture.state = need;
    texture.copied = 0;
}

void VulkanBackend::UseSubresource(Texture& texture, uint32_t subresource, uint32_t need)
{
    if (texture.SubresourceCount() == 1)
    {
        UseTexture(texture, need);
        return;
    }
    if (texture.mixed.empty())
    {
        if (Holds(texture.state, need))
            return;
        if (isInPicture_)
            NoteInPicture(texture);
        texture.mixed.assign(texture.SubresourceCount(), texture.state);
        if (texture.isModels)
            strayed_.push_back(&texture);
    }
    uint32_t& state = texture.mixed[subresource];
    if (Holds(state, need))
        return;
    if (isInPicture_)
        NoteInPicture(texture);
    Transition(texture, PartOf(texture.Shape(), subresource), state, need);
    state = need;
}

// The first use in a list has nothing to wait for, and more reads can be added to those.
bool VulkanBackend::ReadWithoutBarrier(Buffer& buffer, uint32_t need) const
{
    if (buffer.fixed)
        return true;
    const auto list = static_cast<uint32_t>(listSerial_);
    BufferUse use = buffer.use.load(std::memory_order_relaxed);
    for (;;)
    {
        const uint32_t state = use.list == list ? use.state : kNoState;
        if (state != kNoState && Holds(state, need))
            return true;
        if (state != kNoState && (!use.promoted || (state & ~kBufferReads) != 0))
            return false;
        if (buffer.use.compare_exchange_weak(use, {list, state | need, 1}, std::memory_order_relaxed))
            return true;
    }
}

void VulkanBackend::UseBuffer(Buffer& buffer, uint32_t need)
{
    const bool reads = (need & ~kBufferReads) == 0;
    if (buffer.fixed || (reads && ReadWithoutBarrier(buffer, need)))
        return;
    const auto list = static_cast<uint32_t>(listSerial_);
    const BufferUse use = buffer.use.load(std::memory_order_relaxed);
    const uint32_t state = use.list == list ? use.state : kNoState;
    if (state == kNoState)
    {
        buffer.use.store({list, need, 1}, std::memory_order_relaxed);
        buffer.copiedFrom = buffer.copiedTo = 0;
        return;
    }
    if (Holds(state, need))
    {
        if (need == kRawWrite)
            Transition(need, need);
        return;
    }
    const uint32_t after = reads ? kBufferReads : need;
    Transition(state, after);
    buffer.use.store({list, after, 0}, std::memory_order_relaxed);
    buffer.copiedFrom = buffer.copiedTo = 0;
}

// The GPU may reorder copies without a barrier between them.
void VulkanBackend::PrepareTextureCopy(Texture& texture, uint32_t subresource)
{
    const uint64_t bit = 1ull << (subresource % 64);
    if (texture.copied & bit)
    {
        const bool mixed = !texture.mixed.empty();
        const ImageShape shape = texture.Shape();
        Transition(texture, mixed ? PartOf(shape, subresource) : WholeOf(shape), kCopyDest, kCopyDest);
        if (!mixed)
            texture.copied = 0;
    }
    texture.copied |= bit;
}

void VulkanBackend::PrepareBufferCopy(Buffer& buffer, uint32_t offset, uint32_t size)
{
    UseBuffer(buffer, kCopyDest);
    const uint32_t end = offset + size;
    const bool isFirst = buffer.copiedFrom == buffer.copiedTo;
    if (!isFirst && offset < buffer.copiedTo && end > buffer.copiedFrom)
        Transition(kCopyDest, kCopyDest);
    else if (!isFirst)
    {
        buffer.copiedFrom = std::min(buffer.copiedFrom, offset);
        buffer.copiedTo = std::max(buffer.copiedTo, end);
        return;
    }
    buffer.copiedFrom = offset;
    buffer.copiedTo = end;
}

void VulkanBackend::CopyBufferPart(VkBuffer dest, uint64_t destOffset, VkBuffer source, uint64_t sourceOffset,
                                   uint64_t size)
{
    Record([dest, source, region = VkBufferCopy{sourceOffset, destOffset, size}](Recording* recording, const std::byte*)
           { vkCmdCopyBuffer(recording->Apart(), source, dest, 1, &region); });
}

void VulkanBackend::CopyWhole(const Texture& dest, const Texture& source)
{
    Record([to = dest.image, from = source.image, shape = source.Shape()](Recording* recording, const std::byte*)
           { CopyImage(recording->Apart(), to, from, shape); });
}

bool VulkanBackend::CanDrawTo(Format format)
{
    VkFormatProperties support{};
    vkGetPhysicalDeviceFormatProperties(device_.Card(), FormatOf(format), &support);
    return FormatOf(format) != VK_FORMAT_UNDEFINED &&
           Holds(support.optimalTilingFeatures,
                 VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT);
}

TextureId VulkanBackend::CreateTexture(const TextureDesc& desc)
{
    std::unique_ptr<Texture> texture = MakeTexture(desc);
    return texture ? textures_.Add(std::move(texture)) : TextureId::None;
}

void VulkanBackend::DestroyTexture(TextureId texture)
{
    if (const std::unique_ptr<Texture> removed = textures_.Remove(texture))
    {
        if (removed->isModels)
            std::erase(strayed_, removed.get());
        RetireTexture(*removed);
    }
}

// Before draws of models, which only expect their textures to be readable.
void VulkanBackend::ReturnStrayed()
{
    if (strayed_.empty())
        return;
    for (Texture* const texture : std::exchange(strayed_, {}))
        UseTexture(*texture, kSampled);
    FlushBarriers();
}

ModelId VulkanBackend::CreateModel(const ModelDesc& desc)
{
    Buffer* const vertices = buffers_.Find(desc.vertices.buffer);
    Buffer* const indices = buffers_.Find(desc.indices.buffer);
    if (!vertices || !indices || !desc.vertices.size || desc.vertexConstants.size() > kMostVertexModelConstants ||
        desc.pixelConstants.size() > kMostPixelModelConstants)
        return ModelId::None;
    if (modelPlaces_.empty() && modelPlacesUsed_ == kModelPlaces)
    {
        if (modelGraves_.empty())
            return ModelId::None;
        const uint64_t fence = modelGraves_.front().first;
        if (fence > lastFence_)
            Flush();
        WaitFor(fence);
        Collect();
    }
    if (modelPlaces_.empty())
    {
        if (modelPlacesUsed_ == modelBlocks_.size() * kModelsPerBlock)
        {
            std::unique_ptr<UploadBlock> block = MakeUploadBlock(kModelsPerBlock * kModelConstantBytes);
            OwnedPool pool = MakePool(kModelsPerBlock);
            std::array<VkDescriptorSetLayout, kModelsPerBlock> layouts;
            layouts.fill(setLayouts_[kPixelSet].Get());
            VkDescriptorSetAllocateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            info.descriptorPool = pool.Get();
            info.descriptorSetCount = kModelsPerBlock;
            info.pSetLayouts = layouts.data();
            std::array<VkDescriptorSet, kModelsPerBlock> sets;
            if (!block || !pool || vkAllocateDescriptorSets(device_.Get(), &info, sets.data()) != VK_SUCCESS)
                return ModelId::None;
            block->local = CreateBufferObject(BufferKind::Local, uint64_t{block->size} + kConstantRange);
            modelBlocks_.push_back(std::move(block));
            modelPools_.push_back(std::move(pool));
            modelSets_.insert(modelSets_.end(), sets.begin(), sets.end());
        }
        modelPlaces_.push_back(modelPlacesUsed_++);
    }

    auto model = std::make_unique<Model>();
    model->place = modelPlaces_.back();
    modelPlaces_.pop_back();
    const UploadBlock& block = *modelBlocks_[model->place / kModelsPerBlock];
    const uint32_t offset = model->place % kModelsPerBlock * kModelConstantBytes;
    const VkBuffer source = block.object->buffer.Get();
    const VkBuffer constants = block.local ? block.local->buffer.Get() : source;
    model->vertexConstants = {constants, offset, kConstantRange};
    std::memcpy(block.object->mapped + offset, desc.vertexConstants.data(), desc.vertexConstants.size());
    if (!desc.pixelConstants.empty())
    {
        model->pixelConstants = {constants, offset + kMostVertexModelConstants, kConstantRange};
        std::memcpy(block.object->mapped + offset + kMostVertexModelConstants, desc.pixelConstants.data(),
                    desc.pixelConstants.size());
    }
    if (block.local)
        Ahead().Add([constants, source, region = VkBufferCopy{offset, offset, kModelConstantBytes}](
                        Recording* recording, const std::byte*)
                    { vkCmdCopyBuffer(recording->Apart(), source, constants, 1, &region); });

    // They stay readable: what's written to neither has to be looked after when it's drawn.
    constexpr uint32_t kReads = kVertexOrConstant | kIndex | kRawRead;
    UseBuffer(*vertices, kReads);
    UseBuffer(*indices, kReads);
    model->vertices = {vertices->handle, desc.vertices.offset, AlignUp(desc.vertices.size, 4u)};
    model->indices = {indices->handle, desc.indices.offset, desc.indices.size / desc.indexSize * desc.indexSize,
                      static_cast<uint64_t>(desc.indexSize == 4 ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16)};
    std::copy(std::begin(desc.pixel), std::end(desc.pixel), model->pixel);
    model->hasGeneral = desc.hasGeneral;

    ImageSet images;
    const VkDescriptorImageInfo sampler = {FindSampler(maker_, DefaultSampler())};
    for (uint64_t left = BindingsOf(kPixelSet); left; left &= left - 1)
    {
        const auto binding = static_cast<uint32_t>(std::countr_zero(left));
        images.Set(binding, binding < kPixelSamplers ? VkDescriptorImageInfo{} : sampler);
    }
    for (const TextureBinding& binding : desc.textures)
    {
        const SetPlace place = TexturePlace(Stage::Pixel, binding.slot);
        Texture* const texture = textures_.Find(binding.texture);
        if (place.set != kPixelSet || !texture || !Fits(texture->desc, binding.view))
            continue;
        texture->isModels = true;
        UseTexture(*texture, kSampled);
        images.Set(place.binding, SampledImage(*texture, ViewOf(maker_, *texture, binding)));
    }
    FlushBarriers();
    for (const SamplerBinding& binding : desc.samplers)
    {
        if (const SetPlace place = SamplerPlace(Stage::Pixel, binding.slot); place.set == kPixelSet)
            images.Set(place.binding, {FindSampler(maker_, binding.state)});
    }
    model->images = modelSets_[model->place];
    FillImages(model->images, kPixelSet, images);
    return models_.Add(std::move(model));
}

void VulkanBackend::DestroyModel(ModelId model)
{
    if (const std::unique_ptr<Model> removed = models_.Remove(model))
        modelGraves_.emplace_back(UseFence(), removed->place);
}

BufferId VulkanBackend::CreateBuffer(uint32_t size)
{
    std::unique_ptr<Buffer> buffer = MakeBuffer(size);
    return buffer ? buffers_.Add(std::move(buffer)) : BufferId::None;
}

BufferId VulkanBackend::CreateFixedBuffer(uint32_t size)
{
    std::unique_ptr<Buffer> buffer = MakeBuffer(size);
    if (!buffer)
        return BufferId::None;
    buffer->fixed = true;
    return buffers_.Add(std::move(buffer));
}

void VulkanBackend::DestroyBuffer(BufferId buffer)
{
    const std::unique_ptr<Buffer> removed = buffers_.Remove(buffer);
    if (!removed)
        return;
    if (removed->upload)
        std::erase(uploads_, removed.get());
    RetireBuffer(*removed);
}

ShaderId VulkanBackend::CreateShader(Stage stage, std::span<const uint8_t> bytecode)
{
    if (bytecode.empty())
        return ShaderId::None;
    auto shader = std::make_unique<Shader>();
    shader->stage = stage;
    shader->code = bytecode;
    if (stage != Stage::Pixel)
        ReflectOnce(shader.get());
    return shaders_.Add(std::move(shader));
}

void VulkanBackend::DestroyShader(ShaderId shader)
{
    if (!shaders_.Remove(shader))
        return;
    const auto forget = [](Maker& maker)
    {
        maker.lastPipeline = nullptr;
        maker.models = {};
    };
    forget(maker_);
    for (const std::unique_ptr<Maker>& maker : partMakers_)
        forget(*maker);
    for (auto it = pipelines_.begin(); it != pipelines_.end();)
    {
        const PipelineKey& key = it->first;
        if (key.vertex == shader || key.pixel == shader)
        {
            pipelineWorkers_.WaitFor(it->second);
            Retire(std::make_shared<OwnedPipeline>(std::move(it->second.object)));
            it = pipelines_.erase(it);
        }
        else
            ++it;
    }
}

const LayoutElement* ElementFor(std::span<const LayoutElement> elements, const ShaderInterface::Input& input)
{
    const auto found = std::find_if(elements.begin(), elements.end(),
                                    [&](const LayoutElement& element)
                                    {
                                        return element.index == input.index &&
                                               !String_CompareCaseless(element.semantic, input.semantic.c_str());
                                    });
    return found == elements.end() ? nullptr : &*found;
}

LayoutId VulkanBackend::CreateLayout(std::span<const LayoutElement> elements, ShaderId shader)
{
    const Shader* found = shaders_.Find(shader);
    if (!found || std::any_of(found->declares.inputs.begin(), found->declares.inputs.end(),
                              [&](const ShaderInterface::Input& input) { return !ElementFor(elements, input); }))
        return LayoutId::None;
    layouts_.emplace_back(elements.begin(), elements.end());
    return static_cast<LayoutId>(layouts_.size());
}

// Of a volume it writes the slices from the given one to the last. Depth comes as floats, and zeroes the stencil.
void VulkanBackend::WriteTexture(TextureId texture, uint32_t slice, uint32_t level, const void* data, uint32_t rowPitch,
                                 uint32_t slicePitch)
{
    Texture* found = textures_.Find(texture);
    if (!found || !data || found->desc.samples > 1 || !found->Has(slice, level))
        return;

    const bool volume = found->desc.kind == TextureKind::Volume;
    const bool isDepth = found->desc.format == kDepthFormat;
    const uint32_t slices = volume ? LevelSize(found->desc.depth, level) - slice : 1;
    const VkExtent3D whole = found->Shape().extent;
    const uint32_t width = LevelSize(whole.width, level);
    const uint32_t height = LevelSize(whole.height, level);
    const BlockLayout block = BlockLayoutOf(found->desc.format);
    const uint32_t rows = (height + block.side - 1) / block.side;
    const size_t rowBytes = size_t{(width + block.side - 1) / block.side} * block.bytes;
    const uint64_t size = uint64_t{rowBytes} * rows * slices;
    const uint64_t stencilSize = isDepth ? uint64_t{width} * height : 0;
    const UploadSpace space = AllocateStaging(size + stencilSize, kTexelAlignment);
    if (!space.block)
        return;

    std::byte* const memory = space.block->object->mapped + space.offset;
    const size_t bytes = std::min<size_t>(rowBytes, rowPitch);
    for (uint32_t z = 0; z < slices; ++z)
    {
        const auto* const from = static_cast<const std::byte*>(data) + size_t{z} * slicePitch;
        std::byte* const to = memory + size_t{z} * rows * rowBytes;
        for (uint32_t row = 0; row < rows; ++row)
            std::memcpy(to + row * rowBytes, from + size_t{row} * rowPitch, bytes);
    }
    if (stencilSize)
        std::memset(memory + size, 0, static_cast<size_t>(stencilSize));

    UseTexture(*found, kCopyDest);
    PrepareTextureCopy(*found, found->Subresource(slice, level));
    FlushBarriers();
    std::array<VkBufferImageCopy, 2> regions{};
    regions[0].bufferOffset = space.offset;
    regions[0].imageSubresource = {isDepth ? VkImageAspectFlags{VK_IMAGE_ASPECT_DEPTH_BIT}
                                           : VkImageAspectFlags{VK_IMAGE_ASPECT_COLOR_BIT},
                                   level, volume ? 0 : slice, 1};
    regions[0].imageOffset.z = volume ? static_cast<int32_t>(slice) : 0;
    regions[0].imageExtent = {width, height, slices};
    regions[1] = regions[0];
    regions[1].bufferOffset += size;
    regions[1].imageSubresource.aspectMask = VK_IMAGE_ASPECT_STENCIL_BIT;
    Record([buffer = space.block->object->buffer.Get(), image = found->image, regions,
            count = isDepth ? 2u : 1u](Recording* recording, const std::byte*)
           { vkCmdCopyBufferToImage(recording->Apart(), buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, count,
                                    regions.data()); });
}

void VulkanBackend::WriteBuffer(BufferId buffer, uint32_t offset, const void* data, uint32_t size)
{
    Buffer* found = buffers_.Find(buffer);
    if (!found || found->fixed || !data || offset >= found->size)
        return;
    size = std::min(size, found->size - offset);
    if (!size)
        return;
    const UploadSpace space = AllocateStaging(size, 16);
    if (!space.block)
        return;
    std::memcpy(space.block->object->mapped + space.offset, data, size);

    NoteWrite(*found);
    PrepareBufferCopy(*found, offset, size);
    FlushBarriers();
    CopyBufferPart(found->handle, offset, space.block->object->buffer.Get(), space.offset, size);
}

void VulkanBackend::FillBuffer(BufferId buffer, uint32_t offset, const void* data, uint32_t size)
{
    const Buffer* const found = buffers_.Find(buffer);
    if (!found || !data || !size || offset > found->size || size > found->size - offset)
        return;
    const UploadSpace space = AllocateStaging(size, 16);
    if (!space.block)
        return;
    std::memcpy(space.block->object->mapped + space.offset, data, size);
    recorded_ = true;
    Ahead().Add([dest = found->handle, source = space.block->object->buffer.Get(),
                 region = VkBufferCopy{space.offset, offset, size}](Recording* recording, const std::byte*)
                { vkCmdCopyBuffer(recording->Apart(), source, dest, 1, &region); });
}

BufferSlice VulkanBackend::Upload(UploadKind kind, const void* data, uint32_t size)
{
    const uint32_t alignment = kind == UploadKind::Constants ? kConstantAlignment : kRawAlignment;
    if (!data || !size || size > UINT32_MAX - 2 * alignment)
        return {};
    const uint32_t padded = AlignUp(size, alignment);
    const UploadSpace space = AllocateUpload(slices_, padded, alignment);
    if (!space.block)
        return {};
    std::byte* const memory = space.block->object->mapped + space.offset;
    std::memcpy(memory, data, size);
    std::memset(memory + size, 0, padded - size);

    if (space.block->id == BufferId::None)
        space.block->id = AddUploadBuffer(*space.block);
    return {space.block->id, space.offset, size};
}

BufferId VulkanBackend::AddUploadBuffer(const UploadBlock& block)
{
    auto buffer = std::make_unique<Buffer>();
    buffer->object = CreateBufferObject(BufferKind::Local, uint64_t{block.size} + kConstantRange);
    if (buffer->object)
    {
        buffer->source = block.object;
        uploads_.push_back(buffer.get());
    }
    else
        buffer->object = block.object;
    buffer->handle = buffer->object->buffer.Get();
    buffer->size = block.size;
    buffer->fixed = buffer->upload = true;
    return buffers_.Add(std::move(buffer));
}

MappedBuffer VulkanBackend::CreateMappedBuffer(uint32_t size)
{
    const std::unique_ptr<UploadBlock> block = MakeUploadBlock(size);
    if (!block)
        return {};
    const BufferId buffer = AddUploadBuffer(*block);
    return {buffer, buffer == BufferId::None ? nullptr : block->object->mapped};
}

// What makes a copy that the GPU has finished visible to the CPU.
void AddHostBarrier(VkCommandBuffer commands)
{
    VkMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
    AddBarriers(commands, {}, &barrier);
}

std::shared_ptr<BufferObject> VulkanBackend::CopyForReading(Texture& texture, uint32_t slice, uint32_t level,
                                                            uint32_t* rowBytes, uint32_t* rows)
{
    const VkExtent3D whole = texture.Shape().extent;
    const BlockLayout block = BlockLayoutOf(texture.desc.format);
    const bool volume = texture.desc.kind == TextureKind::Volume;
    VkBufferImageCopy region{};
    region.imageExtent = {LevelSize(whole.width, level), LevelSize(whole.height, level), 1};
    region.imageOffset.z = volume ? static_cast<int32_t>(slice) : 0;
    region.imageSubresource = {texture.desc.format == kDepthFormat ? VkImageAspectFlags{VK_IMAGE_ASPECT_DEPTH_BIT}
                                                                   : VkImageAspectFlags{VK_IMAGE_ASPECT_COLOR_BIT},
                               level, volume ? 0 : slice, 1};
    *rowBytes = (region.imageExtent.width + block.side - 1) / block.side * block.bytes;
    *rows = (region.imageExtent.height + block.side - 1) / block.side;
    std::shared_ptr<BufferObject> memory = CreateBufferObject(BufferKind::Readback, uint64_t{*rowBytes} * *rows);
    if (!memory)
        return nullptr;
    UseTexture(texture, kCopySource);
    FlushBarriers();
    Record(
        [image = texture.image, buffer = memory->buffer.Get(), region](Recording* recording, const std::byte*)
        {
            const VkCommandBuffer commands = recording->Apart();
            vkCmdCopyImageToBuffer(commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &region);
            AddHostBarrier(commands);
        });
    return memory;
}

std::shared_ptr<BufferObject> VulkanBackend::CopyForReading(Buffer& buffer, uint32_t offset, uint32_t size)
{
    std::shared_ptr<BufferObject> memory = CreateBufferObject(BufferKind::Readback, size);
    if (!memory)
        return nullptr;
    UseBuffer(buffer, kCopySource);
    FlushBarriers();
    CopyBufferPart(memory->buffer.Get(), 0, buffer.handle, offset, size);
    Record([](Recording* recording, const std::byte*) { AddHostBarrier(recording->Apart()); });
    return memory;
}

bool VulkanBackend::ReadTexture(TextureId texture, uint32_t slice, uint32_t level, void* out, uint32_t rowPitch)
{
    Texture* found = textures_.Find(texture);
    if (!found || !out || found->desc.samples > 1 || !found->Has(slice, level))
        return false;
    uint32_t rowBytes = 0;
    uint32_t rows = 0;
    const std::shared_ptr<BufferObject> memory = CopyForReading(*found, slice, level, &rowBytes, &rows);
    if (!memory)
        return false;
    Flush();
    WaitFor(lastFence_);
    for (uint32_t row = 0; row < rows; ++row)
        std::memcpy(static_cast<std::byte*>(out) + size_t{row} * rowPitch, memory->mapped + size_t{row} * rowBytes,
                    std::min(rowBytes, rowPitch));
    return true;
}

bool VulkanBackend::ReadBuffer(BufferId buffer, uint32_t offset, void* out, uint32_t size)
{
    Buffer* found = buffers_.Find(buffer);
    if (!found || !out || offset > found->size || size > found->size - offset)
        return false;
    if (!size)
        return true;
    const std::shared_ptr<BufferObject> memory = CopyForReading(*found, offset, size);
    if (!memory)
        return false;
    Flush();
    WaitFor(lastFence_);
    std::memcpy(out, memory->mapped, size);
    return true;
}

ReadId VulkanBackend::BeginReadTexture(TextureId texture)
{
    Texture* found = textures_.Find(texture);
    if (!found || found->desc.kind != TextureKind::Flat || found->desc.samples > 1 || found->desc.format == kDepthFormat)
        return ReadId::None;
    auto read = std::make_unique<PendingRead>();
    read->memory = CopyForReading(*found, 0, 0, &read->rowBytes, &read->rows);
    read->fence = nextFence_;
    return read->memory ? reads_.Add(std::move(read)) : ReadId::None;
}

ReadId VulkanBackend::BeginReadBuffer(BufferId buffer, uint32_t offset, uint32_t size)
{
    Buffer* found = buffers_.Find(buffer);
    if (!found || !size || offset > found->size || size > found->size - offset)
        return ReadId::None;
    auto read = std::make_unique<PendingRead>();
    read->memory = CopyForReading(*found, offset, size);
    read->rowBytes = size;
    read->rows = 1;
    read->fence = nextFence_;
    return read->memory ? reads_.Add(std::move(read)) : ReadId::None;
}

ReadState VulkanBackend::FinishRead(ReadId read, bool wait, void* out, uint32_t rowPitch)
{
    PendingRead* pending = reads_.Find(read);
    if (!pending)
        return ReadState::Failed;
    if (!IsComplete(pending->fence))
    {
        if (!wait)
            return ReadState::Pending;
        if (pending->fence > lastFence_)
            Flush();
        WaitFor(pending->fence);
    }
    for (uint32_t row = 0; row < pending->rows; ++row)
        std::memcpy(static_cast<std::byte*>(out) + size_t{row} * rowPitch,
                    pending->memory->mapped + size_t{row} * pending->rowBytes, pending->rowBytes);
    reads_.Remove(read);
    return ReadState::Done;
}

void VulkanBackend::DropRead(ReadId read)
{
    if (PendingRead* const pending = reads_.Find(read))
    {
        Retire(std::move(pending->memory));
        reads_.Remove(read);
    }
}

// A copy of the texture as it is before the current draw, ready for shaders.
Texture* VulkanBackend::RefreshShadow(Texture& texture)
{
    if (texture.shadow && texture.shadowDraw == drawSerial_)
        return texture.shadow.get();
    if (!texture.shadow)
        texture.shadow = MakeTexture(texture.desc);
    if (!texture.shadow)
        return nullptr;
    texture.shadowDraw = drawSerial_;

    NoteRead(texture);
    Texture& shadow = *texture.shadow;
    UseTexture(texture, kCopySource);
    UseTexture(shadow, kCopyDest);
    FlushBarriers();
    CopyWhole(shadow, texture);
    UseTexture(shadow, kSampled);
    return &shadow;
}

void VulkanBackend::CopyTexture(TextureId dest, uint32_t destSlice, uint32_t destLevel, uint32_t destX, uint32_t destY,
                                TextureId source, uint32_t sourceSlice, uint32_t sourceLevel, const Rect& rect)
{
    Texture* to = textures_.Find(dest);
    Texture* from = textures_.Find(source);
    if (!to || !from || !to->Has(destSlice, destLevel) || !from->Has(sourceSlice, sourceLevel) ||
        to->desc.format != from->desc.format || to->desc.samples != from->desc.samples)
        return;

    const uint32_t destWidth = LevelSize(to->desc.width, destLevel);
    const uint32_t destHeight = LevelSize(to->desc.height, destLevel);
    const uint32_t sourceWidth = LevelSize(from->desc.width, sourceLevel);
    const uint32_t sourceHeight = LevelSize(from->desc.height, sourceLevel);
    if (rect.left < 0 || rect.top < 0 || destX >= destWidth || destY >= destHeight)
        return;
    const auto left = static_cast<uint32_t>(rect.left);
    const auto top = static_cast<uint32_t>(rect.top);
    const uint32_t right = std::min(static_cast<uint32_t>(std::max(rect.right, 0)), sourceWidth);
    const uint32_t bottom = std::min(static_cast<uint32_t>(std::max(rect.bottom, 0)), sourceHeight);
    if (left >= right || top >= bottom)
        return;
    uint32_t width = std::min(right - left, destWidth - destX);
    uint32_t height = std::min(bottom - top, destHeight - destY);
    const bool wholeSource = !left && !top && width == sourceWidth && height == sourceHeight;
    const bool wholeDest = !destX && !destY && width == destWidth && height == destHeight;
    if ((to->desc.samples > 1 || to->desc.format == kDepthFormat) && !(wholeSource && wholeDest))
        return; // Direct3D can't copy part of these
    if (const uint32_t side = BlockLayoutOf(to->desc.format).side; side > 1)
    {
        // Whole blocks, but for those that the texture itself only has a part of.
        width = std::min({AlignUp(width, side), sourceWidth - left, destWidth - destX});
        height = std::min({AlignUp(height, side), sourceHeight - top, destHeight - destY});
    }

    // A subresource can't be both sides of a copy, which for a volume goes for all the slices of a level.
    if (to == from && to->Subresource(destSlice, destLevel) == from->Subresource(sourceSlice, sourceLevel))
    {
        ++drawSerial_;
        from = RefreshShadow(*from);
        if (!from)
            return;
    }

    NoteRead(*from);
    NoteWrite(*to, wholeDest && to->desc.kind == TextureKind::Flat && to->desc.levels == 1);
    const uint32_t subresource = to->Subresource(destSlice, destLevel);
    if (to != from)
    {
        UseTexture(*from, kCopySource);
        UseTexture(*to, kCopyDest);
    }
    else
    {
        UseSubresource(*from, from->Subresource(sourceSlice, sourceLevel), kCopySource);
        UseSubresource(*to, subresource, kCopyDest);
    }
    PrepareTextureCopy(*to, subresource);
    FlushBarriers();

    const auto place = [](const Texture& texture, uint32_t slice, uint32_t level)
    {
        const bool volume = texture.desc.kind == TextureKind::Volume;
        return std::pair(VkImageSubresourceLayers{AspectsOf(texture.desc.format), level, volume ? 0 : slice, 1},
                         volume ? static_cast<int32_t>(slice) : 0);
    };
    VkImageCopy region{};
    std::tie(region.srcSubresource, region.srcOffset.z) = place(*from, sourceSlice, sourceLevel);
    std::tie(region.dstSubresource, region.dstOffset.z) = place(*to, destSlice, destLevel);
    region.srcOffset.x = static_cast<int32_t>(left);
    region.srcOffset.y = static_cast<int32_t>(top);
    region.dstOffset.x = static_cast<int32_t>(destX);
    region.dstOffset.y = static_cast<int32_t>(destY);
    region.extent = {width, height, 1};
    Record([dest = to->image, source = from->image, region](Recording* recording, const std::byte*)
           { vkCmdCopyImage(recording->Apart(), source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dest,
                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region); });
}

void VulkanBackend::ResolveTexture(TextureId dest, TextureId source)
{
    Texture* to = textures_.Find(dest);
    Texture* from = textures_.Find(source);
    if (!to || !from || to == from || to->desc.samples > 1 || from->desc.samples <= 1 ||
        from->desc.format == kDepthFormat || to->desc.format != from->desc.format)
        return;
    NoteRead(*from);
    NoteWrite(*to, to->SubresourceCount() == 1);
    UseTexture(*from, kCopySource);
    UseTexture(*to, kCopyDest);
    PrepareTextureCopy(*to, 0);
    FlushBarriers();
    VkImageResolve region{};
    region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.extent = {std::min(to->desc.width, from->desc.width), std::min(to->desc.height, from->desc.height), 1};
    Record([dest = to->image, source = from->image, region](Recording* recording, const std::byte*)
           { vkCmdResolveImage(recording->Apart(), source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dest,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region); });
}

void VulkanBackend::ClearColor(TextureId target, const float (&color)[4])
{
    Texture* found = textures_.Find(target);
    if (!found || !found->target.view || found->desc.format == kDepthFormat)
        return;
    NoteWrite(*found, found->desc.levels == 1);
    UseTexture(*found, kColorTarget);
    FlushBarriers();
    VkClearValue value{};
    std::copy(std::begin(color), std::end(color), value.color.float32);
    Record([view = found->target, value](Recording* recording, const std::byte*)
           { recording->Clear(view, VK_IMAGE_ASPECT_COLOR_BIT, value); });
}

void VulkanBackend::ClearDepth(TextureId target, bool clearDepth, bool clearStencil, float depth, uint8_t stencil)
{
    Texture* found = textures_.Find(target);
    if (!found || !found->target.view || found->desc.format != kDepthFormat || (!clearDepth && !clearStencil))
        return;
    NoteWrite(*found, clearDepth && clearStencil && found->desc.levels == 1);
    UseTexture(*found, kDepthTarget);
    FlushBarriers();
    VkClearValue value{};
    value.depthStencil = {depth, stencil};
    const VkImageAspectFlags aspects =
        (clearDepth ? VK_IMAGE_ASPECT_DEPTH_BIT : 0) | (clearStencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
    Record([view = found->target, aspects, value](Recording* recording, const std::byte*)
           { recording->Clear(view, aspects, value); });
}

void VulkanBackend::Discard(TextureId target)
{
    Texture* const found = textures_.Find(target);
    if (found && found->target.view)
        NoteWrite(*found, found->desc.levels == 1);
}

VkImageView VulkanBackend::ViewOf(Maker& maker, Texture& texture, const TextureBinding& binding)
{
    const uint32_t firstLevel = std::min<uint32_t>(binding.firstLevel, texture.desc.levels - 1);
    for (const ShaderView& view : texture.views)
    {
        if (view.kind == binding.view && view.firstLevel == firstLevel && view.components == binding.components)
            return view.view;
    }
    if (maker.part)
    {
        maker.part->failed = true;
        return VK_NULL_HANDLE;
    }
    const VkImageViewCreateInfo info = ViewInfoOf(texture, binding.view, firstLevel, binding.components);
    VkImageView view = VK_NULL_HANDLE;
    if (vkCreateImageView(device_.Get(), &info, nullptr, &view) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    texture.object->views.emplace_back(device_.Get(), view);
    texture.views.push_back({binding.view, firstLevel, binding.components, view});
    return view;
}

// What isn't there counts as no target, which is what the draw has set too.
PipelineKey VulkanBackend::KeyOf(const PipelineState& state, const FoundTargets& targets) const
{
    PipelineKey key;
    std::memset(&key, 0, sizeof(key));
    key.vertex = state.vertex;
    key.pixel = state.pixel;
    key.layout = state.layout;
    for (uint32_t i = 0; i < targets.count; ++i)
    {
        if (!targets.colors[i])
            continue;
        key.targets[i] = targets.colors[i]->desc.format;
        if (state.blend[i].enable)
            key.blend[i] = state.blend[i];
        else
            key.blend[i].writeMask = state.blend[i].writeMask;
    }
    key.depthTarget = targets.depth ? kDepthFormat : 0;
    key.samples = SamplesOf(state.samples, device_.Limits());
    key.topology = TopologyClassOf(state.topology);
    key.fill = state.fill;
    key.alphaToCoverage = state.alphaToCoverage ? 1 : 0;
    key.instanced = state.instanced ? 1 : 0;
    return key;
}

// Null with *isComing when it's still being made.
VkPipeline VulkanBackend::FindPipeline(Maker& maker, const PipelineKey& key, bool waits, bool isReplaceable,
                                       bool* isComing)
{
    *isComing = false;
    if (maker.lastPipeline && BytesEqual<PipelineKey>()(maker.lastPipeline->first, key))
        return maker.lastPipeline->second.object.Get();
    if (maker.part)
    {
        const auto known = pipelines_.find(key);
        const bool isReady = known != pipelines_.end() && known->second.ready.load(std::memory_order_acquire);
        if (isReady)
        {
            maker.lastPipeline = &*known;
            return known->second.object.Get();
        }
        *isComing = true;
        maker.part->failed |= known == pipelines_.end() || waits;
        return VK_NULL_HANDLE;
    }
    const auto [found, added] = pipelines_.try_emplace(key);
    std::optional<PipelineJob> job = added ? MakePipelineJob(key) : std::nullopt;
    if (!pipelineWorkers_.Get(found->second, added, std::move(job), isReplaceable, waits))
    {
        *isComing = true;
        return VK_NULL_HANDLE;
    }
    maker.lastPipeline = &*found;
    return found->second.object.Get();
}

void VulkanBackend::WarmPixelShaders(ShaderId vertex, std::span<const std::span<const uint8_t>> pixels,
                                     uint32_t firstCount)
{
    const Shader* const shader = shaders_.Find(vertex);
    if (!shader || pipelineWorkers_.IsWarming())
        return;
    warmVertex_ = *shader;
    pipelineWorkers_.Warm(pixels, firstCount);
}

void VulkanBackend::WarmPipeline(const PipelineState& state)
{
    bool isComing = false;
    FindPipeline(maker_, KeyOf(state, {}), false, false, &isComing);
}

// The driver keeps what it made of the shader, whatever state it's drawn with later, so the pipeline itself can go.
void VulkanBackend::WarmPixelShader(std::span<const uint8_t> pixel) const
{
    PipelineJob job{};
    job.key.blend[0].writeMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    job.key.targets[0] = kBackBufferFormat;
    job.key.depthTarget = kDepthFormat;
    job.key.samples = 1;
    job.key.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    job.key.fill = D3D11_FILL_SOLID;
    job.code[static_cast<size_t>(Stage::Vertex)] = warmVertex_.code;
    job.code[static_cast<size_t>(Stage::Pixel)] = pixel;
    job.isModel = true;
    MakePipeline(job);
}

std::optional<VulkanBackend::PipelineJob> VulkanBackend::MakePipelineJob(const PipelineKey& key) const
{
    PipelineJob job{key};
    const ShaderId ids[kStageCount] = {key.vertex, key.pixel};
    for (uint32_t i = 0; i < kStageCount; ++i)
    {
        const Shader* const shader = shaders_.Find(ids[i]);
        if (!shader && (ids[i] != ShaderId::None || i == static_cast<uint32_t>(Stage::Vertex)))
            return std::nullopt;
        if (!shader)
            continue;
        job.code[i] = shader->code;
        if (shader->stage == Stage::Vertex)
        {
            job.inputs = shader->declares.inputs;
            job.isModel = (shader->declares.bindings[kBufferSet] >> kModelVertices & 1) != 0;
        }
    }
    const size_t layout = static_cast<size_t>(key.layout);
    if (layout > layouts_.size())
        return std::nullopt;
    if (layout)
        job.layout = layouts_[layout - 1];
    return job;
}

OwnedPipeline VulkanBackend::MakePipeline(const PipelineJob& job) const
{
    constexpr VkShaderStageFlagBits kStages[kStageCount] = {VK_SHADER_STAGE_VERTEX_BIT, VK_SHADER_STAGE_FRAGMENT_BIT};
    const PipelineKey& key = job.key;
    constexpr VkSpecializationMapEntry kSamples = {kSamplesConstant, 0, sizeof(key.samples)};
    const VkSpecializationInfo constants = {1, &kSamples, sizeof(key.samples), &key.samples};
    static_assert(kStageCount == 2);
    const ShaderCodeUse uses[] = {ShaderCodeUse(job.code[0]), ShaderCodeUse(job.code[1])};
    const std::span<const uint8_t> pixel = job.code[static_cast<size_t>(Stage::Pixel)];
    const uint32_t outputs = pixel.empty() ? 0 : ReadShaderInterface(pixel).outputs;
    bool usesColor = key.alphaToCoverage != 0;
    for (uint32_t i = 0; i < kMaxTargets; ++i)
        usesColor |= key.targets[i] && (outputs >> i & 1) && key.blend[i].writeMask;

    std::array<VkShaderModuleCreateInfo, kStageCount> modules;
    std::array<VkPipelineShaderStageCreateInfo, kStageCount> stages;
    uint32_t stageCount = 0;
    for (uint32_t i = 0; i < kStageCount; ++i)
    {
        if (job.code[i].empty())
            continue;
        // One that changes nothing isn't needed, and Nvidia's compiler crashes over most of those.
        if (kStages[i] == VK_SHADER_STAGE_FRAGMENT_BIT && !usesColor && !DoesMoreThanColor(job.code[i]))
            continue;
        modules[i] = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        modules[i].codeSize = job.code[i].size();
        modules[i].pCode = reinterpret_cast<const uint32_t*>(job.code[i].data());
        VkPipelineShaderStageCreateInfo& stage = stages[stageCount++];
        stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, &modules[i]};
        stage.stage = kStages[i];
        stage.pName = EntryPointOf(job.code[i]);
        if (kStages[i] == VK_SHADER_STAGE_FRAGMENT_BIT && key.samples > 1)
            stage.pSpecializationInfo = &constants;
    }

    std::vector<VkVertexInputAttributeDescription> attributes;
    std::vector<VkVertexInputBindingDescription> streams;
    const VkVertexInputRate rate = key.instanced ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX;
    for (const ShaderInterface::Input& input : job.inputs)
    {
        const LayoutElement* const element = ElementFor(job.layout, input);
        if (!element || FormatOf(element->format) == VK_FORMAT_UNDEFINED)
            return {};
        attributes.push_back({input.location, element->stream, FormatOf(element->format), element->offset});
        if (std::none_of(streams.begin(), streams.end(), [&](const VkVertexInputBindingDescription& stream)
                         { return stream.binding == element->stream; }))
            streams.push_back({element->stream, 0, rate});
    }
    VkPipelineVertexInputStateCreateInfo vertexInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vertexInput.vertexBindingDescriptionCount = static_cast<uint32_t>(streams.size());
    vertexInput.pVertexBindingDescriptions = streams.data();
    vertexInput.vertexAttributeDescriptionCount = static_cast<uint32_t>(attributes.size());
    vertexInput.pVertexAttributeDescriptions = attributes.data();

    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = key.topology;
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = key.fill == D3D11_FILL_WIREFRAME ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
    raster.frontFace = VK_FRONT_FACE_CLOCKWISE;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisample.rasterizationSamples = static_cast<VkSampleCountFlagBits>(key.samples);
    multisample.alphaToCoverageEnable = key.alphaToCoverage;
    const VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};

    // What the shader doesn't write is left as it is, which Vulkan wouldn't do by itself.
    std::array<VkPipelineColorBlendAttachmentState, kMaxTargets> blends{};
    std::array<VkFormat, kMaxTargets> formats{};
    uint32_t targetCount = 0;
    for (uint32_t i = 0; i < kMaxTargets; ++i)
    {
        if (!key.targets[i])
            continue;
        targetCount = i + 1;
        formats[i] = FormatOf(key.targets[i]);
        if (outputs >> i & 1)
            blends[i] = BlendOf(key.blend[i]);
    }
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = targetCount;
    blend.pAttachments = blends.data();

    constexpr VkDynamicState kOpen[] = {VK_DYNAMIC_STATE_VIEWPORT,
                                        VK_DYNAMIC_STATE_SCISSOR,
                                        VK_DYNAMIC_STATE_BLEND_CONSTANTS,
                                        VK_DYNAMIC_STATE_CULL_MODE,
                                        VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY,
                                        VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE,
                                        VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE,
                                        VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE,
                                        VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE,
                                        VK_DYNAMIC_STATE_DEPTH_COMPARE_OP,
                                        VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE,
                                        VK_DYNAMIC_STATE_DEPTH_BIAS,
                                        VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE,
                                        VK_DYNAMIC_STATE_STENCIL_OP,
                                        VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,
                                        VK_DYNAMIC_STATE_STENCIL_WRITE_MASK,
                                        VK_DYNAMIC_STATE_STENCIL_REFERENCE};
    VkPipelineDynamicStateCreateInfo open{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    open.dynamicStateCount = static_cast<uint32_t>(std::size(kOpen));
    open.pDynamicStates = kOpen;

    VkPipelineRobustnessCreateInfo robustness{VK_STRUCTURE_TYPE_PIPELINE_ROBUSTNESS_CREATE_INFO};
    robustness.uniformBuffers = VK_PIPELINE_ROBUSTNESS_BUFFER_BEHAVIOR_DISABLED;
    robustness.storageBuffers = job.isModel ? VK_PIPELINE_ROBUSTNESS_BUFFER_BEHAVIOR_DISABLED
                                            : VK_PIPELINE_ROBUSTNESS_BUFFER_BEHAVIOR_ROBUST_BUFFER_ACCESS_2;
    robustness.vertexInputs = robustness.storageBuffers;
    robustness.images = job.isModel ? VK_PIPELINE_ROBUSTNESS_IMAGE_BEHAVIOR_DISABLED
                                    : VK_PIPELINE_ROBUSTNESS_IMAGE_BEHAVIOR_ROBUST_IMAGE_ACCESS_2;
    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, &robustness};
    rendering.colorAttachmentCount = targetCount;
    rendering.pColorAttachmentFormats = formats.data();
    rendering.depthAttachmentFormat = rendering.stencilAttachmentFormat = FormatOf(key.depthTarget);

    VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &rendering};
    info.stageCount = stageCount;
    info.pStages = stages.data();
    info.pVertexInputState = &vertexInput;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &multisample;
    info.pDepthStencilState = &depth;
    info.pColorBlendState = &blend;
    info.pDynamicState = &open;
    info.layout = layout_.Get();
    VkPipeline pipeline = VK_NULL_HANDLE;
    if (vkCreateGraphicsPipelines(device_.Get(), pipelineCache_.Get(), 1, &info, nullptr, &pipeline) != VK_SUCCESS)
        return {};
    return {device_.Get(), pipeline};
}

VkSampler VulkanBackend::FindSampler(Maker& maker, SamplerState state)
{
    state.unused = 0;
    if (const auto known = samplers_.find(state); known != samplers_.end())
        return known->second.Get();
    if (maker.part)
    {
        maker.part->failed = true;
        return VK_NULL_HANDLE;
    }
    const VkSamplerCreateInfo info = SamplerInfoOf(state, device_.Limits());
    VkSampler sampler = VK_NULL_HANDLE;
    vkCreateSampler(device_.Get(), &info, nullptr, &sampler);
    samplers_.emplace(state, OwnedSampler(device_.Get(), sampler));
    return sampler;
}

VkDescriptorSet VulkanBackend::AllocateSet(Maker& maker, uint32_t set)
{
    if (!maker.setsLeft)
    {
        if (maker.pool)
            maker.fullPools.push_back(std::move(maker.pool));
        maker.pool = {};
        {
            const std::lock_guard lock(poolMutex_);
            if (!idlePools_.empty())
            {
                maker.pool = std::move(idlePools_.back());
                idlePools_.pop_back();
            }
        }
        if (!maker.pool)
            maker.pool = MakePool(kSetsPerPool);
        if (!maker.pool)
            return VK_NULL_HANDLE;
        maker.setsLeft = kSetsPerPool;
    }
    --maker.setsLeft;
    const VkDescriptorSetLayout layout = setLayouts_[set].Get();
    VkDescriptorSetAllocateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    info.descriptorPool = maker.pool.Get();
    info.descriptorSetCount = 1;
    info.pSetLayouts = &layout;
    VkDescriptorSet made = VK_NULL_HANDLE;
    vkAllocateDescriptorSets(device_.Get(), &info, &made);
    return made;
}

void VulkanBackend::FillImages(VkDescriptorSet set, uint32_t kind, const ImageSet& images) const
{
    std::array<VkWriteDescriptorSet, 64> writes;
    uint32_t count = 0;
    for (uint64_t left = images.filled; left; left &= left - 1)
    {
        const auto binding = static_cast<uint32_t>(std::countr_zero(left));
        writes[count++] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                           nullptr,
                           set,
                           binding,
                           0,
                           1,
                           binding < FirstSampler(kind) ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLER,
                           &images.images[binding],
                           nullptr,
                           nullptr};
    }
    vkUpdateDescriptorSets(device_.Get(), count, writes.data(), 0, nullptr);
}

void VulkanBackend::BindImages(Maker& maker, uint32_t set, const ImageSet& images)
{
    BoundSet& bound = maker.bound.sets[set];
    if (!bound.made || !bound.images.Has(images))
    {
        const VkDescriptorSet made = AllocateSet(maker, set);
        if (!made)
            return;
        FillImages(made, set, images);
        bound.images.Take(images);
        bound.made = made;
    }
    if (bound.set == bound.made)
        return;
    bound.set = bound.made;
    CommandsOf(maker).Add([layout = layout_.Get(), set, images = bound.set](Recording* recording, const std::byte*)
                          { vkCmdBindDescriptorSets(recording->State(), VK_PIPELINE_BIND_POINT_GRAPHICS, layout, set, 1,
                                                    &images, 0, nullptr); });
}

// The textures and samplers that all of a call's models have in common.
void VulkanBackend::BindShared(Maker& maker, const DrawCall& draw)
{
    ImageSet images;
    const VkDescriptorImageInfo sampler = {FindSampler(maker, DefaultSampler())};
    for (uint32_t i = 0; i < kSharedSlots; ++i)
    {
        images.Set(i, {});
        images.Set(kSharedSamplers + i, sampler);
    }
    for (const SamplerBinding& binding : draw.samplers)
    {
        if (const SetPlace place = SamplerPlace(binding.stage, binding.slot); place.set == kPixelSharedSet)
            images.Set(place.binding, {FindSampler(maker, binding.state)});
    }
    for (const TextureBinding& binding : draw.textures)
    {
        const SetPlace place = TexturePlace(binding.stage, binding.slot);
        Texture* const texture = textures_.Find(binding.texture);
        if (place.set != kPixelSharedSet || !texture || !Fits(texture->desc, binding.view))
            continue;
        NoteRead(*texture);
        if (!maker.part)
        {
            // Never one of the targets: those hold no shadows while models are drawn with them.
            if (texture->targetDraw == drawSerial_)
                continue;
            UseTexture(*texture, kSampled);
        }
        else
        {
            maker.part->failed |= maker.IsPartTarget(texture);
            if (!texture->mixed.empty() || !Holds(texture->state, kSampled))
                maker.part->textures.push_back(texture);
        }
        images.Set(place.binding, SampledImage(*texture, ViewOf(maker, *texture, binding)));
    }
    if (!maker.part || !maker.part->failed)
        BindImages(maker, kPixelSharedSet, images);
}

// The buffer to read a slice from: a copy if the draw also writes the buffer, and null if there's nothing to read.
Buffer* VulkanBackend::PrepareRead(Maker& maker, const BufferSlice& slice, uint32_t need, uint32_t* size)
{
    Buffer* buffer = buffers_.Find(slice.buffer);
    *size = buffer && slice.offset < buffer->size ? std::min(slice.size, buffer->size - slice.offset) : 0;
    if (!*size)
        return nullptr;
    if (buffer->source)
        NoteUploadRead(*buffer, slice.offset, std::min(AlignUp(slice.offset + *size, kConstantAlignment), buffer->size));
    if (maker.part)
    {
        if (!ReadWithoutBarrier(*buffer, need))
            maker.part->buffers.emplace_back(buffer, need);
        return buffer;
    }
    if (buffer->memoryDraw != drawSerial_)
    {
        UseBuffer(*buffer, need);
        return buffer;
    }

    if (!buffer->shadow)
        buffer->shadow = MakeBuffer(buffer->size);
    if (!buffer->shadow)
        return nullptr;
    Buffer& shadow = *buffer->shadow;
    UseBuffer(*buffer, kCopySource);
    PrepareBufferCopy(shadow, slice.offset, *size);
    FlushBarriers();
    CopyBufferPart(shadow.handle, slice.offset, buffer->handle, slice.offset, *size);
    UseBuffer(shadow, need);
    return &shadow;
}

VkDescriptorBufferInfo VulkanBackend::ConstantsOf(Maker& maker, const BufferSlice& slice)
{
    uint32_t size = 0;
    const Buffer* const buffer = PrepareRead(maker, slice, kVertexOrConstant, &size);
    if (!buffer)
        return {zeros_->buffer.Get(), 0, kConstantRange};
    if (buffer->upload)
        return {buffer->handle, slice.offset, std::max(size, kConstantRange)};
    const uint32_t bytes = AlignUp(std::max(buffer->size, 1u), kBufferSizeStep);
    return {buffer->handle, slice.offset, std::min(bytes - slice.offset, kConstantRange)};
}

VkDescriptorBufferInfo VulkanBackend::RawOf(Maker& maker, const BufferSlice& slice)
{
    uint32_t size = 0;
    if (const Buffer* const buffer = PrepareRead(maker, slice, kRawRead, &size))
        return {buffer->handle, slice.offset, AlignUp(size, 4u)};
    return {VK_NULL_HANDLE, 0, VK_WHOLE_SIZE};
}

// The parts are made at once and then go in the list in order, each behind what its resources need. The ones that can't
// be are drawn one by one, as are the rest once there's a new list, which they weren't made for.
void VulkanBackend::DrawParts(const DrawTargets& targets, uint32_t count, const PartCalls& calls)
{
    const TakeCall draw = [this](const DrawCall& call) { return MakeDraw(maker_, call); };
    if (count == 1)
    {
        calls(0, draw);
        return;
    }

    ReturnStrayed();
    std::array<Texture*, kMaxTargets + 1> textures{};
    for (uint32_t i = 0; i < kMaxTargets; ++i)
        textures[i] = textures_.Find(targets.colors[i]);
    textures[kMaxTargets] = textures_.Find(targets.depth);

    if (parts_.size() < count)
        parts_.resize(count);
    helpers_->Run(count,
                  [&](uint32_t index, uint32_t worker)
                  {
                      Maker& maker = *partMakers_[worker];
                      maker.part = &parts_[index];
                      std::copy(textures.begin(), textures.end(), maker.partTargets.begin());
                      maker.bound = {};
                      calls(index, [&](const DrawCall& call) { return MakeDraw(maker, call); });
                  });

    const uint64_t list = listSerial_;
    for (uint32_t i = 0; i < count; ++i)
    {
        ListPart& part = parts_[i];
        const bool isGood = !part.failed && listSerial_ == list;
        if (!isGood)
            calls(i, draw);
        else
            drawsLeftOut_ += part.drawsLeftOut;
        if (isGood && !part.commands.IsEmpty())
        {
            if (partDraws_ >= kDrawsPerPart)
                OpenPart();
            for (Texture* const texture : part.textures)
                UseTexture(*texture, kSampled);
            for (const auto& [buffer, need] : part.buffers)
                UseBuffer(*buffer, need);
            for (Texture* const texture : textures)
            {
                if (!texture || !texture->target.view)
                    continue;
                NoteWrite(*texture, false);
                UseTexture(*texture, texture->desc.format == kDepthFormat ? kDepthTarget : kColorTarget);
            }
            FlushBarriers();
            recorder_.Append(part.commands);
            recorded_ = true;
            partDraws_ += part.draws;
            maker_.bound = {};
        }
        part.commands.Clear();
        part.textures.clear();
        part.buffers.clear();
        part.draws = 0;
        part.drawsLeftOut = 0;
        part.failed = false;
    }
}

VulkanBackend::FoundTargets VulkanBackend::FindTargets(const DrawCall& draw) const
{
    FoundTargets found;
    for (uint32_t i = 0; i < kMaxTargets; ++i)
    {
        Texture* const target = draw.pipeline.targets[i] ? textures_.Find(draw.targets[i]) : nullptr;
        if (!target || !target->target.view || target->desc.format == kDepthFormat)
            continue;
        found.colors[i] = target;
        found.count = i + 1;
    }
    Texture* const depth = draw.pipeline.depthTarget ? textures_.Find(draw.depthTarget) : nullptr;
    if (depth && depth->target.view && depth->desc.format == kDepthFormat)
        found.depth = depth;
    return found;
}

void VulkanBackend::TakeTargets(Maker& maker, const FoundTargets& targets) const
{
    const auto take = [&](Texture* texture)
    {
        if (texture && maker.part)
            maker.part->failed |= !maker.IsPartTarget(texture);
        else if (texture)
            texture->targetDraw = drawSerial_;
    };
    std::for_each(targets.colors.begin(), targets.colors.end(), take);
    take(targets.depth);
}

// With what else is set next to the targets. It comes after all that the draw reads has been looked after.
void VulkanBackend::SetTargets(Maker& maker, const DrawCall& draw, const FoundTargets& targets, bool depthRead,
                               bool cutsStrips)
{
    Targets wanted;
    wanted.count = targets.count;
    VkExtent2D area{UINT32_MAX, UINT32_MAX};
    const auto take = [&](const Texture& texture)
    {
        area = {std::min(area.width, texture.target.width), std::min(area.height, texture.target.height)};
        return texture.target;
    };
    for (uint32_t i = 0; i < targets.count; ++i)
    {
        if (!targets.colors[i])
            continue;
        wanted.colors[i] = take(*targets.colors[i]);
        if (!maker.part)
        {
            NoteWrite(*targets.colors[i], false);
            UseTexture(*targets.colors[i], kColorTarget);
        }
    }
    if (targets.depth)
    {
        wanted.depth = take(*targets.depth);
        wanted.readsDepth = depthRead ? 1 : 0;
        if (!maker.part)
        {
            if (!depthRead)
                NoteWrite(*targets.depth, false);
            UseTexture(*targets.depth, depthRead ? kDepthTest | kSampled : kDepthTarget);
        }
    }
    if (!maker.part)
    {
        FlushBarriers();
        recorded_ = true;
    }

    // Until a draw has set all of it, what the list has isn't known: a part goes behind any other.
    Commands& commands = CommandsOf(maker);
    Bound& bound = maker.bound;
    const bool isFirst = !bound.started;
    bound.started = true;
    const bool changesTargets = isFirst || bound.targets != wanted;
    if (changesTargets)
    {
        bound.targets = wanted;
        commands.Add([wanted](Recording* recording, const std::byte*) { recording->SetTargets(wanted); });
    }
    const RasterState raster = RasterOf(draw.pipeline, targets.depth != nullptr, cutsStrips);
    if (isFirst || std::memcmp(&bound.raster, &raster, sizeof(raster)) != 0)
    {
        bound.raster = raster;
        commands.Add([raster](Recording* recording, const std::byte*) { recording->SetRaster(raster); });
    }
    if (isFirst || std::memcmp(&bound.viewport, &draw.viewport, sizeof(Viewport)) != 0)
    {
        bound.viewport = draw.viewport;
        const VkViewport viewport = {draw.viewport.x,
                                     draw.viewport.y + draw.viewport.height, // upside down, as Direct3D has it
                                     draw.viewport.width,
                                     -draw.viewport.height,
                                     std::clamp(draw.viewport.minZ, 0.0f, 1.0f),
                                     std::clamp(draw.viewport.maxZ, 0.0f, 1.0f)};
        commands.Add([viewport](Recording* recording, const std::byte*)
                     { vkCmdSetViewport(recording->State(), 0, 1, &viewport); });
    }
    if (changesTargets || std::memcmp(&bound.scissor, &draw.scissor, sizeof(Rect)) != 0)
    {
        bound.scissor = draw.scissor;
        const auto side = [](int32_t first, int32_t end, uint32_t most)
        {
            const uint32_t from = std::min(static_cast<uint32_t>(std::max(first, 0)), most);
            const uint32_t to = std::min(static_cast<uint32_t>(std::max(end, 0)), most);
            return std::pair(static_cast<int32_t>(from), to > from ? to - from : 0);
        };
        VkRect2D scissor;
        std::tie(scissor.offset.x, scissor.extent.width) = side(draw.scissor.left, draw.scissor.right, area.width);
        std::tie(scissor.offset.y, scissor.extent.height) = side(draw.scissor.top, draw.scissor.bottom, area.height);
        commands.Add([scissor](Recording* recording, const std::byte*)
                     { vkCmdSetScissor(recording->State(), 0, 1, &scissor); });
    }
    if (isFirst || std::memcmp(bound.blendFactor.data(), draw.blendFactor, sizeof(draw.blendFactor)) != 0)
    {
        std::memcpy(bound.blendFactor.data(), draw.blendFactor, sizeof(draw.blendFactor));
        commands.Add([factor = bound.blendFactor](Recording* recording, const std::byte*)
                     { vkCmdSetBlendConstants(recording->State(), factor.data()); });
    }
    if (isFirst || bound.stencilRef != draw.stencilRef)
    {
        bound.stencilRef = draw.stencilRef;
        commands.Add([reference = draw.stencilRef](Recording* recording, const std::byte*)
                     { vkCmdSetStencilReference(recording->State(), VK_STENCIL_FACE_FRONT_AND_BACK, reference); });
    }
}

// The pixel shader doesn't count: each model has its own.
uint32_t VulkanBackend::FindModelStates(ModelPipelines& models, const PipelineKey& key)
{
    constexpr size_t kMostStates = 1024;
    PipelineKey wanted = key;
    wanted.pixel = ShaderId::None;
    for (size_t i = 0; i < models.states.size(); ++i)
    {
        if (BytesEqual<PipelineKey>()(models.states[i], wanted))
            return static_cast<uint32_t>(i);
    }
    if (models.states.size() == kMostStates)
        models = {};
    models.states.push_back(wanted);
    return static_cast<uint32_t>(models.states.size() - 1);
}

// Null when it can't be drawn now.
VkPipeline VulkanBackend::FindModelPipeline(Maker& maker, const DrawCall& draw, uint32_t states, ShaderId pixel,
                                            bool hasGeneral)
{
    const uint64_t place = uint64_t{states} << 32 | static_cast<uint32_t>(pixel);
    if (const auto known = maker.models.pipelines.find(place); known != maker.models.pipelines.end())
        return known->second;

    PipelineKey key = maker.models.states[states];
    key.pixel = pixel;
    const ShaderId general = draw.pipeline.pixel;
    const bool isReplaceable = hasGeneral && general != ShaderId::None && general != pixel;
    bool isComing = false;
    VkPipeline pipeline = FindPipeline(maker, key, draw.waits, isReplaceable, &isComing);
    if (!isComing)
    {
        maker.models.pipelines.emplace(place, pipeline);
        return pipeline;
    }
    if (isReplaceable)
    {
        key.pixel = general;
        pipeline = FindPipeline(maker, key, draw.waits, false, &isComing);
    }
    if (isComing)
        ++(maker.part ? maker.part->drawsLeftOut : drawsLeftOut_);
    return pipeline;
}

// Solid models look the same in any order, so those with the same shader come together, as changing it costs the GPU
// the most. The alpha test's keep theirs, as it's used for layers that lie on each other.
void VulkanBackend::OrderModels(const DrawCall& draw, std::vector<ModelOrder>* order) const
{
    const PipelineState& state = draw.pipeline;
    const bool isSolid = state.pixel != ShaderId::None && state.depthEnable && state.depthWrite &&
                         !state.stencilEnable && !draw.modelsTest &&
                         std::none_of(std::begin(state.blend), std::end(state.blend),
                                      [](const BlendTarget& blend) { return blend.enable != 0; });
    order->clear();
    for (uint32_t i = 0; i < draw.models.size(); ++i)
    {
        const Model* const model = isSolid ? models_.Find(draw.models[i].model) : nullptr;
        order->push_back({model ? model->pixel[0] : ShaderId::None, i});
    }
    if (isSolid)
        std::sort(order->begin(), order->end(), [](const ModelOrder& a, const ModelOrder& b)
                  { return std::tie(a.pixel, a.index) < std::tie(b.pixel, b.index); });
}

// Each needs little more than its buffers, as the rest was put in place when the model was made.
bool VulkanBackend::MakeModelDraws(Maker& maker, const DrawCall& draw)
{
    struct Command
    {
        VkPipeline pipeline; // like the set and the indices' buffer, 0 when it's what the command buffer has
        VkPipelineLayout layout;
        VkDescriptorSet images;
        IndexBinding indices;
        uint32_t buffers;
        uint32_t count;
    };

    ListPart* const part = maker.part;
    if (IsEmpty(draw))
        return true;
    if (part && part->failed)
        return false;

    const auto drawCount = static_cast<uint32_t>(draw.models.size());
    if (part)
        part->draws += drawCount;
    else
    {
        if (partDraws_ >= kDrawsPerPart)
            OpenPart();
        ReturnStrayed();
        partDraws_ += drawCount;
        ++drawSerial_;
    }

    const FoundTargets targets = FindTargets(draw);
    TakeTargets(maker, targets);
    const bool hasPixel = shaders_.Find(draw.pipeline.pixel) != nullptr;
    if (hasPixel)
        BindShared(maker, draw);
    const auto& vertexSlices = draw.constants[static_cast<uint32_t>(Stage::Vertex)];
    const auto& pixelSlices = draw.constants[static_cast<uint32_t>(Stage::Pixel)];
    const std::array<VkDescriptorBufferInfo, 3> shared = {
        ConstantsOf(maker, vertexSlices[0]), ConstantsOf(maker, vertexSlices[1]),
        hasPixel ? ConstantsOf(maker, pixelSlices[0]) : VkDescriptorBufferInfo{}};
    SetTargets(maker, draw, targets, false, false);
    if (part && part->failed)
        return false;

    Commands& commands = CommandsOf(maker);
    Bound& bound = maker.bound;
    BufferChanges changes;
    changes.Want(bound, kVertexConstants, shared[0]);
    changes.Want(bound, kVertexConstants + 1, shared[1]);
    if (hasPixel)
        changes.Want(bound, kPixelConstants, shared[2]);

    const uint32_t states = FindModelStates(maker.models, KeyOf(draw.pipeline, targets));
    OrderModels(draw, &maker.modelOrder);
    for (const ModelOrder& order : maker.modelOrder)
    {
        const ModelDraw& each = draw.models[order.index];
        const Model* const model = models_.Find(each.model);
        if (!model || !each.count)
            continue;
        const ShaderId own = draw.modelsShare ? draw.pipeline.pixel : model->pixel[draw.modelsTest ? 1 : 0];
        const VkPipeline pipeline =
            FindModelPipeline(maker, draw, states, hasPixel ? own : ShaderId::None, model->hasGeneral);
        if (part && part->failed)
            return false;
        if (!pipeline)
            continue;

        VkDescriptorBufferInfo bones = RawOf(maker, each.bones);
        if (!bones.buffer)
            bones = {zeros_->buffer.Get(), 0, kZerosSize};
        changes.Want(bound, kVertexConstants + 2, model->vertexConstants);
        changes.Want(bound, kModelPlaceConstants, ConstantsOf(maker, each.place));
        changes.Want(bound, kModelVertices, model->vertices);
        changes.Want(bound, kModelBones, bones);
        Command command = {};
        command.layout = layout_.Get();
        if (hasPixel)
        {
            changes.Want(bound, kPixelConstants + 1, ConstantsOf(maker, each.pixelDraw));
            const bool isOwn = each.pixelConstants.buffer == BufferId::None && !draw.modelsShare;
            changes.Want(bound, kPixelConstants + 2,
                         model->pixelConstants.buffer && isOwn ? model->pixelConstants
                                                               : ConstantsOf(maker, each.pixelConstants));
            if (BoundSet& set = bound.sets[kPixelSet]; set.set != model->images)
                command.images = set.set = model->images;
        }
        if (!part)
            FlushBarriers();

        if (bound.pipeline != pipeline)
            command.pipeline = bound.pipeline = pipeline;
        if (std::memcmp(&bound.indices, &model->indices, sizeof(bound.indices)) != 0)
            command.indices = bound.indices = model->indices;
        command.count = each.count;
        command.buffers = std::exchange(changes.count, 0u);
        const size_t bytes = command.buffers * sizeof(BufferBinding);
        std::byte* const copy = commands.Add(
            [command](Recording* recording, const std::byte* buffers)
            {
                const VkCommandBuffer list = recording->Drawing();
                if (command.pipeline)
                    vkCmdBindPipeline(list, VK_PIPELINE_BIND_POINT_GRAPHICS, command.pipeline);
                if (command.images)
                    vkCmdBindDescriptorSets(list, VK_PIPELINE_BIND_POINT_GRAPHICS, command.layout, kPixelSet, 1,
                                            &command.images, 0, nullptr);
                if (command.indices.buffer)
                    vkCmdBindIndexBuffer2(list, command.indices.buffer, command.indices.offset, command.indices.size,
                                          static_cast<VkIndexType>(command.indices.type));
                if (command.buffers)
                    PushBuffers(list, command.layout, reinterpret_cast<const BufferBinding*>(buffers), command.buffers);
                vkCmdDrawIndexed(list, command.count, 1, 0, 0, 0);
            },
            bytes);
        std::memcpy(copy, changes.buffers.data(), bytes);
    }
    // What no model has come after isn't set yet.
    for (uint32_t i = 0; i < changes.count; ++i)
        bound.knownBuffers &= ~(1u << changes.buffers[i].binding);
    return true;
}

uint32_t VulkanBackend::TakeDrawsLeftOut()
{
    EndTogether();
    return std::exchange(drawsLeftOut_, 0u);
}

// Those that belong together are only asked for until a whole picture's worth of them is there.
void VulkanBackend::EndTogether()
{
    const bool lacksAny = lacksTogether_.exchange(false);
    if (hasTogether_.exchange(false))
        canDrawTogether_ = !lacksAny;
}

bool VulkanBackend::MakeDraw(Maker& maker, const DrawCall& draw)
{
    if (!draw.models.empty())
        return MakeModelDraws(maker, draw);
    ListPart* const part = maker.part;
    const PipelineState& state = draw.pipeline;
    const bool indexed = draw.indices.buffer != BufferId::None;
    if (!draw.count || IsEmpty(draw) || (indexed && !buffers_.Find(draw.indices.buffer)))
        return true;
    if (part && !draw.memory.empty())
        part->failed = true;
    if (part && part->failed)
        return false;
    bool isComing = false;
    const FoundTargets targets = FindTargets(draw);
    PipelineKey key = KeyOf(state, targets);
    const bool isReplaceable = draw.generalPixel != ShaderId::None && draw.generalPixel != state.pixel;
    const bool waits = draw.waits || (draw.together && canDrawTogether_);
    VkPipeline pipeline = FindPipeline(maker, key, waits, isReplaceable, &isComing);
    if (isComing && isReplaceable)
    {
        key.pixel = draw.generalPixel;
        pipeline = FindPipeline(maker, key, waits, false, &isComing);
    }
    if (part && part->failed)
        return false;
    if (draw.together)
    {
        hasTogether_ = true;
        if (isComing)
            lacksTogether_ = true;
        isComing |= !canDrawTogether_;
    }
    if (isComing)
        ++(part ? part->drawsLeftOut : drawsLeftOut_);
    if (!pipeline || (draw.together && !canDrawTogether_))
        return true;
    const Shader* const vertex = shaders_.Find(state.vertex);
    const Shader* const pixel = ReflectOnce(shaders_.Find(key.pixel));

    if (part)
        ++part->draws;
    else
    {
        if (partDraws_ >= kDrawsPerPart)
            OpenPart();
        ++partDraws_;
        ++drawSerial_;
    }
    TakeTargets(maker, targets);
    const bool depthWritten = WritesDepthOrStencil(state);
    for (const RawBinding& binding : draw.memory)
    {
        Buffer* buffer = buffers_.Find(binding.slice.buffer);
        if (buffer && !buffer->fixed)
            buffer->memoryDraw = drawSerial_;
    }

    // Only what the shaders declare counts, and all of that is there: what isn't listed reads as zeros.
    std::array<ImageSet, kDescriptorSetCount> images;
    const uint64_t declared[kDescriptorSetCount] = {0, vertex->declares.bindings[kVertexSet],
                                                    pixel ? pixel->declares.bindings[kPixelSet] : 0,
                                                    pixel ? pixel->declares.bindings[kPixelSharedSet] : 0};
    const auto isDeclared = [&](const SetPlace& place) { return (declared[place.set] >> place.binding & 1) != 0; };
    bool depthRead = false;
    for (const TextureBinding& binding : draw.textures)
    {
        const SetPlace place = TexturePlace(binding.stage, binding.slot);
        Texture* texture = textures_.Find(binding.texture);
        if (!isDeclared(place) || static_cast<uint32_t>(binding.view) >= kViewKindCount || !texture ||
            !Fits(texture->desc, binding.view))
            continue;
        NoteRead(*texture);
        if (part)
        {
            part->failed |= maker.IsPartTarget(texture);
            if (!texture->mixed.empty() || !Holds(texture->state, kSampled))
                part->textures.push_back(texture);
        }
        else if (texture->targetDraw == drawSerial_)
        {
            if (texture != targets.depth || depthWritten)
                texture = RefreshShadow(*texture);
            else
                depthRead = true;
        }
        else
            UseTexture(*texture, kSampled);
        if (texture)
            images[place.set].Set(place.binding,
                                  SampledImage(*texture, ViewOf(maker, *texture, binding)));
    }
    for (const SamplerBinding& binding : draw.samplers)
    {
        if (const SetPlace place = SamplerPlace(binding.stage, binding.slot); isDeclared(place))
            images[place.set].Set(place.binding, {FindSampler(maker, binding.state)});
    }
    for (const uint32_t set : {kVertexSet, kPixelSet, kPixelSharedSet})
    {
        for (uint64_t left = declared[set] & ~images[set].filled; left; left &= left - 1)
        {
            const auto binding = static_cast<uint32_t>(std::countr_zero(left));
            images[set].Set(binding, binding < FirstSampler(set) ? VkDescriptorImageInfo{}
                                                                 : VkDescriptorImageInfo{FindSampler(maker, DefaultSampler())});
        }
    }
    if (part && part->failed)
        return false;

    // Everything read goes before the buffers written change state, as reads of those are copied first.
    std::array<VertexBinding, kMaxVertexBuffers> vertexBuffers{};
    for (const VertexBufferBinding& binding : draw.vertexBuffers)
    {
        if (binding.slot >= kMaxVertexBuffers)
            continue;
        uint32_t size = 0;
        if (const Buffer* buffer = PrepareRead(maker, binding.slice, kVertexOrConstant, &size))
            vertexBuffers[binding.slot] = {buffer->handle, binding.slice.offset, size, binding.stride};
    }
    IndexBinding indices = {};
    if (indexed)
    {
        uint32_t size = 0;
        const Buffer* const buffer = PrepareRead(maker, draw.indices, kIndex, &size);
        const uint32_t indexSize = draw.indexSize == 4 ? 4 : 2;
        if (!buffer)
            return true;
        indices = {buffer->handle, draw.indices.offset, size / indexSize * indexSize,
                   static_cast<uint64_t>(indexSize == 4 ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16)};
    }

    std::array<VkDescriptorBufferInfo, kBufferCount> buffers;
    uint32_t used = 0; // a bit for each
    const auto use = [&](uint32_t binding, const VkDescriptorBufferInfo& info)
    {
        buffers[binding] = info;
        used |= 1u << binding;
    };
    const Shader* const shaders[kStageCount] = {vertex, pixel};
    for (uint32_t stage = 0; stage < kStageCount; ++stage)
    {
        for (uint32_t slot = 0; shaders[stage] && slot < kConstantSlots; ++slot)
        {
            const uint32_t binding = vulkan::ConstantsOf(static_cast<Stage>(stage)) + slot;
            if (shaders[stage]->declares.bindings[kBufferSet] >> binding & 1)
                use(binding, ConstantsOf(maker, draw.constants[stage][slot]));
        }
    }
    const auto raw = static_cast<uint32_t>(vertex->declares.bindings[kBufferSet]) & kRawBuffers;
    for (const RawBinding& binding : draw.raw)
    {
        const uint32_t place = RawBindingOf(binding.slot);
        if (place < kBufferCount && (raw >> place & 1))
            use(place, RawOf(maker, binding.slice));
    }
    for (const RawBinding& binding : draw.memory)
    {
        const uint32_t place = kMemory + binding.slot - kFirstMemorySlot;
        Buffer* buffer = buffers_.Find(binding.slice.buffer);
        if (binding.slot - kFirstMemorySlot >= kMemoryCount || !(raw >> place & 1) || !buffer || buffer->fixed ||
            !binding.slice.size || binding.slice.offset >= buffer->size)
            continue;
        if (buffer->barrierDraw != drawSerial_)
        {
            buffer->barrierDraw = drawSerial_;
            NoteWrite(*buffer);
            UseBuffer(*buffer, kRawWrite);
        }
        const uint32_t size = std::min(binding.slice.size, buffer->size - binding.slice.offset);
        use(place, {buffer->handle, binding.slice.offset, AlignUp(size, 4u)});
    }
    for (uint32_t left = raw & ~used; left; left &= left - 1)
        use(static_cast<uint32_t>(std::countr_zero(left)), {VK_NULL_HANDLE, 0, VK_WHOLE_SIZE});

    Commands& commands = CommandsOf(maker);
    Bound& bound = maker.bound;
    SetTargets(maker, draw, targets, depthRead, indexed && IsStrip(state.topology));
    if (part && part->failed)
        return false;
    if (bound.pipeline != pipeline)
    {
        bound.pipeline = pipeline;
        commands.Add([pipeline](Recording* recording, const std::byte*)
                     { vkCmdBindPipeline(recording->State(), VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline); });
    }

    uint32_t firstChanged = kMaxVertexBuffers;
    uint32_t endChanged = 0;
    for (uint32_t i = 0; i < kMaxVertexBuffers; ++i)
    {
        if (bound.hasVertexBuffers && std::memcmp(&bound.vertexBuffers[i], &vertexBuffers[i], sizeof(VertexBinding)) == 0)
            continue;
        firstChanged = std::min(firstChanged, i);
        endChanged = i + 1;
    }
    bound.hasVertexBuffers = true;
    if (firstChanged < endChanged)
    {
        bound.vertexBuffers = vertexBuffers;
        const uint32_t count = endChanged - firstChanged;
        std::byte* const copy = commands.Add(
            [firstChanged, count](Recording* recording, const std::byte* extra)
            {
                const auto* const bindings = reinterpret_cast<const VertexBinding*>(extra);
                std::array<VkBuffer, kMaxVertexBuffers> handles;
                std::array<VkDeviceSize, kMaxVertexBuffers> offsets;
                std::array<VkDeviceSize, kMaxVertexBuffers> sizes;
                std::array<VkDeviceSize, kMaxVertexBuffers> strides;
                for (uint32_t i = 0; i < count; ++i)
                {
                    handles[i] = bindings[i].buffer;
                    offsets[i] = bindings[i].offset;
                    sizes[i] = bindings[i].buffer ? bindings[i].size : VK_WHOLE_SIZE;
                    strides[i] = bindings[i].stride;
                }
                vkCmdBindVertexBuffers2(recording->State(), firstChanged, count, handles.data(), offsets.data(),
                                        sizes.data(), strides.data());
            },
            count * sizeof(VertexBinding));
        std::memcpy(copy, &vertexBuffers[firstChanged], count * sizeof(VertexBinding));
    }
    if (indexed && std::memcmp(&bound.indices, &indices, sizeof(indices)) != 0)
    {
        bound.indices = indices;
        commands.Add([indices](Recording* recording, const std::byte*)
                     { vkCmdBindIndexBuffer2(recording->State(), indices.buffer, indices.offset, indices.size,
                                             static_cast<VkIndexType>(indices.type)); });
    }
    BufferChanges changes;
    for (uint32_t left = used; left; left &= left - 1)
    {
        const auto binding = static_cast<uint32_t>(std::countr_zero(left));
        changes.Want(bound, binding, buffers[binding]);
    }
    if (changes.count)
    {
        const size_t bytes = changes.count * sizeof(BufferBinding);
        std::byte* const copy = commands.Add(
            [layout = layout_.Get(), count = changes.count](Recording* recording, const std::byte* extra)
            { PushBuffers(recording->State(), layout, reinterpret_cast<const BufferBinding*>(extra), count); },
            bytes);
        std::memcpy(copy, changes.buffers.data(), bytes);
    }
    for (const uint32_t set : {kVertexSet, kPixelSet, kPixelSharedSet})
    {
        if (images[set].filled)
            BindImages(maker, set, images[set]);
    }

    if (indexed)
        commands.Add([count = draw.count, instances = draw.instances, first = draw.first,
                      baseVertex = draw.baseVertex](Recording* recording, const std::byte*)
                     { vkCmdDrawIndexed(recording->Drawing(), count, instances, first, baseVertex, 0); });
    else
        commands.Add([count = draw.count, instances = draw.instances, first = draw.first](Recording* recording,
                                                                                          const std::byte*)
                     { vkCmdDraw(recording->Drawing(), count, instances, first, 0); });
    return true;
}

void VulkanBackend::Submit()
{
    Flush();
    RetireUploads(slices_, lastFence_);
    Collect();
}

void VulkanBackend::WaitIdle()
{
    Flush();
    Signal(); // after any Present too, which Flush's own fence may come before
    WaitFor(lastFence_);
    Collect();
}

void VulkanBackend::BeginPicture(int64_t time)
{
    if (isInPicture_)
        return;
    Flush();
    recorder_.BeginPicture(time);
    ++picture_;
    isInPicture_ = true;
    pictureList_ = static_cast<uint32_t>(listSerial_);
}

PictureTexture& VulkanBackend::NoteInPicture(Texture& texture)
{
    if (texture.picture != picture_)
    {
        texture.picture = picture_;
        texture.pictureIndex = pictureTextures_.size();
        const TextureStates states(texture);
        pictureTextures_.push_back({&texture, texture.image, texture.Shape(), states, states});
    }
    return pictureTextures_[texture.pictureIndex];
}

void VulkanBackend::NoteWrite(Texture& texture, bool isWhole)
{
    if (!isInPicture_)
        return;
    PictureTexture& noted = NoteInPicture(texture);
    if (std::exchange(noted.isWritten, true) || (isWhole && texture.readIn != picture_))
        return;
    if (!texture.saved)
        texture.saved = MakeTexture(texture.desc);
    if (!texture.saved)
        return;
    Texture& saved = *texture.saved;
    noted.saved = saved.image; // before the next, which may move what's noted
    NoteInPicture(saved);      // also when it can be copied to as it is
    UseTexture(texture, kCopySource);
    UseTexture(saved, kCopyDest);
    PrepareTextureCopy(saved, 0);
    FlushBarriers();
    CopyWhole(saved, texture);
}

// Only what's read before it's written matters, which the first write after a read still finds as it was: the rest is
// written again with the same.
void VulkanBackend::NoteWrite(Buffer& buffer)
{
    if (!isInPicture_ || buffer.savedIn == picture_)
        return;
    const BufferUse use = buffer.use.load(std::memory_order_relaxed);
    if (use.state == kNoState || (use.state & ~kBufferReads) != 0 || static_cast<int32_t>(use.list - pictureList_) < 0)
        return;
    buffer.savedIn = picture_;
    if (!buffer.saved)
        buffer.saved = MakeBuffer(buffer.size);
    if (!buffer.saved)
        return;
    Buffer& saved = *buffer.saved;
    UseBuffer(buffer, kCopySource);
    UseBuffer(saved, kCopyDest);
    FlushBarriers();
    CopyBufferPart(saved.handle, 0, buffer.handle, 0, buffer.size);
    pictureBuffers_.push_back({buffer.handle, saved.handle, buffer.size});
}

void VulkanBackend::NoteRead(Texture& texture) const
{
    if (isInPicture_ && texture.readIn.load(std::memory_order_relaxed) != picture_)
        texture.readIn.store(picture_, std::memory_order_relaxed);
}

PictureDevice::Loop VulkanBackend::MakeLoop()
{
    PictureDevice::Loop loop;
    const auto change = [](std::vector<VkImageMemoryBarrier2>& barriers, const PictureTexture& noted,
                           const TextureStates* from, const TextureStates* to, uint32_t other)
    {
        const auto stateOf = [&](const TextureStates* states, uint32_t i)
        { return !states ? other : states->mixed.empty() ? states->state : states->mixed[i]; };
        const bool isMixed = (from && !from->mixed.empty()) || (to && !to->mixed.empty());
        for (uint32_t i = 0; i < (isMixed ? noted.shape.levels * noted.shape.layers : 1); ++i)
        {
            if (stateOf(from, i) != stateOf(to, i))
                barriers.push_back(ImageBarrier(noted.image, isMixed ? PartOf(noted.shape, i) : WholeOf(noted.shape),
                                                stateOf(from, i), stateOf(to, i)));
        }
    };
    std::vector<VkImage> sources;
    for (PictureTexture& noted : pictureTextures_)
    {
        if (noted.texture)
            noted.end = TextureStates(*noted.texture);
        if (!noted.saved)
            continue;
        loop.images.push_back({noted.image, noted.saved, noted.shape});
        sources.push_back(noted.saved);
    }
    const auto useOf = [&](const PictureTexture& noted) -> uint32_t
    {
        if (noted.saved)
            return kCopyDest;
        const bool isSource = std::find(sources.begin(), sources.end(), noted.image) != sources.end();
        return isSource ? kCopySource : kNoState;
    };

    for (const PictureTexture& noted : pictureTextures_)
    {
        const uint32_t use = useOf(noted);
        change(loop.before, noted, &noted.end, use == kNoState ? &noted.start : nullptr, use);
        if (use != kNoState)
            change(loop.after, noted, nullptr, &noted.start, use);
    }
    loop.buffers = std::move(pictureBuffers_);
    pictureTextures_.clear();
    pictureBuffers_.clear();
    return loop;
}

void VulkanBackend::BackBufferSize(uint32_t* width, uint32_t* height)
{
    const Texture* texture = textures_.Find(image_);
    *width = texture ? texture->desc.width : 1;
    *height = texture ? texture->desc.height : 1;
}

void VulkanBackend::Present(uint32_t syncInterval, int64_t showAt)
{
    Texture* const image = textures_.Find(image_);
    if (image)
    {
        UseTexture(*image, kCopySource);
        FlushBarriers();
    }
    Submit();
    EndTogether();
    PictureDevice::Loop loop = MakeLoop();
    isInPicture_ = false;
    if (image)
        recorder_.Present({{std::min(syncInterval, 4u), showAt},
                           image->image,
                           {image->desc.width, image->desc.height},
                           std::move(loop)});

    // Keeps the CPU from running more than kFramesInFlight frames ahead, the next one included.
    Signal();
    frameFences_[frame_] = lastFence_;
    frame_ = (frame_ + 1) % kFramesInFlight;
    WaitUntilComplete(frameFences_[frame_]);
    Collect();
}

// The window's own images follow its size by themselves.
void VulkanBackend::Resize(uint32_t width, uint32_t height)
{
    if (!width || !height)
        return;
    recorder_.DropLater();
    WaitIdle();
    DestroyTexture(image_);
    Collect();
    CreateImage(width, height);
}
} // namespace
} // namespace render::vulkan

namespace render
{
std::unique_ptr<Backend> CreateVulkanBackend(void* window, uint32_t width, uint32_t height, std::string* why)
{
    auto backend = std::make_unique<vulkan::VulkanBackend>();
    if (!backend->Init(window, width, height, why))
        return nullptr;
    return backend;
}
} // namespace render
