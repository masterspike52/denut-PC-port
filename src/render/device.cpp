#include "render/device.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <iterator>
#include <new>
#include <span>
#include <utility>

#include "platform/low_heap.h"
#include "platform/platform.h"
#include "platform/window.h"
#include "render/draw_queue.h"
#include "render/geometry_cache.h"
#include "render/kept_models.h"
#include "render/material.h"
#include "render/render_states.h"
#include "render/renderer.h"

namespace render
{
namespace
{
constexpr uint32_t kDeviceTypeCommandBuffer = 2;
constexpr int32_t kOutOfMemory = static_cast<int32_t>(0x8007000E);
constexpr size_t kDeviceAlignment = 128;
constexpr size_t kRegisterBytes = 4 * sizeof(float);
constexpr uint32_t kFirstPixelBool = 128;
constexpr int32_t kLargest = 0xFFFF; // the size of a viewport and a scissor rect that leave nothing out
constexpr uint32_t kPresentImmediately = 0x80000000;
constexpr uint32_t kPresentThree = 4;

constexpr uint32_t kLevelBits = 0x3FC;
constexpr uint32_t kAnisotropyBits = 0xE000000;
constexpr uint32_t kMagAnisotropic = 0x400;
constexpr uint32_t kMinAnisotropic = 0x800;
constexpr uint32_t kPointMips = 2u << 23; // D3DTEXF_NONE, which reads one level
constexpr uint8_t kMostLevels = 13;

constexpr uint32_t kLeastModelDraws = 8; // that a command has room for

// The registers that the shaders of kept models read, by TakeChanges' groups: the eye and what pushes, then what brushes
// against models; and the pixel shaders', from the sun's colour to the last light.
constexpr uint64_t kModelVertexGroups = (1ull << 63 >> 24 / kGroupRegisters) | (1ull << 63 >> 32 / kGroupRegisters);
constexpr uint64_t kModelPixelGroups = (~0ull >> 32 / kGroupRegisters) & ~(~0ull >> 104 / kGroupRegisters);

// dword_82003CA8: what the fetch constant has for up to so many samples.
constexpr uint32_t kAnisotropyCodes[17] = {0, 0, 2, 2, 3, 3, 3, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5};

void SetConstants(D3DDevice* device, uint32_t stage, uint32_t start, const float* data, uint32_t count)
{
    if (start >= kFloatRegisters || !count)
        return;
    count = std::min(count, kFloatRegisters - start);
    std::memcpy(const_cast<float*>(ConstantsOf(ImplOf(device), stage)) + size_t{start} * 4, data,
                count * kRegisterBytes);
    uint64_t& dirty = stage == kVertexConstants ? device->dirtyVertexConstants : device->dirtyPixelConstants;
    for (uint32_t group = start / kGroupRegisters; group <= (start + count - 1) / kGroupRegisters; ++group)
        dirty |= (1ull << 63) >> group;
}

void SetBools(DeviceImpl& device, uint32_t start, const int32_t* data, uint32_t count)
{
    for (uint32_t i = start; count; ++i, ++data, --count)
    {
        uint32_t& word = device.boolConstants[(i / 32) % std::size(device.boolConstants)];
        word = (word & ~(1u << (i % 32))) | ((static_cast<uint32_t>(*data) & 1) << (i % 32));
    }
}

void SetBits(uint32_t& word, uint32_t shift, uint32_t count, uint32_t value)
{
    const uint32_t mask = ((1u << count) - 1) << shift;
    word = (word & ~mask) | ((value << shift) & mask);
}

// The levels to use are the texture's own, less those that the sampler leaves out.
void UpdateLevels(DeviceImpl& device, uint32_t sampler)
{
    const D3DTexture& texture = device.textures[sampler];
    if (!texture.levels)
        return;
    const uint32_t last = std::min<uint32_t>(device.lastLevels[sampler], texture.levels - 1u);
    uint32_t& word = device.fetchConstants[sampler][4];
    word = (word & ~kLevelBits) | ((device.firstLevels[sampler] & 0xFu) << 2) | (last << 6);
}

void UpdateAnisotropy(DeviceImpl& device, uint32_t sampler)
{
    const bool wanted = (device.fetchConstants[sampler][4] & (kMagAnisotropic | kMinAnisotropic)) != 0;
    const uint32_t code = wanted ? kAnisotropyCodes[std::min<uint32_t>(device.anisotropy[sampler], 16)] : 0;
    uint32_t& word = device.fetchConstants[sampler][3];
    word = (word & ~kAnisotropyBits) | (code << 25);
}

void SetFilter(D3DDevice* device, uint32_t sampler, uint32_t filter, uint32_t shift, uint32_t anisotropic)
{
    if (sampler >= kFetchConstants)
        return;
    uint32_t (&words)[kFetchWords] = device->fetchConstants[sampler];
    SetBits(words[3], shift, 2, filter);
    words[4] = filter & 4 ? words[4] | anisotropic : words[4] & ~anisotropic;
    UpdateAnisotropy(ImplOf(device), sampler);
}

void SetStream(DeviceImpl& device, uint32_t stream, const D3DVertexBuffer* buffer, uint32_t offset, uint32_t stride)
{
    if (stream < kMaxStreams)
        device.streams[stream] = buffer ? StreamState{*buffer, offset, stride} : StreamState{};
}

void ColorOf(uint32_t argb, float (&color)[4])
{
    for (uint32_t i = 0; i < 3; ++i)
        color[i] = static_cast<float>((argb >> (16 - 8 * i)) & 0xFF) / 255.0f;
    color[3] = static_cast<float>(argb >> 24) / 255.0f;
}

void SetDefaults(DeviceImpl& device)
{
    constexpr float kOnes[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    device.depthEnabled = 1;
    device.depthStencil = 4 | (3 << 4) | (7 << 8) | (7 << 20);
    device.alphaTest = kAlphaAlways;
    device.rasterMode = 6 | (1 << 15);
    device.blendModes = 1 | (1 << 16);
    std::copy(std::begin(kOnes), std::end(kOnes), device.blendFactor);
    device.stencilMasks = 0x00FFFF00;
    for (uint32_t* const mask : {&device.colourWriteMask, &device.colourWriteMask1, &device.colourWriteMask2, &device.colourWriteMask3})
        *mask = 0xF;
    device.viewportTransform = 1087;
    device.maxTessellationLevel = 1.0f;
    device.presentationInterval = 1;
    device.pointSizeMax = 64.0f;
    for (uint32_t i = 0; i < kFetchConstants; ++i)
    {
        device.fetchConstants[i][3] = kPointMips;
        device.lastLevels[i] = kMostLevels;
        device.anisotropy[i] = 1;
    }
    device.scissorRect = {0, 0, kLargest, kLargest};
}

// The size of what's drawn to; the whole screen's while it's drawn in tiles that hold less.
bool TargetSize(const DeviceImpl& device, int32_t* width, int32_t* height)
{
    const SurfaceInfo& surface = device.renderTarget ? device.targets.colors[0] : device.targets.depth;
    if (!device.renderTarget && !device.depthStencilSurface)
        return false;
    const bool tiled = device.tiling && (device.records ||
                                         ((!device.renderTarget || device.renderTarget == device.tiledTargets[0]) &&
                                          (!device.depthStencilSurface || device.depthStencilSurface == device.tiledTargets[1])));
    *width = tiled ? device.frameWidth : static_cast<int32_t>(surface.width);
    *height = tiled ? device.frameHeight : static_cast<int32_t>(surface.height);
    return true;
}

void SetViewport(DeviceImpl& device, const D3DViewport& viewport)
{
    int32_t width = 0;
    int32_t height = 0;
    if (!TargetSize(device, &width, &height))
        return;
    const auto x = static_cast<int32_t>(viewport.x);
    const auto y = static_cast<int32_t>(viewport.y);
    width = std::min(width, x + static_cast<int32_t>(viewport.width)) - x;
    height = std::min(height, y + static_cast<int32_t>(viewport.height)) - y;
    if (width < 0 || height < 0)
    {
        width = 0;
        height = 0;
    }
    const float values[6] = {static_cast<float>(x),      static_cast<float>(y), static_cast<float>(width),
                             static_cast<float>(height), viewport.minZ,         viewport.maxZ};
    std::copy(std::begin(values), std::end(values), device.viewport);
}

// A new first target, or a depth one without it, brings back a viewport and a scissor rect of its size.
void ResetViewport(DeviceImpl& device)
{
    device.scissorRect = {0, 0, kLargest, kLargest};
    SetViewport(device, {0, 0, kLargest, kLargest, 0.0f, 1.0f});
}

void Do(const DrawCommand& command)
{
    const DrawState& state = command.state;
    Draw(command, {{LiveConstants(kVertexConstants, state.vertex.changes), LiveConstants(kPixelConstants, state.pixel.changes)},
                   &state.targets,
                   state.tileMasks[0],
                   false});
}

void Do(const ClearCommand& command)
{
    Clear(command);
}

void Do(const ResolveCommand& command)
{
    Resolve(command);
}

template <typename Command>
void Perform(DeviceImpl& device, const Command* command)
{
    if (device.list)
        device.list->commands.push_back(command);
    else if (!device.records)
        PostJob([command] { Do(*command); });
}

RenderStates StatesOf(const DeviceImpl& device)
{
    RenderStates states{};
    states.depthStencil = device.depthStencil;
    states.alphaTest = device.alphaTest;
    states.clipping = device.clipping;
    states.rasterMode = device.rasterMode;
    states.viewportTransform = device.viewportTransform;
    states.blendModes = device.blendModes;
    states.blendEnable = device.blendEnable;
    states.colourWriteMasks = device.colourWriteMasks;
    states.scissorTest = device.scissorTest;
    states.halfPixelOffset = device.halfPixelOffset;
    states.stencilMasks = device.stencilMasks;
    std::copy(std::begin(device.blendFactor), std::end(device.blendFactor), states.blendFactor);
    states.alphaReference = device.alphaReference;
    states.slopeDepthBias = device.slopeDepthBias;
    states.depthBias = device.depthBias;
    std::copy(std::begin(device.clipPlanes[0]), std::end(device.clipPlanes[0]), states.clipPlane);
    states.pointSizeMax = device.pointSizeMax;
    return states;
}

// The textures and samplers that a stage reads. A material's are its own, and the shadows when it has any. Kept models
// have their own, so with them it's the shadows alone.
class FetchList
{
public:
    FetchList(const DeviceImpl& device, Arena& arena, ShaderState& state, bool forModels = false) : m_device(device)
    {
        const Program& program = *state.program;
        m_textures = arena.Array<TextureFetch>(forModels ? kSharedSlots : program.textures.size());
        m_samplers = arena.Array<SamplerFetch>(forModels ? kSharedSlots : program.samplers.size());
        if (forModels)
        {
            AddShadows(program);
        }
        else if (program.stage == Stage::Pixel && state.data)
        {
            AddMaterial(program, *static_cast<const MaterialData*>(state.data));
        }
        else
        {
            for (const TextureUse& use : program.textures)
                Add(use, use.constant);
            for (const SamplerUse& use : program.samplers)
                Add(use);
        }
        state.textures = m_textures.first(m_textureCount);
        state.samplers = m_samplers.first(m_samplerCount);
    }

private:
    void Add(const TextureUse& use, uint8_t place)
    {
        m_textures[m_textureCount++] = {use, place, m_device.textures[use.constant % kFetchConstants]};
    }

    void Add(const SamplerUse& use)
    {
        SamplerFetch& sampler = m_samplers[m_samplerCount++];
        sampler.use = use;
        std::copy_n(m_device.fetchConstants[use.constant % kFetchConstants], kFetchWords, sampler.fetch.words);
    }

    void AddMaterial(const Program& program, const MaterialData& material)
    {
        for (uint8_t i = 0; i < material.readCount; ++i)
        {
            const MaterialReadData& read = material.reads[i];
            Add(TextureUseOf(read, i), i);
            Add({i, read.constant});
        }
        if (material.shadowed)
            AddShadows(program);
    }

    void AddShadows(const Program& program)
    {
        for (const TextureUse& use : program.textures)
        {
            if (IsShadowSlot(use.slot))
                Add(use, use.constant);
        }
        for (const SamplerUse& use : program.samplers)
        {
            if (IsShadowSlot(use.slot))
                Add(use);
        }
    }

    static bool IsShadowSlot(uint32_t slot)
    {
        return slot >= kFirstSharedSlot && slot < kFirstSharedSlot + kSharedSlots;
    }

    const DeviceImpl& m_device;
    std::span<TextureFetch> m_textures;
    std::span<SamplerFetch> m_samplers;
    size_t m_textureCount = 0;
    size_t m_samplerCount = 0;
};

void CaptureStates(const DeviceImpl& device, DrawState* state)
{
    std::copy(std::begin(device.boolConstants), std::end(device.boolConstants), state->boolConstants);
    state->states = StatesOf(device);
    state->targets = device.targets;
    std::copy(std::begin(device.viewport), std::end(device.viewport), state->viewport);
    state->scissor = device.scissorRect;
    std::copy(std::begin(device.tileMasks), std::end(device.tileMasks), state->tileMasks);
    state->motion = device.motion;
    state->together = device.drawsTogether;
    state->isGlow = device.drawsGlow;
}

// A command for kept models to be added to, with what they have in common.
DrawCommand* CaptureForModels(DeviceImpl& device, Arena& arena, bool drawsColours)
{
    constexpr uint32_t kTriangles = 4; // D3DPT_TRIANGLELIST
    static const Program* const vertex = FindProgram("model_vertex_kept");
    static const Program* const pixel = FindProgram("model");
    auto* const command = arena.New(DrawCommand{});
    command->parameters = {DrawKind::Indexed, kTriangles, 0, 0, 1};
    DrawState& state = command->state;
    state.vertex.program = vertex;
    state.vertex.changes = TakeChanges(device, kVertexConstants);
    if (drawsColours)
    {
        state.pixel.program = pixel;
        state.pixel.changes = TakeChanges(device, kPixelConstants);
        FetchList(device, arena, state.pixel, true);
    }
    CaptureStates(device, &state);
    return command;
}

template <typename Item>
bool IsSame(const Item& a, const Item& b)
{
    return !std::memcmp(&a, &b, sizeof(a));
}

// Whether a command of kept models would be the same if it was captured now.
bool HasStatesOf(const DeviceImpl& device, const DrawCommand& command)
{
    const DrawState& state = command.state;
    if (device.dirtyVertexConstants & kModelVertexGroups ||
        (state.pixel.program && device.dirtyPixelConstants & kModelPixelGroups))
        return false;
    const TargetStates& targets = state.targets;
    if (!IsSame(state.states, StatesOf(device)) || !IsSame(state.boolConstants, device.boolConstants) ||
        !IsSame(state.viewport, device.viewport) || !IsSame(state.scissor, device.scissorRect) ||
        !IsSame(state.tileMasks, device.tileMasks) || !IsSame(targets.colors, device.targets.colors) ||
        !IsSame(targets.depth, device.targets.depth) || targets.ofRunner != device.targets.ofRunner)
        return false;
    for (const TextureFetch& fetched : state.pixel.textures)
    {
        if (!IsSame(fetched.texture, device.textures[fetched.use.constant % kFetchConstants]))
            return false;
    }
    for (const SamplerFetch& sampler : state.pixel.samplers)
    {
        if (!IsSame(sampler.fetch.words, device.fetchConstants[sampler.use.constant % kFetchConstants]))
            return false;
    }
    return true;
}

// The draw as the device's state makes it. Null when there's no vertex shader to do it with.
DrawCommand* Capture(DeviceImpl& device, Arena& arena, const DrawParameters& parameters)
{
    const auto* const vertexShader = static_cast<const D3DVertexShader*>(device.vertexShader);
    const auto* const pixelShader = static_cast<const D3DPixelShader*>(device.pixelShader);
    if (!vertexShader || !vertexShader->program)
        return nullptr;
    auto* const command = arena.New(DrawCommand{});
    command->parameters = parameters;
    DrawState& state = command->state;
    state.vertex.program = vertexShader->program;
    state.vertex.data = vertexShader->data;
    if (pixelShader)
    {
        state.pixel.program = pixelShader->program;
        state.pixel.data = pixelShader->data;
    }
    state.declaration = device.vertexDeclaration ? device.vertexDeclaration : vertexShader->declaration;
    if (state.vertex.program->floatConstants || !state.vertex.program->memory.empty())
        state.vertex.changes = TakeChanges(device, kVertexConstants);
    if (state.pixel.program && (state.pixel.program->floatConstants || state.pixel.data))
        state.pixel.changes = TakeChanges(device, kPixelConstants);
    CaptureStates(device, &state);
    FetchList(device, arena, state.vertex);
    if (state.pixel.program)
        FetchList(device, arena, state.pixel);

    size_t streams = kMaxStreams;
    while (streams && !device.streams[streams - 1].buffer.data)
        --streams;
    const std::span<StreamState> copies = arena.Array<StreamState>(std::max<size_t>(streams, 1));
    for (size_t i = 0; i < streams; ++i)
    {
        copies[i] = device.streams[i];
        if (!copies[i].stride)
            copies[i].stride = vertexShader->strides[i];
    }
    state.streams = copies;
    state.indices = device.indices;
    return command;
}

// For vertices that come with the draw: they're its first stream.
uint8_t* AddVertices(DrawCommand* command, Arena& arena, uint32_t count, uint32_t stride)
{
    const uint32_t size = count * stride;
    auto* const data = static_cast<uint8_t*>(arena.Allocate(size));
    const std::span<StreamState> streams = arena.Array<StreamState>(command->state.streams.size());
    std::copy(command->state.streams.begin(), command->state.streams.end(), streams.begin());
    streams[0] = {{size, data, 0, 0}, 0, stride};
    command->state.streams = streams;
    return data;
}

// The Xbox works it out from the other three. The game only draws one rectangle at a time, of floats and with the corner
// across from this one first.
void AddFourthCorner(float* corners, uint32_t floats)
{
    for (uint32_t i = 0; i < floats; ++i)
        corners[3 * floats + i] = corners[floats + i] + corners[2 * floats + i] - corners[i];
}

void DrawWith(D3DDevice* device, const DrawParameters& parameters)
{
    DeviceImpl& impl = ImplOf(device);
    Arena& arena = ArenaFor(impl);
    if (impl.rayNotes == RayNotes::Unseen)
        return;
    if (const DrawCommand* const command = Capture(impl, arena, parameters))
        Perform(impl, command);
}

void ClearTargets(DeviceImpl& device, std::span<const D3DRect> rects, uint32_t flags, const float (&color)[4], float z,
                  uint32_t stencil)
{
    Arena& arena = ArenaFor(device);
    const std::span<D3DRect> copies = arena.Array<D3DRect>(rects.size());
    std::copy(rects.begin(), rects.end(), copies.begin());
    ClearCommand* const command = arena.New(ClearCommand{});
    command->targets = device.targets;
    command->rects = copies;
    command->flags = flags;
    std::copy(std::begin(color), std::end(color), command->color);
    command->depth = z;
    command->stencil = stencil;
    Perform(device, command);
}

ResolveCommand* NewResolve(DeviceImpl& device, const D3DTexture& texture, const float* clearColor)
{
    ResolveCommand* const command = ArenaFor(device).New(ResolveCommand{});
    command->targets = device.targets;
    command->dest = texture;
    if (clearColor)
        std::copy_n(clearColor, 4, command->clearColor);
    return command;
}

uint32_t SwapInterval(uint32_t presentInterval)
{
    if (presentInterval == kPresentImmediately)
        return 0;
    return presentInterval == kPresentThree ? 3 : std::clamp(presentInterval, 1u, 3u);
}
} // namespace

DeviceImpl& ImplOf(D3DDevice* device)
{
    return *static_cast<DeviceImpl*>(device);
}

const float* ConstantsOf(const DeviceImpl& device, uint32_t stage)
{
    constexpr size_t kOffsets[] = {offsetof(D3DDevice, vertexConstant0), offsetof(D3DDevice, pixelConstant0)};
    return reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(static_cast<const D3DDevice*>(&device)) +
                                          kOffsets[stage]);
}

KeptDraw& AddKeptDraw(DeviceImpl& device, bool drawsColours, bool readsShadows, bool isSame)
{
    CommandList& list = *device.list;
    const DrawCommand* const* const last =
        list.commands.empty() ? nullptr : std::get_if<const DrawCommand*>(&list.commands.back());
    const DrawCommand* const command = device.modelCommand;
    if (!command || !last || *last != command || (command->state.pixel.program != nullptr) != drawsColours ||
        command->modelCount == kKeptMostInRow || !(isSame || HasStatesOf(device, *command)))
    {
        device.modelCommand = CaptureForModels(device, list.arena, drawsColours);
        device.modelDraws = list.arena.Array<KeptDraw>(kLeastModelDraws).data();
        device.modelRoom = kLeastModelDraws;
        device.modelCommand->models = device.modelDraws;
        list.commands.push_back(device.modelCommand);
    }
    else if (command->modelCount == device.modelRoom)
    {
        const std::span<KeptDraw> more = list.arena.Array<KeptDraw>(2 * size_t{device.modelRoom});
        std::copy_n(device.modelDraws, device.modelRoom, more.begin());
        device.modelDraws = more.data();
        device.modelRoom *= 2;
        device.modelCommand->models = device.modelDraws;
    }
    device.modelCommand->modelsReadShadows |= readsShadows;
    return device.modelDraws[device.modelCommand->modelCount++];
}

void FlushDraw(DeviceImpl& device)
{
    if (const DrawCommand* const command = std::exchange(device.waiting, nullptr))
        Perform(device, command);
}

Arena& ArenaFor(DeviceImpl& device)
{
    if (device.list)
        return device.list->arena;
    FlushDraw(device);
    Arena& arena = device.arenas[device.arena];
    if (device.records) // but not now, so nothing is done with what goes there
    {
        arena.Reset();
        std::fill(std::begin(device.changes), std::end(device.changes), nullptr);
    }
    return arena;
}

// The first since a command buffer or a frame began has all groups there are, and after that they're only what changed.
const ConstantChanges* TakeChanges(DeviceImpl& device, uint32_t stage)
{
    uint64_t& dirty = stage == kVertexConstants ? device.dirtyVertexConstants : device.dirtyPixelConstants;
    const ConstantChanges*& last = device.changes[stage];
    if (last && !dirty)
        return last;
    const uint64_t changed = last ? dirty : device.ownGroups[stage] | dirty;
    dirty = 0;
    Arena& arena = device.list ? device.list->arena : device.arenas[device.arena];
    last = PackChanges(arena, changed, reinterpret_cast<const float (*)[4]>(ConstantsOf(device, stage)));
    return last;
}

const ConstantChanges* PackChanges(Arena& arena, uint64_t changed, const float (*values)[4])
{
    const std::span<ConstantChanges> changes = arena.Array<ConstantChanges>(1);
    auto* const packed = static_cast<float (*)[4]>(
        arena.Allocate(static_cast<size_t>(std::popcount(changed)) * kGroupRegisters * kRegisterBytes));
    float (*to)[4] = packed;
    ForEachRun(changed,
               [&](uint32_t first, uint32_t count)
               {
                   std::memcpy(to, values + first, count * kRegisterBytes);
                   to += count;
               });
    changes.front() = {changed, packed, NextConstantVersion()};
    return changes.data();
}

void ApplyChanges(const ConstantChanges& changes, float (*values)[4])
{
    const float (*from)[4] = changes.values;
    ForEachRun(changes.changed,
               [&](uint32_t first, uint32_t count)
               {
                   std::memcpy(values + first, from, count * kRegisterBytes);
                   from += count;
               });
}

const ConstantBlock* LiveConstants(uint32_t stage, const ConstantChanges* changes)
{
    static ConstantBlock blocks[2] = {};
    if (!changes)
        return nullptr;
    ConstantBlock& block = blocks[stage];
    if (block.version != changes->version)
    {
        ApplyChanges(*changes, block.values);
        block.version = changes->version;
    }
    return &block;
}
} // namespace render

using namespace render;

// 0x82634990. The window is the renderer's, and the parameters only matter for the buffers the game doesn't use.
int32_t Direct3D_CreateDevice(uint32_t, uint32_t deviceType, void*, uint32_t, D3DPresentParameters* parameters,
                              D3DDevice** device)
{
    Start();
    *device = nullptr;
    void* const block = platform::low_heap::Alloc(sizeof(DeviceImpl), kDeviceAlignment);
    if (!block)
        return kOutOfMemory;
    auto* const made = new (block) DeviceImpl{};
    made->references = 1;
    made->records = deviceType == kDeviceTypeCommandBuffer;
    made->ownGroups[kVertexConstants] = kAllGroups;
    made->ownGroups[kPixelConstants] = kAllGroups;
    SetDefaults(*made);
    if (parameters && parameters->presentationInterval)
        made->presentationInterval = parameters->presentationInterval;
    *device = made;
    return 0;
}

// 0x82634AE8
void D3DDevice_Release(D3DDevice* device)
{
    DeviceImpl& impl = ImplOf(device);
    if (--impl.references)
        return;
    if (!impl.records)
    {
        FlushDraw(impl);
        WaitForDraws();
    }
    impl.~DeviceImpl();
    platform::low_heap::Free(&impl);
}

void D3DDevice_AcquireThread(D3DDevice* device)
{
    device->ownerThreadId = platform::CurrentThreadId();
}

void D3DDevice_ReleaseThread(D3DDevice* device)
{
    D3DDevice_BlockUntilIdle(device);
    device->ownerThreadId = 0;
}

// 0x82640010
void D3DDevice_BlockUntilIdle(D3DDevice* device)
{
    DeviceImpl& impl = ImplOf(device);
    if (impl.records)
        return;
    FlushDraw(impl);
    Finish();
}

// 0x821DFFF0. Only leaving a world waits for a fence, so they aren't told apart: all there is to draw has to be done.
void D3DDevice_KickOff(D3DDevice* device)
{
    DeviceImpl& impl = ImplOf(device);
    ++device->currentFence;
    if (impl.records)
        return;
    FlushDraw(impl);
    Submit();
}

// 0x8225D1D0
void D3D_BlockOnFence(uint32_t)
{
    WaitForDraws();
}

// 0x8225D370
void D3DDevice_BlockOnFence(uint32_t, uint32_t, uint32_t)
{
    WaitForDraws();
}

// 0x8225D468
bool D3DDevice_IsFencePending(uint32_t)
{
    WaitForDraws();
    return false;
}

// 0x821EFD38. How the Xbox splits its shader registers between the stages.
void D3DDevice_SetShaderGPRAllocation(D3DDevice*, uint32_t, uint32_t, uint32_t)
{
}

// 0x82258778. Swap does the waiting.
void D3DDevice_SynchronizeToPresentationInterval(D3DDevice*, int32_t)
{
}

// 0x82634B90. For constants the command processor had fetched; draws here have their own.
void D3DDevice_InvalidateConstants(D3DDevice*)
{
}

// Port-only.
void D3DDevice_DirtySamplerStates(D3DDevice*, uint32_t)
{
}

// Port-only.
void D3DDevice_SetMotion(D3DDevice* device, const Matrix44* motion)
{
    DeviceImpl& impl = ImplOf(device);
    if (!motion && !impl.motion)
        return;
    float (*rows)[4] = nullptr;
    if (motion)
    {
        rows = static_cast<float (*)[4]>(ArenaFor(impl).Allocate(sizeof(*motion)));
        std::memcpy(rows, motion, sizeof(*motion));
    }
    else
        FlushDraw(impl);
    impl.motion = rows;
}

// Port-only.
void D3DDevice_SetDrawsTogether(D3DDevice* device, bool together)
{
    DeviceImpl& impl = ImplOf(device);
    FlushDraw(impl);
    impl.drawsTogether = together;
}

// Port-only.
void D3DDevice_NoteForRays(D3DDevice* device, RayNotes notes, uint8_t mask)
{
    DeviceImpl& impl = ImplOf(device);
    impl.rayNotes = notes;
    impl.rayMask = mask;
}

static ScenePassCommand ScenePassOf(const DeviceImpl& impl, const float (&viewport)[4], const float (&projection)[4],
                                    uint32_t samples, bool isHalfSize, bool tracesRays = false)
{
    ScenePassCommand command{impl.targets, {}, {}, samples, isHalfSize, tracesRays};
    std::copy(std::begin(viewport), std::end(viewport), command.viewport);
    std::copy(std::begin(projection), std::end(projection), command.projection);
    return command;
}

// Port-only. Not for command buffers, like those up to D3DDevice_SmoothEdges.
void D3DDevice_DrawOcclusion(D3DDevice* device, const float (&viewport)[4], const float (&projection)[4],
                             uint32_t samples, bool isHalfSize)
{
    DeviceImpl& impl = ImplOf(device);
    FlushDraw(impl);
    PostJob([command = ScenePassOf(impl, viewport, projection, samples, isHalfSize)] { Occlude(command); });
}

// Port-only.
void D3DDevice_BeginReflections(D3DDevice* device, bool isOfGlass)
{
    DeviceImpl& impl = ImplOf(device);
    FlushDraw(impl);
    PostJob([targets = impl.targets, isOfGlass] { BeginReflections(targets, isOfGlass); });
}

// Port-only.
void D3DDevice_DrawReflections(D3DDevice* device, const float (&viewport)[4], const float (&projection)[4],
                               uint32_t steps, bool isHalfSize, bool tracesRays)
{
    DeviceImpl& impl = ImplOf(device);
    FlushDraw(impl);
    PostJob([command = ScenePassOf(impl, viewport, projection, steps, isHalfSize, tracesRays)] { Reflect(command); });
}

// Port-only. Not for command buffers, like the next.
void D3DDevice_BeginRayDepths(D3DDevice* device, const float (&viewport)[4], const float (&projection)[4],
                              const RaySettings& settings)
{
    DeviceImpl& impl = ImplOf(device);
    FlushDraw(impl);
    RayPassCommand command{impl.targets, {}, {}, settings};
    std::copy(std::begin(viewport), std::end(viewport), command.viewport);
    std::copy(std::begin(projection), std::end(projection), command.projection);
    PostJob([command] { BeginRayDepths(command); });
}

// Port-only.
void D3DDevice_TraceRays(D3DDevice* device)
{
    FlushDraw(ImplOf(device));
    PostJob([] { TraceRays(); });
}

// Port-only.
void D3DDevice_MirrorInWater(D3DDevice* device, D3DSurface* target, const D3DTexture& texture, float height)
{
    DeviceImpl& impl = ImplOf(device);
    FlushDraw(impl);
    RayWaterCommand command{impl.targets, {}, height};
    command.picture.colors[0] = target->info;
    ResolveCommand resolve{};
    resolve.targets = command.picture;
    resolve.dest = texture;
    PostJob(
        [command, resolve]
        {
            MirrorInWater(command);
            Resolve(resolve);
        });
}

// Port-only.
void D3DDevice_AddSunbeams(D3DDevice* device)
{
    DeviceImpl& impl = ImplOf(device);
    FlushDraw(impl);
    PostJob([targets = impl.targets] { AddSunbeams(targets); });
}

// Port-only.
void D3DDevice_ShowRays(D3DDevice* device)
{
    DeviceImpl& impl = ImplOf(device);
    FlushDraw(impl);
    PostJob([targets = impl.targets] { ShowRays(targets); });
}

// Port-only. Not for command buffers.
void D3DDevice_SmoothEdges(D3DDevice* device, bool isThorough)
{
    DeviceImpl& impl = ImplOf(device);
    FlushDraw(impl);
    PostJob([command = SmoothEdgesCommand{impl.targets, isThorough}] { SmoothEdges(command); });
}

// Port-only.
void D3DDevice_BeginPicture(D3DDevice* device, int64_t time)
{
    FlushDraw(ImplOf(device));
    BeginPicture(time);
}

// The frame before this one is done after its swap, so what its commands were in can be used for the next.
template <typename SwapCall>
void EndFrame(D3DDevice* device, void* frontBuffer, SwapCall swap)
{
    DeviceImpl& impl = ImplOf(device);
    FlushDraw(impl);
    device->frontBuffer = static_cast<D3DTexture*>(frontBuffer);
    swap(*device->frontBuffer);
    impl.arena ^= 1;
    impl.arenas[impl.arena].Reset();
    impl.motion = nullptr;
    std::fill(std::begin(impl.changes), std::end(impl.changes), nullptr);
    CountKeptFrame();
}

// 0x822554F8. The game asks for 30 frames a second, which -30fps brings back.
void D3DDevice_Swap(D3DDevice* device, void* frontBuffer, const void*)
{
    static const bool isCapped = platform::HasArgument("-30fps");
    EndFrame(device, frontBuffer, [&](const D3DTexture& texture)
             { Swap(texture, isCapped ? SwapInterval(device->presentationInterval) : 0); });
}

// Port-only.
void D3DDevice_SwapAhead(D3DDevice* device, void* frontBuffer, uint32_t blanks, int64_t showAt)
{
    EndFrame(device, frontBuffer, [&](const D3DTexture& texture) { SwapAhead(texture, blanks, showAt); });
}

// 0x82636F48
void D3DDevice_SetGammaRamp(D3DDevice*, const GammaRamp* ramp)
{
    SetGammaRamp(*ramp);
}

// 0x82248BD0
void D3DDevice_SetRenderTarget(D3DDevice* device, uint32_t index, D3DSurface* surface)
{
    if (index >= kSurfaceSlots)
        return;
    DeviceImpl& impl = ImplOf(device);
    impl.targets.colors[index] = surface ? surface->info : SurfaceInfo{};
    impl.targets.ofRunner = false;
    const uint32_t masks[] = {device->colourWriteMask, device->colourWriteMask1, device->colourWriteMask2, device->colourWriteMask3};
    SetBits(device->colourWriteMasks, 4 * index, 4, surface ? masks[index] : 0);
    if (index == 1)
        device->renderTarget1 = surface;
    else if (index == 2)
        device->renderTarget2 = surface;
    if (index)
        return;
    device->renderTarget = surface;
    if (surface || device->depthStencilSurface)
        ResetViewport(impl);
}

// 0x82248FB0
void D3DDevice_SetDepthStencilSurface(D3DDevice* device, D3DSurface* surface)
{
    DeviceImpl& impl = ImplOf(device);
    impl.targets.depth = surface ? surface->info : SurfaceInfo{};
    impl.targets.ofRunner = false;
    device->depthStencilSurface = surface;
    SetBits(device->depthStencil, 0, 1, surface ? device->stencilEnabled : 0);
    SetBits(device->depthStencil, 1, 1, surface ? device->depthEnabled : 0);
    if (surface && !device->renderTarget)
        ResetViewport(impl);
}

// 0x821F2090
void D3DDevice_SetViewport(D3DDevice* device, const D3DViewport* viewport)
{
    SetViewport(ImplOf(device), *viewport);
}

// 0x82244B18
void D3DDevice_GetViewport(D3DDevice* device, D3DViewport* viewport)
{
    const float (&values)[6] = device->viewport;
    const auto whole = [](float value) { return static_cast<uint32_t>(static_cast<int64_t>(value)); };
    *viewport = {whole(values[0]), whole(values[1]), whole(values[2]), whole(values[3]), values[4], values[5]};
}

// 0x821F2368
void D3DDevice_SetScissorRect(D3DDevice* device, const D3DRect* rect)
{
    device->scissorRect = *rect;
}

// 0x821F9A48
void D3DDevice_SetPredication(D3DDevice* device, uint32_t mask)
{
    ImplOf(device).tileMasks[0] = mask;
}

// 0x826411C0. The other mask is for the pass that the Xbox finds hidden pixels with.
void D3DDevice_SetCommandBufferPredication(D3DDevice* device, uint32_t tileMask, uint32_t)
{
    ImplOf(device).tileMasks[1] = tileMask;
}

// 0x8224F238
void D3DDevice_Clear(D3DDevice* device, uint32_t count, const D3DRect* rects, uint32_t flags, uint32_t color, float z,
                     uint32_t stencil, bool)
{
    float values[4];
    ColorOf(color, values);
    ClearTargets(ImplOf(device), {rects, rects ? count : 0}, flags, values, z, stencil);
}

// 0x8224F110
void D3DDevice_ClearF(D3DDevice* device, uint32_t flags, const D3DRect* rect, const Vec4* color, float z,
                      uint32_t stencil)
{
    const Vec4 value = color ? *color : Vec4{};
    ClearTargets(ImplOf(device), {rect, rect ? 1u : 0u}, flags, {value.x, value.y, value.z, value.w}, z, stencil);
}

// Port-only.
void D3DDevice_DiscardTargets(D3DDevice* device, uint32_t flags)
{
    DeviceImpl& impl = ImplOf(device);
    ClearCommand* const command = ArenaFor(impl).New(ClearCommand{});
    command->targets = impl.targets;
    command->flags = flags;
    command->discards = true;
    Perform(impl, command);
}

// 0x82246798. The Xbox draws the scene once for each tile; here the targets grow to hold them all.
void D3DDevice_BeginTiling(D3DDevice* device, uint32_t tileCount, const D3DRect* tiles, const Vec4* clearColor)
{
    constexpr uint32_t kEverything = 0x3F;
    DeviceImpl& impl = ImplOf(device);
    FlushDraw(impl);
    impl.tiling = true;
    impl.tiledTargets[0] = device->renderTarget;
    impl.tiledTargets[1] = device->depthStencilSurface;
    impl.frameWidth = 0;
    impl.frameHeight = 0;
    for (uint32_t i = 0; i < tileCount; ++i)
    {
        impl.frameWidth = std::max(impl.frameWidth, tiles[i].x2);
        impl.frameHeight = std::max(impl.frameHeight, tiles[i].y2);
    }
    BeginTiles(impl.targets, {tiles, tileCount});
    D3DDevice_ClearF(device, kEverything, nullptr, clearColor, 0.0f, 0);
}

// 0x821E17C0
void D3DDevice_EndTiling(D3DDevice* device, D3DTexture* texture, const Vec4*)
{
    DeviceImpl& impl = ImplOf(device);
    Perform(impl, NewResolve(impl, *texture, nullptr));
    impl.tiling = false;
    EndTiles();
}

// 0x821FC7A0
void D3DDevice_Resolve(D3DDevice* device, uint32_t flags, const void* sourceRect, void* destTexture,
                       const void* destPoint, uint32_t destLevel, uint32_t destSliceOrFace, const float* clearColor,
                       float clearZ, uint32_t clearStencil, const void*)
{
    if (!destTexture)
        return;
    DeviceImpl& impl = ImplOf(device);
    ResolveCommand* const command = NewResolve(impl, *static_cast<const D3DTexture*>(destTexture), clearColor);
    command->flags = flags;
    if (sourceRect)
    {
        command->hasSource = true;
        command->source = *static_cast<const D3DRect*>(sourceRect);
    }
    if (const auto* const point = static_cast<const int32_t*>(destPoint))
    {
        command->destX = point[0];
        command->destY = point[1];
    }
    command->destLevel = destLevel;
    command->destSlice = destSliceOrFace;
    command->clearDepth = clearZ;
    command->clearStencil = clearStencil;
    Perform(impl, command);
}

// 0x821F90D8
void D3DDevice_SetVertexShader(D3DDevice* device, D3DVertexShader* shader)
{
    device->vertexShader = shader;
}

// 0x821F58A8
void D3DDevice_SetPixelShader(D3DDevice* device, D3DPixelShader* shader)
{
    device->pixelShader = shader;
}

// 0x821FE108
void D3DDevice_SetVertexShaderConstantF(D3DDevice* device, uint32_t startRegister, const float* data,
                                        uint32_t vector4fCount, uint64_t)
{
    SetConstants(device, kVertexConstants, startRegister, data, vector4fCount);
}

// 0x821FE230
void D3DDevice_SetPixelShaderConstantF(D3DDevice* device, uint32_t startRegister, const float* data,
                                       uint32_t vector4fCount, uint64_t)
{
    SetConstants(device, kPixelConstants, startRegister, data, vector4fCount);
}

// 0x821F0B40, the vertex shader's
void D3DDevice_SetShaderConstantB(D3DDevice* device, uint32_t startRegister, const int32_t* data, uint32_t count)
{
    SetBools(ImplOf(device), startRegister, data, count);
}

// 0x82237208, the pixel shader's
void D3DDevice_SetBoolConstants(D3DDevice* device, uint32_t startRegister, const int32_t* data, uint32_t count)
{
    SetBools(ImplOf(device), kFirstPixelBool + startRegister, data, count);
}

// 0x821FE558
void D3DDevice_SetTexture(D3DDevice* device, uint32_t sampler, D3DTexture* texture, uint64_t)
{
    if (sampler >= std::size(device->boundTextures))
        return;
    DeviceImpl& impl = ImplOf(device);
    device->boundTextures[sampler] = texture;
    impl.textures[sampler] = texture ? *texture : D3DTexture{};
    UpdateLevels(impl, sampler);
}

// 0x821FE3D0
void D3DDevice_SetSamplerMinFilter(D3DDevice* device, uint32_t sampler, uint32_t filter)
{
    SetFilter(device, sampler, filter, 21, kMinAnisotropic);
}

// 0x821FE308
void D3DDevice_SetSamplerMagFilter(D3DDevice* device, uint32_t sampler, uint32_t filter)
{
    SetFilter(device, sampler, filter, 19, kMagAnisotropic);
}

// 0x82636938, D3DSAMP_MAXANISOTROPY
void D3DDevice_SetSamplerMaxAnisotropy(D3DDevice* device, uint32_t sampler, uint32_t value)
{
    if (sampler >= kFetchConstants)
        return;
    ImplOf(device).anisotropy[sampler] = static_cast<uint8_t>(value);
    UpdateAnisotropy(ImplOf(device), sampler);
}

// 0x821FE6D8, D3DSAMP_MAXMIPLEVEL
void D3DDevice_SetSamplerMaxMipLevel(D3DDevice* device, uint32_t sampler, uint32_t value)
{
    if (sampler >= kFetchConstants)
        return;
    ImplOf(device).firstLevels[sampler] = static_cast<uint8_t>(value);
    UpdateLevels(ImplOf(device), sampler);
}

// 0x82636B10, D3DSAMP_MINMIPLEVEL
void D3DDevice_SetSamplerMinMipLevel(D3DDevice* device, uint32_t sampler, uint32_t value)
{
    if (sampler >= kFetchConstants)
        return;
    ImplOf(device).lastLevels[sampler] = static_cast<uint8_t>(value);
    UpdateLevels(ImplOf(device), sampler);
}

// 0x826367D8. Between a volume's slices PCs filter as they do within them, and the game only sets it to 0.
void D3DDevice_SetSamplerMagFilterZ(D3DDevice*, uint32_t, uint32_t)
{
}

// 0x826366F8, the same for the minifying filter
void D3DDevice_SetSamplerMinFilterZ(D3DDevice*, uint32_t, uint32_t)
{
}

// 0x821F9438
void D3DDevice_SetStreamSource(D3DDevice* device, uint32_t stream, void* buffer, uint32_t offset, uint32_t stride,
                               uint64_t)
{
    if (stream >= std::size(device->streamSources))
        return;
    device->streamSources[stream] = buffer;
    SetStream(ImplOf(device), stream, static_cast<const D3DVertexBuffer*>(buffer), offset, stride);
}

// 0x82637138, which only sets the vertex fetch constant: the device's list of streams stays as it is.
void D3DDevice_SetVertexFetchConstant(D3DDevice* device, uint32_t index, void* buffer, uint32_t offset)
{
    SetStream(ImplOf(device), index, static_cast<const D3DVertexBuffer*>(buffer), offset, 0);
}

// 0x821DE438
void D3DDevice_SetIndices(D3DDevice* device, void* buffer)
{
    device->indexBuffer = buffer;
    ImplOf(device).indices = buffer ? *static_cast<const D3DIndexBuffer*>(buffer) : D3DIndexBuffer{};
}

// 0x821FB880
void D3DDevice_DrawVertices(D3DDevice* device, uint32_t primitiveType, uint32_t startVertex, uint32_t vertexCount)
{
    DrawWith(device, {DrawKind::Vertices, primitiveType, 0, startVertex, vertexCount});
}

// 0x8263F358
void D3DDevice_DrawIndexedVertices(D3DDevice* device, uint32_t primitiveType, int32_t baseVertex, uint32_t startIndex,
                                   uint32_t indexCount)
{
    DrawWith(device, {DrawKind::Indexed, primitiveType, baseVertex, startIndex, indexCount});
}

// 0x821FF958. The index buffer has a level for each edge there, for a tessellator that PCs don't have.
void D3DDevice_DrawIndexedTessellatedVertices(D3DDevice* device, uint32_t primitiveType, int32_t baseVertex,
                                      uint32_t startIndex, uint32_t patchCount)
{
    DrawWith(device, {DrawKind::Tessellated, primitiveType, baseVertex, startIndex, patchCount});
}

// 0x821FD698
void D3DDevice_DrawVerticesUP(D3DDevice* device, uint32_t primitiveType, uint32_t vertexCount, const void* data,
                              uint32_t stride)
{
    DeviceImpl& impl = ImplOf(device);
    Arena& arena = ArenaFor(impl);
    const uint32_t added = primitiveType == kRectangleList ? 1 : 0;
    if (impl.rayNotes == RayNotes::Unseen)
        return;
    DrawCommand* const command = Capture(impl, arena, {DrawKind::Vertices, primitiveType, 0, 0, vertexCount + added});
    if (!command)
        return;
    uint8_t* const vertices = AddVertices(command, arena, vertexCount + added, stride);
    std::memcpy(vertices, data, size_t{vertexCount} * stride);
    if (added)
        AddFourthCorner(reinterpret_cast<float*>(vertices), stride / sizeof(float));
    Perform(impl, command);
}

// 0x821FBD30. The game writes the vertices after this, so the draw waits for the device's next command.
void* D3DDevice_BeginVertices(D3DDevice* device, uint32_t primitiveType, uint32_t vertexCount, uint32_t stride)
{
    DeviceImpl& impl = ImplOf(device);
    Arena& arena = ArenaFor(impl);
    DrawCommand* const command =
        impl.rayNotes == RayNotes::Unseen
            ? nullptr
            : Capture(impl, arena, {DrawKind::Vertices, primitiveType, 0, 0, vertexCount});
    if (!command)
        return arena.Allocate(size_t{vertexCount} * stride);
    void* const vertices = AddVertices(command, arena, vertexCount, stride);
    if (impl.list)
        impl.list->commands.push_back(command);
    else if (!impl.records)
        impl.waiting = command;
    return vertices;
}

// 0x82237FE8. It can be an index buffer too, which has its size and data in the same places.
void D3DDevice_BeginExport(D3DDevice* device, uint32_t, void* resource, uint32_t)
{
    static_assert(offsetof(D3DVertexBuffer, size) == offsetof(D3DIndexBuffer, size) &&
                  offsetof(D3DVertexBuffer, data) == offsetof(D3DIndexBuffer, data));
    if (!ImplOf(device).records)
        FlushDraw(ImplOf(device));
    const auto* const buffer = static_cast<const D3DVertexBuffer*>(resource);
    NoteExport(buffer->data, buffer->size);
}

// 0x82237D80. Draws see what the ones before them wrote without this.
void D3DDevice_EndExport(D3DDevice*, uint32_t, void*, uint32_t)
{
}

// Port-only.
void D3DDevice_ReadBackExport(D3DDevice* device, void* resource)
{
    FlushDraw(ImplOf(device));
    RequestExport(static_cast<const D3DVertexBuffer*>(resource)->data);
}

// 0x821F9748, D3DRS_ALPHABLENDENABLE
void D3DDevice_SetAlphaBlendEnable(D3DDevice* device, uint32_t value)
{
    SetBits(device->blendEnable, 31, 1, value);
}

// 0x821F96C0, D3DRS_SEPARATEALPHABLENDENABLE
void D3DDevice_SetSeparateAlphaBlendEnable(D3DDevice* device, uint32_t value)
{
    SetBits(device->blendEnable, 30, 1, value);
}

// 0x821FF1D0, D3DRS_SRCBLEND
void D3DDevice_SetSrcBlend(D3DDevice* device, uint32_t value)
{
    SetBits(device->blendModes, 0, 5, value);
}

// 0x821F54F0, D3DRS_BLENDOP
void D3DDevice_SetBlendOp(D3DDevice* device, uint32_t value)
{
    SetBits(device->blendModes, 5, 3, value);
}

// 0x821FF8D8, D3DRS_DESTBLEND
void D3DDevice_SetDestBlend(D3DDevice* device, uint32_t value)
{
    SetBits(device->blendModes, 8, 5, value);
}

// 0x82235CD8, D3DRS_SRCBLENDALPHA
void D3DDevice_SetSrcBlendAlpha(D3DDevice* device, uint32_t value)
{
    SetBits(device->blendModes, 16, 5, value);
}

// 0x821EE830, D3DRS_BLENDOPALPHA
void D3DDevice_SetBlendOpAlpha(D3DDevice* device, uint32_t value)
{
    SetBits(device->blendModes, 21, 3, value);
}

// 0x821EFB00, D3DRS_DESTBLENDALPHA
void D3DDevice_SetDestBlendAlpha(D3DDevice* device, uint32_t value)
{
    SetBits(device->blendModes, 24, 5, value);
}

// 0x8223D118
void D3DDevice_SetBlendFactor(D3DDevice* device, uint32_t argb)
{
    ColorOf(argb, device->blendFactor);
}

// 0x8225D188
void D3DDevice_SetClipPlaneEnable(D3DDevice* device, uint32_t value)
{
    SetBits(device->clipping, 0, 6, value);
}

// 0x826370E8
void D3DDevice_SetClipPlane(D3DDevice* device, uint32_t index, const float* plane)
{
    if (index < std::size(device->clipPlanes))
        std::copy_n(plane, 4, device->clipPlanes[index]);
}

// 0x822371C0
void D3DDevice_SetPointSizeMax(D3DDevice* device, float size)
{
    ImplOf(device).pointSizeMax = size;
}
