#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>

#include "render/ray_instance.h"

// The little of a graphics API that the renderer needs, with versions for Direct3D 12, Vulkan and Metal. Calls come from
// one thread at a time and take effect in order; numbers for formats and states are Direct3D's.
namespace render
{
using Format = uint32_t; // a DXGI_FORMAT
constexpr Format kDepthFormat = 20; // D32_FLOAT_S8X24_UINT, the only depth format; shaders read its depth as red

enum class TextureId : uint32_t
{
    None,
};
enum class BufferId : uint32_t
{
    None,
};
enum class ShaderId : uint32_t
{
    None,
};
enum class LayoutId : uint32_t
{
    None,
};
enum class ReadId : uint32_t
{
    None,
};
enum class ModelId : uint32_t
{
    None,
};

enum class ReadState
{
    Pending,
    Done,
    Failed,
};

struct Rect
{
    int32_t left;
    int32_t top;
    int32_t right;
    int32_t bottom;
};

enum class TextureKind : uint8_t
{
    Flat,
    Volume,
    Cube,
    Array,
    Line, // one texel high, for Texture1D
};

struct TextureDesc
{
    Format format;
    TextureKind kind;
    uint32_t width;
    uint32_t height;
    uint32_t depth;   // a volume's depth or an array's slices; 6 for a cube, else 1
    uint32_t levels;
    uint32_t samples; // 1, 2, 4 or 8; more than 1 only for flat targets
    bool target;      // drawn to: as depth and stencil with kDepthFormat, else as colour

    bool operator==(const TextureDesc&) const = default;
};

// How a shader declares a texture; the texture's kind must fit it.
enum class ViewKind : uint8_t
{
    Flat,        // Texture2D
    Volume,      // Texture3D
    Cube,        // TextureCube
    Array,       // Texture2DArray
    Multisample, // Texture2DMS
    Line,        // Texture1D
    Stencil,     // Texture2D<uint2> of a kDepthFormat texture, with the stencil value in green
    StencilMultisample, // Texture2DMS<uint2>, the same
};

enum class Stage : uint8_t
{
    Vertex,
    Pixel,
};
constexpr uint32_t kStageCount = 2;

// What a backend's shaders are compiled to.
enum class ShaderCode : uint8_t
{
    Dxbc, // Shader Model 5 bytecode
    Spirv,
    Metal, // see metal_shader.h
};
constexpr uint32_t kShaderCodeCount = 3;

constexpr uint32_t kMaxTargets = 4;
constexpr uint32_t kMaxVertexBuffers = 16;
constexpr uint32_t kMaxLayoutElements = 16;
constexpr uint32_t kMaxTextureSlot = 64;    // textures are t0 to t63
constexpr uint32_t kFirstRawSlot = 64;      // raw buffers are t64 to t127, vertex shaders' only
constexpr uint32_t kMaxRawSlot = 128;
constexpr uint32_t kModelVertexSlot = 120;  // those from here on are for ModelDraws alone
constexpr uint32_t kModelBoneSlot = 121;
constexpr uint32_t kFirstSharedSlot = 12;   // textures and samplers that a pixel shader's ModelDraws have in common
constexpr uint32_t kSharedSlots = 4;
constexpr uint32_t kMaxModelTextureSlot = 42;
constexpr uint32_t kMaxSamplerSlot = 16;
constexpr uint32_t kFirstMemorySlot = 4;    // written buffers are u4 to u19, vertex shaders' only
constexpr uint32_t kMaxMemorySlot = 20;
constexpr uint32_t kConstantSlots = 3;      // b0 to b2 of each stage
constexpr uint32_t kRawAlignment = 16;      // of the offset of a raw or written buffer
constexpr uint32_t kConstantAlignment = 256;

struct TextureBinding
{
    Stage stage;
    ViewKind view;
    uint8_t slot;
    uint8_t firstLevel; // the most detailed one the shader sees
    TextureId texture;  // None reads as zeros
    uint32_t components = 0; // PackComponents' value, what the shader gets as its red to alpha, or 0 for them as they are
};

struct SamplerState
{
    uint8_t filter;     // D3D11_FILTER, no comparisons
    uint8_t anisotropy; // with an anisotropic filter
    uint8_t address[3]; // D3D11_TEXTURE_ADDRESS_MODE
    uint8_t border;     // 0 transparent black, 1 opaque black, 2 opaque white
    uint8_t maxLevel;   // the coarsest level read; 255 for all
    uint8_t unused;
    float bias;

    bool operator==(const SamplerState&) const = default;
};

struct SamplerBinding
{
    Stage stage;
    uint8_t slot;
    SamplerState state;
};

// Part of a buffer. Slices from Upload can be used by any call until the next Submit.
struct BufferSlice
{
    BufferId buffer;
    uint32_t offset;
    uint32_t size;

    bool operator==(const BufferSlice&) const = default;
};

struct VertexBufferBinding
{
    uint32_t slot;
    BufferSlice slice;
    uint32_t stride;
};

// A ByteAddressBuffer or a RWByteAddressBuffer of the vertex shader.
struct RawBinding
{
    uint32_t slot;
    BufferSlice slice;
};

struct LayoutElement
{
    const char* semantic; // a literal
    uint32_t index;
    Format format;
    uint32_t stream; // the vertex buffer slot
    uint32_t offset;
};

// D3D11_BLEND and D3D11_BLEND_OP values, and a D3D11_COLOR_WRITE_ENABLE mask.
struct BlendTarget
{
    uint8_t enable;
    uint8_t source;
    uint8_t dest;
    uint8_t op;
    uint8_t sourceAlpha;
    uint8_t destAlpha;
    uint8_t opAlpha;
    uint8_t writeMask;
};

// D3D11_STENCIL_OP and D3D11_COMPARISON_FUNC values.
struct StencilFace
{
    uint8_t fail;
    uint8_t depthFail;
    uint8_t pass;
    uint8_t func;
};

// D3D11_CULL_MODE; triangles clockwise on the screen are front faces.
constexpr uint8_t kCullNone = 1;
constexpr uint8_t kCullFrontFaces = 2;
constexpr uint8_t kCullBackFaces = 3;

// Everything a pipeline is made from. It's compared and hashed by its bytes, so whoever fills one in clears it first.
struct PipelineState
{
    ShaderId vertex;
    ShaderId pixel;  // or None, to write depth only
    LayoutId layout; // or None for a vertex shader without inputs

    BlendTarget blend[kMaxTargets];
    Format targets[kMaxTargets]; // 0 for none, as with depthTarget
    Format depthTarget;
    uint32_t samples;

    int32_t depthBias;
    float slopeDepthBias;

    uint8_t topology; // D3D11_PRIMITIVE_TOPOLOGY
    uint8_t fill;     // D3D11_FILL_MODE
    uint8_t cull;     // kCullNone or one of the others
    uint8_t alphaToCoverage;
    uint8_t depthEnable;
    uint8_t depthWrite;
    uint8_t depthFunc; // D3D11_COMPARISON_FUNC
    uint8_t stencilEnable;
    uint8_t stencilReadMask;
    uint8_t stencilWriteMask;
    uint8_t instanced; // vertex buffers have a vertex for each instance
    uint8_t unused;
    StencilFace front;
    StencilFace back;
};
static_assert(sizeof(PipelineState) % 4 == 0);

struct Viewport
{
    float x;
    float y;
    float width;
    float height;
    float minZ; // never more than maxZ, and both from 0 to 1
    float maxZ;
};

// What the backend keeps on the GPU for a part of a model: all that its draws don't bring.
struct ModelDesc
{
    BufferSlice vertices; // read by the vertex shader at kModelVertexSlot; neither buffer is written to any more
    BufferSlice indices;  // of triangles
    uint32_t indexSize;
    ShaderId pixel[2]; // without and with the alpha test, or None when it draws no colours
    bool hasGeneral;   // the pixel shader its draws come with draws the same, for until the pipeline with its own is made
    std::span<const std::byte> vertexConstants; // b2, as the pixel shader's, which are empty when draws bring their own
    std::span<const std::byte> pixelConstants;
    std::span<const TextureBinding> textures; // the pixel shader's, but not the shared ones
    std::span<const SamplerBinding> samplers;
};
constexpr uint32_t kMostModels = 10240;
constexpr uint32_t kMostVertexModelConstants = 768;
constexpr uint32_t kMostPixelModelConstants = 2048;

// A draw of one, with the rest from a DrawCall.
struct ModelDraw
{
    ModelId model;
    uint32_t count; // of indices
    BufferSlice place;  // the vertex shader's b3
    BufferSlice bones;  // its buffer at kModelBoneSlot; None reads as zeros
    BufferSlice pixelDraw;      // the pixel shader's b1
    BufferSlice pixelConstants; // its b2; None for the model's own
};

// A model, or one of the parts it's drawn with, as rays find it at each of its places.
struct RayInstance
{
    ModelId model;
    uint32_t count;     // of indices, for one place
    BufferSlice bones;  // or None when nothing bends it
    uint32_t boneNumbers; // where a vertex has those, and how much of each
    uint32_t boneWeights;
    uint32_t firstPlace; // of those that come with it
    uint32_t placeCount;
    uint8_t mask;
    uint8_t cull;  // as in PipelineState; a ray only hits the sides that are shown
    bool isOpaque; // or the surface's opacity decides
    RaySurface surface;
};

struct DrawCall
{
    PipelineState pipeline;
    TextureId targets[kMaxTargets]; // with the formats and samples the pipeline says
    TextureId depthTarget;
    Viewport viewport;
    Rect scissor; // always applied
    float blendFactor[4];
    uint32_t stencilRef;

    BufferSlice indices; // None for a draw without indices
    uint32_t indexSize;  // 2 or 4
    BufferSlice constants[kStageCount][kConstantSlots]; // from Upload; None for those a stage doesn't read

    // Slots the shaders read but these don't list read as zeros.
    std::span<const TextureBinding> textures;
    std::span<const SamplerBinding> samplers;
    std::span<const VertexBufferBinding> vertexBuffers;
    std::span<const RawBinding> raw;    // read
    std::span<const RawBinding> memory; // written, whole buffers' worth of ordering between draws included

    uint32_t count; // of indices, or of vertices without them
    uint32_t first; // index or vertex; SV_VertexID starts at 0 whatever it and baseVertex are
    int32_t baseVertex;
    uint32_t instances = 1;
    bool waits; // for its pipeline to be made, instead of being left out until then
    bool together; // left out until the pipelines of all the draws that have this set are made
    bool tracesRays; // its pixel shader does, see shaders/ray_scene.hlsli
    ShaderId generalPixel; // draws the same as the pipeline's pixel shader, for until that pipeline is made, or None

    // When there are any, it's these that are drawn, in order. Of the above they use the targets, the states, b0 and b1,
    // the pipeline's vertex shader, its pixel shader until their own is ready, and the shared textures and samplers.
    std::span<const ModelDraw> models;
    bool modelsTest;  // with the alpha test
    bool modelsShare; // the pipeline's pixel shader, instead of having their own, and their b2 comes with the draw
};

enum class UploadKind
{
    Constants, // aligned to kConstantAlignment, with a size of up to 65536
    Geometry,  // vertices and indices
    Raw,       // read through RawBinding, and aligned to kRawAlignment
};

// A buffer the CPU writes in place, for draws to read.
struct MappedBuffer
{
    BufferId buffer;
    std::byte* memory; // null when there's none
};

// What draws are given to, with what they read.
class DrawSink
{
public:
    virtual ~DrawSink() = default;

    // Data goes in at once, so the pointers needn't outlive the call.
    virtual BufferSlice Upload(UploadKind kind, const void* data, uint32_t size) = 0;
    virtual void Draw(const DrawCall& draw) = 0;
};

struct DrawTargets
{
    TextureId colors[kMaxTargets];
    TextureId depth;
};

// Gives take a part's draws in order, until it returns false. It can be called for a part more than once, and for
// different parts on several threads at the same time.
using TakeCall = std::function<bool(const DrawCall& draw)>;
using PartCalls = std::function<void(uint32_t part, const TakeCall& take)>;

// How long the graphics card worked, in milliseconds.
struct CardTimes
{
    double all;
    double draws; // of that, which is when shaders run
};

// Draws that a DrawList took down.
class DrawPart
{
public:
    virtual ~DrawPart() = default;
};

// Takes down draws for later. A thread can fill one while others fill theirs, and its uploads can be used by the draws
// of any list that it fills until the next Submit.
class DrawList : public DrawSink
{
public:
    virtual std::unique_ptr<DrawPart> Take() = 0; // the draws since the last time, for Backend::Play
};

class Backend : public DrawSink
{
public:
    virtual bool CanDrawTo(Format format) = 0; // whether a colour texture of it can be a target

    // Destroying something only drops the caller's handle: work already given to the backend still finishes with it.
    virtual TextureId CreateTexture(const TextureDesc& desc) = 0; // zeroed
    virtual void DestroyTexture(TextureId texture) = 0;
    virtual BufferId CreateBuffer(uint32_t size) = 0; // for vertices, indices, reading and writing as raw memory
    virtual BufferId CreateFixedBuffer(uint32_t size) = 0; // the same, but only FillBuffer writes to it
    virtual void DestroyBuffer(BufferId buffer) = 0;
    virtual ShaderCode TakesCode() const { return ShaderCode::Dxbc; } // the kind all its bytecode has to be
    // The bytecode has to stay where it is, and may be read later, while there's a ShaderCodeUse for it.
    virtual ShaderId CreateShader(Stage stage, std::span<const uint8_t> bytecode) = 0;
    virtual void DestroyShader(ShaderId shader) = 0;
    // Kept for good; shader is one whose inputs it feeds. Nothing is drawn with one that lacks any of them.
    virtual LayoutId CreateLayout(std::span<const LayoutElement> elements, ShaderId shader) = 0;
    // The driver takes long over a pixel shader it hasn't had yet, so this gives it them in the background: the first ones
    // at full speed. They're for a vertex shader that feeds them.
    virtual void WarmPixelShaders(ShaderId, std::span<const std::span<const uint8_t>>, uint32_t /*firstCount*/) {}
    // Has it go before those that aren't on their way yet, as it'll be drawn with soon, or only after the other hurried
    // ones when it may not be. Any thread can call it.
    virtual void HurryPixelShader(std::span<const uint8_t> /*bytecode*/, bool /*isSure*/) {}
    // Has a pipeline without targets made in the background, ahead of those shaders. The driver keeps what it made of the
    // vertex shader for other states too.
    virtual void WarmPipeline(const PipelineState& /*state*/) {}
    // While a loading screen shows, making them can have all the processors. Any thread can call this too.
    virtual void SetLoads(bool /*loads*/) {}

    // Without it there are no models and none can be drawn. What a model's made from has to stay while it's drawn.
    virtual bool KeepsModels() const { return false; }
    virtual ModelId CreateModel(const ModelDesc& /*desc*/) { return ModelId::None; }
    virtual void DestroyModel(ModelId /*model*/) {}

    virtual bool TracesRays() const { return false; } // or there's nothing to build and no draw can trace any
    // Has the draws from here on that trace rays do so among these. What's new comes in over some frames.
    virtual void BuildRayScene(std::span<const RayInstance> /*instances*/, std::span<const RayPlace> /*places*/) {}

    // Data goes in at once, so the pointers needn't outlive the call. Rows and slices are of blocks, and a volume gets all
    // its slices from the given one on. Depth is written and read as rows of R32_FLOAT.
    virtual void WriteTexture(TextureId texture, uint32_t slice, uint32_t level, const void* data, uint32_t rowPitch,
                              uint32_t slicePitch) = 0;
    virtual void WriteBuffer(BufferId buffer, uint32_t offset, const void* data, uint32_t size) = 0;
    // No draw that the GPU hasn't finished may read that part, also of those given to the backend before this.
    virtual void FillBuffer(BufferId buffer, uint32_t offset, const void* data, uint32_t size) = 0;

    // Kept until it's destroyed. What a draw reads of it has to stay as it is until the submit after that draw has finished.
    virtual MappedBuffer CreateMappedBuffer(uint32_t /*size*/) { return {}; }
    virtual uint64_t LastSubmit() const { return 0; }
    virtual bool HasFinished(uint64_t /*submit*/) const { return true; }

    // These two wait for the GPU. ReadTexture takes one level of one slice, not of a multisampled texture.
    virtual bool ReadTexture(TextureId texture, uint32_t slice, uint32_t level, void* out, uint32_t rowPitch) = 0;
    virtual bool ReadBuffer(BufferId buffer, uint32_t offset, void* out, uint32_t size) = 0;

    // Reads in two steps, so that nothing waits unless FinishRead is told to. The texture's level 0 is what's read, of a
    // flat one without blocks, depth or samples; rowPitch is for textures only.
    virtual ReadId BeginReadTexture(TextureId texture) = 0; // None when it can't be
    virtual ReadId BeginReadBuffer(BufferId buffer, uint32_t offset, uint32_t size) = 0;
    virtual ReadState FinishRead(ReadId read, bool wait, void* out, uint32_t rowPitch) = 0; // ends it unless it's Pending
    virtual void DropRead(ReadId read) = 0; // without waiting

    // Texels between textures of the same format and samples; with more than one sample, only whole textures.
    virtual void CopyTexture(TextureId dest, uint32_t destSlice, uint32_t destLevel, uint32_t destX, uint32_t destY,
                             TextureId source, uint32_t sourceSlice, uint32_t sourceLevel, const Rect& rect) = 0;
    // A whole multisampled colour texture into level 0 of one of its size and format, averaged.
    virtual void ResolveTexture(TextureId dest, TextureId source) = 0;

    // The whole of a target, whatever the viewport and scissor are.
    virtual void ClearColor(TextureId target, const float (&color)[4]) = 0;
    virtual void ClearDepth(TextureId target, bool clearDepth, bool clearStencil, float depth, uint8_t stencil) = 0;
    // What the target has won't be read anymore: what's drawn next covers all that will be.
    virtual void Discard(TextureId target) = 0;

    // Draws that all have these targets, part after part. Only a part on its own may have some that write memory.
    virtual void DrawParts(const DrawTargets& /*targets*/, uint32_t count, const PartCalls& calls)
    {
        for (uint32_t part = 0; part < count; ++part)
            calls(part,
                  [this](const DrawCall& draw)
                  {
                      Draw(draw);
                      return true;
                  });
    }

    virtual uint32_t TakeDrawsLeftOut() { return 0; } // since the last call, as their pipelines weren't made yet

    // Null when the backend has none. While lists are being filled, whoever calls the backend holds calls, and the lists
    // take it when they need the backend themselves.
    virtual std::unique_ptr<DrawList> CreateDrawList(std::mutex& /*calls*/) { return nullptr; }
    virtual void Play(std::unique_ptr<DrawPart>) {} // does the draws now

    // Hands what there is to the GPU.
    virtual void Submit() = 0;
    virtual void WaitIdle() = 0;

    // What comes from here up to the next Present may be drawn several times, on the way from the frame before to how
    // things were at that time by platform::QueryCounter. Vertex shaders are told how far it is, in b4.
    virtual bool ShowsPicturesBetween() const { return false; } // or a frame is shown once and BeginPicture does nothing
    virtual void BeginPicture(int64_t /*time*/) {}
    virtual uint64_t PicturesShown() const { return 0; } // so far, or 0 when each Present shows one
    // Since the last call, for what's finished. It's only measured while the frame rate shows, and 0 when it isn't.
    virtual CardTimes TakeCardTimes() { return {}; }

    // The window's next image, a target in kBackBufferFormat that's good until Present, which also submits.
    virtual TextureId BackBuffer() = 0;
    // With showAt, a time by platform::QueryCounter, the image is kept and only shown then, whatever the caller does in
    // the meantime. Those without one come after all that are kept.
    virtual void Present(uint32_t syncInterval, int64_t showAt) = 0;
    virtual bool ShowsLater() const { return false; } // or showAt does nothing
    virtual void BackBufferSize(uint32_t* width, uint32_t* height) = 0;
    virtual void Resize(uint32_t width, uint32_t height) = 0; // of the window, not between BackBuffer and Present
};

constexpr Format kBackBufferFormat = 87; // B8G8R8A8_UNORM

// Null, with the reason in why, when the machine can't run it. window is a HWND, or an SDL_Window elsewhere.
std::unique_ptr<Backend> CreateD3D12Backend(void* window, uint32_t width, uint32_t height, std::string* why);
std::unique_ptr<Backend> CreateVulkanBackend(void* window, uint32_t width, uint32_t height, std::string* why);
std::unique_ptr<Backend> CreateMetalBackend(void* window, uint32_t width, uint32_t height, std::string* why);
} // namespace render
