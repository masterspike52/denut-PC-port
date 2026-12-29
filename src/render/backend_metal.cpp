#include "render/backend.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstring>
#include <deque>
#include <optional>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/string_util.h"
#include "platform/window.h"
#include "render/d3d_values.h"
#include "render/formats.h"
#include "render/metal_shader.h"
#include "render/pipeline_workers.h"
#include "render/shader_code.h"
#include "render/slot_map.h"
#include "render/spare_blocks.h"
#include "render/states_metal.h"
#include "render/window_metal.h"
#include "render/work_clock.h"

namespace render::metal
{
namespace
{
template <typename T>
using Owned = NS::SharedPtr<T>;

constexpr uint32_t kFramesInFlight = 3;

constexpr uint32_t kUploadBlockSize = 8u << 20;
constexpr uint32_t kConstantRange = 4096; // of the game's 256 registers, which is what shaders see of a constant buffer
constexpr size_t kMostIdleSlices = 2;     // blocks with slices of the caller's, which stay buffers
constexpr uint64_t kMaxPendingStaging = 256ull << 20; // written between submits before the backend submits by itself
constexpr uint32_t kZerosSize = 65536;                // the most a constant buffer can hold
constexpr uint32_t kBufferSizeStep = 256;
constexpr uint32_t kTexelAlignment = 48; // a multiple of every format's size
constexpr uint32_t kStagingAlignment = 16;
// Copies between buffers only take whole ones of these on a Mac. Buffers and their parts have the room for the last.
constexpr uint32_t kCopyAlignment = 4;

constexpr uint32_t kViewKindCount = static_cast<uint32_t>(ViewKind::StencilMultisample) + 1;
constexpr uint32_t kModelsPerBlock = 64; // of memory for their constants
constexpr uint32_t kModelConstantBytes = kMostVertexModelConstants + kMostPixelModelConstants;
static_assert(kModelConstantBytes % kConstantAlignment == 0 && kMostVertexModelConstants % kConstantAlignment == 0);
constexpr uint32_t kModelPlaceConstants = 3; // the vertex shader's b3
constexpr uint32_t kNoBuffer = kBufferCount;

template <typename T>
constexpr T AlignUp(T value, T alignment)
{
    return (value + alignment - 1) / alignment * alignment;
}

constexpr uint32_t LevelSize(uint32_t size, uint32_t level)
{
    return std::max(1u, size >> level);
}

bool Fail(std::string* why, const char* what)
{
    if (why)
        *why = std::string("Metal: ") + what;
    return false;
}

// Lets go of what Metal makes for the caller to use for a moment only.
class Pool
{
public:
    Pool() : m_pool(NS::AutoreleasePool::alloc()->init()) {}
    ~Pool() { m_pool->release(); }
    Pool(const Pool&) = delete;
    Pool& operator=(const Pool&) = delete;

private:
    NS::AutoreleasePool* m_pool;
};

template <typename T>
Owned<T> New()
{
    return NS::TransferPtr(T::alloc()->init());
}

struct ShaderView
{
    ViewKind kind;
    uint32_t firstLevel;
    uint32_t components;
    Owned<MTL::Texture> view;
};

struct Texture
{
    TextureDesc desc;
    Owned<MTL::Texture> object;
    uint32_t layers = 1; // also for a volume
    bool isTarget = false;

    // How the next pass that draws to it begins, or what has to be done before anything else uses it.
    bool clearsMain = false; // the colour or the depth
    bool clearsStencil = false;
    bool isDropped = false; // what it has isn't needed any more
    MTL::ClearColor color;
    float depth = 0.0f;
    uint8_t stencil = 0;

    std::vector<ShaderView> views;
    std::unique_ptr<Texture> shadow; // what draws read when they also write the texture
    uint64_t targetDraw = 0;         // the last draws that had it as a target, and that filled the shadow
    uint64_t shadowDraw = 0;
    uint64_t usedIn = 0;   // the last list whose own commands use it
    bool isModels = false; // models read it without looking at any of this

    bool Has(uint32_t slice, uint32_t level) const
    {
        if (level >= desc.levels)
            return false;
        return slice < (desc.kind == TextureKind::Volume ? LevelSize(desc.depth, level) : layers);
    }
    uint32_t Height() const { return desc.kind == TextureKind::Line ? 1 : desc.height; }
    bool IsOnePart() const { return desc.levels == 1 && layers == 1 && desc.kind != TextureKind::Volume; }
};

struct Buffer
{
    Owned<MTL::Buffer> object;
    uint32_t size = 0;
    bool fixed = false; // never written by the GPU's draws

    std::unique_ptr<Buffer> shadow; // what draws read when they also write the buffer
    uint64_t memoryDraw = 0;        // the last draw that writes it
    uint64_t usedIn = 0;            // the last list whose own commands use it
    uint64_t readIn = 0;            // the last stretches of draws that did, see stretch_
    uint64_t writtenIn = 0;
    uint64_t writtenPass = 0;
};

struct PendingRead
{
    Owned<MTL::Buffer> memory;
    uint64_t fence;
    uint32_t rowBytes;
    uint32_t rows; // 1 for a buffer
};

struct Shader
{
    Stage stage;
    std::span<const uint8_t> code;
    // The rest is a vertex shader's.
    ShaderHeader declares;
    Owned<MTL::Function> function;
};

struct Layout
{
    std::vector<LayoutElement> elements;
    uint32_t streams = 0; // a bit for each that they're from
};

struct UploadBlock
{
    Owned<MTL::Buffer> object;
    uint32_t size = 0;
    uint32_t used = 0;
    BufferId id = BufferId::None; // once it has slices of the caller's
    uint64_t fence = 0;

    std::byte* Memory() const { return static_cast<std::byte*>(object->contents()); }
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
    uint32_t alphaToCoverage;
    uint32_t instanced;
    uint32_t strides[kMaxVertexBuffers]; // of the streams in the layout; 0 for the same for every vertex
};

struct PipelineObject
{
    Owned<MTL::RenderPipelineState> state;
    std::array<uint8_t, kMaxVertexBuffers> streams{}; // the buffer that each vertex stream is

    // The pixel shader's, unless it was left out.
    uint64_t textures = 0;
    uint32_t samplers = 0;
    uint32_t buffers = 0;
    std::array<ViewKind, kMaxTextureSlot> views{};
};

struct DepthKey
{
    uint8_t depthEnable;
    uint8_t depthWrite;
    uint8_t depthFunc;
    uint8_t stencilEnable;
    uint8_t stencilReadMask;
    uint8_t stencilWriteMask;
    uint8_t unused[2];
    StencilFace front;
    StencilFace back;
};

struct RasterState
{
    int32_t depthBias;
    float slopeDepthBias;
    uint32_t cull;
    uint32_t fill;

    bool operator==(const RasterState&) const = default;
};

struct BufferPlace
{
    MTL::Buffer* buffer;
    uint32_t offset;
};

// A part of a model with all that its draws need, so that they only have to name it.
struct Model
{
    uint32_t place; // of its constants
    BufferPlace vertices;
    BufferPlace indices;
    MTL::IndexType indexType;
    uint32_t indexCount;
    BufferPlace vertexConstants;
    BufferPlace pixelConstants; // without a buffer when draws bring them
    std::array<MTL::Texture*, kMaxModelTextureSlot> textures{}; // null for those that it doesn't have
    std::array<MTL::SamplerState*, kMaxSamplerSlot> samplers{};
    ShaderId pixel[2];
    bool hasGeneral;
};

struct FoundTargets
{
    uint32_t count = 0; // up to the last there is
    std::array<Texture*, kMaxTargets> colors{};
    Texture* depth = nullptr;
};

// The pass that draws are being given to, with what it has set. A new one has none of it.
struct Pass
{
    std::array<MTL::Texture*, kMaxTargets + 1> targets{}; // the depth last
    uint32_t width = 0;
    uint32_t height = 0;
    bool writesDepth = false; // any draw so far
    bool readsDepth = false;  // in a shader

    bool isStarted = false; // whether a draw has set all of the next
    MTL::RenderPipelineState* pipeline = nullptr;
    MTL::DepthStencilState* depth = nullptr;
    RasterState raster{};
    Viewport viewport{};
    Rect scissor{};
    std::array<float, 4> blendFactor{};
    uint32_t stencilRef = 0;
    std::array<std::array<BufferPlace, kBufferCount>, kStageCount> buffers{};
    std::array<std::array<MTL::Texture*, kMaxTextureSlot>, kStageCount> textures{};
    std::array<std::array<MTL::SamplerState*, kMaxSamplerSlot>, kStageCount> samplers{};
};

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

MTL::TextureType TypeOf(ViewKind view)
{
    switch (view)
    {
    case ViewKind::Volume:
        return MTL::TextureType3D;
    case ViewKind::Cube:
        return MTL::TextureTypeCube;
    case ViewKind::Array:
        return MTL::TextureType2DArray;
    case ViewKind::Multisample:
    case ViewKind::StencilMultisample:
        return MTL::TextureType2DMultisample;
    case ViewKind::Line:
        return MTL::TextureType1D;
    default:
        return MTL::TextureType2D;
    }
}

bool IsStencil(ViewKind view)
{
    return view == ViewKind::Stencil || view == ViewKind::StencilMultisample;
}

MTL::TextureSwizzle SwizzleOf(uint32_t component, bool isDepth)
{
    constexpr MTL::TextureSwizzle kOwn[] = {MTL::TextureSwizzleRed, MTL::TextureSwizzleGreen, MTL::TextureSwizzleBlue,
                                            MTL::TextureSwizzleAlpha};
    constexpr MTL::TextureSwizzle kDepth[] = {MTL::TextureSwizzleRed, MTL::TextureSwizzleZero, MTL::TextureSwizzleZero,
                                              MTL::TextureSwizzleOne};
    if (component < 4)
        return isDepth ? kDepth[component] : kOwn[component];
    return component == 4 ? MTL::TextureSwizzleZero : MTL::TextureSwizzleOne;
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

// Nothing would be drawn.
bool IsEmpty(const DrawCall& draw)
{
    return draw.scissor.right <= std::max(draw.scissor.left, 0) || draw.scissor.bottom <= std::max(draw.scissor.top, 0) ||
           !(draw.viewport.width > 0.0f) || !(draw.viewport.height > 0.0f);
}

// The code has to be there, see ShaderCodeUse.
bool ReadHeader(std::span<const uint8_t> code, ShaderHeader* header)
{
    if (code.size() < sizeof(*header))
        return false;
    std::memcpy(header, code.data(), sizeof(*header));
    return header->magic == kShaderMagic && header->librarySize <= code.size() - sizeof(*header);
}

const LayoutElement* ElementFor(std::span<const LayoutElement> elements, const ShaderInput& input)
{
    const auto found = std::find_if(elements.begin(), elements.end(),
                                    [&](const LayoutElement& element)
                                    {
                                        return element.index == input.index &&
                                               !String_CompareCaseless(element.semantic, input.semantic);
                                    });
    return found == elements.end() ? nullptr : &*found;
}

std::span<const ShaderInput> InputsOf(const ShaderHeader& header)
{
    return {header.inputs, header.inputCount};
}

class MetalBackend final : public Backend
{
public:
    MetalBackend() = default;
    MetalBackend(const MetalBackend&) = delete;
    MetalBackend& operator=(const MetalBackend&) = delete;
    ~MetalBackend() override;

    bool Init(void* window, uint32_t width, uint32_t height, std::string* why);

    bool CanDrawTo(Format format) override;
    TextureId CreateTexture(const TextureDesc& desc) override;
    void DestroyTexture(TextureId texture) override;
    BufferId CreateBuffer(uint32_t size) override;
    BufferId CreateFixedBuffer(uint32_t size) override;
    void DestroyBuffer(BufferId buffer) override { buffers_.Remove(buffer); }
    ShaderCode TakesCode() const override { return ShaderCode::Metal; }
    ShaderId CreateShader(Stage stage, std::span<const uint8_t> bytecode) override;
    void DestroyShader(ShaderId shader) override;
    LayoutId CreateLayout(std::span<const LayoutElement> elements, ShaderId shader) override;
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
    void DropRead(ReadId read) override { reads_.Remove(read); }

    void CopyTexture(TextureId dest, uint32_t destSlice, uint32_t destLevel, uint32_t destX, uint32_t destY,
                     TextureId source, uint32_t sourceSlice, uint32_t sourceLevel, const Rect& rect) override;
    void ResolveTexture(TextureId dest, TextureId source) override;

    void ClearColor(TextureId target, const float (&color)[4]) override;
    void ClearDepth(TextureId target, bool clearDepth, bool clearStencil, float depth, uint8_t stencil) override;
    void Discard(TextureId target) override;

    void Draw(const DrawCall& draw) override;
    uint32_t TakeDrawsLeftOut() override;

    void Submit() override;
    void WaitIdle() override;
    CardTimes TakeCardTimes() override;

    TextureId BackBuffer() override { return image_; }
    void BackBufferSize(uint32_t* width, uint32_t* height) override;
    void Present(uint32_t syncInterval, int64_t showAt) override;
    void Resize(uint32_t width, uint32_t height) override;

private:
    using Pipeline = render::Pipeline<PipelineObject>;
    struct PipelineJob
    {
        PipelineKey key;
        std::array<std::span<const uint8_t>, kStageCount> code;
        Owned<MTL::Function> vertex;
        std::vector<ShaderInput> inputs;
        uint32_t vertexBuffers = 0; // those that the vertex shader has itself
        std::vector<LayoutElement> layout;
    };
    using PipelineMap = std::unordered_map<PipelineKey, Pipeline, BytesHash<PipelineKey>, BytesEqual<PipelineKey>>;

    // The pipelines that models are drawn with, found by their states' index here and their pixel shader. Ready ones only.
    struct ModelPipelines
    {
        std::vector<PipelineKey> states;
        std::unordered_map<uint64_t, const PipelineObject*> pipelines;
    };

    struct ModelOrder
    {
        ShaderId pixel;
        uint32_t index; // in the DrawCall
    };

    // What the GPU has been given.
    struct Submitted
    {
        uint64_t fence;
        Owned<MTL::CommandBuffer> commands;
        bool isDrawing;
    };

    enum class Use
    {
        Vertices, // or constants or raw memory, all by the vertex shader
        Other,
    };

    Owned<MTL::Buffer> NewBuffer(uint64_t size, bool isShared) const;
    std::unique_ptr<Buffer> MakeBuffer(uint32_t size) const;
    std::unique_ptr<Texture> MakeTexture(const TextureDesc& desc) const;
    bool CreateImage(uint32_t width, uint32_t height);
    uint32_t SamplesOf(uint32_t wanted) const;

    // "The list" is all that's given to Metal between two submits: copies to what nothing in it uses yet, then the rest.
    MTL::CommandBuffer* List();
    MTL::BlitCommandEncoder* Copies();
    MTL::BlitCommandEncoder* Ahead();
    MTL::BlitCommandEncoder* CopiesTo(uint64_t* usedIn, bool isModels);
    void EndPass();
    void EndCopies();
    void Commit(Owned<MTL::CommandBuffer> commands, bool isDrawing);
    void Flush();
    bool IsComplete(uint64_t fence) const;
    void WaitFor(uint64_t fence) const;
    uint64_t UseFence() const { return recorded_ ? nextFence_ : lastFence_; }
    void Collect();

    std::unique_ptr<UploadBlock> MakeUploadBlock(uint32_t size) const; // on any thread
    BufferId AddUploadBuffer(const UploadBlock& block);
    UploadSpace AllocateUpload(UploadArena& arena, uint32_t size, uint32_t alignment);
    static void RetireUploads(UploadArena& arena, uint64_t fence);
    void ReclaimUploads(UploadArena& arena);
    UploadSpace AllocateStaging(uint64_t size, uint32_t alignment);

    void ClearNow(Texture& texture);
    void UseTexture(Texture& texture, bool isReplaced = false); // for anything but being drawn to
    void LeavePass(const Texture& texture);
    Texture* RefreshShadow(Texture& texture);
    MTL::Texture* ViewOf(Texture& texture, const TextureBinding& binding) const;
    MTL::Texture* BlankFor(ViewKind view);
    MTL::SamplerState* FindSampler(SamplerState state);
    MTL::DepthStencilState* FindDepthState(const PipelineState& state, bool hasDepth);
    Owned<MTL::Buffer> CopyForReading(Texture& texture, uint32_t slice, uint32_t level, uint32_t* rowBytes,
                                      uint32_t* rows);
    Owned<MTL::Buffer> CopyForReading(Buffer& buffer, uint32_t offset, uint32_t size);

    Owned<MTL::Function> LoadFunction(std::span<const uint8_t> code, const ShaderHeader& header, uint32_t samples) const;
    PipelineKey KeyOf(const DrawCall& draw, const FoundTargets& targets) const;
    const PipelineObject* FindPipeline(const PipelineKey& key, bool waits, bool isReplaceable, bool* isComing);
    std::optional<PipelineJob> MakePipelineJob(const PipelineKey& key) const;
    PipelineObject MakePipeline(const PipelineJob& job) const; // on any thread

    // For the draw being put together: what it reads and writes, then its pass, then all that's set in that.
    void BeginDraw(const FoundTargets& targets);
    FoundTargets FindTargets(const DrawCall& draw) const;
    Buffer* PrepareRead(const BufferSlice& slice, Use use, uint32_t* size);
    BufferPlace ConstantsOf(const BufferSlice& slice, Stage stage);
    BufferPlace RawOf(const BufferSlice& slice);
    bool SetTargets(const DrawCall& draw, const FoundTargets& targets, bool depthRead); // false when none of it shows
    void OpenPass(const FoundTargets& targets);
    void SetPipeline(const PipelineObject& pipeline);
    void SetBuffer(Stage stage, uint32_t index, const BufferPlace& place);
    void SetTexture(Stage stage, uint32_t index, MTL::Texture* texture);
    void SetSamplerState(Stage stage, uint32_t index, MTL::SamplerState* sampler);

    void DrawModels(const DrawCall& draw);
    const PipelineObject* FindModelPipeline(const DrawCall& draw, uint32_t states, ShaderId pixel, bool hasGeneral);
    uint32_t FindModelStates(const PipelineKey& key);
    void OrderModels(const DrawCall& draw);
    void EndTogether();

    Owned<MTL::Device> device_; // goes last
    Owned<MTL::CommandQueue> queue_;
    CA::MetalLayer* layer_ = nullptr;
    void* window_ = nullptr;
    uint32_t shownInterval_ = UINT32_MAX; // the last that a picture was shown with

    mutable std::deque<Submitted> submitted_; // that hadn't finished when last looked at
    mutable uint64_t done_ = 0;               // the last fence that had
    mutable CardTimes times_{};
    uint64_t lastFence_ = 0; // the last one given out
    uint64_t nextFence_ = 1;

    Owned<MTL::CommandBuffer> list_; // these are null until something needs them
    Owned<MTL::CommandBuffer> aheadList_;
    Owned<MTL::BlitCommandEncoder> copies_;
    Owned<MTL::BlitCommandEncoder> ahead_;
    Owned<MTL::RenderCommandEncoder> draws_;
    Pass pass_;
    uint64_t listSerial_ = 1;
    uint64_t passSerial_ = 0;
    uint64_t stretch_ = 0; // of a pass, up to where draws wait for the ones before
    uint64_t drawSerial_ = 0;
    bool recorded_ = false; // whether the list has anything worth submitting

    bool needsNewPass_ = false; // for the draw being put together, like the next ones
    bool needsBarrier_ = false;
    std::vector<Buffer*> drawReads_;
    std::vector<Buffer*> drawWrites_;

    TextureId image_ = TextureId::None; // copied to the window's each time it's shown
    std::array<uint64_t, kFramesInFlight> frameFences_{};
    uint32_t frame_ = 0;

    SlotMap<TextureId, Texture> textures_;
    SlotMap<BufferId, Buffer> buffers_;
    SlotMap<ShaderId, Shader> shaders_;
    SlotMap<ReadId, PendingRead> reads_;
    SlotMap<ModelId, Model> models_;
    std::vector<uint32_t> modelPlaces_;                     // given back
    uint32_t modelPlacesUsed_ = 0;                          // ever
    std::deque<std::pair<uint64_t, uint32_t>> modelGraves_; // places with the fence that frees them
    std::vector<std::unique_ptr<UploadBlock>> modelBlocks_;
    std::vector<TextureId> strayed_; // models' textures that have to be cleared before they're read
    ModelPipelines modelPipelines_;
    std::vector<ModelOrder> modelOrder_;
    std::vector<Layout> layouts_;
    PipelineMap pipelines_;
    const PipelineMap::value_type* lastPipeline_ = nullptr; // a ready one
    std::unordered_map<SamplerState, Owned<MTL::SamplerState>, BytesHash<SamplerState>, BytesEqual<SamplerState>>
        samplers_;
    std::unordered_map<DepthKey, Owned<MTL::DepthStencilState>, BytesHash<DepthKey>, BytesEqual<DepthKey>> depthStates_;
    std::array<Owned<MTL::Texture>, kViewKindCount> blanks_;
    uint32_t drawsLeftOut_ = 0;
    bool canDrawTogether_ = false; // whether the last picture with DrawCall::together's had all their pipelines
    bool hasTogether_ = false;     // this one has any
    bool lacksTogether_ = false;   // and not all of their pipelines
    PipelineWorkers<PipelineObject, PipelineJob> pipelineWorkers_;

    UploadArena slices_;  // the caller's, until Submit
    UploadArena staging_; // copied from, until the list is submitted
    SpareBlocks<UploadBlock> spareBlocks_;
    uint64_t stagingPending_ = 0;
    Owned<MTL::Buffer> zeros_;
    Owned<MTL::Texture> nowhere_; // a target for draws that have none, which leave it as it is
};

MetalBackend::~MetalBackend()
{
    pipelineWorkers_.Stop();
    if (queue_)
        MetalBackend::WaitIdle();
}

bool MetalBackend::Init(void* window, uint32_t width, uint32_t height, std::string* why)
{
    const Pool pool;
    device_ = NS::TransferPtr(MTL::CreateSystemDefaultDevice());
    if (!device_)
        return Fail(why, "no graphics card that has it");
    if (!device_->supportsBCTextureCompression())
        return Fail(why, "the graphics card can't read the game's textures");
    queue_ = NS::TransferPtr(device_->newCommandQueue());
    zeros_ = NewBuffer(kZerosSize, true); // which Metal fills with them
    if (!queue_ || !zeros_)
        return Fail(why, "no memory on the graphics card");
    window_ = window;
    layer_ = MakeLayer(window);
    if (!layer_)
        return Fail(why, "no way to show pictures in the window");
    layer_->setDevice(device_.get());
    layer_->setPixelFormat(PixelFormatOf(kBackBufferFormat));
    layer_->setFramebufferOnly(false); // so that pictures can be copied to it
    layer_->setMaximumDrawableCount(kFramesInFlight);

    pipelineWorkers_.Init([this](const PipelineJob& job) { return MakePipeline(job); }, {});
    spareBlocks_.Start([this] { return MakeUploadBlock(kUploadBlockSize); });
    const auto descriptor = New<MTL::TextureDescriptor>();
    descriptor->setPixelFormat(PixelFormatOf(kBackBufferFormat));
    descriptor->setUsage(MTL::TextureUsageRenderTarget);
    descriptor->setStorageMode(MTL::StorageModePrivate);
    nowhere_ = NS::TransferPtr(device_->newTexture(descriptor.get()));
    if (!nowhere_ || !CreateImage(width, height))
        return Fail(why, "no image for the window");
    return true;
}

bool MetalBackend::CreateImage(uint32_t width, uint32_t height)
{
    image_ = CreateTexture({kBackBufferFormat, TextureKind::Flat, width, height, 1, 1, 1, true});
    return image_ != TextureId::None;
}

uint32_t MetalBackend::SamplesOf(uint32_t wanted) const
{
    uint32_t count = std::max(wanted, 1u);
    while (count > 1 && !device_->supportsTextureSampleCount(count))
        count /= 2;
    return count;
}

Owned<MTL::Buffer> MetalBackend::NewBuffer(uint64_t size, bool isShared) const
{
    const MTL::ResourceOptions options =
        isShared ? MTL::ResourceStorageModeShared : MTL::ResourceStorageModePrivate;
    return NS::TransferPtr(device_->newBuffer(size, options));
}

std::unique_ptr<Buffer> MetalBackend::MakeBuffer(uint32_t size) const
{
    const Pool pool;
    auto buffer = std::make_unique<Buffer>();
    buffer->object = NewBuffer(AlignUp<uint64_t>(std::max(size, 1u), kBufferSizeStep), false);
    buffer->size = size;
    return buffer->object ? std::move(buffer) : nullptr;
}

std::unique_ptr<Texture> MetalBackend::MakeTexture(const TextureDesc& desc) const
{
    const MTL::PixelFormat format = PixelFormatOf(desc.format);
    if (!desc.width || !desc.height || !desc.depth || !desc.levels || format == MTL::PixelFormatInvalid)
        return nullptr;
    const Pool pool;
    auto texture = std::make_unique<Texture>();
    texture->desc = desc;
    texture->desc.samples = SamplesOf(desc.samples);
    texture->isTarget = desc.format == kDepthFormat || desc.target || desc.samples > 1;
    texture->layers = desc.kind == TextureKind::Array || desc.kind == TextureKind::Cube ? desc.depth : 1;

    const auto descriptor = New<MTL::TextureDescriptor>();
    const ViewKind view = desc.kind == TextureKind::Volume  ? ViewKind::Volume
                          : desc.kind == TextureKind::Cube  ? ViewKind::Cube
                          : desc.kind == TextureKind::Array ? ViewKind::Array
                          : desc.kind == TextureKind::Line  ? ViewKind::Line
                          : texture->desc.samples > 1       ? ViewKind::Multisample
                                                            : ViewKind::Flat;
    descriptor->setTextureType(TypeOf(view));
    descriptor->setPixelFormat(format);
    descriptor->setWidth(desc.width);
    descriptor->setHeight(texture->Height());
    descriptor->setDepth(desc.kind == TextureKind::Volume ? desc.depth : 1);
    descriptor->setArrayLength(desc.kind == TextureKind::Array ? desc.depth : 1);
    descriptor->setMipmapLevelCount(desc.levels);
    descriptor->setSampleCount(texture->desc.samples);
    descriptor->setStorageMode(MTL::StorageModePrivate);
    MTL::TextureUsage usage = MTL::TextureUsageShaderRead;
    if (texture->isTarget)
        usage |= MTL::TextureUsageRenderTarget;
    if (desc.format == kDepthFormat)
        usage |= MTL::TextureUsagePixelFormatView; // the stencil alone
    descriptor->setUsage(usage);
    texture->object = NS::TransferPtr(device_->newTexture(descriptor.get()));
    if (!texture->object)
        return nullptr;

    // Only targets start with zeros, as everything else is written whole before it's read.
    texture->clearsMain = texture->isTarget;
    texture->clearsStencil = desc.format == kDepthFormat;
    texture->color = MTL::ClearColor::Make(0.0, 0.0, 0.0, 0.0);
    return texture;
}

MTL::CommandBuffer* MetalBackend::List()
{
    if (!list_)
        list_ = NS::RetainPtr(queue_->commandBuffer());
    recorded_ = true;
    return list_.get();
}

MTL::BlitCommandEncoder* MetalBackend::Copies()
{
    if (!copies_)
    {
        const Pool pool;
        EndPass();
        copies_ = NS::RetainPtr(List()->blitCommandEncoder());
    }
    return copies_.get();
}

MTL::BlitCommandEncoder* MetalBackend::Ahead()
{
    if (!ahead_)
    {
        const Pool pool;
        aheadList_ = NS::RetainPtr(queue_->commandBuffer());
        ahead_ = NS::RetainPtr(aheadList_->blitCommandEncoder());
        recorded_ = true;
    }
    return ahead_.get();
}

// What nothing in the list has used can be written ahead of it, which doesn't break up a pass.
MTL::BlitCommandEncoder* MetalBackend::CopiesTo(uint64_t* usedIn, bool isModels)
{
    if (*usedIn != listSerial_ && !isModels)
        return Ahead();
    *usedIn = listSerial_;
    return Copies();
}

void MetalBackend::EndPass()
{
    if (!draws_)
        return;
    draws_->endEncoding();
    draws_.reset();
}

void MetalBackend::EndCopies()
{
    if (!copies_)
        return;
    copies_->endEncoding();
    copies_.reset();
}

void MetalBackend::Commit(Owned<MTL::CommandBuffer> commands, bool isDrawing)
{
    commands->commit();
    submitted_.push_back({nextFence_, std::move(commands), isDrawing});
}

// Hands the list to the GPU but, unlike Submit, leaves the caller's upload slices usable.
void MetalBackend::Flush()
{
    if (!recorded_)
        return;
    const Pool pool;
    EndPass();
    EndCopies();
    if (ahead_)
    {
        ahead_->endEncoding();
        ahead_.reset();
        Commit(std::move(aheadList_), false);
    }
    if (list_)
        Commit(std::move(list_), true);
    lastFence_ = nextFence_++;
    recorded_ = false;
    ++listSerial_;
    RetireUploads(staging_, lastFence_);
    stagingPending_ = 0;
    Collect();
}

bool MetalBackend::IsComplete(uint64_t fence) const
{
    if (done_ >= fence)
        return true;
    const Pool pool;
    while (!submitted_.empty() && submitted_.front().commands->status() >= MTL::CommandBufferStatusCompleted)
    {
        const Submitted& finished = submitted_.front();
        if (platform::ShowsFrameRate())
        {
            const double time = (finished.commands->GPUEndTime() - finished.commands->GPUStartTime()) * 1000.0;
            times_.all += time;
            times_.draws += finished.isDrawing ? time : 0.0;
        }
        submitted_.pop_front();
    }
    done_ = submitted_.empty() ? lastFence_ : std::min(submitted_.front().fence - 1, lastFence_);
    return done_ >= fence;
}

void MetalBackend::WaitFor(uint64_t fence) const
{
    const Waiting waiting;
    while (!IsComplete(fence) && !submitted_.empty())
        submitted_.front().commands->waitUntilCompleted();
}

void MetalBackend::Collect()
{
    for (; !modelGraves_.empty() && IsComplete(modelGraves_.front().first); modelGraves_.pop_front())
        modelPlaces_.push_back(modelGraves_.front().second);
    ReclaimUploads(slices_);
    ReclaimUploads(staging_);
}

std::unique_ptr<UploadBlock> MetalBackend::MakeUploadBlock(uint32_t size) const
{
    const Pool pool;
    auto block = std::make_unique<UploadBlock>();
    // Shaders see more constants than they may have been given, so the last ones have room after them.
    block->object = NewBuffer(uint64_t{size} + kConstantRange, true);
    block->size = size;
    return block->object ? std::move(block) : nullptr;
}

BufferId MetalBackend::AddUploadBuffer(const UploadBlock& block)
{
    auto buffer = std::make_unique<Buffer>();
    buffer->object = block.object;
    buffer->size = block.size;
    buffer->fixed = true;
    return buffers_.Add(std::move(buffer));
}

UploadSpace MetalBackend::AllocateUpload(UploadArena& arena, uint32_t size, uint32_t alignment)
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
void MetalBackend::RetireUploads(UploadArena& arena, uint64_t fence)
{
    for (std::unique_ptr<UploadBlock>& block : arena.full)
    {
        block->fence = fence;
        arena.busy.push_back(std::move(block));
    }
    arena.full.clear();
}

void MetalBackend::ReclaimUploads(UploadArena& arena)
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
        else
            buffers_.Remove(block->id);
    }
}

// Call it before recording, since it may submit what there is to keep the memory for copies in bounds.
UploadSpace MetalBackend::AllocateStaging(uint64_t size, uint32_t alignment)
{
    if (size > UINT32_MAX - alignment)
        return {};
    if (stagingPending_ + size > kMaxPendingStaging)
        Flush();
    stagingPending_ += size;
    return AllocateUpload(staging_, static_cast<uint32_t>(size), alignment);
}

// A pass of its own for a clear that no draw came after, or that has more than one slice.
void MetalBackend::ClearNow(Texture& texture)
{
    const Pool pool;
    EndPass();
    EndCopies();
    const bool isVolume = texture.desc.kind == TextureKind::Volume;
    const uint32_t slices = isVolume ? texture.desc.depth : texture.layers;
    const auto descriptor = New<MTL::RenderPassDescriptor>();
    if (slices > 1)
        descriptor->setRenderTargetArrayLength(slices);
    const MTL::LoadAction keeps = texture.isDropped ? MTL::LoadActionDontCare : MTL::LoadActionLoad;
    if (texture.desc.format == kDepthFormat)
    {
        MTL::RenderPassDepthAttachmentDescriptor* const depth = descriptor->depthAttachment();
        depth->setTexture(texture.object.get());
        depth->setLoadAction(texture.clearsMain ? MTL::LoadActionClear : keeps);
        depth->setStoreAction(MTL::StoreActionStore);
        depth->setClearDepth(texture.depth);
        MTL::RenderPassStencilAttachmentDescriptor* const stencil = descriptor->stencilAttachment();
        stencil->setTexture(texture.object.get());
        stencil->setLoadAction(texture.clearsStencil ? MTL::LoadActionClear : keeps);
        stencil->setStoreAction(MTL::StoreActionStore);
        stencil->setClearStencil(texture.stencil);
    }
    else
    {
        MTL::RenderPassColorAttachmentDescriptor* const color = descriptor->colorAttachments()->object(0);
        color->setTexture(texture.object.get());
        color->setLoadAction(MTL::LoadActionClear);
        color->setStoreAction(MTL::StoreActionStore);
        color->setClearColor(texture.color);
    }
    List()->renderCommandEncoder(descriptor.get())->endEncoding();
    texture.clearsMain = texture.clearsStencil = texture.isDropped = false;
    texture.usedIn = listSerial_;
}

void MetalBackend::UseTexture(Texture& texture, bool isReplaced)
{
    if (isReplaced)
        texture.clearsMain = texture.clearsStencil = false;
    if (texture.clearsMain || texture.clearsStencil)
        ClearNow(texture);
    texture.isDropped = false;
}

void MetalBackend::LeavePass(const Texture& texture)
{
    if (draws_ && std::find(pass_.targets.begin(), pass_.targets.end(), texture.object.get()) != pass_.targets.end())
        EndPass();
}

bool MetalBackend::CanDrawTo(Format format)
{
    return PixelFormatOf(format) != MTL::PixelFormatInvalid && BlockLayoutOf(format).side == 1 && !IsWidened(format);
}

TextureId MetalBackend::CreateTexture(const TextureDesc& desc)
{
    std::unique_ptr<Texture> texture = MakeTexture(desc);
    return texture ? textures_.Add(std::move(texture)) : TextureId::None;
}

// Metal keeps what the lists use until they've finished.
void MetalBackend::DestroyTexture(TextureId texture)
{
    textures_.Remove(texture);
}

BufferId MetalBackend::CreateBuffer(uint32_t size)
{
    std::unique_ptr<Buffer> buffer = MakeBuffer(size);
    return buffer ? buffers_.Add(std::move(buffer)) : BufferId::None;
}

BufferId MetalBackend::CreateFixedBuffer(uint32_t size)
{
    std::unique_ptr<Buffer> buffer = MakeBuffer(size);
    if (!buffer)
        return BufferId::None;
    buffer->fixed = true;
    return buffers_.Add(std::move(buffer));
}

ModelId MetalBackend::CreateModel(const ModelDesc& desc)
{
    Buffer* const vertices = buffers_.Find(desc.vertices.buffer);
    Buffer* const indices = buffers_.Find(desc.indices.buffer);
    if (!vertices || !indices || !desc.vertices.size || desc.vertexConstants.size() > kMostVertexModelConstants ||
        desc.pixelConstants.size() > kMostPixelModelConstants)
        return ModelId::None;
    if (modelPlaces_.empty())
    {
        if (modelPlacesUsed_ == modelBlocks_.size() * kModelsPerBlock)
        {
            std::unique_ptr<UploadBlock> block = MakeUploadBlock(kModelsPerBlock * kModelConstantBytes);
            if (!block)
                return ModelId::None;
            modelBlocks_.push_back(std::move(block));
        }
        modelPlaces_.push_back(modelPlacesUsed_++);
    }

    auto model = std::make_unique<Model>();
    model->place = modelPlaces_.back();
    modelPlaces_.pop_back();
    const UploadBlock& block = *modelBlocks_[model->place / kModelsPerBlock];
    const uint32_t offset = model->place % kModelsPerBlock * kModelConstantBytes;
    model->vertexConstants = {block.object.get(), offset};
    std::memcpy(block.Memory() + offset, desc.vertexConstants.data(), desc.vertexConstants.size());
    if (!desc.pixelConstants.empty())
    {
        model->pixelConstants = {block.object.get(), offset + kMostVertexModelConstants};
        std::memcpy(block.Memory() + offset + kMostVertexModelConstants, desc.pixelConstants.data(),
                    desc.pixelConstants.size());
    }

    model->vertices = {vertices->object.get(), desc.vertices.offset};
    model->indices = {indices->object.get(), desc.indices.offset};
    model->indexType = desc.indexSize == 4 ? MTL::IndexTypeUInt32 : MTL::IndexTypeUInt16;
    model->indexCount = desc.indices.size / desc.indexSize;
    std::copy(std::begin(desc.pixel), std::end(desc.pixel), model->pixel);
    model->hasGeneral = desc.hasGeneral;
    for (const TextureBinding& binding : desc.textures)
    {
        Texture* const texture = textures_.Find(binding.texture);
        if (binding.slot >= kMaxModelTextureSlot || binding.slot - kFirstSharedSlot < kSharedSlots || !texture ||
            !Fits(texture->desc, binding.view))
            continue;
        texture->isModels = true;
        UseTexture(*texture);
        model->textures[binding.slot] = ViewOf(*texture, binding);
    }
    model->samplers.fill(FindSampler(DefaultSampler()));
    for (const SamplerBinding& binding : desc.samplers)
    {
        if (binding.slot < kMaxSamplerSlot)
            model->samplers[binding.slot] = FindSampler(binding.state);
    }
    return models_.Add(std::move(model));
}

void MetalBackend::DestroyModel(ModelId model)
{
    if (const std::unique_ptr<Model> removed = models_.Remove(model))
        modelGraves_.emplace_back(UseFence(), removed->place);
}

ShaderId MetalBackend::CreateShader(Stage stage, std::span<const uint8_t> bytecode)
{
    if (bytecode.empty())
        return ShaderId::None;
    auto shader = std::make_unique<Shader>();
    shader->stage = stage;
    shader->code = bytecode;
    if (stage == Stage::Vertex)
    {
        const ShaderCodeUse use(bytecode);
        if (ReadHeader(bytecode, &shader->declares))
            shader->function = LoadFunction(bytecode, shader->declares, 1);
        if (!shader->function)
            return ShaderId::None;
    }
    return shaders_.Add(std::move(shader));
}

void MetalBackend::DestroyShader(ShaderId shader)
{
    if (!shaders_.Remove(shader))
        return;
    lastPipeline_ = nullptr;
    modelPipelines_ = {};
    for (auto it = pipelines_.begin(); it != pipelines_.end();)
    {
        if (it->first.vertex == shader || it->first.pixel == shader)
        {
            pipelineWorkers_.WaitFor(it->second);
            it = pipelines_.erase(it);
        }
        else
            ++it;
    }
}

LayoutId MetalBackend::CreateLayout(std::span<const LayoutElement> elements, ShaderId shader)
{
    const Shader* const found = shaders_.Find(shader);
    if (!found || found->stage != Stage::Vertex)
        return LayoutId::None;
    Layout layout;
    layout.elements.assign(elements.begin(), elements.end());
    for (const ShaderInput& input : InputsOf(found->declares))
    {
        const LayoutElement* const element = ElementFor(elements, input);
        if (!element || element->stream >= kMaxVertexBuffers)
            return LayoutId::None;
        layout.streams |= 1u << element->stream;
    }
    layouts_.push_back(std::move(layout));
    return static_cast<LayoutId>(layouts_.size());
}

// Of a volume it writes the slices from the given one to the last. Depth comes as floats, and zeroes the stencil.
void MetalBackend::WriteTexture(TextureId texture, uint32_t slice, uint32_t level, const void* data, uint32_t rowPitch,
                                uint32_t slicePitch)
{
    Texture* const found = textures_.Find(texture);
    if (!found || !data || found->desc.samples > 1 || !found->Has(slice, level))
        return;

    const bool isVolume = found->desc.kind == TextureKind::Volume;
    const bool isDepth = found->desc.format == kDepthFormat;
    const bool isWidened = IsWidened(found->desc.format);
    const uint32_t slices = isVolume ? LevelSize(found->desc.depth, level) - slice : 1;
    const uint32_t width = LevelSize(found->desc.width, level);
    const uint32_t height = LevelSize(found->Height(), level);
    const BlockLayout block = BlockLayoutOf(found->desc.format);
    const uint32_t rows = (height + block.side - 1) / block.side;
    const size_t rowBytes = size_t{(width + block.side - 1) / block.side} * block.bytes;
    const uint64_t size = uint64_t{rowBytes} * rows * slices;
    const uint64_t stencilSize = isDepth ? uint64_t{width} * height : 0;
    const UploadSpace space = AllocateStaging(size + stencilSize, kTexelAlignment);
    if (!space.block)
        return;

    std::byte* const memory = space.block->Memory() + space.offset;
    const size_t bytes = std::min<size_t>(rowBytes, rowPitch);
    for (uint32_t z = 0; z < slices; ++z)
    {
        const auto* const from = static_cast<const std::byte*>(data) + size_t{z} * slicePitch;
        std::byte* const to = memory + size_t{z} * rows * rowBytes;
        for (uint32_t row = 0; row < rows; ++row)
        {
            if (isWidened)
                WidenRow(found->desc.format, from + size_t{row} * rowPitch, to + row * rowBytes,
                         std::min(width, rowPitch / 2));
            else
                std::memcpy(to + row * rowBytes, from + size_t{row} * rowPitch, bytes);
        }
    }
    if (stencilSize)
        std::memset(memory + size, 0, static_cast<size_t>(stencilSize));

    UseTexture(*found, found->IsOnePart());
    const Pool pool;
    MTL::BlitCommandEncoder* const copies = CopiesTo(&found->usedIn, found->isModels);
    MTL::Buffer* const buffer = space.block->object.get();
    const MTL::Size extent(width, height, slices);
    const MTL::Origin origin(0, 0, isVolume ? slice : 0);
    const uint32_t layer = isVolume ? 0 : slice;
    if (!isDepth)
    {
        copies->copyFromBuffer(buffer, space.offset, rowBytes, rowBytes * rows, extent, found->object.get(), layer,
                               level, origin);
        return;
    }
    copies->copyFromBuffer(buffer, space.offset, rowBytes, rowBytes * rows, extent, found->object.get(), layer, level,
                           origin, MTL::BlitOptionDepthFromDepthStencil);
    copies->copyFromBuffer(buffer, space.offset + size, width, stencilSize, extent, found->object.get(), layer, level,
                           origin, MTL::BlitOptionStencilFromDepthStencil);
}

void MetalBackend::WriteBuffer(BufferId buffer, uint32_t offset, const void* data, uint32_t size)
{
    Buffer* const found = buffers_.Find(buffer);
    if (!found || found->fixed || !data || offset >= found->size)
        return;
    size = std::min(size, found->size - offset);
    if (!size)
        return;
    const uint32_t copied = AlignUp(size, kCopyAlignment);
    const UploadSpace space = AllocateStaging(copied, kStagingAlignment);
    if (!space.block)
        return;
    std::memcpy(space.block->Memory() + space.offset, data, size);
    CopiesTo(&found->usedIn, false)
        ->copyFromBuffer(space.block->object.get(), space.offset, found->object.get(), offset, copied);
}

void MetalBackend::FillBuffer(BufferId buffer, uint32_t offset, const void* data, uint32_t size)
{
    const Buffer* const found = buffers_.Find(buffer);
    if (!found || !data || !size || offset > found->size || size > found->size - offset)
        return;
    const uint32_t copied = AlignUp(size, kCopyAlignment);
    const UploadSpace space = AllocateStaging(copied, kStagingAlignment);
    if (!space.block)
        return;
    std::memcpy(space.block->Memory() + space.offset, data, size);
    Ahead()->copyFromBuffer(space.block->object.get(), space.offset, found->object.get(), offset, copied);
}

BufferSlice MetalBackend::Upload(UploadKind kind, const void* data, uint32_t size)
{
    const uint32_t alignment = kind == UploadKind::Constants ? kConstantAlignment : kRawAlignment;
    if (!data || !size || size > UINT32_MAX - 2 * alignment)
        return {};
    const uint32_t padded = AlignUp(size, alignment);
    const UploadSpace space = AllocateUpload(slices_, padded, alignment);
    if (!space.block)
        return {};
    std::byte* const memory = space.block->Memory() + space.offset;
    std::memcpy(memory, data, size);
    std::memset(memory + size, 0, padded - size);
    if (space.block->id == BufferId::None)
        space.block->id = AddUploadBuffer(*space.block);
    return {space.block->id, space.offset, size};
}

MappedBuffer MetalBackend::CreateMappedBuffer(uint32_t size)
{
    const std::unique_ptr<UploadBlock> block = MakeUploadBlock(size);
    if (!block)
        return {};
    const BufferId buffer = AddUploadBuffer(*block);
    return {buffer, buffer == BufferId::None ? nullptr : block->Memory()};
}

Owned<MTL::Buffer> MetalBackend::CopyForReading(Texture& texture, uint32_t slice, uint32_t level, uint32_t* rowBytes,
                                                uint32_t* rows)
{
    const Pool pool;
    const uint32_t width = LevelSize(texture.desc.width, level);
    const uint32_t height = LevelSize(texture.Height(), level);
    const BlockLayout block = BlockLayoutOf(texture.desc.format);
    const bool isVolume = texture.desc.kind == TextureKind::Volume;
    *rowBytes = (width + block.side - 1) / block.side * block.bytes;
    *rows = (height + block.side - 1) / block.side;
    const uint64_t size = uint64_t{*rowBytes} * *rows;
    Owned<MTL::Buffer> memory = NewBuffer(size, true);
    if (!memory)
        return memory;
    UseTexture(texture);
    texture.usedIn = listSerial_;
    Copies()->copyFromTexture(texture.object.get(), isVolume ? 0 : slice, level, MTL::Origin(0, 0, isVolume ? slice : 0),
                              MTL::Size(width, height, 1), memory.get(), 0, *rowBytes, size,
                              texture.desc.format == kDepthFormat ? MTL::BlitOptionDepthFromDepthStencil
                                                                  : MTL::BlitOptionNone);
    return memory;
}

Owned<MTL::Buffer> MetalBackend::CopyForReading(Buffer& buffer, uint32_t offset, uint32_t size)
{
    const Pool pool;
    const uint32_t copied = AlignUp(size, kCopyAlignment);
    Owned<MTL::Buffer> memory = NewBuffer(copied, true);
    if (!memory)
        return memory;
    buffer.usedIn = listSerial_;
    Copies()->copyFromBuffer(buffer.object.get(), offset, memory.get(), 0, copied);
    return memory;
}

bool MetalBackend::ReadTexture(TextureId texture, uint32_t slice, uint32_t level, void* out, uint32_t rowPitch)
{
    Texture* const found = textures_.Find(texture);
    if (!found || !out || found->desc.samples > 1 || !found->Has(slice, level) || IsWidened(found->desc.format))
        return false;
    uint32_t rowBytes = 0;
    uint32_t rows = 0;
    const Owned<MTL::Buffer> memory = CopyForReading(*found, slice, level, &rowBytes, &rows);
    if (!memory)
        return false;
    Flush();
    WaitFor(lastFence_);
    for (uint32_t row = 0; row < rows; ++row)
        std::memcpy(static_cast<std::byte*>(out) + size_t{row} * rowPitch,
                    static_cast<const std::byte*>(memory->contents()) + size_t{row} * rowBytes,
                    std::min(rowBytes, rowPitch));
    return true;
}

bool MetalBackend::ReadBuffer(BufferId buffer, uint32_t offset, void* out, uint32_t size)
{
    Buffer* const found = buffers_.Find(buffer);
    if (!found || !out || offset > found->size || size > found->size - offset)
        return false;
    if (!size)
        return true;
    const Owned<MTL::Buffer> memory = CopyForReading(*found, offset, size);
    if (!memory)
        return false;
    Flush();
    WaitFor(lastFence_);
    std::memcpy(out, memory->contents(), size);
    return true;
}

ReadId MetalBackend::BeginReadTexture(TextureId texture)
{
    Texture* const found = textures_.Find(texture);
    if (!found || found->desc.kind != TextureKind::Flat || found->desc.samples > 1 ||
        found->desc.format == kDepthFormat || IsWidened(found->desc.format))
        return ReadId::None;
    auto read = std::make_unique<PendingRead>();
    read->memory = CopyForReading(*found, 0, 0, &read->rowBytes, &read->rows);
    read->fence = nextFence_;
    return read->memory ? reads_.Add(std::move(read)) : ReadId::None;
}

ReadId MetalBackend::BeginReadBuffer(BufferId buffer, uint32_t offset, uint32_t size)
{
    Buffer* const found = buffers_.Find(buffer);
    if (!found || !size || offset > found->size || size > found->size - offset)
        return ReadId::None;
    auto read = std::make_unique<PendingRead>();
    read->memory = CopyForReading(*found, offset, size);
    read->rowBytes = size;
    read->rows = 1;
    read->fence = nextFence_;
    return read->memory ? reads_.Add(std::move(read)) : ReadId::None;
}

ReadState MetalBackend::FinishRead(ReadId read, bool wait, void* out, uint32_t rowPitch)
{
    const PendingRead* const pending = reads_.Find(read);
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
    const auto* const memory = static_cast<const std::byte*>(pending->memory->contents());
    for (uint32_t row = 0; row < pending->rows; ++row)
        std::memcpy(static_cast<std::byte*>(out) + size_t{row} * rowPitch, memory + size_t{row} * pending->rowBytes,
                    pending->rowBytes);
    reads_.Remove(read);
    return ReadState::Done;
}

// A copy of the texture as it is before the current draw, ready for shaders.
Texture* MetalBackend::RefreshShadow(Texture& texture)
{
    if (texture.shadow && texture.shadowDraw == drawSerial_)
        return texture.shadow.get();
    if (!texture.shadow)
        texture.shadow = MakeTexture(texture.desc);
    if (!texture.shadow)
        return nullptr;
    texture.shadowDraw = drawSerial_;
    Texture& shadow = *texture.shadow;
    UseTexture(texture);
    UseTexture(shadow, true);
    texture.usedIn = shadow.usedIn = listSerial_;
    Copies()->copyFromTexture(texture.object.get(), shadow.object.get());
    return &shadow;
}

void MetalBackend::CopyTexture(TextureId dest, uint32_t destSlice, uint32_t destLevel, uint32_t destX, uint32_t destY,
                               TextureId source, uint32_t sourceSlice, uint32_t sourceLevel, const Rect& rect)
{
    Texture* const to = textures_.Find(dest);
    Texture* from = textures_.Find(source);
    if (!to || !from || !to->Has(destSlice, destLevel) || !from->Has(sourceSlice, sourceLevel) ||
        to->desc.format != from->desc.format || to->desc.samples != from->desc.samples)
        return;

    const uint32_t destWidth = LevelSize(to->desc.width, destLevel);
    const uint32_t destHeight = LevelSize(to->Height(), destLevel);
    const uint32_t sourceWidth = LevelSize(from->desc.width, sourceLevel);
    const uint32_t sourceHeight = LevelSize(from->Height(), sourceLevel);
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
    const bool isWholeSource = !left && !top && width == sourceWidth && height == sourceHeight;
    const bool isWholeDest = !destX && !destY && width == destWidth && height == destHeight;
    if ((to->desc.samples > 1 || to->desc.format == kDepthFormat) && !(isWholeSource && isWholeDest))
        return; // Direct3D can't copy part of these
    if (const uint32_t side = BlockLayoutOf(to->desc.format).side; side > 1)
    {
        // Whole blocks, but for those that the texture itself only has a part of.
        width = std::min({AlignUp(width, side), sourceWidth - left, destWidth - destX});
        height = std::min({AlignUp(height, side), sourceHeight - top, destHeight - destY});
    }

    const bool isToVolume = to->desc.kind == TextureKind::Volume;
    const bool isFromVolume = from->desc.kind == TextureKind::Volume;
    if (to == from && destLevel == sourceLevel && (isToVolume || destSlice == sourceSlice))
    {
        ++drawSerial_;
        from = RefreshShadow(*from);
        if (!from)
            return;
    }
    UseTexture(*from);
    UseTexture(*to, isWholeDest && to->IsOnePart());
    from->usedIn = to->usedIn = listSerial_;
    Copies()->copyFromTexture(from->object.get(), isFromVolume ? 0 : sourceSlice, sourceLevel,
                              MTL::Origin(left, top, isFromVolume ? sourceSlice : 0), MTL::Size(width, height, 1),
                              to->object.get(), isToVolume ? 0 : destSlice, destLevel,
                              MTL::Origin(destX, destY, isToVolume ? destSlice : 0));
}

void MetalBackend::ResolveTexture(TextureId dest, TextureId source)
{
    Texture* const to = textures_.Find(dest);
    Texture* const from = textures_.Find(source);
    if (!to || !from || to == from || to->desc.samples > 1 || from->desc.samples <= 1 ||
        from->desc.format == kDepthFormat || to->desc.format != from->desc.format || to->desc.width != from->desc.width ||
        to->desc.height != from->desc.height)
        return;
    const Pool pool;
    UseTexture(*from);
    UseTexture(*to, to->IsOnePart());
    EndPass();
    EndCopies();
    from->usedIn = to->usedIn = listSerial_;
    const auto descriptor = New<MTL::RenderPassDescriptor>();
    MTL::RenderPassColorAttachmentDescriptor* const color = descriptor->colorAttachments()->object(0);
    color->setTexture(from->object.get());
    color->setLoadAction(MTL::LoadActionLoad);
    color->setStoreAction(MTL::StoreActionStoreAndMultisampleResolve);
    color->setResolveTexture(to->object.get());
    List()->renderCommandEncoder(descriptor.get())->endEncoding();
}

void MetalBackend::ClearColor(TextureId target, const float (&color)[4])
{
    Texture* const found = textures_.Find(target);
    if (!found || !found->isTarget || found->desc.format == kDepthFormat)
        return;
    LeavePass(*found);
    found->clearsMain = true;
    found->color = MTL::ClearColor::Make(color[0], color[1], color[2], color[3]);
    if (found->isModels)
        strayed_.push_back(target);
}

void MetalBackend::ClearDepth(TextureId target, bool clearDepth, bool clearStencil, float depth, uint8_t stencil)
{
    Texture* const found = textures_.Find(target);
    if (!found || found->desc.format != kDepthFormat || (!clearDepth && !clearStencil))
        return;
    LeavePass(*found);
    if (clearDepth)
    {
        found->clearsMain = true;
        found->depth = depth;
    }
    if (clearStencil)
    {
        found->clearsStencil = true;
        found->stencil = stencil;
    }
    if (found->isModels)
        strayed_.push_back(target);
}

void MetalBackend::Discard(TextureId target)
{
    Texture* const found = textures_.Find(target);
    if (!found || !found->isTarget)
        return;
    LeavePass(*found);
    found->isDropped = true;
}

MTL::Texture* MetalBackend::ViewOf(Texture& texture, const TextureBinding& binding) const
{
    const uint32_t firstLevel = std::min<uint32_t>(binding.firstLevel, texture.desc.levels - 1);
    const MTL::TextureType type = TypeOf(binding.view);
    const bool isDepth = texture.desc.format == kDepthFormat;
    const bool isStencil = IsStencil(binding.view);
    if (!firstLevel && !binding.components && !isDepth && type == texture.object->textureType())
        return texture.object.get();
    for (const ShaderView& view : texture.views)
    {
        if (view.kind == binding.view && view.firstLevel == firstLevel && view.components == binding.components)
            return view.view.get();
    }
    const Pool pool;
    MTL::TextureSwizzleChannels swizzle = MTL::TextureSwizzleChannels::Default();
    if (!isStencil && (isDepth || binding.components))
    {
        const auto component = [&](uint32_t place)
        { return SwizzleOf(binding.components ? UnpackComponent(binding.components, place) : place, isDepth); };
        swizzle = MTL::TextureSwizzleChannels::Make(component(0), component(1), component(2), component(3));
    }
    const bool hasLayers = binding.view == ViewKind::Cube || binding.view == ViewKind::Array;
    Owned<MTL::Texture> view = NS::TransferPtr(texture.object->newTextureView(
        isStencil ? MTL::PixelFormatX32_Stencil8 : PixelFormatOf(texture.desc.format), type,
        NS::Range::Make(firstLevel, texture.desc.levels - firstLevel),
        NS::Range::Make(0, hasLayers ? texture.layers : 1), swizzle));
    texture.views.push_back({binding.view, firstLevel, binding.components, view});
    return view.get();
}

// Zeros of the kind a shader declares, for a texture that it doesn't get.
MTL::Texture* MetalBackend::BlankFor(ViewKind view)
{
    Owned<MTL::Texture>& blank = blanks_[static_cast<size_t>(view)];
    if (blank)
        return blank.get();
    const Pool pool;
    const bool isMultisampled = view == ViewKind::Multisample || view == ViewKind::StencilMultisample;
    const auto descriptor = New<MTL::TextureDescriptor>();
    descriptor->setTextureType(TypeOf(view));
    descriptor->setPixelFormat(IsStencil(view) ? MTL::PixelFormatR8Uint : MTL::PixelFormatRGBA8Unorm);
    descriptor->setSampleCount(isMultisampled ? 4 : 1); // which they all have
    descriptor->setUsage(MTL::TextureUsageShaderRead | MTL::TextureUsageRenderTarget);
    descriptor->setStorageMode(MTL::StorageModePrivate);
    blank = NS::TransferPtr(device_->newTexture(descriptor.get()));
    if (!blank)
        return nullptr;

    // It's needed in the middle of a draw, so what makes it zeros goes ahead.
    if (isMultisampled)
    {
        const Owned<MTL::CommandBuffer> commands = NS::RetainPtr(queue_->commandBuffer());
        const auto pass = New<MTL::RenderPassDescriptor>();
        MTL::RenderPassColorAttachmentDescriptor* const color = pass->colorAttachments()->object(0);
        color->setTexture(blank.get());
        color->setLoadAction(MTL::LoadActionClear);
        color->setStoreAction(MTL::StoreActionStore);
        color->setClearColor(MTL::ClearColor::Make(0.0, 0.0, 0.0, 0.0));
        commands->renderCommandEncoder(pass.get())->endEncoding();
        commands->commit();
        return blank.get();
    }
    constexpr uint32_t kTexelBytes = 4;
    for (uint32_t face = 0; face < (view == ViewKind::Cube ? 6u : 1u); ++face)
        Ahead()->copyFromBuffer(zeros_.get(), 0, kTexelBytes, kTexelBytes, MTL::Size(1, 1, 1), blank.get(), face, 0,
                                MTL::Origin(0, 0, 0));
    return blank.get();
}

MTL::SamplerState* MetalBackend::FindSampler(SamplerState state)
{
    state.unused = 0;
    if (const auto known = samplers_.find(state); known != samplers_.end())
        return known->second.get();
    const Pool pool;
    const auto descriptor = New<MTL::SamplerDescriptor>();
    SetSampler(descriptor.get(), state);
    if (state.bias != 0.0f)
        SetBias(descriptor.get(), state.bias);
    return samplers_.emplace(state, NS::TransferPtr(device_->newSamplerState(descriptor.get()))).first->second.get();
}

MTL::DepthStencilState* MetalBackend::FindDepthState(const PipelineState& state, bool hasDepth)
{
    DepthKey key;
    std::memset(&key, 0, sizeof(key));
    if (hasDepth && state.depthEnable)
    {
        key.depthEnable = 1;
        key.depthWrite = state.depthWrite ? 1 : 0;
        key.depthFunc = state.depthFunc;
    }
    if (hasDepth && state.stencilEnable)
    {
        key.stencilEnable = 1;
        key.stencilReadMask = state.stencilReadMask;
        key.stencilWriteMask = state.stencilWriteMask;
        key.front = state.front;
        key.back = state.back;
    }
    if (const auto known = depthStates_.find(key); known != depthStates_.end())
        return known->second.get();

    const Pool pool;
    const auto descriptor = New<MTL::DepthStencilDescriptor>();
    descriptor->setDepthCompareFunction(key.depthEnable ? CompareOf(key.depthFunc) : MTL::CompareFunctionAlways);
    descriptor->setDepthWriteEnabled(key.depthWrite != 0);
    const auto faceOf = [&](const StencilFace& face)
    {
        auto stencil = New<MTL::StencilDescriptor>();
        stencil->setStencilFailureOperation(StencilOf(face.fail));
        stencil->setDepthFailureOperation(StencilOf(face.depthFail));
        stencil->setDepthStencilPassOperation(StencilOf(face.pass));
        stencil->setStencilCompareFunction(CompareOf(face.func));
        stencil->setReadMask(key.stencilReadMask);
        stencil->setWriteMask(key.stencilWriteMask);
        return stencil;
    };
    if (key.stencilEnable)
    {
        descriptor->setFrontFaceStencil(faceOf(key.front).get());
        descriptor->setBackFaceStencil(faceOf(key.back).get());
    }
    return depthStates_.emplace(key, NS::TransferPtr(device_->newDepthStencilState(descriptor.get())))
        .first->second.get();
}

Owned<MTL::Function> MetalBackend::LoadFunction(std::span<const uint8_t> code, const ShaderHeader& header,
                                                uint32_t samples) const
{
    const Pool pool;
    const Owned<MTL::Library> library =
        LoadLibrary(device_.get(), code.subspan(sizeof(ShaderHeader), header.librarySize));
    if (!library)
        return {};
    const NS::String* const name = NS::String::string(kFunctionName, NS::UTF8StringEncoding);
    if (!header.hasSamplesConstant)
        return NS::TransferPtr(library->newFunction(name));
    const auto constants = New<MTL::FunctionConstantValues>();
    constants->setConstantValue(&samples, MTL::DataTypeUInt, NS::UInteger{kSamplesConstant});
    NS::Error* error = nullptr;
    return NS::TransferPtr(library->newFunction(name, constants.get(), &error));
}

FoundTargets MetalBackend::FindTargets(const DrawCall& draw) const
{
    FoundTargets found;
    for (uint32_t i = 0; i < kMaxTargets; ++i)
    {
        Texture* const target = draw.pipeline.targets[i] ? textures_.Find(draw.targets[i]) : nullptr;
        if (!target || !target->isTarget || target->desc.format == kDepthFormat)
            continue;
        found.colors[i] = target;
        found.count = i + 1;
    }
    Texture* const depth = draw.pipeline.depthTarget ? textures_.Find(draw.depthTarget) : nullptr;
    if (depth && depth->desc.format == kDepthFormat)
        found.depth = depth;
    return found;
}

// What isn't there counts as no target, which is what the draw has set too.
PipelineKey MetalBackend::KeyOf(const DrawCall& draw, const FoundTargets& targets) const
{
    const PipelineState& state = draw.pipeline;
    PipelineKey key;
    std::memset(&key, 0, sizeof(key));
    key.vertex = state.vertex;
    key.pixel = state.pixel;
    key.layout = state.layout;
    key.samples = targets.depth ? targets.depth->desc.samples : 1;
    for (uint32_t i = 0; i < targets.count; ++i)
    {
        if (!targets.colors[i])
            continue;
        key.targets[i] = targets.colors[i]->desc.format;
        key.samples = targets.colors[i]->desc.samples;
        if (state.blend[i].enable)
            key.blend[i] = state.blend[i];
        else
            key.blend[i].writeMask = state.blend[i].writeMask;
    }
    key.depthTarget = targets.depth ? kDepthFormat : 0;
    key.alphaToCoverage = state.alphaToCoverage && key.targets[0] ? 1 : 0;
    key.instanced = state.instanced ? 1 : 0;
    const size_t layout = static_cast<size_t>(state.layout);
    if (layout && layout <= layouts_.size())
    {
        for (const VertexBufferBinding& binding : draw.vertexBuffers)
        {
            if (binding.slot < kMaxVertexBuffers && (layouts_[layout - 1].streams >> binding.slot & 1) &&
                buffers_.Find(binding.slice.buffer))
                key.strides[binding.slot] = binding.stride;
        }
    }
    return key;
}

// Null with *isComing when it's still being made.
const PipelineObject* MetalBackend::FindPipeline(const PipelineKey& key, bool waits, bool isReplaceable, bool* isComing)
{
    *isComing = false;
    const auto objectOf = [](const Pipeline& pipeline) { return pipeline.object.state ? &pipeline.object : nullptr; };
    if (lastPipeline_ && BytesEqual<PipelineKey>()(lastPipeline_->first, key))
        return objectOf(lastPipeline_->second);
    const auto [found, added] = pipelines_.try_emplace(key);
    std::optional<PipelineJob> job = added ? MakePipelineJob(key) : std::nullopt;
    if (!pipelineWorkers_.Get(found->second, added, std::move(job), isReplaceable, waits))
    {
        *isComing = true;
        return nullptr;
    }
    lastPipeline_ = &*found;
    return objectOf(found->second);
}

std::optional<MetalBackend::PipelineJob> MetalBackend::MakePipelineJob(const PipelineKey& key) const
{
    const Shader* const vertex = shaders_.Find(key.vertex);
    const Shader* const pixel = shaders_.Find(key.pixel);
    const size_t layout = static_cast<size_t>(key.layout);
    if (!vertex || vertex->stage != Stage::Vertex || (key.pixel != ShaderId::None && !pixel) || layout > layouts_.size())
        return std::nullopt;
    PipelineJob job{key};
    job.code[static_cast<size_t>(Stage::Vertex)] = vertex->code;
    if (pixel)
        job.code[static_cast<size_t>(Stage::Pixel)] = pixel->code;
    job.vertex = vertex->function;
    const std::span<const ShaderInput> inputs = InputsOf(vertex->declares);
    job.inputs.assign(inputs.begin(), inputs.end());
    job.vertexBuffers = vertex->declares.buffers;
    if (layout)
        job.layout = layouts_[layout - 1].elements;
    return job;
}

PipelineObject MetalBackend::MakePipeline(const PipelineJob& job) const
{
    const Pool pool;
    const PipelineKey& key = job.key;
    PipelineObject made;
    const auto descriptor = New<MTL::RenderPipelineDescriptor>();
    descriptor->setVertexFunction(job.vertex.get());

    uint32_t outputs = 0;
    if (const std::span<const uint8_t> code = job.code[static_cast<size_t>(Stage::Pixel)]; !code.empty())
    {
        const ShaderCodeUse use(code);
        ShaderHeader header;
        if (!ReadHeader(code, &header))
            return {};
        outputs = header.outputs;
        bool isNeeded = key.alphaToCoverage || header.doesMoreThanColor;
        for (uint32_t i = 0; i < kMaxTargets; ++i)
            isNeeded |= key.targets[i] && (outputs >> i & 1) && key.blend[i].writeMask;
        if (isNeeded)
        {
            const Owned<MTL::Function> function = LoadFunction(code, header, key.samples);
            if (!function)
                return {};
            descriptor->setFragmentFunction(function.get());
            made.textures = header.textures;
            made.samplers = header.samplers;
            made.buffers = header.buffers;
            std::copy(std::begin(header.views), std::end(header.views), made.views.begin());
        }
    }

    // The vertex streams get the buffers that the shader itself leaves, from the last one down.
    const auto vertices = New<MTL::VertexDescriptor>();
    std::array<uint32_t, kMaxVertexBuffers> ends{};
    made.streams.fill(kNoBuffer);
    uint32_t next = kBufferCount;
    for (const ShaderInput& input : job.inputs)
    {
        const LayoutElement* const element = ElementFor(job.layout, input);
        const MTL::VertexFormat format = element ? VertexFormatOf(element->format, input.type) : MTL::VertexFormatInvalid;
        if (format == MTL::VertexFormatInvalid)
            return {};
        uint8_t& place = made.streams[element->stream];
        if (place == kNoBuffer)
        {
            do
            {
                if (!next)
                    return {};
                --next;
            } while (job.vertexBuffers >> next & 1);
            place = static_cast<uint8_t>(next);
        }
        ends[element->stream] = std::max(ends[element->stream], element->offset + BlockLayoutOf(element->format).bytes);
        MTL::VertexAttributeDescriptor* const attribute = vertices->attributes()->object(input.location);
        attribute->setFormat(format);
        attribute->setOffset(element->offset);
        attribute->setBufferIndex(place);
    }
    for (uint32_t i = 0; i < kMaxVertexBuffers; ++i)
    {
        if (made.streams[i] == kNoBuffer)
            continue;
        MTL::VertexBufferLayoutDescriptor* const stream = vertices->layouts()->object(made.streams[i]);
        const bool isConstant = !key.strides[i];
        stream->setStride(isConstant ? AlignUp(ends[i], 4u) : key.strides[i]);
        stream->setStepFunction(isConstant      ? MTL::VertexStepFunctionConstant
                                : key.instanced ? MTL::VertexStepFunctionPerInstance
                                                : MTL::VertexStepFunctionPerVertex);
        stream->setStepRate(isConstant ? 0 : 1);
    }
    if (!job.inputs.empty())
        descriptor->setVertexDescriptor(vertices.get());

    bool hasTarget = key.depthTarget != 0;
    for (uint32_t i = 0; i < kMaxTargets; ++i)
    {
        if (!key.targets[i])
            continue;
        hasTarget = true;
        MTL::RenderPipelineColorAttachmentDescriptor* const target = descriptor->colorAttachments()->object(i);
        target->setPixelFormat(PixelFormatOf(key.targets[i]));
        SetBlend(target, outputs >> i & 1 ? key.blend[i] : BlendTarget{});
    }
    if (!hasTarget)
    {
        MTL::RenderPipelineColorAttachmentDescriptor* const target = descriptor->colorAttachments()->object(0);
        target->setPixelFormat(PixelFormatOf(kBackBufferFormat));
        target->setWriteMask(MTL::ColorWriteMaskNone);
    }
    if (key.depthTarget)
    {
        descriptor->setDepthAttachmentPixelFormat(PixelFormatOf(kDepthFormat));
        descriptor->setStencilAttachmentPixelFormat(PixelFormatOf(kDepthFormat));
    }
    descriptor->setRasterSampleCount(key.samples);
    descriptor->setAlphaToCoverageEnabled(key.alphaToCoverage && (outputs & 1));
    NS::Error* error = nullptr;
    made.state = NS::TransferPtr(device_->newRenderPipelineState(descriptor.get(), &error));
    return made;
}

void MetalBackend::BeginDraw(const FoundTargets& targets)
{
    ++drawSerial_;
    needsNewPass_ = needsBarrier_ = false;
    drawReads_.clear();
    drawWrites_.clear();
    for (Texture* const color : targets.colors)
    {
        if (color)
            color->targetDraw = drawSerial_;
    }
    if (targets.depth)
        targets.depth->targetDraw = drawSerial_;
}

// The buffer to read a slice from: a copy if the draw also writes the buffer, and null if there's nothing to read.
Buffer* MetalBackend::PrepareRead(const BufferSlice& slice, Use use, uint32_t* size)
{
    Buffer* const buffer = buffers_.Find(slice.buffer);
    *size = buffer && slice.offset < buffer->size ? std::min(slice.size, buffer->size - slice.offset) : 0;
    if (!*size)
        return nullptr;
    if (buffer->fixed)
        return buffer;
    if (buffer->memoryDraw != drawSerial_)
    {
        needsBarrier_ |= buffer->writtenIn == stretch_;
        needsNewPass_ |= use == Use::Other && buffer->writtenPass == passSerial_;
        drawReads_.push_back(buffer);
        return buffer;
    }

    if (!buffer->shadow)
        buffer->shadow = MakeBuffer(buffer->size);
    if (!buffer->shadow)
        return nullptr;
    buffer->usedIn = buffer->shadow->usedIn = listSerial_;
    const uint32_t offset = slice.offset / kCopyAlignment * kCopyAlignment;
    Copies()->copyFromBuffer(buffer->object.get(), offset, buffer->shadow->object.get(), offset,
                             AlignUp(slice.offset + *size - offset, kCopyAlignment));
    return buffer->shadow.get();
}

BufferPlace MetalBackend::ConstantsOf(const BufferSlice& slice, Stage stage)
{
    uint32_t size = 0;
    const Buffer* const buffer = PrepareRead(slice, stage == Stage::Vertex ? Use::Vertices : Use::Other, &size);
    return buffer ? BufferPlace{buffer->object.get(), slice.offset} : BufferPlace{zeros_.get(), 0};
}

BufferPlace MetalBackend::RawOf(const BufferSlice& slice)
{
    uint32_t size = 0;
    const Buffer* const buffer = PrepareRead(slice, Use::Vertices, &size);
    return buffer ? BufferPlace{buffer->object.get(), slice.offset} : BufferPlace{zeros_.get(), 0};
}

void MetalBackend::OpenPass(const FoundTargets& targets)
{
    const Pool pool;
    // A clear of several slices isn't one that a draw's own pass can do.
    const auto clearSlices = [&](Texture& texture)
    {
        const bool isSingle = texture.layers == 1 && (texture.desc.kind != TextureKind::Volume || texture.desc.depth == 1);
        if (!isSingle && (texture.clearsMain || texture.clearsStencil))
            ClearNow(texture);
    };
    for (Texture* const color : targets.colors)
    {
        if (color)
            clearSlices(*color);
    }
    if (targets.depth)
        clearSlices(*targets.depth);
    EndPass();
    EndCopies();

    pass_ = {};
    pass_.width = pass_.height = UINT32_MAX;
    const auto descriptor = New<MTL::RenderPassDescriptor>();
    const auto attach = [&](MTL::RenderPassAttachmentDescriptor* attachment, Texture& texture, bool clears)
    {
        attachment->setTexture(texture.object.get());
        attachment->setLoadAction(clears              ? MTL::LoadActionClear
                                  : texture.isDropped ? MTL::LoadActionDontCare
                                                      : MTL::LoadActionLoad);
        attachment->setStoreAction(MTL::StoreActionStore);
        pass_.width = std::min(pass_.width, texture.desc.width);
        pass_.height = std::min(pass_.height, texture.Height());
        texture.usedIn = listSerial_;
    };
    const auto isBegun = [](Texture& texture) { texture.clearsMain = texture.clearsStencil = texture.isDropped = false; };
    for (uint32_t i = 0; i < targets.count; ++i)
    {
        Texture* const texture = targets.colors[i];
        if (!texture)
            continue;
        MTL::RenderPassColorAttachmentDescriptor* const color = descriptor->colorAttachments()->object(i);
        attach(color, *texture, texture->clearsMain);
        color->setClearColor(texture->color);
        pass_.targets[i] = texture->object.get();
        isBegun(*texture);
    }
    if (Texture* const texture = targets.depth)
    {
        MTL::RenderPassDepthAttachmentDescriptor* const depth = descriptor->depthAttachment();
        attach(depth, *texture, texture->clearsMain);
        depth->setClearDepth(texture->depth);
        MTL::RenderPassStencilAttachmentDescriptor* const stencil = descriptor->stencilAttachment();
        attach(stencil, *texture, texture->clearsStencil);
        stencil->setClearStencil(texture->stencil);
        pass_.targets[kMaxTargets] = texture->object.get();
        isBegun(*texture);
    }
    if (!targets.count && !targets.depth)
    {
        MTL::RenderPassColorAttachmentDescriptor* const color = descriptor->colorAttachments()->object(0);
        color->setTexture(nowhere_.get());
        color->setLoadAction(MTL::LoadActionDontCare);
        color->setStoreAction(MTL::StoreActionDontCare);
        pass_.width = pass_.height = 1;
    }
    draws_ = NS::RetainPtr(List()->renderCommandEncoder(descriptor.get()));
    draws_->setFrontFacingWinding(MTL::WindingClockwise);
    ++passSerial_;
    ++stretch_;
}

// With what else is set next to the targets. It comes after all that the draw reads has been looked after.
bool MetalBackend::SetTargets(const DrawCall& draw, const FoundTargets& targets, bool depthRead)
{
    std::array<MTL::Texture*, kMaxTargets + 1> wanted{};
    bool hasClears = false;
    for (uint32_t i = 0; i < targets.count; ++i)
    {
        wanted[i] = targets.colors[i] ? targets.colors[i]->object.get() : nullptr;
        hasClears |= targets.colors[i] && targets.colors[i]->clearsMain;
    }
    if (targets.depth)
    {
        wanted[kMaxTargets] = targets.depth->object.get();
        hasClears |= targets.depth->clearsMain || targets.depth->clearsStencil;
    }
    // A shader only sees what of the depth had been there before the pass, which so mustn't change it.
    const bool depthWritten = targets.depth && WritesDepthOrStencil(draw.pipeline);
    if (!draws_ || needsNewPass_ || hasClears || pass_.targets != wanted || (depthRead && pass_.writesDepth) ||
        (depthWritten && pass_.readsDepth))
        OpenPass(targets);
    else if (needsBarrier_)
    {
        draws_->memoryBarrier(MTL::BarrierScopeBuffers, MTL::RenderStageVertex, MTL::RenderStageVertex);
        ++stretch_;
    }
    pass_.readsDepth |= depthRead;
    pass_.writesDepth |= depthWritten;
    for (Buffer* const buffer : drawReads_)
    {
        buffer->usedIn = listSerial_;
        buffer->readIn = stretch_;
    }
    for (Buffer* const buffer : drawWrites_)
    {
        buffer->usedIn = listSerial_;
        buffer->writtenIn = stretch_;
        buffer->writtenPass = passSerial_;
    }

    const auto side = [](int32_t first, int32_t end, uint32_t most)
    {
        const uint32_t from = std::min(static_cast<uint32_t>(std::max(first, 0)), most);
        const uint32_t to = std::min(static_cast<uint32_t>(std::max(end, 0)), most);
        return std::pair(NS::UInteger{from}, NS::UInteger{to > from ? to - from : 0});
    };
    MTL::ScissorRect scissor;
    std::tie(scissor.x, scissor.width) = side(draw.scissor.left, draw.scissor.right, pass_.width);
    std::tie(scissor.y, scissor.height) = side(draw.scissor.top, draw.scissor.bottom, pass_.height);
    if (!scissor.width || !scissor.height)
    {
        if (draw.memory.empty())
            return false;
        scissor = {0, 0, 1, 1}; // Metal takes no empty one, and what it writes still counts
    }

    const bool isFirst = !pass_.isStarted;
    pass_.isStarted = true;
    if (isFirst || std::memcmp(&pass_.scissor, &draw.scissor, sizeof(Rect)) != 0)
    {
        pass_.scissor = draw.scissor;
        draws_->setScissorRect(scissor);
    }
    if (isFirst || std::memcmp(&pass_.viewport, &draw.viewport, sizeof(Viewport)) != 0)
    {
        pass_.viewport = draw.viewport;
        draws_->setViewport({draw.viewport.x, draw.viewport.y, draw.viewport.width, draw.viewport.height,
                             std::clamp(draw.viewport.minZ, 0.0f, 1.0f), std::clamp(draw.viewport.maxZ, 0.0f, 1.0f)});
    }
    const PipelineState& state = draw.pipeline;
    const RasterState raster = {state.depthBias, state.slopeDepthBias, state.cull, state.fill};
    if (isFirst || !(pass_.raster == raster))
    {
        pass_.raster = raster;
        draws_->setCullMode(CullOf(state.cull));
        draws_->setTriangleFillMode(state.fill == D3D11_FILL_WIREFRAME ? MTL::TriangleFillModeLines
                                                                       : MTL::TriangleFillModeFill);
        draws_->setDepthBias(static_cast<float>(state.depthBias), state.slopeDepthBias, 0.0f);
    }
    MTL::DepthStencilState* const depth = FindDepthState(state, targets.depth != nullptr);
    if (isFirst || pass_.depth != depth)
    {
        pass_.depth = depth;
        draws_->setDepthStencilState(depth);
    }
    if (isFirst || std::memcmp(pass_.blendFactor.data(), draw.blendFactor, sizeof(draw.blendFactor)) != 0)
    {
        std::memcpy(pass_.blendFactor.data(), draw.blendFactor, sizeof(draw.blendFactor));
        draws_->setBlendColor(draw.blendFactor[0], draw.blendFactor[1], draw.blendFactor[2], draw.blendFactor[3]);
    }
    if (isFirst || pass_.stencilRef != draw.stencilRef)
    {
        pass_.stencilRef = draw.stencilRef;
        draws_->setStencilReferenceValue(draw.stencilRef);
    }
    return true;
}

void MetalBackend::SetPipeline(const PipelineObject& pipeline)
{
    if (pass_.pipeline == pipeline.state.get())
        return;
    pass_.pipeline = pipeline.state.get();
    draws_->setRenderPipelineState(pass_.pipeline);
}

void MetalBackend::SetBuffer(Stage stage, uint32_t index, const BufferPlace& place)
{
    BufferPlace& now = pass_.buffers[static_cast<size_t>(stage)][index];
    const bool isSame = now.buffer == place.buffer;
    if (isSame && now.offset == place.offset)
        return;
    now = place;
    if (stage == Stage::Vertex)
        isSame ? draws_->setVertexBufferOffset(place.offset, index)
               : draws_->setVertexBuffer(place.buffer, place.offset, index);
    else
        isSame ? draws_->setFragmentBufferOffset(place.offset, index)
               : draws_->setFragmentBuffer(place.buffer, place.offset, index);
}

void MetalBackend::SetTexture(Stage stage, uint32_t index, MTL::Texture* texture)
{
    MTL::Texture*& now = pass_.textures[static_cast<size_t>(stage)][index];
    if (now == texture)
        return;
    now = texture;
    stage == Stage::Vertex ? draws_->setVertexTexture(texture, index) : draws_->setFragmentTexture(texture, index);
}

void MetalBackend::SetSamplerState(Stage stage, uint32_t index, MTL::SamplerState* sampler)
{
    MTL::SamplerState*& now = pass_.samplers[static_cast<size_t>(stage)][index];
    if (now == sampler)
        return;
    now = sampler;
    stage == Stage::Vertex ? draws_->setVertexSamplerState(sampler, index)
                           : draws_->setFragmentSamplerState(sampler, index);
}

// The pixel shader doesn't count: each model has its own.
uint32_t MetalBackend::FindModelStates(const PipelineKey& key)
{
    constexpr size_t kMostStates = 1024;
    ModelPipelines& models = modelPipelines_;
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
const PipelineObject* MetalBackend::FindModelPipeline(const DrawCall& draw, uint32_t states, ShaderId pixel,
                                                      bool hasGeneral)
{
    const uint64_t place = uint64_t{states} << 32 | static_cast<uint32_t>(pixel);
    if (const auto known = modelPipelines_.pipelines.find(place); known != modelPipelines_.pipelines.end())
        return known->second;

    PipelineKey key = modelPipelines_.states[states];
    key.pixel = pixel;
    const ShaderId general = draw.pipeline.pixel;
    const bool isReplaceable = hasGeneral && general != ShaderId::None && general != pixel;
    bool isComing = false;
    const PipelineObject* pipeline = FindPipeline(key, draw.waits, isReplaceable, &isComing);
    if (!isComing)
    {
        modelPipelines_.pipelines.emplace(place, pipeline);
        return pipeline;
    }
    if (isReplaceable)
    {
        key.pixel = general;
        pipeline = FindPipeline(key, draw.waits, false, &isComing);
    }
    if (isComing)
        ++drawsLeftOut_;
    return pipeline;
}

// Solid models look the same in any order, so those with the same shader come together. The alpha test's keep theirs,
// as it's used for layers that lie on each other.
void MetalBackend::OrderModels(const DrawCall& draw)
{
    const PipelineState& state = draw.pipeline;
    const bool isSolid = state.pixel != ShaderId::None && state.depthEnable && state.depthWrite &&
                         !state.stencilEnable && !draw.modelsTest &&
                         std::none_of(std::begin(state.blend), std::end(state.blend),
                                      [](const BlendTarget& blend) { return blend.enable != 0; });
    modelOrder_.clear();
    for (uint32_t i = 0; i < draw.models.size(); ++i)
    {
        const Model* const model = isSolid ? models_.Find(draw.models[i].model) : nullptr;
        modelOrder_.push_back({model ? model->pixel[0] : ShaderId::None, i});
    }
    if (isSolid)
        std::sort(modelOrder_.begin(), modelOrder_.end(), [](const ModelOrder& a, const ModelOrder& b)
                  { return std::tie(a.pixel, a.index) < std::tie(b.pixel, b.index); });
}

// Each needs little more than its buffers, as the rest was put in place when the model was made.
void MetalBackend::DrawModels(const DrawCall& draw)
{
    if (IsEmpty(draw))
        return;
    for (const TextureId texture : std::exchange(strayed_, {}))
    {
        if (Texture* const found = textures_.Find(texture))
            UseTexture(*found);
    }
    const FoundTargets targets = FindTargets(draw);
    BeginDraw(targets);
    const bool hasPixel = shaders_.Find(draw.pipeline.pixel) != nullptr;

    // The textures and samplers that they have in common, which are never one of the targets.
    std::array<MTL::Texture*, kSharedSlots> textures{};
    std::array<MTL::SamplerState*, kSharedSlots> samplers;
    samplers.fill(FindSampler(DefaultSampler()));
    for (const TextureBinding& binding : draw.textures)
    {
        const uint32_t slot = binding.slot - kFirstSharedSlot;
        Texture* const texture = textures_.Find(binding.texture);
        if (binding.stage != Stage::Pixel || slot >= kSharedSlots || !texture || !Fits(texture->desc, binding.view) ||
            texture->targetDraw == drawSerial_)
            continue;
        UseTexture(*texture);
        texture->usedIn = listSerial_;
        textures[slot] = ViewOf(*texture, binding);
    }
    for (const SamplerBinding& binding : draw.samplers)
    {
        const uint32_t slot = binding.slot - kFirstSharedSlot;
        if (binding.stage == Stage::Pixel && slot < kSharedSlots)
            samplers[slot] = FindSampler(binding.state);
    }

    const auto& vertexSlices = draw.constants[static_cast<uint32_t>(Stage::Vertex)];
    const auto& pixelSlices = draw.constants[static_cast<uint32_t>(Stage::Pixel)];
    const BufferPlace shared[] = {ConstantsOf(vertexSlices[0], Stage::Vertex), ConstantsOf(vertexSlices[1], Stage::Vertex),
                                  ConstantsOf(pixelSlices[0], Stage::Pixel)};
    // What bones draws have written has to be looked after before the pass, so all of them come first.
    for (const ModelDraw& each : draw.models)
        RawOf(each.bones);
    if (!SetTargets(draw, targets, false))
        return;
    SetBuffer(Stage::Vertex, 0, shared[0]);
    SetBuffer(Stage::Vertex, 1, shared[1]);
    SetBuffer(Stage::Vertex, kPictureConstants, {zeros_.get(), 0});

    const uint32_t states = FindModelStates(KeyOf(draw, targets));
    OrderModels(draw);
    for (const ModelOrder& order : modelOrder_)
    {
        const ModelDraw& each = draw.models[order.index];
        const Model* const model = models_.Find(each.model);
        if (!model || !each.count)
            continue;
        const ShaderId own = draw.modelsShare ? draw.pipeline.pixel : model->pixel[draw.modelsTest ? 1 : 0];
        const PipelineObject* const pipeline =
            FindModelPipeline(draw, states, hasPixel ? own : ShaderId::None, model->hasGeneral);
        if (!pipeline)
            continue;
        SetPipeline(*pipeline);
        SetBuffer(Stage::Vertex, 2, model->vertexConstants);
        SetBuffer(Stage::Vertex, kModelPlaceConstants, ConstantsOf(each.place, Stage::Vertex));
        SetBuffer(Stage::Vertex, kModelVertices, model->vertices);
        SetBuffer(Stage::Vertex, kModelBones, RawOf(each.bones));
        if (pipeline->buffers & 1)
            SetBuffer(Stage::Pixel, 0, shared[2]);
        if (pipeline->buffers & 2)
            SetBuffer(Stage::Pixel, 1, ConstantsOf(each.pixelDraw, Stage::Pixel));
        const bool isOwn = each.pixelConstants.buffer == BufferId::None && !draw.modelsShare;
        if (pipeline->buffers & 4)
            SetBuffer(Stage::Pixel, 2,
                      model->pixelConstants.buffer && isOwn ? model->pixelConstants
                                                            : ConstantsOf(each.pixelConstants, Stage::Pixel));
        for (uint64_t left = pipeline->textures; left; left &= left - 1)
        {
            const auto slot = static_cast<uint32_t>(std::countr_zero(left));
            const bool isShared = slot - kFirstSharedSlot < kSharedSlots;
            MTL::Texture* const texture = isShared                      ? textures[slot - kFirstSharedSlot]
                                          : slot < kMaxModelTextureSlot ? model->textures[slot]
                                                                        : nullptr;
            SetTexture(Stage::Pixel, slot, texture ? texture : BlankFor(pipeline->views[slot]));
        }
        for (uint32_t left = pipeline->samplers; left; left &= left - 1)
        {
            const auto slot = static_cast<uint32_t>(std::countr_zero(left));
            const bool isShared = slot - kFirstSharedSlot < kSharedSlots;
            SetSamplerState(Stage::Pixel, slot, isShared ? samplers[slot - kFirstSharedSlot] : model->samplers[slot]);
        }
        draws_->drawIndexedPrimitives(MTL::PrimitiveTypeTriangle, std::min(each.count, model->indexCount),
                                      model->indexType, model->indices.buffer, model->indices.offset);
    }
}

uint32_t MetalBackend::TakeDrawsLeftOut()
{
    EndTogether();
    return std::exchange(drawsLeftOut_, 0u);
}

// Those that belong together are only asked for until a whole picture's worth of them is there.
void MetalBackend::EndTogether()
{
    const bool lacksAny = std::exchange(lacksTogether_, false);
    if (std::exchange(hasTogether_, false))
        canDrawTogether_ = !lacksAny;
}

void MetalBackend::Draw(const DrawCall& draw)
{
    if (!draw.models.empty())
    {
        DrawModels(draw);
        return;
    }
    const PipelineState& state = draw.pipeline;
    const bool isIndexed = draw.indices.buffer != BufferId::None;
    if (!draw.count || IsEmpty(draw) || (isIndexed && !buffers_.Find(draw.indices.buffer)))
        return;
    bool isComing = false;
    const FoundTargets targets = FindTargets(draw);
    PipelineKey key = KeyOf(draw, targets);
    const bool isReplaceable = draw.generalPixel != ShaderId::None && draw.generalPixel != state.pixel;
    const bool waits = draw.waits || (draw.together && canDrawTogether_);
    const PipelineObject* pipeline = FindPipeline(key, waits, isReplaceable, &isComing);
    if (isComing && isReplaceable)
    {
        key.pixel = draw.generalPixel;
        pipeline = FindPipeline(key, waits, false, &isComing);
    }
    if (draw.together)
    {
        hasTogether_ = true;
        lacksTogether_ |= isComing;
        isComing |= !canDrawTogether_;
    }
    if (isComing)
        ++drawsLeftOut_;
    if (!pipeline || (draw.together && !canDrawTogether_))
        return;
    const ShaderHeader& vertex = shaders_.Find(state.vertex)->declares;

    BeginDraw(targets);
    for (const RawBinding& binding : draw.memory)
    {
        Buffer* const buffer = buffers_.Find(binding.slice.buffer);
        if (buffer && !buffer->fixed)
            buffer->memoryDraw = drawSerial_;
    }

    // Only what the shaders declare counts, and all of that is there: what isn't listed reads as zeros.
    const std::array<uint64_t, kStageCount> declaredTextures = {vertex.textures, pipeline->textures};
    const std::array<uint32_t, kStageCount> declaredSamplers = {vertex.samplers, pipeline->samplers};
    const std::array<uint32_t, kStageCount> declaredBuffers = {vertex.buffers, pipeline->buffers};
    std::array<std::array<MTL::Texture*, kMaxTextureSlot>, kStageCount> textures{};
    std::array<std::array<MTL::SamplerState*, kMaxSamplerSlot>, kStageCount> samplers{};
    bool depthRead = false;
    for (const TextureBinding& binding : draw.textures)
    {
        const auto stage = static_cast<size_t>(binding.stage);
        Texture* texture = textures_.Find(binding.texture);
        if (binding.slot >= kMaxTextureSlot || !(declaredTextures[stage] >> binding.slot & 1) ||
            static_cast<uint32_t>(binding.view) >= kViewKindCount || !texture || !Fits(texture->desc, binding.view))
            continue;
        if (texture->targetDraw != drawSerial_)
            UseTexture(*texture);
        else if (texture == targets.depth && !WritesDepthOrStencil(state))
        {
            UseTexture(*texture);
            depthRead = true;
        }
        else
            texture = RefreshShadow(*texture);
        if (!texture)
            continue;
        texture->usedIn = listSerial_;
        textures[stage][binding.slot] = ViewOf(*texture, binding);
    }
    for (const SamplerBinding& binding : draw.samplers)
    {
        if (binding.slot < kMaxSamplerSlot)
            samplers[static_cast<size_t>(binding.stage)][binding.slot] = FindSampler(binding.state);
    }

    std::array<std::array<BufferPlace, kBufferCount>, kStageCount> buffers{};
    std::array<BufferPlace, kBufferCount>& vertexBuffers = buffers[static_cast<size_t>(Stage::Vertex)];
    for (const uint8_t place : pipeline->streams)
    {
        if (place < kBufferCount)
            vertexBuffers[place] = {zeros_.get(), 0};
    }
    for (const VertexBufferBinding& binding : draw.vertexBuffers)
    {
        const uint32_t place = binding.slot < kMaxVertexBuffers ? pipeline->streams[binding.slot] : kNoBuffer;
        uint32_t size = 0;
        const Buffer* const buffer = place < kBufferCount ? PrepareRead(binding.slice, Use::Vertices, &size) : nullptr;
        if (buffer)
            vertexBuffers[place] = {buffer->object.get(), binding.slice.offset};
    }
    const uint32_t indexSize = draw.indexSize == 4 ? 4 : 2;
    BufferPlace indices{};
    uint32_t count = draw.count;
    if (isIndexed)
    {
        uint32_t size = 0;
        const Buffer* const buffer = PrepareRead(draw.indices, Use::Other, &size);
        if (!buffer || size / indexSize <= draw.first)
            return;
        indices = {buffer->object.get(), draw.indices.offset + draw.first * indexSize};
        count = std::min(count, size / indexSize - draw.first);
    }
    for (uint32_t stage = 0; stage < kStageCount; ++stage)
    {
        for (uint32_t slot = 0; slot < kConstantSlots; ++slot)
        {
            if (declaredBuffers[stage] >> slot & 1)
                buffers[stage][slot] = ConstantsOf(draw.constants[stage][slot], static_cast<Stage>(stage));
        }
    }
    for (const RawBinding& binding : draw.raw)
    {
        const uint32_t place = RawBufferOf(binding.slot);
        if (place < kBufferCount && (vertex.buffers >> place & 1))
            vertexBuffers[place] = RawOf(binding.slice);
    }
    for (const RawBinding& binding : draw.memory)
    {
        const uint32_t slot = binding.slot - kFirstMemorySlot;
        Buffer* const buffer = buffers_.Find(binding.slice.buffer);
        if (slot >= kMemoryCount || !(vertex.buffers >> (kMemory + slot) & 1) || !buffer || buffer->fixed ||
            !binding.slice.size || binding.slice.offset >= buffer->size)
            continue;
        needsBarrier_ |= buffer->writtenIn == stretch_ || buffer->readIn == stretch_;
        drawWrites_.push_back(buffer);
        vertexBuffers[kMemory + slot] = {buffer->object.get(), binding.slice.offset};
    }

    if (!SetTargets(draw, targets, depthRead))
        return;
    SetPipeline(*pipeline);
    for (uint32_t i = 0; i < kStageCount; ++i)
    {
        const auto stage = static_cast<Stage>(i);
        for (uint32_t index = 0; index < kBufferCount; ++index)
        {
            if (buffers[i][index].buffer)
                SetBuffer(stage, index, buffers[i][index]);
            else if (declaredBuffers[i] >> index & 1)
                SetBuffer(stage, index, {zeros_.get(), 0});
        }
        for (uint64_t left = declaredTextures[i]; left; left &= left - 1)
        {
            const auto slot = static_cast<uint32_t>(std::countr_zero(left));
            const ViewKind view = stage == Stage::Vertex ? vertex.views[slot] : pipeline->views[slot];
            SetTexture(stage, slot, textures[i][slot] ? textures[i][slot] : BlankFor(view));
        }
        for (uint32_t left = declaredSamplers[i]; left; left &= left - 1)
        {
            const auto slot = static_cast<uint32_t>(std::countr_zero(left));
            SetSamplerState(stage, slot, samplers[i][slot] ? samplers[i][slot] : FindSampler(DefaultSampler()));
        }
    }

    const MTL::PrimitiveType primitive = PrimitiveOf(state.topology);
    if (isIndexed)
        draws_->drawIndexedPrimitives(primitive, count, indexSize == 4 ? MTL::IndexTypeUInt32 : MTL::IndexTypeUInt16,
                                      indices.buffer, indices.offset, draw.instances, draw.baseVertex, 0);
    else
        draws_->drawPrimitives(primitive, draw.first, count, draw.instances);
}

void MetalBackend::Submit()
{
    Flush();
    RetireUploads(slices_, lastFence_);
    Collect();
}

void MetalBackend::WaitIdle()
{
    Flush();
    WaitFor(lastFence_);
    Collect();
}

CardTimes MetalBackend::TakeCardTimes()
{
    return std::exchange(times_, {});
}

void MetalBackend::BackBufferSize(uint32_t* width, uint32_t* height)
{
    const Texture* const texture = textures_.Find(image_);
    *width = texture ? texture->desc.width : 1;
    *height = texture ? texture->desc.height : 1;
}

void MetalBackend::Present(uint32_t syncInterval, int64_t)
{
    const Pool pool;
    Texture* const image = textures_.Find(image_);
    if (image)
        UseTexture(*image);
    Submit();
    EndTogether();
    pipelineWorkers_.NotePicture();

    const bool isCovered = IsCovered(window_);
    CA::MetalDrawable* drawable = nullptr;
    if (image && !isCovered)
    {
        const Waiting waiting;
        const CGSize size = layer_->drawableSize();
        const auto width = static_cast<double>(image->desc.width);
        const auto height = static_cast<double>(image->desc.height);
        if (size.width != width || size.height != height)
            layer_->setDrawableSize({width, height});
        if (std::exchange(shownInterval_, syncInterval) != syncInterval)
            layer_->setDisplaySyncEnabled(syncInterval != 0);
        drawable = layer_->nextDrawable();
    }
    if (drawable)
    {
        MTL::Texture* const shown = drawable->texture();
        Owned<MTL::CommandBuffer> commands = NS::RetainPtr(queue_->commandBuffer());
        MTL::BlitCommandEncoder* const copies = commands->blitCommandEncoder();
        copies->copyFromTexture(image->object.get(), 0, 0, MTL::Origin(0, 0, 0),
                                MTL::Size(std::min<NS::UInteger>(image->desc.width, shown->width()),
                                          std::min<NS::UInteger>(image->desc.height, shown->height()), 1),
                                shown, 0, 0, MTL::Origin(0, 0, 0));
        copies->endEncoding();
        if (syncInterval > 1)
            commands->presentDrawableAfterMinimumDuration(
                drawable, (syncInterval - 0.5) / std::max(platform::DisplayRefreshRate(), 1u));
        else
            commands->presentDrawable(drawable);
        Commit(std::move(commands), false);
        lastFence_ = nextFence_++;
    }
    else if (syncInterval) // nothing else would keep the game from running as fast as it can
        std::this_thread::sleep_for(std::chrono::duration<double>(static_cast<double>(syncInterval) /
                                                                  std::max(platform::DisplayRefreshRate(), 1u)));

    // Keeps the CPU from running more than kFramesInFlight frames ahead, the next one included.
    frameFences_[frame_] = lastFence_;
    frame_ = (frame_ + 1) % kFramesInFlight;
    WaitFor(frameFences_[frame_]);
    Collect();
}

void MetalBackend::Resize(uint32_t width, uint32_t height)
{
    if (!width || !height)
        return;
    DestroyTexture(image_);
    CreateImage(width, height);
}
} // namespace
} // namespace render::metal

namespace render
{
std::unique_ptr<Backend> CreateMetalBackend(void* window, uint32_t width, uint32_t height, std::string* why)
{
    auto backend = std::make_unique<metal::MetalBackend>();
    if (!backend->Init(window, width, height, why))
        return nullptr;
    return backend;
}
} // namespace render
