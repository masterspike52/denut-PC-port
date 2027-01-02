#include "render/renderer.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "assets/asset_data.h"
#include "platform/low_address.h"
#include "platform/low_heap.h"
#include "platform/platform.h"
#include "platform/window.h"
#include "render/backend.h"
#include "render/copy_allowance.h"
#include "render/draw_constants.h"
#include "render/draw_queue.h"
#include "render/formats.h"
#include "render/geometry_cache.h"
#include "render/helpers.h"
#include "render/kept_models.h"
#include "render/material.h"
#include "render/model_vertex.h"
#include "render/picture_rate.h"
#include "render/quality.h"
#include "render/ray_passes.h"
#include "render/ray_scene.h"
#include "render/ray_surface.h"
#include "render/render_states.h"
#include "render/scene_effects.h"
#include "render/shader_code.h"
#include "render/shader_library.h"
#include "render/shader_resources.h"
#include "render/sharing.h"
#include "render/shine.h"
#include "render/surfaces.h"
#include "render/texture_cache.h"
#include "render/texture_memory.h"
#include "render/threaded_backend.h"
#include "render/work_clock.h"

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
constexpr uint32_t kBaseRate = 60; // the frame rate a swap interval of 1 stands for
constexpr uint32_t kMostSyncIntervals = 4;
constexpr int64_t kAgesPerSecond = 30;
constexpr int64_t kCountsPerSecond = 2; // how often the shown frame rate changes
constexpr uint32_t kAlphaGreater = 4;
constexpr uint32_t kAlphaBounds = 5; // of a D3DCMPFUNC, whether less and greater pass
constexpr uint8_t kCompareAlways = 8; // a D3D11_COMPARISON_FUNC
constexpr uint32_t kDrawsPerSubmit = 256;
constexpr uint32_t kModelsPerDraw = 8; // kept ones, that are as much as another draw
constexpr uint32_t kMostDrawThreads = 4; // that put a command buffer's draws together
constexpr size_t kSmallestForgotten = 256; // the alignment of the smallest things the GPU has copies of
constexpr uint32_t kViewportOn = 0x3F;     // the scales and offsets, which the game sets all at once
constexpr uint32_t kClipPlaneOn = 1;
constexpr uint32_t kHalfPixelOffset = 1;
constexpr uint32_t kFloat = 41;       // DXGI_FORMAT_R32_FLOAT
constexpr uint32_t kThreeFloats = 6;  // DXGI_FORMAT_R32G32B32_FLOAT
constexpr uint32_t kWholeSize = UINT32_MAX;
constexpr uint32_t kBoneStream = 10; // of the models' vertex shaders, after the vertices and the shapes
constexpr uint32_t kNearShadows = 13; // the slot of the first shadow map in the models' pixel shaders
constexpr uint8_t kRayPictureSlot = 12;
constexpr uint32_t kModelRegisters = 123; // the models' vertex shaders read some up to the world matrix's last row
// By D3DPRIMITIVETYPE. A rectangle is a strip, as D3DDevice_DrawVerticesUP adds its fourth corner.
constexpr uint32_t kTopologies[] = {0, 1, 2, 3, 4, 4, 5, 0, 5, 0, 0, 0, 0, 4, 4, 0, 0, 4, 4};

std::atomic<bool> g_showsPicturesBetween{false};
std::atomic<bool> g_tracesRays{false};
std::atomic<uint32_t> g_picturesAhead{0};

struct FreedBlock
{
    uint32_t address;
    uint32_t size;
    uint64_t lastJob; // that could draw with it
    bool isKept;      // by the heap until then
};

struct MemoryNotes
{
    std::mutex mutex;
    std::deque<FreedBlock> freed;
    std::set<uint32_t> readBack; // where the game has waited once for something of the GPU's to come
};

MemoryNotes& Notes()
{
    static MemoryNotes* const notes = new MemoryNotes;
    return *notes;
}

uint32_t AddressOf(const void* data)
{
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(data));
}

bool NoteFree(const void* block, size_t size)
{
    if (size < kSmallestForgotten)
        return false;
    const uint32_t address = AddressOf(block);
    MemoryNotes& notes = Notes();
    const std::lock_guard lock(notes.mutex);
    const uint64_t lastJob = LastJob();
    const bool isKept = DoneJobs() < lastJob;
    notes.freed.push_back({address, static_cast<uint32_t>(size), lastJob, isKept});
    for (auto read = notes.readBack.lower_bound(address); read != notes.readBack.end() && *read - address < size;)
        read = notes.readBack.erase(read);
    return isKept;
}

// Whether the game asks for the first time for what the GPU put there. After that it does with what has come so far.
bool IsFirstReadBack(const void* data)
{
    MemoryNotes& notes = Notes();
    const std::lock_guard lock(notes.mutex);
    return notes.readBack.insert(AddressOf(data)).second;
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

using TileMasks = uint32_t[2];

bool IsDrawnIn(const TileMasks& masks, size_t tile)
{
    const uint32_t bits = 3u << (2 * tile);
    return (!masks[0] || (masks[0] & bits)) && (!masks[1] || (masks[1] & bits));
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

// How many registers, from the first, a model's vertex shader reads. It says all of them itself, as it picks them by
// the model's numbers.
uint32_t RegistersOf(const ModelVertexData& model)
{
    if (model.batched)
        return kFloatRegisters;
    uint32_t end = std::max(kModelRegisters, model.clipRow + 4);
    if (model.shapes)
        end = std::max(end, model.shapeWeights + (model.shapes + 3) / 4);
    if (model.push != kNoModelNumber)
        end = std::max(end, model.push + 1);
    for (const ModelOutputData& output : model.outputs)
    {
        if (output.kind == ModelOutputKind::Shadowed)
            end = std::max(end, output.index + 4);
        for (const uint32_t places : output.places)
        {
            const uint32_t row = places >> 8;
            if (row != kNoModelNumber)
                end = std::max(end, row + 3);
        }
    }
    return std::min(end, kFloatRegisters);
}

// Points whose vertex shader makes a square of each: an instance of four corners that all get the one vertex.
void MakeSquares(DrawCall* draw)
{
    draw->instances = draw->count;
    draw->count = 4;
    draw->pipeline.instanced = 1;
    draw->pipeline.topology = static_cast<uint8_t>(kTopologies[kTriangleStrip]);
}

// Whether a draw over its whole viewport gives each pixel of a depth, which is as large as the texture, its value.
bool CoversDepth(const DrawCall& draw, const BoundTargets& bound, const D3DTexture& texture)
{
    const PipelineState& pipeline = draw.pipeline;
    const auto width = static_cast<int32_t>(bound.width);
    const auto height = static_cast<int32_t>(bound.height);
    const Viewport& view = draw.viewport;
    const Rect& scissor = draw.scissor;
    return bound.depth != TextureId::None && pipeline.depthEnable && pipeline.depthWrite &&
           pipeline.depthFunc == kCompareAlways && bound.width == texture.width && bound.height == texture.height &&
           view.x == 0.0f && view.y == 0.0f && view.width == static_cast<float>(width) &&
           view.height == static_cast<float>(height) && view.minZ == 0.0f && view.maxZ == 1.0f && scissor.left <= 0 &&
           scissor.top <= 0 && scissor.right >= width && scissor.bottom >= height;
}

// What draws are put together from.
struct Caches
{
    explicit Caches(Backend& backend)
        : shaders(backend, sharing), textures(backend, allowance, sharing), geometry(backend, allowance, sharing),
          surfaces(backend, allowance, shaders, textures), effects(backend, shaders, surfaces),
          models(backend, sharing, allowance, shaders, textures, geometry), rayScene(backend, models, geometry),
          rays(backend, shaders, surfaces)
    {
    }

    void EndSharing()
    {
        sharing.isOn = false;
        shaders.EndSharing();
        textures.EndSharing();
        geometry.EndSharing();
    }

    Sharing sharing;
    CopyAllowance allowance;
    ShaderObjects shaders;
    TextureCache textures;
    GeometryCache geometry;
    Surfaces surfaces;
    SceneEffects effects;
    ModelObjects models;
    RayScene rayScene;
    RayPasses rays;
    std::vector<D3DRect> tiles;
    ShineNotes shine;
};

// Puts draws together and gives them to its sink. While the caches are shared, several can do so at once.
class DrawMaker
{
public:
    // shineList is for the draws that ShineNotes says to do again, or null when the backend has no lists.
    DrawMaker(Caches& caches, DrawSink& sink, std::unique_ptr<DrawList> shineList)
        : m_sink(sink), m_sharing(caches.sharing), m_allowance(caches.allowance), m_shaders(caches.shaders),
          m_textures(caches.textures), m_geometry(caches.geometry), m_surfaces(caches.surfaces), m_kept(caches.models),
          m_tiles(caches.tiles), m_rays(caches.rays), m_shine(caches.shine), m_shineList(std::move(shineList))
    {
    }

    // targets are the draw's own, or null for them to be bound here, which can't be while the caches are shared.
    void Draw(const DrawCommand& command, const RunState& run, const BoundTargets* targets);

    // Of all the draws since the last DropUploads.
    uint32_t DrawCount() const { return m_drawCount; }
    void DropUploads();

    uint32_t TakeWrites() { return std::exchange(m_writes, 0); } // what the draws since the last time can change
    std::unique_ptr<DrawPart> TakeShine() // null without any
    {
        return std::exchange(m_hasShine, false) ? m_shineList->Take() : nullptr;
    }
    RayLights& Lights() { return m_lights; } // of the draws for the rays' depths, until they're cleared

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

    // One of a draw's smaller constant buffers, which the next draws use too while theirs would be the same.
    struct RepeatedConstants
    {
        uint32_t size = 0;
        BufferSlice slice{};
        alignas(16) uint8_t bytes[sizeof(MaterialConstants)];
    };
    static_assert(sizeof(RepeatedConstants::bytes) >= sizeof(VertexDrawConstants) &&
                  sizeof(RepeatedConstants::bytes) >= sizeof(PixelDrawConstants) &&
                  sizeof(RepeatedConstants::bytes) >= sizeof(ModelVertexData));

    // What the material was last worked out from.
    struct WorkedOutFrom
    {
        const void* data = nullptr;
        uint64_t version = 0;
    };

    bool SetMemory(const Program& vertex, const ConstantBlock* constants);
    void SetInputs(const DrawState& state, const VertexRange& range);
    void SetPatchInputs(const DrawParameters& parameters, DrawCall* draw);
    void SetStreams(const DrawState& state, VertexDrawConstants* constants);
    bool SetGeometry(const DrawState& state, const DrawParameters& parameters, VertexDrawConstants* constants,
                     DrawCall* draw);
    void AddTextures(const ShaderState& state, Stage stage, uint32_t (&stacks)[kShaderTextures]);
    bool AddSampledTextures(const ShaderState& state, const Program& ofSamples); // for Program::ofSamples
    void AddModels(const DrawCommand& command, bool isBare, PixelDrawConstants* pixelConstants);
    bool AddCut(const KeptDraw& kept, PixelDrawConstants* pixelConstants, ModelDraw* draw);
    void DrawInDepths(DrawCall* draw) const;
    void AddRayPicture(const DrawCall& draw, PixelDrawConstants* pixelConstants);
    float GlowingOf(const DrawCall& draw, const DrawState& state, uint32_t alphaTest) const;
    void NoteShine(const DrawCommand& command, const DrawCall& draw);
    bool IsBare(const DrawCall& draw) const;
    BufferSlice UploadBare(const MaterialData& material, const MaterialConstants& values, uint32_t size);
    bool SetIndices(const DrawState& state, const DrawParameters& parameters, VertexRange* range, DrawCall* draw);
    bool ReadsChangingVertices(const DrawState& state) const;
    void SetViewport(const DrawState& state, const BoundTargets& bound, VertexDrawConstants* constants,
                     DrawCall* draw) const;
    Rect ScissorOf(const DrawState& state, const TileMasks& masks, const BoundTargets& bound) const;
    void MoveToTile(const TileMasks& masks, DrawState* state) const;
    BufferSlice UploadConstants(Stage stage, const ShaderState& state, const ConstantBlock* block);
    BufferSlice UploadRepeated(RepeatedConstants& last, const void* data, uint32_t size);
    BufferSlice UploadMaterial(const MaterialData& data, const ConstantBlock& constants);

    DrawSink& m_sink;
    const Sharing& m_sharing;
    CopyAllowance& m_allowance;
    ShaderObjects& m_shaders;
    TextureCache& m_textures;
    GeometryCache& m_geometry;
    Surfaces& m_surfaces;
    ModelObjects& m_kept;
    const std::vector<D3DRect>& m_tiles;
    const RayPasses& m_rays;
    RayLights m_lights;
    const ShineNotes& m_shine;
    std::unique_ptr<DrawList> m_shineList;
    bool m_hasShine = false;
    UploadedConstants m_constants[kStageCount];
    RepeatedConstants m_vertexDraw;
    RepeatedConstants m_pixelDraw;
    RepeatedConstants m_model;
    RepeatedConstants m_material;
    RepeatedConstants m_bareMaterial;
    RepeatedConstants m_shineMaterial;
    WorkedOutFrom m_materialFrom;
    uint32_t m_drawCount = 0;
    uint32_t m_writes = 0;

    // Of the draw being put together; kept for their memory.
    std::vector<TextureBinding> m_textureBindings;
    std::vector<TextureFetch> m_unsampled;
    std::vector<SamplerBinding> m_samplerBindings;
    std::vector<VertexBufferBinding> m_vertexBuffers;
    std::vector<RawBinding> m_rawBindings;
    std::vector<RawBinding> m_memoryBindings;
    std::vector<LayoutElement> m_layout;
    std::vector<ModelDraw> m_models;
    std::vector<ModelDraw> m_shinyModels; // those of them that are, with their ShineMaterials
};

class Renderer
{
public:
    explicit Renderer(std::unique_ptr<Backend> backend)
        : m_backend(std::move(backend)), m_caches(*m_backend),
          m_maker(m_caches, *m_backend, m_backend->CreateDrawList(m_caches.sharing.mutex)),
          m_helpers(std::clamp(std::thread::hardware_concurrency() / 2, 1u, kMostDrawThreads) - 1)
    {
        for (uint32_t i = 0; i < 256; ++i)
            std::fill_n(m_ramp[i], 4, static_cast<uint16_t>(i * 257));
        // It stands in for all the materials' own until those are there, so it goes before everything.
        const Program& general = *FindProgram("model");
        for (const bool isTested : {false, true})
            m_backend->HurryPixelShader(general.Code(m_backend->TakesCode(), isTested), true);
        OpenMaterials(m_backend->TakesCode());
        uint32_t firstCount = 0;
        const std::vector<std::span<const uint8_t>> pixels = AllPixelShaders(m_backend->TakesCode(), &firstCount);
        m_backend->WarmPixelShaders(m_caches.shaders.Get("model_vertex"), pixels, firstCount);
        WarmMemoryShaders();
        SetKeepsModels(m_backend->KeepsModels());
        g_showsPicturesBetween = m_backend->ShowsPicturesBetween();
        g_tracesRays = m_backend->TracesRays();
        for (uint32_t i = 0; i < m_helpers.WorkerCount(); ++i)
        {
            std::unique_ptr<DrawList> list = m_backend->CreateDrawList(m_caches.sharing.mutex);
            if (!list)
                break;
            m_workers.push_back(std::make_unique<Worker>(m_caches, std::move(list),
                                                         m_backend->CreateDrawList(m_caches.sharing.mutex)));
        }
    }

    void Draw(const DrawCommand& command, const RunState& run) { m_maker.Draw(command, run, nullptr); }
    void DrawParts(uint32_t count, const TargetStates& targets, const PartDraws& draws);
    void Clear(const ClearCommand& command)
    {
        if (!IsForDepths())
            m_caches.surfaces.Clear(command);
    }
    void Resolve(const ResolveCommand& command)
    {
        if (!IsForDepths())
            m_caches.surfaces.Resolve(command);
    }
    void BeginRayDepths(const RayPassCommand& command);
    void NoteRays(std::span<const RayNote> notes)
    {
        if (IsForDepths())
            m_caches.rayScene.Note(notes);
    }
    void TraceRays();
    void Occlude(const ScenePassCommand& command) { m_caches.effects.Occlude(command); }
    void MirrorInWater(const RayWaterCommand& command) { m_caches.rays.MirrorInWater(command); }
    void AddSunbeams(const TargetStates& targets) { m_caches.rays.AddSunbeams(targets); }
    void ShowRays(const TargetStates& targets) { m_caches.rays.Show(targets); }
    void BeginReflections(const TargetStates& targets, bool isOfGlass)
    {
        DropShine();
        m_caches.effects.BeginReflections(targets, isOfGlass, &m_caches.shine);
    }
    void Reflect(const ScenePassCommand& command);
    void SmoothEdges(const SmoothEdgesCommand& command) { m_caches.effects.SmoothEdges(command); }
    void BeginTiles(const TargetStates& targets, std::span<const D3DRect> tiles);
    void EndTiles() { m_caches.tiles.clear(); }
    void Submit();
    void Finish() { m_backend->WaitIdle(); }
    uint32_t TakeDrawsLeftOut() { return m_backend->TakeDrawsLeftOut(); }
    void BeginHidden(uint32_t milliseconds);
    uint32_t EndHidden();
    void BeginPicture(int64_t time);
    bool SkipHidden(); // ends the frame without showing it, if it's one of those
    void Swap(const D3DTexture& frontBuffer, uint32_t syncInterval, int64_t showAt);
    void SetGammaRamp(const GammaRamp& ramp);
    void HurryPixelShaders(const Program& program)
    {
        m_backend->HurryPixelShader(program.Code(m_backend->TakesCode(), false), true);
        m_backend->HurryPixelShader(program.Code(m_backend->TakesCode(), true), false);
    }
    void SetLoads(bool loads) { m_backend->SetLoads(loads); }

    void Forget(); // what was freed, once nothing is to be drawn with it anymore
    TextureCache& Textures() { return m_caches.textures; }
    GeometryCache& Geometry() { return m_caches.geometry; }
    ModelObjects& Models() { return m_caches.models; }

private:
    struct Worker
    {
        Worker(Caches& caches, std::unique_ptr<DrawList> drawList, std::unique_ptr<DrawList> shineList)
            : list(std::move(drawList)), maker(caches, *list, std::move(shineList))
        {
        }

        std::unique_ptr<DrawList> list;
        DrawMaker maker;
    };

    bool IsForDepths() const { return m_caches.rays.Depths().texture != TextureId::None; }
    void WarmMemoryShaders();
    void DropUploads();
    void DropShine(); // what was noted of it
    void EndFrame();
    const FrameTimes& CountFrame();

    std::unique_ptr<Backend> m_backend;
    Caches m_caches;
    DrawMaker m_maker; // for draws that are put together one by one
    Helpers m_helpers;
    std::vector<std::unique_ptr<Worker>> m_workers; // none when the backend has no draw lists
    std::vector<FreedBlock> m_freed; // while Forget goes through them
    bool m_isHidden = false;
    bool m_isInPicture = false;
    uint16_t m_ramp[256][4];
    uint32_t m_rampVersion = 1;
    int64_t m_agedAt = 0;
    int64_t m_countedFrom = 0;
    int64_t m_countedFrames = 0;
    uint64_t m_countedPictures = 0;
    FrameTimes m_frameTimes;
};

void DrawMaker::DropUploads()
{
    for (UploadedConstants& constants : m_constants)
        constants = {};
    for (RepeatedConstants* const constants :
         {&m_vertexDraw, &m_pixelDraw, &m_model, &m_material, &m_bareMaterial, &m_shineMaterial})
        constants->size = 0;
    m_drawCount = 0;
}

BufferSlice DrawMaker::UploadRepeated(RepeatedConstants& last, const void* data, uint32_t size)
{
    if (last.size == size && !std::memcmp(last.bytes, data, size))
        return last.slice;
    last.slice = m_sink.Upload(UploadKind::Constants, data, size);
    last.size = last.slice.buffer == BufferId::None ? 0 : size;
    std::memcpy(last.bytes, data, size);
    return last.slice;
}

// A material stays where it is until its model goes, so the same values are only worked out once in a row.
BufferSlice DrawMaker::UploadMaterial(const MaterialData& data, const ConstantBlock& constants)
{
    if (!m_material.size || m_materialFrom.data != &data || m_materialFrom.version != constants.version)
    {
        MaterialConstants material;
        const uint32_t size = WorkOutMaterial(data, constants.values, &material);
        UploadRepeated(m_material, &material, size);
        m_materialFrom = {&data, constants.version};
    }
    return m_material.slice;
}

BufferSlice DrawMaker::UploadConstants(Stage stage, const ShaderState& state, const ConstantBlock* block)
{
    uint32_t count = state.program->floatConstants;
    if (!block || !count)
        return {};
    if (stage == Stage::Vertex && state.data)
        count = std::min(count, RegistersOf(*static_cast<const ModelVertexData*>(state.data)));
    UploadedConstants& last = m_constants[static_cast<uint32_t>(stage)];
    if (last.version != block->version || last.count < count)
        last = {block->version, count,
                m_sink.Upload(UploadKind::Constants, block->values,
                              count * static_cast<uint32_t>(sizeof(block->values[0])))};
    return last.slice;
}

// Export streams have the address in the first word of the constant, in units of four bytes.
bool DrawMaker::SetMemory(const Program& vertex, const ConstantBlock* constants)
{
    if (!constants)
        return false;
    for (const MemoryUse& use : vertex.memory)
    {
        uint32_t address;
        std::memcpy(&address, constants->values[use.constant], sizeof(address));
        const BufferSlice slice = m_geometry.Export(address << 2);
        if (slice.buffer != BufferId::None)
            m_memoryBindings.push_back({use.slot, slice});
    }
    return !m_memoryBindings.empty();
}

bool DrawMaker::ReadsChangingVertices(const DrawState& state) const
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
bool DrawMaker::SetIndices(const DrawState& state, const DrawParameters& parameters, VertexRange* range, DrawCall* draw)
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
    const bool readsVertices = ReadsChangingVertices(state);
    if (buffer.revision && (readsVertices || GeometryCache::NeedsTriangles(parameters.primitive)))
        assets::AssetData_Keep(source);
    if (readsVertices)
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
        draw->indices = GeometryCache::TriangleIndices(m_sink, parameters.primitive, source, buffer.indexSize, count,
                                                       &draw->count);
        draw->indexSize = sizeof(uint32_t);
    }
    else
    {
        draw->indices = m_geometry.Slice(m_sink, {buffer.data, buffer.size, buffer.revision}, offset,
                                         count * buffer.indexSize, UploadKind::Geometry);
        draw->indexSize = buffer.indexSize;
        draw->count = count;
    }
    return draw->count && draw->indices.buffer != BufferId::None;
}

void DrawMaker::SetInputs(const DrawState& state, const VertexRange& range)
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
            m_vertexBuffers.push_back(
                {streamIndex,
                 m_geometry.Slice(m_sink, MemoryOf(stream->buffer), static_cast<uint32_t>(start),
                                  static_cast<uint32_t>(std::min<uint64_t>(size, kWholeSize)), UploadKind::Geometry),
                 stride});
    }

    // What the declaration doesn't have comes from an empty slot, which reads as zeros with 1 for w.
    const auto empty = static_cast<uint32_t>(std::find(std::begin(used), std::end(used), false) - std::begin(used));
    for (LayoutElement& element : m_layout)
    {
        if (element.stream == kNoSlot)
            element.stream = std::min(empty, kMaxVertexBuffers - 1);
    }
}

void DrawMaker::SetPatchInputs(const DrawParameters& parameters, DrawCall* draw)
{
    const PatchMesh mesh = m_geometry.Patches(parameters.primitive, parameters.count);
    m_vertexBuffers.push_back(
        {0, {mesh.vertices, 0, mesh.verticesPerPatch * parameters.count * kPatchVertexSize}, kPatchVertexSize});
    draw->count = mesh.indicesPerPatch * parameters.count;
    draw->indices = {mesh.indices, 0, draw->count * static_cast<uint32_t>(sizeof(uint32_t))};
    draw->indexSize = sizeof(uint32_t);
    m_layout.push_back({"REGISTER", 0, kThreeFloats, 0, 0});
    m_layout.push_back({"REGISTER", 1, kFloat, 0, kPatchSecondOffset});
}

// Streams and elements that the shader reads as raw memory, all from the buffer's own first vertex on.
void DrawMaker::SetStreams(const DrawState& state, VertexDrawConstants* constants)
{
    const ModelVertexData* const model = ModelOf(state);
    for (const StreamUse& use : state.vertex.program->streams)
    {
        const StreamState* const stream = !model || HasStream(*model, use.stream) ? FindStream(state, use.stream) : nullptr;
        if (!stream)
            continue;
        const BufferSlice slice =
            m_geometry.Slice(m_sink, MemoryOf(stream->buffer), stream->offset, kWholeSize, UploadKind::Raw);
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
            m_geometry.Slice(m_sink, MemoryOf(stream->buffer), stream->offset, kWholeSize, UploadKind::Raw);
        if (slice.buffer == BufferId::None)
            continue;
        m_rawBindings.push_back({use.slot, slice});
        uint32_t (&words)[4] = constants->vertexElements[use.place];
        words[0] = element->offset;
        words[1] = stream->stride;
    }
}

void DrawMaker::AddTextures(const ShaderState& state, Stage stage, uint32_t (&stacks)[kShaderTextures])
{
    render::AddTextures(m_textures, state.textures, state.samplers, stage, false, stacks, &m_textureBindings,
                        &m_samplerBindings);
}

// Whether the surfaces still have, with several samples, all that the shader of samples reads of them. m_unsampled gets
// the other textures.
bool DrawMaker::AddSampledTextures(const ShaderState& state, const Program& ofSamples)
{
    m_unsampled.clear();
    for (const TextureFetch& fetched : state.textures)
    {
        const auto isIts = [&](const TextureUse& use) { return use.slot == fetched.use.slot; };
        const auto use = std::ranges::find_if(ofSamples.textures, isIts);
        if (use == ofSamples.textures.end() ||
            (use->view != ViewKind::Multisample && use->view != ViewKind::StencilMultisample))
        {
            m_unsampled.push_back(fetched);
            continue;
        }
        const Loan loan = m_textures.LoanOf(fetched.texture);
        const bool hasWords = loan.kind == LoanKind::Words;
        if (loan.surface == TextureId::None || loan.samples < 2 || hasWords != (use->view == ViewKind::StencilMultisample))
        {
            m_textureBindings.clear();
            return false;
        }
        m_textureBindings.push_back({Stage::Pixel, use->view, use->slot, 0, loan.surface});
    }
    return true;
}

// Many of a command's models have their place in common, or their bones, and those go up once.
void DrawMaker::AddModels(const DrawCommand& command, bool isBare, PixelDrawConstants* pixelConstants)
{
    constexpr uint32_t kRowBytes = 4 * sizeof(float);
    const float (*lastPlace)[4] = nullptr;
    BufferSlice place{};
    const StreamState* lastBones = nullptr;
    BufferSlice bones{};
    BufferSlice pixelDraw{}; // the same for all but those with stacks of pictures, and the ones right after them
    bool hadStacks = false;
    m_models.clear();
    m_shinyModels.clear();
    const bool isForDepths = m_rays.Depths().texture != TextureId::None;
    const bool isCut = isForDepths && pixelConstants->alphaTest != kAlphaAlways;
    for (const KeptDraw& kept : std::span(command.models, command.modelCount))
    {
        const KeptModel& model = *kept.model;
        const ModelId id = m_kept.Get(*kept.model);
        if (id == ModelId::None)
            continue;
        if (kept.place != lastPlace)
        {
            lastPlace = kept.place;
            place = m_sink.Upload(UploadKind::Constants, kept.place, kept.placeRows * kRowBytes);
        }
        if (kept.bones && kept.bones != lastBones)
        {
            lastBones = kept.bones;
            bones = m_geometry.Slice(m_sink, MemoryOf(lastBones->buffer), lastBones->offset, kWholeSize, UploadKind::Raw);
        }
        if (place.buffer == BufferId::None)
            continue;
        ModelDraw draw{id, kept.indexCount, place, kept.bones ? bones : BufferSlice{}, {}, {}};
        if (isForDepths)
        {
            if (!isCut || AddCut(kept, pixelConstants, &draw))
                m_models.push_back(draw);
            continue;
        }
        if (model.pixel)
        {
            if (model.hasStacks || hadStacks)
                std::copy(std::begin(model.stacks), std::end(model.stacks), pixelConstants->stacks);
            if (model.hasStacks || hadStacks || pixelDraw.buffer == BufferId::None)
                pixelDraw = UploadRepeated(m_pixelDraw, pixelConstants, sizeof(*pixelConstants));
            hadStacks = model.hasStacks;
            draw.pixelDraw = pixelDraw;
        }
        if (model.pixel && !model.materialBytes)
        {
            m_materialFrom = {};
            draw.pixelConstants = UploadRepeated(m_material, kept.material, kept.materialBytes);
            const BufferSlice bare = isBare && kept.materialFrom
                                         ? UploadBare(*kept.materialFrom, *kept.material, kept.materialBytes)
                                         : BufferSlice{};
            if (bare.buffer != BufferId::None)
                draw.pixelConstants = bare;
        }
        else if (isBare && model.bareMaterial)
        {
            draw.pixelConstants = UploadRepeated(m_bareMaterial, model.bareMaterial.get(), model.materialBytes);
        }
        m_models.push_back(draw);
        if (!m_shine.isOn || !model.pixel)
            continue;
        ShineMaterial own;
        if (model.isShiny || (kept.materialFrom && WorkOutShine(*kept.materialFrom, *kept.material, &own)))
        {
            draw.pixelConstants = UploadRepeated(m_shineMaterial, model.isShiny ? model.shine.get() : &own, sizeof(own));
            m_shinyModels.push_back(draw);
        }
    }
}

// What shaders/model_cut.hlsl needs of a model with holes, instead of its material.
bool DrawMaker::AddCut(const KeptDraw& kept, PixelDrawConstants* pixelConstants, ModelDraw* draw)
{
    const KeptModel& model = *kept.model;
    if (!model.pixel || (!model.raySurface && !kept.materialFrom))
        return false;
    const RayPart opacity = model.raySurface
                                ? model.raySurface->opacity
                                : WorkOutRaySurface(model.vertexData, kept.materialFrom, kept.material, model.Averages())
                                      .opacity;
    draw->pixelDraw = UploadRepeated(m_pixelDraw, pixelConstants, sizeof(*pixelConstants));
    draw->pixelConstants = UploadRepeated(m_shineMaterial, &opacity, sizeof(opacity));
    return true;
}

// Has a draw into the scene go into the rays' depths instead, which can have another size.
void DrawMaker::DrawInDepths(DrawCall* draw) const
{
    const RayDepths& depths = m_rays.Depths();
    PipelineState& pipeline = draw->pipeline;
    std::fill(std::begin(draw->targets), std::end(draw->targets), TextureId::None);
    std::fill(std::begin(pipeline.targets), std::end(pipeline.targets), Format{});
    std::fill(std::begin(pipeline.blend), std::end(pipeline.blend), BlendTarget{});
    draw->depthTarget = depths.texture;
    pipeline.depthTarget = kDepthFormat;
    pipeline.samples = 1;
    pipeline.alphaToCoverage = 0;
    pipeline.stencilEnable = 0;
    Viewport& view = draw->viewport;
    for (float* const each : {&view.x, &view.y, &view.width, &view.height})
        *each *= depths.scale;
    const auto scaled = [&](int32_t pixel, float rounding)
    { return static_cast<int32_t>(static_cast<float>(pixel) * depths.scale + rounding); };
    const Rect& scissor = draw->scissor;
    draw->scissor = {scaled(scissor.left, 0.0f), scaled(scissor.top, 0.0f), scaled(scissor.right, 0.5f),
                     scaled(scissor.bottom, 0.5f)};
}

// The light that the rays found takes the place of the shadows' turns, which are only for softer edges.
void DrawMaker::AddRayPicture(const DrawCall& draw, PixelDrawConstants* pixelConstants)
{
    const RayPicture& picture = m_rays.Picture();
    if (picture.texture == TextureId::None || draw.depthTarget != picture.scene)
        return;
    const auto isPlace = [](const TextureBinding& binding)
    { return binding.stage == Stage::Pixel && binding.slot == kRayPictureSlot; };
    std::erase_if(m_textureBindings, isPlace);
    m_textureBindings.push_back({Stage::Pixel, ViewKind::Flat, kRayPictureSlot, 0, picture.texture});
    std::copy(std::begin(picture.constants), std::end(picture.constants), pixelConstants->rayLight);
    pixelConstants->natural = picture.natural;
}

// PixelDrawConstants::glowing. The opacity of something solid is how much it shines, unless it's what has the holes.
float DrawMaker::GlowingOf(const DrawCall& draw, const DrawState& state, uint32_t alphaTest) const
{
    constexpr float kSolidBrighter = 1.7f;
    constexpr float kSeeThroughBrighter = 1.2f;
    constexpr uint8_t kWriteAlpha = 8;
    if (!m_rays.Traces(kRaysForGlow) || draw.depthTarget != m_rays.Picture().scene)
        return 0.0f;
    const PipelineState& pipeline = draw.pipeline;
    if (pipeline.blend[0].enable)
        return state.isGlow ? -kSeeThroughBrighter : 0.0f;
    const bool isShare = pipeline.depthWrite && alphaTest == kAlphaAlways && !IsCoveredByAlpha(state.states) &&
                         (pipeline.blend[0].writeMask & kWriteAlpha);
    return isShare ? kSolidBrighter : 0.0f;
}

// Whether what the draw mirrors comes from rays alone, so that it goes without the game's pictures of the surroundings.
bool DrawMaker::IsBare(const DrawCall& draw) const
{
    return m_shineList && IsOfScene(m_shine, draw) && m_rays.Traces(m_shine.isOfGlass ? kRaysForGlass : kRaysForReflections);
}

// None when the material has no such pictures, or mirrors too little for rays to bring anything.
BufferSlice DrawMaker::UploadBare(const MaterialData& material, const MaterialConstants& values, uint32_t size)
{
    MaterialConstants bare;
    std::memcpy(&bare, &values, size);
    ShineMaterial shine;
    if (!DropSurroundings(material, &bare) || !WorkOutShine(material, values, &shine))
        return {};
    return UploadRepeated(m_bareMaterial, &bare, size);
}

// What the draw brought up to the GPU stays there for its second time.
void DrawMaker::NoteShine(const DrawCommand& command, const DrawCall& draw)
{
    if (!m_shineList || !IsOfScene(m_shine, draw))
        return;
    const auto* const material = static_cast<const MaterialData*>(command.state.pixel.data);
    ShineMaterial shine;
    const auto isShiny = [&]
    {
        if (command.modelCount)
            return !m_shinyModels.empty();
        if (!material)
            return m_shine.isOfGlass && WorkOutGlassShine(command.state.pixel.program->name, &shine);
        return m_material.size && WorkOutShine(*material, *reinterpret_cast<const MaterialConstants*>(m_material.bytes), &shine);
    };
    if (!isShiny())
        return;
    const ShaderId pixel = m_shaders.Get(m_shine.isOfGlass ? "model_shine.WithDepth" : "model_shine");
    if (pixel == ShaderId::None)
        return;
    DrawCall again = AsShine(m_shine, draw, pixel);
    if (command.modelCount)
        again.models = m_shinyModels;
    else
        again.constants[static_cast<uint32_t>(Stage::Pixel)][kMaterialBuffer] =
            UploadRepeated(m_shineMaterial, &shine, sizeof(shine));
    m_shineList->Draw(again);
    m_hasShine = true;
}

// The part of the targets that the viewport, the scissor test and the screen tiles leave.
Rect DrawMaker::ScissorOf(const DrawState& state, const TileMasks& masks, const BoundTargets& bound) const
{
    Rect scissor{0, 0, static_cast<int32_t>(bound.width), static_cast<int32_t>(bound.height)};
    scissor = Intersect(scissor, ViewportRect(state.viewport));
    if (state.states.scissorTest)
        scissor = Intersect(scissor, {state.scissor.x1, state.scissor.y1, state.scissor.x2, state.scissor.y2});
    if (m_tiles.size() < 2 || (!masks[0] && !masks[1]) || !bound.isTiled)
        return scissor;

    Rect kept{INT32_MAX, INT32_MAX, INT32_MIN, INT32_MIN};
    for (size_t i = 0; i < m_tiles.size(); ++i)
    {
        if (!IsDrawnIn(masks, i))
            continue;
        kept = {std::min(kept.left, m_tiles[i].x1), std::min(kept.top, m_tiles[i].y1),
                std::max(kept.right, m_tiles[i].x2), std::max(kept.bottom, m_tiles[i].y2)};
    }
    return IsEmpty(kept) ? Rect{} : Intersect(scissor, kept);
}

// The Xbox moves everything it draws by the tile's corner; here only what was made for a tile alone needs that.
void DrawMaker::MoveToTile(const TileMasks& masks, DrawState* state) const
{
    for (size_t i = 0; i < m_tiles.size(); ++i)
    {
        if (!IsDrawnIn(masks, i))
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
void DrawMaker::SetViewport(const DrawState& state, const BoundTargets& bound, VertexDrawConstants* constants,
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

// The vertices and indices of a draw, or false when there's nothing to draw.
bool DrawMaker::SetGeometry(const DrawState& state, const DrawParameters& parameters, VertexDrawConstants* constants,
                            DrawCall* draw)
{
    VertexRange range{parameters.start, parameters.count};
    constants->baseVertex = static_cast<int32_t>(parameters.start);
    if (parameters.kind == DrawKind::Tessellated)
    {
        constants->baseVertex = 0;
        SetPatchInputs(parameters, draw);
        if (draw->indices.buffer == BufferId::None)
            return false;
    }
    else
    {
        if (parameters.kind == DrawKind::Indexed)
        {
            constants->baseVertex = parameters.baseVertex;
            if (!SetIndices(state, parameters, &range, draw))
                return false;
        }
        else if (GeometryCache::NeedsTriangles(parameters.primitive))
        {
            draw->indices = m_geometry.TriangleIndices(m_sink, parameters.primitive, parameters.count, &draw->count);
            draw->indexSize = sizeof(uint32_t);
            if (draw->indices.buffer == BufferId::None)
                return false;
        }
        else
        {
            draw->count = parameters.count;
        }
        SetInputs(state, range);
    }
    SetStreams(state, constants);
    return true;
}

void DrawMaker::Draw(const DrawCommand& command, const RunState& run, const BoundTargets* targets)
{
    const DrawParameters& parameters = command.parameters;
    const Program* const vertex = command.state.vertex.program;
    const Program* const pixel = command.state.pixel.program;
    if (!vertex || !parameters.count || parameters.primitive >= std::size(kTopologies) ||
        !kTopologies[parameters.primitive] || (parameters.kind == DrawKind::Tessellated) != vertex->tessellated)
        return;
    uint32_t alphaFunc = pixel ? AlphaFuncOf(command.state.states) : kAlphaAlways;
    float alphaReference = command.state.states.alphaReference;
    uint32_t writes = alphaFunc ? WritesOf(command.state.states, pixel ? pixel->targets : 0) : 0;
    if (!writes && vertex->memory.empty())
        return;
    const bool isForDepths = m_rays.Depths().texture != TextureId::None;
    if (isForDepths)
    {
        const bool hasHoles = pixel && (alphaFunc != kAlphaAlways || IsCoveredByAlpha(command.state.states));
        if (command.modelsReadShadows && run.constants[1])
            m_lights.Note(*run.constants[1], command.state.boolConstants);
        writes &= kDepthWrites;
        if (!writes || !vertex->memory.empty() || IsBlended(command.state.states) || (hasHoles && !command.modelCount))
            return;
    }

    m_textureBindings.clear();
    m_samplerBindings.clear();
    m_vertexBuffers.clear();
    m_rawBindings.clear();
    m_memoryBindings.clear();
    m_layout.clear();
    const ConstantBlock* const vertexBlock = run.constants[0];
    const ConstantBlock* const pixelBlock = run.constants[1];
    const bool exports = SetMemory(*vertex, vertexBlock);
    if (!m_sharing.isOn) // nothing is left out while it's on
        m_allowance.SetRequired(exports);

    BoundTargets bound{};
    if (targets && writes)
        bound = *targets;
    const bool drawsNothing = exports && pixel && pixel->isBlank;
    const bool isBound =
        writes && !drawsNothing && (targets || m_surfaces.Bind(*run.targets, isForDepths ? 0 : writes, &bound));
    if (isForDepths && (!isBound || bound.depth != m_rays.Depths().scene))
        return;
    if (isBound && !isForDepths)
        m_writes |= writes;
    const TileMasks tileMasks = {run.tileMask, command.state.tileMasks[1]};
    DrawState moved;
    const bool isMoved = isBound && run.inTile && bound.isTiled && !m_tiles.empty();
    if (isMoved)
    {
        moved = command.state;
        MoveToTile(tileMasks, &moved);
    }
    const DrawState& state = isMoved ? moved : command.state;

    DrawCall draw{};
    Rect scissor{};
    if (isBound)
        scissor = ScissorOf(state, tileMasks, bound);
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
    pipeline.samples = isForDepths ? 1u : std::max(bound.samples, 1u);
    if (pipeline.samples == 1 && pixel && alphaFunc == kAlphaAlways && IsCoveredByAlpha(state.states))
    {
        alphaFunc = kAlphaGreater; // the only sample there is counts from half on
        alphaReference = 0.5f;
    }
    pipeline.topology = static_cast<uint8_t>(kTopologies[parameters.primitive]);
    const bool hasFaces = parameters.primitive != kPointList && parameters.primitive != kRectangleList;
    ApplyStates(state.states, writes, hasFaces, &pipeline);
    ApplyValues(state.states, &draw);

    VertexDrawConstants vertexConstants{};
    PixelDrawConstants pixelConstants{};
    SetViewport(state, bound, &vertexConstants, &draw);
    if (isForDepths)
    {
        if (!pipeline.depthWrite)
            return;
        DrawInDepths(&draw);
    }

    const bool drawsModels = command.modelCount != 0;
    if (!drawsModels && !SetGeometry(state, parameters, &vertexConstants, &draw))
        return;
    const Program* const ofSamples = pixel && bound.samples == 1 && !isForDepths ? pixel->ofSamples : nullptr;
    const bool readsSamples = ofSamples && AddSampledTextures(state.pixel, *ofSamples);
    ShaderState pixelReads = state.pixel;
    if (readsSamples)
        pixelReads.textures = m_unsampled;
    const auto addTextures = [&]
    {
        AddTextures(state.vertex, Stage::Vertex, vertexConstants.stacks);
        if (pixel && !isForDepths && (!drawsModels || command.modelsReadShadows))
            AddTextures(pixelReads, Stage::Pixel, pixelConstants.stacks);
    };
    addTextures();
    if (!targets && !readsSamples && !isForDepths && m_surfaces.SettleReads(bound, m_textureBindings))
    {
        m_textureBindings.clear();
        m_samplerBindings.clear();
        addTextures();
    }

    // What a vertex shader writes to memory may be needed later, so those draws can't be left out.
    draw.waits = exports;
    draw.together = state.together;
    pipeline.vertex = m_shaders.Get(*vertex);
    const bool hasPixel = pixel && writes && (!isForDepths || alphaFunc != kAlphaAlways);
    if (hasPixel && isForDepths)
    {
        pipeline.pixel = m_shaders.Get(*FindProgram("model_cut"), true);
        draw.modelsShare = true;
    }
    else if (hasPixel)
    {
        pipeline.pixel = m_shaders.Get(readsSamples ? *ofSamples : *pixel, alphaFunc != kAlphaAlways);
        if (pixel->general)
            draw.generalPixel = m_shaders.Get(*pixel->general, alphaFunc != kAlphaAlways);
    }
    if (parameters.primitive == kPointList && vertex->pointSize)
        MakeSquares(&draw);
    if (pipeline.vertex == ShaderId::None || (hasPixel && pipeline.pixel == ShaderId::None))
        return;
    pipeline.layout = m_shaders.Layout(m_layout, pipeline.vertex);
    if (!m_layout.empty() && pipeline.layout == LayoutId::None)
        return;

    std::copy(std::begin(state.boolConstants), std::end(state.boolConstants), vertexConstants.boolConstants);
    std::copy(std::begin(state.boolConstants), std::end(state.boolConstants), pixelConstants.boolConstants);
    if (state.states.clipping & kClipPlaneOn)
        std::copy(std::begin(state.states.clipPlane), std::end(state.states.clipPlane), vertexConstants.clipPlane);
    vertexConstants.greatestPointSize = state.states.pointSizeMax;
    if (state.motion && !drawsModels)
        std::memcpy(vertexConstants.motion, state.motion, sizeof(vertexConstants.motion));
    pixelConstants.alphaReference = alphaReference;
    pixelConstants.alphaTest = alphaFunc;
    // Only with a shadow map, as without one the softer edges' shader would divide by its size of zero.
    const auto isShadows = [](const TextureBinding& binding)
    { return binding.stage == Stage::Pixel && binding.slot == kNearShadows && binding.texture != TextureId::None; };
    const ShadowSoftness softness = g_shadowSoftness.load(std::memory_order_relaxed);
    if (softness != ShadowSoftness::Game && std::ranges::any_of(m_textureBindings, isShadows))
        pixelConstants.shadowSoftness = static_cast<uint32_t>(softness);
    pixelConstants.smoothsCutOuts = pipeline.samples > 1 && !pipeline.blend[0].enable &&
                                    (alphaFunc & kAlphaBounds) == kAlphaGreater &&
                                    g_smoothsCutOuts.load(std::memory_order_relaxed);
    if (hasPixel && !isForDepths && (drawsModels || state.pixel.data || std::ranges::any_of(m_textureBindings, isShadows)))
    {
        AddRayPicture(draw, &pixelConstants);
        pixelConstants.glowing = GlowingOf(draw, state, alphaFunc);
    }
    const bool isBare = hasPixel && !isForDepths && IsBare(draw);
    if (isBare && m_shine.isOfGlass && !drawsModels && !state.pixel.data)
        pixelConstants.rayLight[0] |= kRaysForGlass; // for shaders/model_glass.hlsl
    BufferSlice (&vertexSlices)[kConstantSlots] = draw.constants[static_cast<uint32_t>(Stage::Vertex)];
    vertexSlices[0] = UploadConstants(Stage::Vertex, state.vertex, vertexBlock);
    vertexSlices[1] = UploadRepeated(m_vertexDraw, &vertexConstants, sizeof(vertexConstants));
    if (const ModelVertexData* const model = ModelOf(state))
        vertexSlices[kMaterialBuffer] = UploadRepeated(m_model, model, sizeof(*model));
    if (pipeline.pixel != ShaderId::None)
    {
        BufferSlice (&pixelSlices)[kConstantSlots] = draw.constants[static_cast<uint32_t>(Stage::Pixel)];
        pixelSlices[0] = UploadConstants(Stage::Pixel, state.pixel, pixelBlock);
        pixelSlices[1] = UploadRepeated(m_pixelDraw, &pixelConstants, sizeof(pixelConstants));
        if (state.pixel.data && pixelBlock && !isForDepths)
        {
            const auto& material = *static_cast<const MaterialData*>(state.pixel.data);
            BufferSlice& slice = pixelSlices[kMaterialBuffer];
            slice = UploadMaterial(material, *pixelBlock);
            const BufferSlice bare =
                isBare && m_material.size
                    ? UploadBare(material, *reinterpret_cast<const MaterialConstants*>(m_material.bytes), m_material.size)
                    : BufferSlice{};
            if (bare.buffer != BufferId::None)
                slice = bare;
        }
    }
    draw.textures = m_textureBindings;
    draw.samplers = m_samplerBindings;
    draw.vertexBuffers = m_vertexBuffers;
    draw.raw = m_rawBindings;
    draw.memory = m_memoryBindings;
    if (drawsModels)
    {
        AddModels(command, isBare, &pixelConstants);
        if (m_models.empty())
            return;
        draw.models = m_models;
        draw.modelsTest = alphaFunc != kAlphaAlways && !isForDepths;
    }
    m_sink.Draw(draw);
    if (ofSamples && !targets && alphaFunc == kAlphaAlways && !state.pixel.textures.empty() &&
        CoversDepth(draw, bound, state.pixel.textures.front().texture))
        m_surfaces.DepthDrawn(state.pixel.textures.front().texture, bound);
    if (m_shine.isOn && !isForDepths)
        NoteShine(command, draw);
    m_drawCount += 1 + command.modelCount / kModelsPerDraw;
}

// The parts go to the backend in order, each as soon as it and those before it are done.
void Renderer::DrawParts(uint32_t count, const TargetStates& targets, const PartDraws& draws)
{
    BoundTargets bound{};
    if (count < 2 || m_workers.empty() || m_caches.allowance.IsLimited() ||
        !m_caches.surfaces.Bind(targets, 0, &bound))
    {
        for (uint32_t part = 0; part < count; ++part)
            draws(part, [&](const DrawCommand& command, const RunState& run) { m_maker.Draw(command, run, nullptr); });
        return;
    }

    std::vector<std::unique_ptr<DrawPart>> made(count);
    uint32_t next = 0; // of the parts, to go to the backend
    const auto make = [&](uint32_t part, uint32_t index)
    {
        Worker& worker = *m_workers[index];
        draws(part,
              [&](const DrawCommand& command, const RunState& run) { worker.maker.Draw(command, run, &bound); });
        std::unique_ptr<DrawPart> done = worker.list->Take();
        std::unique_ptr<DrawPart> shine = worker.maker.TakeShine();
        const std::lock_guard lock(m_caches.sharing.mutex);
        if (shine)
            m_caches.shine.parts.push_back(std::move(shine));
        made[part] = std::move(done);
        for (; next < count && made[next]; ++next)
            m_backend->Play(std::move(made[next]));
    };
    m_caches.surfaces.PrepareToShare(bound);
    ++m_caches.sharing.run;
    m_caches.sharing.isOn = true;
    m_helpers.Run(count, make);
    m_caches.EndSharing();

    uint32_t writes = 0;
    for (const std::unique_ptr<Worker>& worker : m_workers)
        writes |= worker->maker.TakeWrites();
    if (writes) // for the surfaces to know of them
        m_caches.surfaces.Bind(targets, writes, &bound);
}

// From here up to TraceRays the draws are of the scene, which comes again after it.
void Renderer::BeginRayDepths(const RayPassCommand& command)
{
    m_caches.rayScene.Clear();
    m_maker.Lights().Clear();
    for (const std::unique_ptr<Worker>& worker : m_workers)
        worker->maker.Lights().Clear();
    m_caches.rays.BeginDepths(command);
}

void Renderer::TraceRays()
{
    if (!IsForDepths())
        return;
    m_caches.rays.EndDepths();
    RayLights& lights = m_maker.Lights();
    for (const std::unique_ptr<Worker>& worker : m_workers)
        lights.Add(worker->maker.Lights());
    m_caches.rayScene.Build(lights.Eye(), m_caches.rays.Wants(kRaysForGlow));
    m_caches.rays.Trace(lights, m_caches.rayScene.Glows());
}

void Renderer::Reflect(const ScenePassCommand& command)
{
    ShineNotes& notes = m_caches.shine;
    if (!notes.isOn)
        return;
    if (std::unique_ptr<DrawPart> last = m_maker.TakeShine())
        notes.parts.push_back(std::move(last));
    const bool hasAny = !notes.parts.empty();
    for (std::unique_ptr<DrawPart>& part : notes.parts)
        m_backend->Play(std::move(part));
    if (hasAny)
        m_caches.effects.Reflect(command, notes, m_caches.rays);
    DropShine();
}

void Renderer::DropShine()
{
    m_maker.TakeShine();
    m_caches.shine = {};
}

void Renderer::DropUploads()
{
    m_maker.DropUploads();
    for (const std::unique_ptr<Worker>& worker : m_workers)
        worker->maker.DropUploads();
}

void Renderer::BeginTiles(const TargetStates& targets, std::span<const D3DRect> tiles)
{
    m_caches.tiles.assign(tiles.begin(), tiles.end());
    int32_t width = 0;
    int32_t height = 0;
    for (const D3DRect& tile : tiles)
    {
        width = std::max(width, tile.x2);
        height = std::max(height, tile.y2);
    }
    m_caches.surfaces.SetFrameSize(targets, static_cast<uint32_t>(width), static_cast<uint32_t>(height));
}

// A picture that's shown again goes to the GPU whole, as it would stand still for a moment between two parts. So does
// what has draws that are done again.
void Renderer::Submit()
{
    if (m_isInPicture || m_caches.shine.isOn)
        return;
    uint32_t draws = m_maker.DrawCount();
    for (const std::unique_ptr<Worker>& worker : m_workers)
        draws += worker->maker.DrawCount();
    if (draws < kDrawsPerSubmit)
        return;
    m_backend->Submit();
    DropUploads();
}

// Their draws are waited for, as what they write may be needed later.
void Renderer::WarmMemoryShaders()
{
    std::vector<LayoutElement> inputs;
    for (const Program* const program : MemoryPrograms())
    {
        PipelineState state{};
        state.vertex = m_caches.shaders.Get(*program);
        state.samples = 1;
        state.topology = static_cast<uint8_t>(kTopologies[kPointList]);
        ApplyStates({}, 0, false, &state);
        inputs.clear();
        for (const VertexInput& input : program->inputs)
            inputs.push_back({input.semantic.c_str(), input.index, kFloat, 0, 0});
        state.layout = m_caches.shaders.Layout(inputs, state.vertex);
        if (state.vertex != ShaderId::None && (inputs.empty() || state.layout != LayoutId::None))
            m_backend->WarmPipeline(state);
    }
}

void Renderer::BeginHidden(uint32_t milliseconds)
{
    m_isHidden = true;
    m_caches.models.DropUnused();
    m_caches.allowance.Set(milliseconds);
}

uint32_t Renderer::EndHidden()
{
    m_isHidden = false;
    m_caches.allowance.Set(0);
    return m_caches.allowance.TakeLeftOut();
}

// What isn't used gets older by time, or it would go within moments at a high frame rate.
void Renderer::EndFrame()
{
    DropUploads();
    DropShine();
    const int64_t now = platform::QueryCounter();
    const bool ages = (now - m_agedAt) * kAgesPerSecond >= platform::QueryFrequency();
    if (ages)
        m_agedAt = now;
    m_caches.textures.EndFrame(ages);
    m_caches.surfaces.EndFrame(ages);
    m_caches.effects.EndFrame(ages);
    m_caches.rayScene.Clear();
    m_caches.rays.EndFrame(ages);
    m_caches.geometry.EndFrame(ages);
    m_caches.models.EndFrame(ages);
    if (ages)
        DropUnusedShaderCode();
}

const FrameTimes& Renderer::CountFrame()
{
    const int64_t frequency = platform::QueryFrequency();
    const int64_t now = platform::QueryCounter();
    const int64_t passed = now - m_countedFrom;
    ++m_countedFrames;
    if (passed * kCountsPerSecond >= frequency)
    {
        m_frameTimes.processor = TakeMostWork() / static_cast<double>(m_countedFrames);
        if (const uint64_t pictures = m_backend->PicturesShown())
            m_countedFrames = static_cast<int64_t>(pictures - std::exchange(m_countedPictures, pictures));
        m_frameTimes.rate = static_cast<int32_t>((m_countedFrames * frequency + passed / 2) / passed);
        const CardTimes card = m_backend->TakeCardTimes();
        const double pictures = static_cast<double>(std::max<int64_t>(m_countedFrames, 1));
        m_frameTimes.card = card.all / pictures;
        m_frameTimes.shaders = card.draws / pictures;
        m_countedFrom = now;
        m_countedFrames = 0;
    }
    return m_frameTimes;
}

void Renderer::BeginPicture(int64_t time)
{
    if (m_isHidden)
        return;
    m_backend->BeginPicture(time);
    m_isInPicture = m_backend->ShowsPicturesBetween();
}

bool Renderer::SkipHidden()
{
    if (!m_isHidden)
        return false;
    m_backend->Submit();
    EndFrame();
    return true;
}

void Renderer::Swap(const D3DTexture& frontBuffer, uint32_t syncInterval, int64_t showAt)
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
    g_picturesAhead = m_backend->ShowsLater() ? MostKeptPictures(shownWidth, shownHeight) : 0;
    const TextureCache::Image image = m_caches.textures.Find(frontBuffer, ViewKind::Flat);
    const FrameTimes& times = CountFrame();
    m_caches.surfaces.Show(image.texture, frontBuffer.width, frontBuffer.height, m_ramp, m_rampVersion,
                           platform::ShowsFrameRate() ? &times : nullptr);
    m_backend->Present(syncInterval, showAt);
    m_isInPicture = false;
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
    {
        MemoryNotes& notes = Notes();
        const std::lock_guard lock(notes.mutex);
        const uint64_t done = DoneJobs();
        for (; !notes.freed.empty() && notes.freed.front().lastJob <= done; notes.freed.pop_front())
            m_freed.push_back(notes.freed.front());
    }
    for (const FreedBlock& block : m_freed)
    {
        m_caches.textures.Forget(block.address, block.size);
        m_caches.geometry.Forget(block.address, block.size);
        if (block.isKept)
            platform::low_heap::FreeKept(platform::LowPointer(block.address));
    }
    m_freed.clear();
}

std::atomic<uint32_t> g_windowWidth{1280};
std::atomic<uint32_t> g_windowHeight{720};

// The wanted one until there is one.
std::atomic<BackendKind> g_backend{kBackendKinds[0]};
std::atomic<uint32_t> g_failedBackends{0}; // a bit for each

std::unique_ptr<Backend> CreateBackend(BackendKind kind, void* window, uint32_t width, uint32_t height, std::string* why)
{
    switch (kind)
    {
#ifdef _WIN32
    case BackendKind::D3D12:
        return CreateD3D12Backend(window, width, height, why);
#endif
#ifndef __APPLE__
    case BackendKind::Vulkan:
        return CreateVulkanBackend(window, width, height, why);
#endif
#ifdef DENUT_METAL
    case BackendKind::Metal:
        return CreateMetalBackend(window, width, height, why);
#endif
    default:
        return nullptr;
    }
}

std::unique_ptr<Backend> MakeBackend(void* window, uint32_t width, uint32_t height)
{
    std::vector<BackendKind> kinds(std::begin(kBackendKinds), std::end(kBackendKinds));
    std::ranges::stable_partition(kinds, [](BackendKind kind) { return kind == g_backend; }); // the wanted one first
    std::string reasons;
    for (const BackendKind kind : kinds)
    {
        std::string why;
        std::unique_ptr<Backend> backend = CreateBackend(kind, window, width, height, &why);
        if (backend)
        {
            g_backend = kind;
            return MakeThreadedBackend(std::move(backend));
        }
        g_failedBackends |= 1u << static_cast<uint32_t>(kind);
        reasons += "\n\n" + why;
    }
    platform::FailWithMessage(("The game can't draw on this computer." + reasons).c_str());
}

// Only used on the draw thread once it's there, and never destroyed: that thread and the window's can outlast main.
std::atomic<Renderer*> g_renderer{nullptr};

template <typename Call>
uint64_t Post(Call call)
{
    return PostJob(
        [call = std::move(call)]
        {
            if (Renderer* const renderer = g_renderer)
                call(*renderer);
        });
}

template <typename Call>
uint32_t Ask(Call call)
{
    uint32_t answer = 0;
    WaitForJob(Post([&answer, call](Renderer& renderer) { answer = call(renderer); }));
    return answer;
}

// The heap has no room left, but may have some once what's kept to draw with is freed, which happens ahead of a job.
bool WaitForFreed()
{
    {
        MemoryNotes& notes = Notes();
        const std::lock_guard lock(notes.mutex);
        if (notes.freed.empty())
            return false;
    }
    RunJob([] {});
    return true;
}

// The display does the waiting when its rate is a multiple of 60 Hz, else the clock does.
void Show(Renderer& renderer, const D3DTexture& frontBuffer, uint32_t interval)
{
    static int64_t next = 0;
    if (renderer.SkipHidden())
        return;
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
            const Waiting waiting;
            platform::WaitUntilCounter(next);
            syncInterval = 1;
        }
    }
    if (g_waitsForVerticalBlank)
        syncInterval = std::max(syncInterval, 1u);
    renderer.Swap(frontBuffer, syncInterval, 0);
}

// As on the Xbox, whose swap also waits for the one before, so the GPU gets no more than a frame behind.
void WaitForSwapBefore(uint64_t job)
{
    static std::atomic<uint64_t> last{0};
    WaitForJob(last.exchange(job));
}
} // namespace

void SetWantedWindowSize(uint32_t width, uint32_t height)
{
    g_windowWidth = width;
    g_windowHeight = height;
}

void SetWantedBackend(BackendKind kind)
{
    if (!g_renderer && std::ranges::find(kBackendKinds, kind) != std::end(kBackendKinds))
        g_backend = kind;
}

BackendKind StartedBackend()
{
    return g_backend;
}

bool HasBackendFailed(BackendKind kind)
{
    return (g_failedBackends >> static_cast<uint32_t>(kind) & 1) != 0;
}

void ReadAhead()
{
    // Vulkan's materials come last in the exe, so that Direct3D's start can do without them.
    static_assert(static_cast<int>(BackendKind::Metal) == static_cast<int>(ShaderCode::Metal));
    ReadProgramAhead(MaterialsResource(static_cast<ShaderCode>(g_backend.load())));
}

void Start()
{
    static std::mutex mutex;
    const std::lock_guard lock(mutex);
    if (g_renderer)
        return;
    void* const window = platform::OpenGameWindow(kTitle, g_windowWidth, g_windowHeight);
    if (!window)
        platform::FailWithMessage("The game's window couldn't be opened.");
    uint32_t width = 0;
    uint32_t height = 0;
    platform::GameWindowSize(&width, &height);
    g_renderer = new Renderer(
        MakeBackend(window, width ? width : g_windowWidth.load(), height ? height : g_windowHeight.load()));
    StartDrawThread([] { g_renderer.load()->Forget(); });
    platform::low_heap::SetFreeObserver(NoteFree);
    platform::low_heap::SetFullHandler(WaitForFreed);
}

void Draw(const DrawCommand& command, const RunState& run)
{
    if (Renderer* const renderer = g_renderer)
        renderer->Draw(command, run);
}

void DrawParts(uint32_t count, const TargetStates& targets, const PartDraws& draws)
{
    if (Renderer* const renderer = g_renderer)
        renderer->DrawParts(count, targets, draws);
}

void DropModels(std::vector<KeptModel*> models)
{
    if (!models.empty())
        Post([models = std::move(models)](Renderer& renderer) { renderer.Models().Drop(models); });
}

void Clear(const ClearCommand& command)
{
    if (Renderer* const renderer = g_renderer)
        renderer->Clear(command);
}

void Resolve(const ResolveCommand& command)
{
    if (Renderer* const renderer = g_renderer)
        renderer->Resolve(command);
}

void Occlude(const ScenePassCommand& command)
{
    if (Renderer* const renderer = g_renderer)
        renderer->Occlude(command);
}

void BeginReflections(const TargetStates& targets, bool isOfGlass)
{
    if (Renderer* const renderer = g_renderer)
        renderer->BeginReflections(targets, isOfGlass);
}

void Reflect(const ScenePassCommand& command)
{
    if (Renderer* const renderer = g_renderer)
        renderer->Reflect(command);
}

void BeginRayDepths(const RayPassCommand& command)
{
    if (Renderer* const renderer = g_renderer)
        renderer->BeginRayDepths(command);
}

void NoteRays(std::span<const RayNote> notes)
{
    if (Renderer* const renderer = g_renderer)
        renderer->NoteRays(notes);
}

void TraceRays()
{
    if (Renderer* const renderer = g_renderer)
        renderer->TraceRays();
}

void MirrorInWater(const RayWaterCommand& command)
{
    if (Renderer* const renderer = g_renderer)
        renderer->MirrorInWater(command);
}

void AddSunbeams(const TargetStates& targets)
{
    if (Renderer* const renderer = g_renderer)
        renderer->AddSunbeams(targets);
}

void ShowRays(const TargetStates& targets)
{
    if (Renderer* const renderer = g_renderer)
        renderer->ShowRays(targets);
}

void SmoothEdges(const SmoothEdgesCommand& command)
{
    if (Renderer* const renderer = g_renderer)
        renderer->SmoothEdges(command);
}

void BeginTiles(const TargetStates& targets, std::span<const D3DRect> tiles)
{
    Post([targets, copies = std::vector(tiles.begin(), tiles.end())](Renderer& renderer)
         { renderer.BeginTiles(targets, copies); });
}

void EndTiles()
{
    Post([](Renderer& renderer) { renderer.EndTiles(); });
}

void Submit()
{
    Post([](Renderer& renderer) { renderer.Submit(); });
}

void Finish()
{
    WaitForJob(Post([](Renderer& renderer) { renderer.Finish(); }));
}

uint32_t TakeDrawsLeftOut()
{
    return Ask([](Renderer& renderer) { return renderer.TakeDrawsLeftOut(); });
}

void BeginHidden(uint32_t milliseconds)
{
    Post([milliseconds](Renderer& renderer) { renderer.BeginHidden(milliseconds); });
}

uint32_t EndHidden()
{
    return Ask([](Renderer& renderer) { return renderer.EndHidden(); });
}

void BeginPicture(int64_t time)
{
    Post([time](Renderer& renderer) { renderer.BeginPicture(time); });
}

bool ShowsPicturesBetween()
{
    return g_showsPicturesBetween.load(std::memory_order_relaxed);
}

bool TracesRays()
{
    return g_tracesRays.load(std::memory_order_relaxed);
}

void Swap(const D3DTexture& frontBuffer, uint32_t interval)
{
    WaitForSwapBefore(Post([frontBuffer, interval](Renderer& renderer) { Show(renderer, frontBuffer, interval); }));
}

uint32_t PicturesAhead()
{
    return g_picturesAhead.load(std::memory_order_relaxed);
}

void SwapAhead(const D3DTexture& frontBuffer, uint32_t blanks, int64_t showAt)
{
    g_lastPictureAhead = INT64_MAX;
    WaitForSwapBefore(
        Post([frontBuffer, blanks, showAt](Renderer& renderer) { renderer.Swap(frontBuffer, blanks, showAt); }));
}

void SkipPicturesAfter(int64_t time)
{
    g_lastPictureAhead = time;
}

void HurryPixelShader(const Program& program)
{
    Renderer* const renderer = g_renderer;
    if (renderer && program.general)
        renderer->HurryPixelShaders(program);
}

void PrepareBuffer(const D3DVertexBuffer& buffer)
{
    Post([memory = MemoryOf(buffer)](Renderer& renderer) { renderer.Geometry().Keep(memory); });
}

void PrepareBuffer(const D3DIndexBuffer& buffer)
{
    Post([memory = Memory{buffer.data, buffer.size, buffer.revision}](Renderer& renderer)
         { renderer.Geometry().Keep(memory); });
}

void DropContents(const void* memory, uint32_t size)
{
    Post([address = AddressOf(memory), size](Renderer& renderer) { renderer.Textures().Forget(address, size); });
}

void SetLoads(bool loads)
{
    if (Renderer* const renderer = g_renderer)
        renderer->SetLoads(loads);
}

void SetGammaRamp(const GammaRamp& ramp)
{
    Post([ramp](Renderer& renderer) { renderer.SetGammaRamp(ramp); });
}

void ReadBackTexture(const D3DTexture& texture, uint32_t slice, uint32_t level, bool recent)
{
    TextureLevel layout = {};
    if (!GetTextureLevel(texture, slice, level, &layout))
        return;
    const uint64_t job = Post([texture, slice, level, recent](Renderer& renderer)
                              { renderer.Textures().ReadBack(texture, slice, level, recent); });
    if (!recent || IsFirstReadBack(layout.data))
        WaitForJob(job);
}

void TextureWritten(const D3DTexture& texture, uint32_t slice, uint32_t level)
{
    Post([texture, slice, level](Renderer& renderer) { renderer.Textures().Written(texture, slice, level); });
}

void NoteExport(const void* data, uint32_t size)
{
    Post([data, size](Renderer& renderer) { renderer.Geometry().NoteExport(static_cast<const uint8_t*>(data), size); });
}

void RequestExport(const void* data)
{
    Post([data](Renderer& renderer) { renderer.Geometry().RequestExport(static_cast<const uint8_t*>(data)); });
}

void ReadBackExport(const void* data)
{
    const uint64_t job = Post(
        [data](Renderer& renderer) { renderer.Geometry().ReadBackExport(static_cast<const uint8_t*>(data)); });
    if (IsFirstReadBack(data))
        WaitForJob(job);
}
} // namespace render
