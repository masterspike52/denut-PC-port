#include "render/renderer.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "platform/low_heap.h"
#include "platform/platform.h"
#include "platform/window.h"
#include "render/backend.h"
#include "render/copy_allowance.h"
#include "render/draw_constants.h"
#include "render/formats.h"
#include "render/geometry_cache.h"
#include "render/material.h"
#include "render/model_vertex.h"
#include "render/render_states.h"
#include "render/shader_library.h"
#include "render/surfaces.h"
#include "render/texture_cache.h"
#include "render/threaded_backend.h"

namespace render
{
uint64_t NextConstantVersion()
{
    // Threads take many at a time, so that they don't wait for each other.
    constexpr uint64_t kTaken = 1 << 20;
    static std::atomic<uint64_t> taken{1};
    thread_local uint64_t next = 0;
    if (next % kTaken == 0)
        next = taken.fetch_add(1) * kTaken;
    return ++next;
}

namespace
{
constexpr const char* kTitle = "Banjo-Kazooie: Nuts & Bolts";
constexpr uint32_t kWindowWidth = 1280;
constexpr uint32_t kWindowHeight = 720;
constexpr uint32_t kBaseRate = 60; // the frame rate a swap interval of 1 stands for
constexpr uint32_t kMostSyncIntervals = 4;
constexpr uint32_t kHeldInterval = 2; // 30 frames a second
constexpr int32_t kHeldFrames = 2;    // so that a swap that comes before the next asking is held too
constexpr int64_t kAgesPerSecond = 30;
constexpr int64_t kCountsPerSecond = 2; // how often the shown frame rate changes
constexpr uint32_t kDrawsPerSubmit = 256;
constexpr size_t kSmallestForgotten = 256; // the alignment of the smallest things the GPU has copies of
constexpr uint32_t kViewportOn = 0x3F;     // the scales and offsets, which the game sets all at once
constexpr uint32_t kClipPlaneOn = 1;
constexpr uint32_t kHalfPixelOffset = 1;
constexpr uint32_t kFloat = 41;       // DXGI_FORMAT_R32_FLOAT
constexpr uint32_t kThreeFloats = 6;  // DXGI_FORMAT_R32G32B32_FLOAT
constexpr uint32_t kWholeSize = UINT32_MAX;
constexpr uint32_t kBoneStream = 10; // of the models' vertex shaders, after the vertices and the shapes
constexpr uint32_t kTopologies[] = {0, 1, 2, 3, 4, 4, 5, 0, 4, 0, 0, 0, 0, 4, 4, 0, 0, 4, 4}; // by D3DPRIMITIVETYPE

std::atomic<int32_t> g_heldFrames{0};

struct FreedMemory
{
    std::mutex mutex;
    std::vector<std::pair<uint32_t, uint32_t>> blocks;
};

FreedMemory& Freed()
{
    static FreedMemory freed;
    return freed;
}

void NoteFree(const void* block, size_t size)
{
    if (size < kSmallestForgotten)
        return;
    FreedMemory& freed = Freed();
    const std::lock_guard lock(freed.mutex);
    freed.blocks.emplace_back(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(block)), static_cast<uint32_t>(size));
}

Rect Intersect(const Rect& a, const Rect& b)
{
    Rect both{std::max(a.left, b.left), std::max(a.top, b.top), std::min(a.right, b.right),
              std::min(a.bottom, b.bottom)};
    both.right = std::max(both.right, both.left);
    both.bottom = std::max(both.bottom, both.top);
    return both;
}

bool IsEmpty(const Rect& rect)
{
    return rect.left >= rect.right || rect.top >= rect.bottom;
}

Rect ViewportRect(const float (&viewport)[6])
{
    const auto left = static_cast<int32_t>(viewport[0]);
    const auto top = static_cast<int32_t>(viewport[1]);
    return {left, top, left + static_cast<int32_t>(viewport[2]), top + static_cast<int32_t>(viewport[3])};
}

bool IsDrawnIn(const DrawState& state, size_t tile)
{
    const uint32_t bits = 3u << (2 * tile);
    return (!state.tileMasks[0] || (state.tileMasks[0] & bits)) && (!state.tileMasks[1] || (state.tileMasks[1] & bits));
}

Memory MemoryOf(const D3DVertexBuffer& buffer)
{
    return {buffer.data, buffer.size, buffer.revision};
}

const D3DVertexElement* FindElement(const D3DVertexDeclaration* declaration, uint32_t usage, uint32_t index)
{
    if (!declaration)
        return nullptr;
    for (uint32_t i = 0; i < declaration->count; ++i)
    {
        const D3DVertexElement& element = declaration->elements[i];
        if (element.usage == usage && element.usageIndex == index)
            return &element;
    }
    return nullptr;
}

const StreamState* FindStream(const DrawState& state, uint32_t stream)
{
    return stream < state.streams.size() && state.streams[stream].buffer.data ? &state.streams[stream] : nullptr;
}

const ModelVertexData* ModelOf(const DrawState& state)
{
    return static_cast<const ModelVertexData*>(state.vertex.data);
}

// Models' shaders declare every stream that any model has.
bool HasStream(const ModelVertexData& model, uint32_t stream)
{
    return stream == kBoneStream ? model.bones != 0 : stream <= model.shapes;
}

// What a primitive needs between its vertex and pixel shaders, or nothing.
std::string_view GeometryShaderOf(const DrawState& state, uint32_t primitive)
{
    const Program& vertex = *state.vertex.program;
    if (primitive == kRectangleList)
        return vertex.cullDistance ? "geometry.CulledRectangles" : "geometry.Rectangles";
    if (primitive != kPointList)
        return {};
    if (vertex.pointSize)
        return "geometry.SizedPoints";
    return state.pixel.program && state.pixel.program->pointCoordinates ? "geometry.Points" : std::string_view{};
}

class Renderer
{
public:
    explicit Renderer(std::unique_ptr<Backend> backend)
        : m_backend(std::move(backend)), m_shaders(*m_backend), m_textures(*m_backend, m_allowance),
          m_geometry(*m_backend, m_allowance), m_surfaces(*m_backend, m_allowance, m_shaders, m_textures)
    {
        for (uint32_t i = 0; i < 256; ++i)
            std::fill_n(m_ramp[i], 4, static_cast<uint16_t>(i * 257));
        uint32_t firstCount = 0;
        const std::vector<std::span<const uint8_t>> pixels = ModelPixelShaders(&firstCount);
        m_backend->WarmPixelShaders(m_shaders.Get("model_vertex"), pixels, firstCount);
    }

    void Draw(const DrawCommand& command);
    void Clear(const ClearCommand& command) { m_surfaces.Clear(command); }
    void Resolve(const ResolveCommand& command) { m_surfaces.Resolve(command); }
    void BeginTiles(const TargetStates& targets, std::span<const D3DRect> tiles);
    void EndTiles() { m_tiles.clear(); }
    void Submit();
    void Finish() { m_backend->WaitIdle(); }
    uint32_t TakeDrawsLeftOut() { return m_backend->TakeDrawsLeftOut(); }
    void BeginHidden(uint32_t milliseconds);
    uint32_t EndHidden();
    bool SkipHidden(); // ends the frame without showing it, if it's one of those
    void Swap(const D3DTexture& frontBuffer, uint32_t syncInterval);
    void SetGammaRamp(const GammaRamp& ramp);

    void Forget();
    TextureCache& Textures() { return m_textures; }
    GeometryCache& Geometry() { return m_geometry; }

private:
    // Which vertices a draw reads: count of them from first on, or all there are when count is kWholeSize.
    struct VertexRange
    {
        int64_t first;
        uint32_t count;
    };

    // A stage's float constants that are already in a slice, good until the next submit.
    struct UploadedConstants
    {
        uint64_t version = 0;
        uint32_t count = 0;
        BufferSlice slice{};
    };

    bool SetMemory(const DrawState& state);
    void SetInputs(const DrawState& state, const VertexRange& range, DrawCall* draw);
    void SetPatchInputs(const DrawParameters& parameters, DrawCall* draw);
    void SetStreams(const DrawState& state, VertexDrawConstants* constants);
    void AddTextures(const ShaderState& state, Stage stage, uint32_t (&components)[kShaderTextures]);
    bool SetIndices(const DrawState& state, const DrawParameters& parameters, VertexRange* range, DrawCall* draw);
    bool ReadsChangingVertices(const DrawState& state) const;
    void SetViewport(const DrawState& state, const BoundTargets& bound, VertexDrawConstants* constants,
                     DrawCall* draw) const;
    Rect ScissorOf(const DrawState& state, const BoundTargets& bound) const;
    void MoveToTile(DrawState* state) const;
    BufferSlice UploadConstants(Stage stage, const ShaderState& state);
    void DropUploads();
    void EndFrame();
    int32_t CountFrame(); // gives the frame rate

    CopyAllowance m_allowance;
    std::unique_ptr<Backend> m_backend;
    ShaderObjects m_shaders;
    TextureCache m_textures;
    GeometryCache m_geometry;
    Surfaces m_surfaces;
    std::vector<D3DRect> m_tiles;
    UploadedConstants m_constants[kStageCount];
    uint32_t m_drawsSinceSubmit = 0;
    bool m_isHidden = false;
    uint16_t m_ramp[256][4];
    uint32_t m_rampVersion = 1;
    int64_t m_agedAt = 0;
    int64_t m_countedFrom = 0;
    int64_t m_countedFrames = 0;
    int32_t m_frameRate = 0;

    // Of the draw being put together; kept for their memory.
    std::vector<TextureBinding> m_textureBindings;
    std::vector<SamplerBinding> m_samplerBindings;
    std::vector<RawBinding> m_rawBindings;
    std::vector<RawBinding> m_memoryBindings;
    std::vector<LayoutElement> m_layout;
};

void Renderer::DropUploads()
{
    for (UploadedConstants& constants : m_constants)
        constants = {};
    m_drawsSinceSubmit = 0;
}

BufferSlice Renderer::UploadConstants(Stage stage, const ShaderState& state)
{
    const ConstantBlock* const block = state.constants;
    const uint32_t count = state.program->floatConstants;
    if (!block || !count)
        return {};
    UploadedConstants& last = m_constants[static_cast<uint32_t>(stage)];
    if (last.version != block->version || last.count < count)
        last = {block->version, count,
                m_backend->Upload(UploadKind::Constants, block->values,
                                  count * static_cast<uint32_t>(sizeof(block->values[0])))};
    return last.slice;
}

// Export streams have the address in the first word of the constant, in units of four bytes.
bool Renderer::SetMemory(const DrawState& state)
{
    if (!state.vertex.constants)
        return false;
    for (const MemoryUse& use : state.vertex.program->memory)
    {
        uint32_t address;
        std::memcpy(&address, state.vertex.constants->values[use.constant], sizeof(address));
        const BufferSlice slice = m_geometry.Export(address << 2);
        if (slice.buffer != BufferId::None)
            m_memoryBindings.push_back({use.slot, slice});
    }
    return !m_memoryBindings.empty();
}

bool Renderer::ReadsChangingVertices(const DrawState& state) const
{
    for (const VertexInput& input : state.vertex.program->inputs)
    {
        const D3DVertexElement* const element = FindElement(state.declaration, input.usage, input.index);
        const StreamState* const found = element ? FindStream(state, element->stream) : nullptr;
        if (found && !m_geometry.IsOnGpu(MemoryOf(found->buffer)))
            return true;
    }
    return false;
}

// The range comes from the indices themselves only when it saves copying vertices.
bool Renderer::SetIndices(const DrawState& state, const DrawParameters& parameters, VertexRange* range, DrawCall* draw)
{
    const D3DIndexBuffer& buffer = state.indices;
    const uint32_t offset = parameters.start * buffer.indexSize;
    if (!buffer.data || !buffer.indexSize || offset >= buffer.size)
        return false;
    const uint32_t count = std::min(parameters.count, (buffer.size - offset) / buffer.indexSize);
    const uint8_t* const source = buffer.data + offset;
    const uint32_t reset = buffer.indexSize == 2 ? 0xFFFF : 0xFFFFFFFF;

    draw->baseVertex = parameters.baseVertex;
    *range = {0, kWholeSize};
    if (ReadsChangingVertices(state))
    {
        uint32_t least = UINT32_MAX;
        uint32_t most = 0;
        for (uint32_t i = 0; i < count; ++i)
        {
            uint32_t index = 0; // little-endian, so a 16-bit one goes to its low half
            std::memcpy(&index, source + size_t{i} * buffer.indexSize, buffer.indexSize);
            if (index == reset)
                continue;
            least = std::min(least, index);
            most = std::max(most, index);
        }
        if (least > most)
            return false;
        *range = {int64_t{parameters.baseVertex} + least, most - least + 1};
        draw->baseVertex = -static_cast<int32_t>(least);
    }

    if (GeometryCache::NeedsTriangles(parameters.primitive))
    {
        draw->indices =
            m_geometry.TriangleIndices(parameters.primitive, source, buffer.indexSize, count, &draw->count);
        draw->indexSize = sizeof(uint32_t);
    }
    else
    {
        draw->indices = m_geometry.Slice({buffer.data, buffer.size, buffer.revision}, offset,
                                         count * buffer.indexSize, UploadKind::Geometry);
        draw->indexSize = buffer.indexSize;
        draw->count = count;
    }
    return draw->count && draw->indices.buffer != BufferId::None;
}

void Renderer::SetInputs(const DrawState& state, const VertexRange& range, DrawCall* draw)
{
    constexpr uint32_t kNoSlot = kMaxVertexBuffers;
    bool used[kMaxVertexBuffers] = {};
    for (const VertexInput& input : state.vertex.program->inputs)
    {
        const D3DVertexElement* const element = FindElement(state.declaration, input.usage, input.index);
        const uint32_t streamIndex = element ? element->stream : kNoSlot;
        const StreamState* const stream = streamIndex < kMaxVertexBuffers ? FindStream(state, streamIndex) : nullptr;
        const uint32_t format = stream ? VertexFormat(element->type) : 0;
        if (!format)
        {
            m_layout.push_back({input.semantic.c_str(), input.index, kFloat, kNoSlot, 0});
            continue;
        }
        m_layout.push_back({input.semantic.c_str(), input.index, format, streamIndex, element->offset});
        if (used[streamIndex])
            continue;
        used[streamIndex] = true;
        const uint32_t stride = stream->stride;
        const int64_t start = stream->offset + range.first * stride;
        const bool whole = range.count == kWholeSize || !stride;
        const uint64_t size = whole ? kWholeSize : uint64_t{range.count} * stride;
        if (start >= 0 && start < stream->buffer.size)
            draw->vertexBuffers[streamIndex] = {
                m_geometry.Slice(MemoryOf(stream->buffer), static_cast<uint32_t>(start),
                                 static_cast<uint32_t>(std::min<uint64_t>(size, kWholeSize)), UploadKind::Geometry),
                stride};
    }

    // What the declaration doesn't have comes from an empty slot, which reads as zeros with 1 for w.
    const auto empty = static_cast<uint32_t>(std::find(std::begin(used), std::end(used), false) - std::begin(used));
    for (LayoutElement& element : m_layout)
    {
        if (element.stream == kNoSlot)
            element.stream = std::min(empty, kMaxVertexBuffers - 1);
    }
}

void Renderer::SetPatchInputs(const DrawParameters& parameters, DrawCall* draw)
{
    const PatchMesh mesh = m_geometry.Patches(parameters.primitive, parameters.count);
    draw->vertexBuffers[0] = {{mesh.vertices, 0, mesh.verticesPerPatch * parameters.count * kPatchVertexSize},
                              kPatchVertexSize};
    draw->count = mesh.indicesPerPatch * parameters.count;
    draw->indices = {mesh.indices, 0, draw->count * static_cast<uint32_t>(sizeof(uint32_t))};
    draw->indexSize = sizeof(uint32_t);
    m_layout.push_back({"REGISTER", 0, kThreeFloats, 0, 0});
    m_layout.push_back({"REGISTER", 1, kFloat, 0, kPatchSecondOffset});
}

// Streams and elements that the shader reads as raw memory, all from the buffer's own first vertex on.
void Renderer::SetStreams(const DrawState& state, VertexDrawConstants* constants)
{
    const ModelVertexData* const model = ModelOf(state);
    for (const StreamUse& use : state.vertex.program->streams)
    {
        const StreamState* const stream = !model || HasStream(*model, use.stream) ? FindStream(state, use.stream) : nullptr;
        if (!stream)
            continue;
        const BufferSlice slice =
            m_geometry.Slice(MemoryOf(stream->buffer), stream->offset, kWholeSize, UploadKind::Raw);
        if (slice.buffer != BufferId::None)
            m_rawBindings.push_back({use.slot, slice});
    }
    for (const ElementUse& use : state.vertex.program->elements)
    {
        const D3DVertexElement* const element = FindElement(state.declaration, use.usage, use.usageIndex);
        const StreamState* const stream = element ? FindStream(state, element->stream) : nullptr;
        if (!stream || use.place >= kShaderElements)
            continue;
        const BufferSlice slice =
            m_geometry.Slice(MemoryOf(stream->buffer), stream->offset, kWholeSize, UploadKind::Raw);
        if (slice.buffer == BufferId::None)
            continue;
        m_rawBindings.push_back({use.slot, slice});
        uint32_t (&words)[4] = constants->vertexElements[use.place];
        words[0] = element->offset;
        words[1] = stream->stride;
    }
}

void Renderer::AddTextures(const ShaderState& state, Stage stage, uint32_t (&components)[kShaderTextures])
{
    struct Seen
    {
        uint32_t levels;
        bool volume;
    };
    Seen seen[kFetchConstants] = {};
    const auto samplerOf = [&](uint32_t constant) -> const SamplerFetch*
    {
        for (const SamplerFetch& sampler : state.samplers)
        {
            if (sampler.use.constant == constant)
                return &sampler;
        }
        return nullptr;
    };

    for (const TextureFetch& fetched : state.textures)
    {
        const TextureUse& use = fetched.use;
        const D3DTexture& texture = fetched.texture;
        TextureBinding binding{stage, use.view, use.slot, 0, TextureId::None};
        if (const TextureCache::Image image = m_textures.Find(texture, use.view); image.texture != TextureId::None)
        {
            LevelRange levels{image.firstLevel, image.firstLevel + image.levels - 1};
            const SamplerFetch* const sampler = samplerOf(use.constant);
            if (sampler)
                levels = LevelsOf(sampler->fetch, image.firstLevel, image.levels);
            binding.texture = image.texture;
            binding.firstLevel = static_cast<uint8_t>(levels.first - image.firstLevel);
            if (use.constant < kFetchConstants)
                seen[use.constant] = {levels.last - levels.first + 1, use.view == ViewKind::Volume};
            if (fetched.place < kShaderTextures)
                components[fetched.place] = PackComponents(texture.components[0], texture.components[1],
                                                           texture.components[2], texture.components[3]);
            if (fetched.place < kShaderTextures && sampler && use.view == ViewKind::Array)
                components[fetched.place] |= StackBits(sampler->fetch, sampler->use);
        }
        m_textureBindings.push_back(binding);
    }
    for (const auto& [use, fetch] : state.samplers)
    {
        const Seen used = use.constant < kFetchConstants ? seen[use.constant] : Seen{};
        m_samplerBindings.push_back({stage, use.slot, SamplerOf(fetch, use, used.volume, used.levels)});
    }
}

// The part of the targets that the viewport, the scissor test and the screen tiles leave.
Rect Renderer::ScissorOf(const DrawState& state, const BoundTargets& bound) const
{
    Rect scissor{0, 0, static_cast<int32_t>(bound.width), static_cast<int32_t>(bound.height)};
    scissor = Intersect(scissor, ViewportRect(state.viewport));
    if (state.states.scissorTest)
        scissor = Intersect(scissor, {state.scissor.x1, state.scissor.y1, state.scissor.x2, state.scissor.y2});
    if (m_tiles.size() < 2 || (!state.tileMasks[0] && !state.tileMasks[1]) || !m_surfaces.IsTiled(state.targets))
        return scissor;

    Rect kept{INT32_MAX, INT32_MAX, INT32_MIN, INT32_MIN};
    for (size_t i = 0; i < m_tiles.size(); ++i)
    {
        if (!IsDrawnIn(state, i))
            continue;
        kept = {std::min(kept.left, m_tiles[i].x1), std::min(kept.top, m_tiles[i].y1),
                std::max(kept.right, m_tiles[i].x2), std::max(kept.bottom, m_tiles[i].y2)};
    }
    return IsEmpty(kept) ? Rect{} : Intersect(scissor, kept);
}

// The Xbox moves everything it draws by the tile's corner; here only what was made for a tile alone needs that.
void Renderer::MoveToTile(DrawState* state) const
{
    if (!m_surfaces.IsTiled(state->targets))
        return;
    for (size_t i = 0; i < m_tiles.size(); ++i)
    {
        if (!IsDrawnIn(*state, i))
            continue;
        const D3DRect& tile = m_tiles[i];
        state->viewport[0] += static_cast<float>(tile.x1);
        state->viewport[1] += static_cast<float>(tile.y1);
        state->scissor = {state->scissor.x1 + tile.x1, state->scissor.y1 + tile.y1, state->scissor.x2 + tile.x1,
                          state->scissor.y2 + tile.y1};
        return;
    }
}

// The Xbox has pixel centres on whole numbers unless told otherwise. Without its viewport, positions are pixels.
void Renderer::SetViewport(const DrawState& state, const BoundTargets& bound, VertexDrawConstants* constants,
                           DrawCall* draw) const
{
    const bool on = (state.states.viewportTransform & kViewportOn) != 0;
    const float width = std::max(on ? state.viewport[2] : static_cast<float>(bound.width), 1.0f);
    const float height = std::max(on ? state.viewport[3] : static_cast<float>(bound.height), 1.0f);
    const float half = state.states.halfPixelOffset & kHalfPixelOffset ? 0.0f : 1.0f;
    float nearest = on ? state.viewport[4] : 0.0f;
    float farthest = on ? state.viewport[5] : 1.0f;
    constants->depthScale = 1.0f;
    constants->depthOffset = 0.0f;
    if (nearest > farthest)
    {
        std::swap(nearest, farthest);
        constants->depthScale = -1.0f;
        constants->depthOffset = 1.0f;
    }
    if (farthest > nearest)
        constants->depthOffset += DepthBiasOf(state.states) / (farthest - nearest);

    constants->positionScale[0] = on ? 1.0f : 2.0f / width;
    constants->positionScale[1] = on ? 1.0f : -2.0f / height;
    constants->positionOffset[0] = (on ? 0.0f : -1.0f) + half / width;
    constants->positionOffset[1] = (on ? 0.0f : 1.0f) - half / height;
    constants->pixelScale[0] = 2.0f / width;
    constants->pixelScale[1] = 2.0f / height;
    draw->viewport = {on ? state.viewport[0] : 0.0f, on ? state.viewport[1] : 0.0f, width, height, nearest, farthest};
}

void Renderer::Draw(const DrawCommand& command)
{
    DrawState moved;
    if (command.state.inTile)
    {
        moved = command.state;
        MoveToTile(&moved);
    }
    const DrawState& state = command.state.inTile ? moved : command.state;
    const DrawParameters& parameters = command.parameters;
    const Program* const vertex = state.vertex.program;
    const Program* const pixel = state.pixel.program;
    if (!vertex || !parameters.count || parameters.primitive >= std::size(kTopologies) ||
        !kTopologies[parameters.primitive] || (parameters.kind == DrawKind::Tessellated) != vertex->tessellated)
        return;
    const uint32_t alphaFunc = pixel ? AlphaFuncOf(state.states) : kAlphaAlways;
    uint32_t writes = alphaFunc ? WritesOf(state.states, pixel ? pixel->targets : 0) : 0;
    if (!writes && vertex->memory.empty())
        return;

    m_textureBindings.clear();
    m_samplerBindings.clear();
    m_rawBindings.clear();
    m_memoryBindings.clear();
    m_layout.clear();
    const bool exports = SetMemory(state);
    m_allowance.SetRequired(exports);

    DrawCall draw{};
    BoundTargets bound{};
    Rect scissor{};
    if (writes && m_surfaces.Bind(state.targets, writes, &bound))
        scissor = ScissorOf(state, bound);
    if (IsEmpty(scissor))
    {
        if (!exports)
            return;
        bound = {};
        bound.width = 1;
        bound.height = 1;
        writes = 0;
        scissor = {0, 0, 1, 1};
    }

    PipelineState& pipeline = draw.pipeline;
    std::copy(std::begin(bound.colors), std::end(bound.colors), draw.targets);
    std::copy(std::begin(bound.formats), std::end(bound.formats), pipeline.targets);
    draw.depthTarget = bound.depth;
    draw.scissor = scissor;
    pipeline.depthTarget = bound.depthFormat;
    pipeline.samples = std::max(bound.samples, 1u);
    pipeline.topology = static_cast<uint8_t>(kTopologies[parameters.primitive]);
    const bool hasFaces = parameters.primitive != kPointList && parameters.primitive != kRectangleList;
    ApplyStates(state.states, writes, hasFaces, &pipeline);
    ApplyValues(state.states, &draw);

    VertexDrawConstants vertexConstants{};
    PixelDrawConstants pixelConstants{};
    SetViewport(state, bound, &vertexConstants, &draw);

    VertexRange range{parameters.start, parameters.count};
    vertexConstants.baseVertex = static_cast<int32_t>(parameters.start);
    if (parameters.kind == DrawKind::Tessellated)
    {
        vertexConstants.baseVertex = 0;
        SetPatchInputs(parameters, &draw);
        if (draw.indices.buffer == BufferId::None)
            return;
    }
    else
    {
        if (parameters.kind == DrawKind::Indexed)
        {
            vertexConstants.baseVertex = parameters.baseVertex;
            if (!SetIndices(state, parameters, &range, &draw))
                return;
        }
        else if (GeometryCache::NeedsTriangles(parameters.primitive))
        {
            draw.indices = m_geometry.TriangleIndices(parameters.primitive, parameters.count, &draw.count);
            draw.indexSize = sizeof(uint32_t);
            if (draw.indices.buffer == BufferId::None)
                return;
        }
        else
        {
            draw.count = parameters.count;
        }
        SetInputs(state, range, &draw);
    }
    SetStreams(state, &vertexConstants);
    AddTextures(state.vertex, Stage::Vertex, vertexConstants.textureComponents);
    if (pixel)
        AddTextures(state.pixel, Stage::Pixel, pixelConstants.textureComponents);

    // What a vertex shader writes to memory may be needed later, so those draws can't be left out.
    draw.waits = exports;
    pipeline.vertex = m_shaders.Get(*vertex);
    if (pixel && writes)
    {
        pipeline.pixel = m_shaders.Get(*pixel, alphaFunc != kAlphaAlways);
        if (pixel->general)
            draw.generalPixel = m_shaders.Get(*pixel->general, alphaFunc != kAlphaAlways);
    }
    const std::string_view geometry = writes ? GeometryShaderOf(state, parameters.primitive) : std::string_view{};
    if (!geometry.empty())
        pipeline.geometry = m_shaders.Get(geometry);
    if (pipeline.vertex == ShaderId::None || (pixel && writes && pipeline.pixel == ShaderId::None))
        return;
    pipeline.layout = m_shaders.Layout(m_layout, pipeline.vertex);
    if (!m_layout.empty() && pipeline.layout == LayoutId::None)
        return;

    std::copy(std::begin(state.boolConstants), std::end(state.boolConstants), vertexConstants.boolConstants);
    std::copy(std::begin(state.boolConstants), std::end(state.boolConstants), pixelConstants.boolConstants);
    if (state.states.clipping & kClipPlaneOn)
        std::copy(std::begin(state.states.clipPlane), std::end(state.states.clipPlane), vertexConstants.clipPlane);
    vertexConstants.greatestPointSize = state.states.pointSizeMax;
    pixelConstants.alphaReference = state.states.alphaReference;
    pixelConstants.alphaTest = alphaFunc;
    BufferSlice (&vertexSlices)[kConstantSlots] = draw.constants[static_cast<uint32_t>(Stage::Vertex)];
    vertexSlices[0] = UploadConstants(Stage::Vertex, state.vertex);
    vertexSlices[1] = m_backend->Upload(UploadKind::Constants, &vertexConstants, sizeof(vertexConstants));
    if (const ModelVertexData* const model = ModelOf(state))
        vertexSlices[kMaterialBuffer] = m_backend->Upload(UploadKind::Constants, model, sizeof(*model));
    if (pipeline.geometry != ShaderId::None)
        draw.constants[static_cast<uint32_t>(Stage::Geometry)][1] = vertexSlices[1];
    if (pipeline.pixel != ShaderId::None)
    {
        BufferSlice (&pixelSlices)[kConstantSlots] = draw.constants[static_cast<uint32_t>(Stage::Pixel)];
        pixelSlices[0] = UploadConstants(Stage::Pixel, state.pixel);
        pixelSlices[1] = m_backend->Upload(UploadKind::Constants, &pixelConstants, sizeof(pixelConstants));
        if (state.pixel.data && state.pixel.constants)
        {
            MaterialConstants material;
            const uint32_t size = WorkOutMaterial(*static_cast<const MaterialData*>(state.pixel.data),
                                                  state.pixel.constants->values, &material);
            pixelSlices[kMaterialBuffer] = m_backend->Upload(UploadKind::Constants, &material, size);
        }
    }
    draw.textures = m_textureBindings;
    draw.samplers = m_samplerBindings;
    draw.raw = m_rawBindings;
    draw.memory = m_memoryBindings;
    m_backend->Draw(draw);
    ++m_drawsSinceSubmit;
}

void Renderer::BeginTiles(const TargetStates& targets, std::span<const D3DRect> tiles)
{
    m_tiles.assign(tiles.begin(), tiles.end());
    int32_t width = 0;
    int32_t height = 0;
    for (const D3DRect& tile : tiles)
    {
        width = std::max(width, tile.x2);
        height = std::max(height, tile.y2);
    }
    m_surfaces.SetFrameSize(targets, static_cast<uint32_t>(width), static_cast<uint32_t>(height));
}

void Renderer::Submit()
{
    if (m_drawsSinceSubmit < kDrawsPerSubmit)
        return;
    m_backend->Submit();
    DropUploads();
}

void Renderer::BeginHidden(uint32_t milliseconds)
{
    m_isHidden = true;
    m_allowance.Set(milliseconds);
}

uint32_t Renderer::EndHidden()
{
    m_isHidden = false;
    m_allowance.Set(0);
    return m_allowance.TakeLeftOut();
}

// What isn't used gets older by time, or it would go within moments at a high frame rate.
void Renderer::EndFrame()
{
    DropUploads();
    const int64_t now = platform::QueryCounter();
    const bool ages = (now - m_agedAt) * kAgesPerSecond >= platform::QueryFrequency();
    if (ages)
        m_agedAt = now;
    m_textures.EndFrame(ages);
    m_surfaces.EndFrame(ages);
    m_geometry.EndFrame(ages);
}

int32_t Renderer::CountFrame()
{
    const int64_t frequency = platform::QueryFrequency();
    const int64_t now = platform::QueryCounter();
    const int64_t passed = now - m_countedFrom;
    ++m_countedFrames;
    if (passed * kCountsPerSecond >= frequency)
    {
        m_frameRate = static_cast<int32_t>((m_countedFrames * frequency + passed / 2) / passed);
        m_countedFrom = now;
        m_countedFrames = 0;
    }
    return m_frameRate;
}

bool Renderer::SkipHidden()
{
    if (!m_isHidden)
        return false;
    m_backend->Submit();
    EndFrame();
    return true;
}

void Renderer::Swap(const D3DTexture& frontBuffer, uint32_t syncInterval)
{
    uint32_t width = 0;
    uint32_t height = 0;
    platform::GameWindowSize(&width, &height);
    uint32_t shownWidth = 0;
    uint32_t shownHeight = 0;
    m_backend->BackBufferSize(&shownWidth, &shownHeight);
    if (width && height && (width != shownWidth || height != shownHeight))
    {
        m_backend->Resize(width, height);
        DropUploads();
    }
    const TextureCache::Image image = m_textures.Find(frontBuffer, ViewKind::Flat);
    const int32_t frameRate = CountFrame();
    m_surfaces.Show(image.texture, frontBuffer.width, frontBuffer.height, m_ramp, m_rampVersion,
                    platform::ShowsFrameRate() ? frameRate : -1);
    m_backend->Present(syncInterval);
    EndFrame();
}

void Renderer::SetGammaRamp(const GammaRamp& ramp)
{
    for (uint32_t i = 0; i < 256; ++i)
    {
        m_ramp[i][0] = ramp.red[i];
        m_ramp[i][1] = ramp.green[i];
        m_ramp[i][2] = ramp.blue[i];
    }
    ++m_rampVersion;
}

void Renderer::Forget()
{
    std::vector<std::pair<uint32_t, uint32_t>> blocks;
    {
        FreedMemory& freed = Freed();
        const std::lock_guard lock(freed.mutex);
        blocks.swap(freed.blocks);
    }
    for (const auto& [address, size] : blocks)
    {
        m_textures.Forget(address, size);
        m_geometry.Forget(address, size);
    }
}

std::unique_ptr<Backend> MakeBackend(void* window, uint32_t width, uint32_t height)
{
    using Create = std::unique_ptr<Backend> (*)(void*, uint32_t, uint32_t, std::string*);
    struct Choice
    {
        const char* name;
        Create create;
    };
    Choice choices[] = {{"Direct3D 12: ", CreateD3D12Backend}, {"Direct3D 11: ", CreateD3D11Backend}};
    if (platform::HasArgument("-d3d11"))
        std::swap(choices[0], choices[1]);
    std::string reasons = "Neither version of Direct3D could be started.\n";
    for (const Choice& choice : choices)
    {
        std::string why;
        if (std::unique_ptr<Backend> backend = choice.create(window, width, height, &why))
            return MakeThreadedBackend(std::move(backend));
        reasons += '\n';
        reasons += choice.name + why;
    }
    platform::FailWithMessage(reasons.c_str());
}

// Never destroyed: the game's threads and the window's can outlast main.
struct Global
{
    std::mutex mutex;
    Renderer* renderer = nullptr;
};

Global& TheRenderer()
{
    static Global* const global = new Global;
    return *global;
}

// The renderer while a call is made to it, with what was freed since the last one forgotten.
class Use
{
public:
    Use() : m_lock(TheRenderer().mutex)
    {
        if (TheRenderer().renderer)
            TheRenderer().renderer->Forget();
    }

    explicit operator bool() const { return TheRenderer().renderer != nullptr; }
    Renderer* operator->() const { return TheRenderer().renderer; }

private:
    std::lock_guard<std::mutex> m_lock;
};
} // namespace

void Start()
{
    Global& global = TheRenderer();
    const std::lock_guard lock(global.mutex);
    if (global.renderer)
        return;
    void* const window = platform::OpenGameWindow(kTitle, kWindowWidth, kWindowHeight);
    if (!window)
        platform::FailWithMessage("The game's window couldn't be opened.");
    uint32_t width = 0;
    uint32_t height = 0;
    platform::GameWindowSize(&width, &height);
    global.renderer = new Renderer(MakeBackend(window, width ? width : kWindowWidth, height ? height : kWindowHeight));
    platform::low_heap::SetFreeObserver(NoteFree);
}

void Draw(const DrawCommand& command)
{
    if (const Use use; use)
        use->Draw(command);
}

void Clear(const ClearCommand& command)
{
    if (const Use use; use)
        use->Clear(command);
}

void Resolve(const ResolveCommand& command)
{
    if (const Use use; use)
        use->Resolve(command);
}

void BeginTiles(const TargetStates& targets, std::span<const D3DRect> tiles)
{
    if (const Use use; use)
        use->BeginTiles(targets, tiles);
}

void EndTiles()
{
    if (const Use use; use)
        use->EndTiles();
}

void Submit()
{
    if (const Use use; use)
        use->Submit();
}

void Finish()
{
    if (const Use use; use)
        use->Finish();
}

uint32_t TakeDrawsLeftOut()
{
    const Use use;
    return use ? use->TakeDrawsLeftOut() : 0;
}

void BeginHidden(uint32_t milliseconds)
{
    if (const Use use; use)
        use->BeginHidden(milliseconds);
}

uint32_t EndHidden()
{
    const Use use;
    return use ? use->EndHidden() : 0;
}

void HoldFrameRate()
{
    g_heldFrames = kHeldFrames;
}

// The display does the waiting when its rate is a multiple of 60 Hz, else the clock does.
void Swap(const D3DTexture& frontBuffer, uint32_t interval)
{
    static int64_t next = 0;
    if (const Use use; use && use->SkipHidden())
        return;
    if (g_heldFrames > 0)
    {
        --g_heldFrames;
        interval = std::max(interval, kHeldInterval);
    }
    uint32_t syncInterval = 0;
    if (interval)
    {
        const uint32_t rate = platform::DisplayRefreshRate();
        const uint32_t multiple = (rate + 1) / kBaseRate; // 59 Hz is what 59.94 is called
        syncInterval = interval * multiple;
        if (!multiple || (rate + 1) % kBaseRate > 2 || syncInterval > kMostSyncIntervals)
        {
            const int64_t now = platform::QueryCounter();
            const int64_t frame = platform::QueryFrequency() * interval / kBaseRate;
            next = next + frame < now ? now : next + frame;
            platform::WaitUntilCounter(next);
            syncInterval = 1;
        }
    }
    if (const Use use; use)
        use->Swap(frontBuffer, syncInterval);
}

void SetGammaRamp(const GammaRamp& ramp)
{
    if (const Use use; use)
        use->SetGammaRamp(ramp);
}

void ReadBackTexture(const D3DTexture& texture, uint32_t slice, uint32_t level, bool recent)
{
    if (const Use use; use)
        use->Textures().ReadBack(texture, slice, level, recent);
}

void TextureWritten(const D3DTexture& texture, uint32_t slice, uint32_t level)
{
    if (const Use use; use)
        use->Textures().Written(texture, slice, level);
}

void NoteExport(const void* data, uint32_t size)
{
    if (const Use use; use)
        use->Geometry().NoteExport(static_cast<const uint8_t*>(data), size);
}

void RequestExport(const void* data)
{
    if (const Use use; use)
        use->Geometry().RequestExport(static_cast<const uint8_t*>(data));
}

void ReadBackExport(const void* data)
{
    if (const Use use; use)
        use->Geometry().ReadBackExport(static_cast<const uint8_t*>(data));
}
} // namespace render
