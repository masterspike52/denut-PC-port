#include "game/fx_systems.h"

#include <bit>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <vector>

#include "core/array.h"
#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/asset_handlers.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/global_shaders.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/post_process.h"
#include "game/replay_recorder.h"
#include "game/world_effects.h"
#include "game/world_query.h"
#include "game/worlds.h"
#include "libraries/d3d.h"

namespace
{
constexpr uint32_t kQuadList = 13;
constexpr uint32_t kRectList = 8;
constexpr uint32_t kScreenTarget = 0x18280186; // the heat haze target's format, and its frame copy's
constexpr uint32_t kEdramTileCount = 2048;
constexpr uint32_t kFloat2 = 0x2C23A5;
constexpr uint32_t kFloat3 = 0x2A23B9;
constexpr uint32_t kFloat4 = 0x1A23A6;
constexpr D3DVertexElement kEnd = {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0};

// The heat haze declarations: the spine's position, axis and corner, the fins' position and corner, the pass's corner.
constexpr D3DVertexElement kSpineElements[] = {
    {0, 0, kFloat3, 0, 0, 0, 0}, {0, 12, kFloat3, 0, 0, 1, 0}, {0, 24, kFloat2, 0, 0, 2, 0}, kEnd};
constexpr D3DVertexElement kFinElements[] = {{0, 0, kFloat3, 0, 0, 0, 0}, {0, 12, kFloat2, 0, 5, 0, 0}, kEnd};
constexpr D3DVertexElement kPassElements[] = {{0, 0, kFloat2, 0, 0, 0, 0}, kEnd};
// 0x82D9A8B4, the pass's triangle over the screen.
constexpr float kPassVertices[3][2] = {{-1.0f, 1.0f}, {1.0f, 1.0f}, {-1.0f, -1.0f}};

// 0x82D9A818 and 0x82D9A830, the laser's glow and beam declarations.
constexpr D3DVertexElement kLaserGlowElements[] = {{0, 0, kFloat3, 0, 0, 0, 0}, kEnd};
constexpr D3DVertexElement kLaserBeamElements[] = {{0, 0, kFloat4, 0, 0, 0, 0}, kEnd};
// 0x82D9A558, the glow's box, 8 across and 1 along the beam, as six quads.
constexpr float kLaserGlowVertices[24][3] = {
    {-4, 4, 0}, {4, 4, 0},   {4, -4, 0},  {-4, -4, 0}, {4, 4, 1},  {-4, 4, 1}, {-4, -4, 1}, {4, -4, 1},
    {-4, 4, 1}, {-4, 4, 0},  {-4, -4, 0}, {-4, -4, 1}, {4, 4, 0},  {4, 4, 1},  {4, -4, 1},  {4, -4, 0},
    {-4, 4, 1}, {4, 4, 1},   {4, 4, 0},   {-4, 4, 0},  {4, -4, 1}, {-4, -4, 1}, {-4, -4, 0}, {4, -4, 0}};
// 0x82D9A678, the cap's box behind it, 4 back.
constexpr float kLaserGlowCapVertices[24][3] = {
    {-4, 4, -4}, {4, 4, -4}, {4, -4, -4}, {-4, -4, -4}, {4, 4, 0},  {-4, 4, 0},  {-4, -4, 0},  {4, -4, 0},
    {-4, 4, 0},  {-4, 4, -4}, {-4, -4, -4}, {-4, -4, 0}, {4, 4, -4}, {4, 4, 0},   {4, -4, 0},   {4, -4, -4},
    {-4, 4, 0},  {4, 4, 0},  {4, 4, -4},  {-4, 4, -4},  {4, -4, 0}, {-4, -4, 0}, {-4, -4, -4}, {4, -4, -4}};
// 0x82D9A798, the beam's quad, also each pulse's.
constexpr float kLaserBeamVertices[4][4] = {{0, 0, 0, 1}, {0, 0, 1, 1}, {0, 0, 1, -1}, {0, 0, 0, -1}};
// 0x82D9A7D8, the muzzle's quad.
constexpr float kLaserMuzzleVertices[4][4] = {{1, 0, -0.4f, 2}, {0, 0, 0, 2}, {0, 1, 0, -2}, {1, 1, -0.4f, -2}};

// 0x82D9A4AC and 0x82D9A48C, the propeller blur's declaration and quad.
constexpr D3DVertexElement kPropellerElements[] = {{0, 0, kFloat2, 0, 0, 0, 0}, kEnd};
constexpr float kPropellerVertices[4][2] = {{-1, 1}, {1, 1}, {1, -1}, {-1, -1}};

// 0x82D9AEB8 and 0x82D9AE98, the EMP's declaration and quad.
constexpr D3DVertexElement kEmpElements[] = {{0, 0, kFloat2, 0, 0, 0, 0}, kEnd};
constexpr float kEmpVertices[4][2] = {{-1, 1}, {1, 1}, {1, -1}, {-1, -1}};

// 0x82D9AE00, the fuel's declaration.
constexpr D3DVertexElement kFuelElements[] = {{0, 0, kFloat3, 0, 0, 0, 0}, kEnd};
constexpr uint32_t kTriangleList = 4;
constexpr uint32_t kTriangleStrip = 6;

// The gravity gun ribbon's vertex, for declaration 23 (position, a FLOAT3 texcoord, colour).
struct RibbonVertex
{
    float position[3];
    float direction[3];
    uint32_t color;
};
static_assert(sizeof(RibbonVertex) == 28);

// The gravity gun strips' vertex, for declaration 17 (position, a FLOAT2 texcoord, colour).
struct StripVertex
{
    float position[3];
    float uv[2];
    uint32_t color;
};
static_assert(sizeof(StripVertex) == 24);

// 0x82D9A1F0, the waterpump's declaration, and its target's format.
constexpr D3DVertexElement kWaterpumpElements[] = {{0, 0, kFloat2, 0, 0, 0, 0}, {0, 8, kFloat4, 0, 5, 0, 0}, kEnd};
constexpr uint32_t kWaterpumpTarget = 0x2D22AB9F;

// 0x82D9AB6C, the CAO quad's declaration.
constexpr D3DVertexElement kCaoElements[] = {{0, 0, kFloat3, 0, 0, 0, 0}, {0, 12, kFloat2, 0, 5, 0, 0}, kEnd};

// The CAO quad's vertex, and the sparks', which draw with g_positionTextureDecl.
struct CaoVertex
{
    float position[3];
    float uv[2];
};
static_assert(sizeof(CaoVertex) == 20);

// 0x82D9A528 and 0x82D9A508, the orb's declaration and quad.
constexpr D3DVertexElement kOrbElements[] = {{0, 0, kFloat2, 0, 0, 0, 0}, kEnd};
constexpr float kOrbVertices[4][2] = {{-1, 1}, {1, 1}, {1, -1}, {-1, -1}};

// 0x82D9AE80 and 0x82D9AE60, the energy shield's declaration and quad.
constexpr D3DVertexElement kEnergyShieldElements[] = {{0, 0, kFloat2, 0, 0, 0, 0}, kEnd};
constexpr float kEnergyShieldVertices[4][2] = {{-1, 1}, {1, 1}, {1, -1}, {-1, -1}};

// 0x82D9A3FC and 0x82D9A414, the smoke sphere's declaration and its triangle over the screen.
constexpr D3DVertexElement kSmokeSphereElements[] = {{0, 0, kFloat2, 0, 0, 0, 0}, kEnd};
constexpr float kSmokeSphereVertices[3][2] = {{-1.0f, 1.0f}, {1.0f, 1.0f}, {-1.0f, -1.0f}};

struct D3DPoint // D3DPOINT
{
    int32_t x;
    int32_t y;
};

struct SpineVertex
{
    float position[3];
    float axis[3];
    float corner[2];
};
static_assert(sizeof(SpineVertex) == 32);

struct FinVertex
{
    float position[3];
    float corner[2];
};
static_assert(sizeof(FinVertex) == 20);

uint64_t SamplerBit(uint32_t sampler)
{
    return (1ull << 63) >> (sampler + 32);
}

D3DVertexShader* VertexShader(const char* name)
{
    AssetId id;
    NamedAssets_Find(name, &id);
    void* const microcode = Asset_Get(&id, 0);
    D3DVertexShader* const shader = D3DDevice_CreateVertexShader(microcode);
    Asset_Release(microcode);
    return shader;
}

D3DPixelShader* PixelShader(const char* name)
{
    AssetId id;
    NamedAssets_Find(name, &id);
    void* const microcode = Asset_Get(&id, 0);
    D3DPixelShader* const shader = D3DDevice_CreatePixelShader(microcode);
    Asset_Release(microcode);
    return shader;
}

void* GetNamedAsset(const char* name)
{
    AssetId id;
    NamedAssets_Find(name, &id);
    return Asset_Get(&id, 0);
}

// Binds the declaration to each shader with the one stride, then lets it go.
void BindDeclaration(const D3DVertexElement* elements, uint32_t stride, D3DVertexShader* shader,
                     D3DVertexShader* shader2 = nullptr)
{
    D3DVertexDeclaration* const declaration = D3DDevice_CreateVertexDeclaration(elements);
    const uint32_t strides[1] = {stride};
    D3DVertexShader_Bind(shader, declaration, strides);
    if (shader2)
        D3DVertexShader_Bind(shader2, declaration, strides);
    D3DResource_Release(declaration);
}

void ReleaseShader(D3DVertexShader*& shader)
{
    if (shader)
        Resource_UnbindVertexShaderAndRelease(&shader);
}

void ReleaseShader(D3DPixelShader*& shader)
{
    if (shader)
        Resource_UnbindPixelShaderAndRelease(&shader);
}

// Deletes each node's instance, then the nodes.
void DestroyNodes(EffectRenderer::Node*& head)
{
    for (EffectRenderer::Node* node = head; node;)
    {
        if (node->instance)
        {
            delete node->instance;
            node->instance = nullptr;
        }
        EffectRenderer::Node* const next = node->next;
        Mem_Free(node);
        node = next;
    }
    head = nullptr;
}

// Adds the instance last on the list.
void AppendNode(EffectRenderer::Node*& head, EffectInstance* instance)
{
    EffectRenderer::Node** link = &head;
    while (*link)
        link = &(*link)->next;
    *link = static_cast<EffectRenderer::Node*>(Mem_Alloc(sizeof(EffectRenderer::Node)));
    (*link)->instance = instance;
    (*link)->next = nullptr;
}

void SetFetchBits(D3DDevice* device, uint32_t sampler, uint32_t shift, uint32_t value)
{
    uint32_t& fetch = device->fetchConstants[sampler][0];
    fetch = (fetch & ~(7u << shift)) | ((value & 7) << shift);
    device->dirtyFetchConstants |= SamplerBit(sampler);
}

void SetDepthWrite(D3DDevice* device, uint32_t bit)
{
    device->depthStencil = (device->depthStencil & ~4u) | ((bit & 1) << 2);
    device->dirtyStates |= 0x800;
}

void SetCullMode(D3DDevice* device, uint32_t value)
{
    device->rasterMode = (device->rasterMode & ~7u) | (value & 7);
    device->dirtyStates |= 0x40;
}

// colourWriteMasks's low nibble follows colourWriteMask only while a render target is set.
void SetColourWriteEnable(D3DDevice* device, uint32_t value)
{
    device->colourWriteMask = value;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | ((device->renderTarget ? value : 0) & 0xF);
    device->dirtyStates |= 1ull << 37;
}

// depthStencil's bit 1 follows depthEnabled only while depthStencilSurface is set.
void SetDepthTest(D3DDevice* device, uint32_t value)
{
    device->depthEnabled = value;
    device->depthStencil = (device->depthStencil & ~2u) | (((device->depthStencilSurface ? value : 0) & 1) << 1);
    device->dirtyStates |= 0x20800;
}

const Matrix44& ViewMatrix(uint32_t viewport)
{
    const ViewportView& slot = g_viewportViews[viewport];
    return slot.isActive ? slot.view : g_viewMatrix;
}

const Matrix44& ProjectionMatrix(uint32_t viewport)
{
    const ViewportView& slot = g_viewportViews[viewport];
    return slot.isActive ? slot.projection : g_projectionMatrix;
}

bool SplitScreen()
{
    int32_t cameras = 0;
    for (const Camera* camera : g_viewportCameras)
    {
        if (camera)
            ++cameras;
    }
    return cameras > 1;
}

// Placed this frame or held in place, shown, and not faded out.
bool EffectShown(const Effect* effect)
{
    return (effect->wasPlaced || effect->skipsPlacement) && effect->isActive && effect->strength != 0.0f;
}

// Adds the instance first on the list.
void PushNode(EffectRenderer::Node*& head, EffectInstance* instance)
{
    auto* const node = static_cast<EffectRenderer::Node*>(Mem_Alloc(sizeof(EffectRenderer::Node)));
    node->instance = instance;
    node->next = head;
    head = node;
}

// depthStencil's bit 0 follows stencilEnabled only while depthStencilSurface is set.
void SetStencilTest(D3DDevice* device, uint32_t value)
{
    device->stencilEnabled = value;
    device->depthStencil = (device->depthStencil & ~1u) | ((device->depthStencilSurface ? value : 0) & 1);
    device->dirtyStates |= 0x20800;
}

void SetStencilFunctionOrPassOp(D3DDevice* device, uint32_t shift, uint32_t value)
{
    device->depthStencil = (device->depthStencil & ~(7u << shift)) | ((value & 7) << shift);
    device->dirtyStates |= 0x800;
}

void SetAlphaTest(D3DDevice* device, uint32_t bit)
{
    device->alphaTest = (device->alphaTest & ~8u) | ((bit & 1) << 3);
    device->dirtyStates |= 0x40200;
}

// The Xbox writes the byte at 0x2903 minus shift / 8.
void SetStencilByteAtShift(D3DDevice* device, uint32_t shift, uint32_t value)
{
    device->stencilMasks = (device->stencilMasks & ~(0xFFu << shift)) | ((value & 0xFF) << shift);
    device->dirtyStates |= 0x10000000;
}

float Random()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    return std::bit_cast<float>((g_randomSeed & 0x7FFFFFu) | 0x3F800000u) - 1.0f;
}

// Two axes across a laser's axis a, neither normalised: u is a crossed with x and w is u crossed with a when a is
// near y; otherwise w is y crossed with a and u is a crossed with w.
void LaserBasis(const Vec4& a, Vec4& w, Vec4& u)
{
    constexpr float kSteep = 0.9f; // flt_820FF150, and flt_82100080 its negative
    if (a.y > kSteep || a.y < -kSteep)
    {
        w = Vec4{a.z * a.z - a.y * -a.y, a.x * -a.y, -(a.x * a.z), 0.0f};
        u = Vec4{0.0f, a.z, -a.y, 0.0f};
    }
    else
    {
        w = Vec4{a.z, 0.0f, -a.x, 0.0f};
        u = Vec4{a.y * -a.x, a.z * a.z - a.x * -a.x, -(a.y * a.z), 0.0f};
    }
}

// The Xbox scales by a refined reciprocal square root estimate, and gives zero for zero.
Vec4 NormalizeOrZero(const Vec4& v)
{
    const float length2 = v.x * v.x + v.y * v.y + v.z * v.z;
    if (length2 == 0.0f)
        return Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    const float scale = 1.0f / std::sqrt(length2);
    return Vec4{v.x * scale, v.y * scale, v.z * scale, 0.0f};
}

// Inlined in both laser passes: the product, view and projection to vertex constants 196 to 207 with the time's
// phase, then the projection's depth terms and scales, the phase and the inverse view to pixel constants 192 to 196.
void SetLaserShaderConstants(uint32_t viewport, float time)
{
    constexpr float kPhase = std::bit_cast<float>(0x414BB7E4u); // flt_8210A37C, 40 / pi
    const Matrix44 view = ViewMatrix(viewport);
    const Matrix44 projection = ProjectionMatrix(viewport);
    Matrix44 both;
    Matrix4_MultiplyUnaligned(&both.r[0].x, &view.r[0].x, &projection.r[0].x);
    const float* const v = &view.r[0].x;
    const float* const p = &projection.r[0].x;
    const float* const b = &both.r[0].x;
    const float phase = time * kPhase;

    float vs[48];
    for (int i = 0; i < 4; ++i)
    {
        for (int j = 0; j < 4; ++j)
        {
            vs[i * 4 + j] = b[j * 4 + i];
            if (i < 3)
                vs[16 + i * 4 + j] = v[j * 4 + i];
            vs[28 + i * 4 + j] = p[j * 4 + i];
        }
    }
    vs[44] = phase;
    vs[45] = 0.0f;
    vs[46] = 0.0f;
    vs[47] = 0.0f;
    D3DDevice_SetVertexShaderConstantF(g_device, 196, vs, 12, 0x7000);

    float ps[20] = {p[10], p[14], p[11], p[15], 1.0f / p[0], 1.0f / p[5], phase, 0.0f};
    for (int row = 0; row < 3; ++row)
    {
        ps[8 + row * 4] = v[row * 4];
        ps[9 + row * 4] = v[row * 4 + 1];
        ps[10 + row * 4] = v[row * 4 + 2];
        ps[11 + row * 4] = -(v[12] * v[row * 4] + (v[14] * v[row * 4 + 2] + v[13] * v[row * 4 + 1]));
    }
    D3DDevice_SetPixelShaderConstantF(g_device, 192, ps, 5, 0xC000);
}
} // namespace

// 0x821B2790
void FxHeatHazeInstance::Draw(float time, uint32_t)
{
    previousDrawTime = lastDrawTime;
    lastDrawTime = time;
}

// 0x82321760
int32_t FxHeatHazeInstance::SetParameter(int32_t param, uintptr_t value)
{
    const float bits = std::bit_cast<float>(static_cast<uint32_t>(value));
    switch (param)
    {
    case 2:
        halfWidth = bits;
        break;
    case 3:
        length = bits;
        break;
    default:
        return EffectInstance::SetParameter(param, value);
    }
    EffectInstance_RecordParameter(this, param, value, -1);
    return 1;
}

// 0x82321240, FxHeatHazeInstance's deleting destructor: Mem_Free.

namespace
{
void FitIntensityTarget(FxHeatHaze* haze)
{
    const uint32_t tiles = EdramTiles(g_displaySettings.width, g_displaySettings.height, kScreenTarget, 0);
    Display_FitTarget(&haze->intensityTarget, kScreenTarget, kEdramTileCount - tiles);
}
} // namespace

// 0x823217C0. The target sits at the top of EDRAM.
FxHeatHaze::FxHeatHaze(EffectManager* manager) : EffectRenderer(manager)
{
    spineVertexShader = VertexShader("fxHeatHazeSpineVertexShader");
    finVertexShader = VertexShader("fxHeatHazeFinVertexShader");
    intensityPixelShader = PixelShader("fxHeatHazeIntensityPixelShader");
    passVertexShader = VertexShader("fxHeatHazePassVertexShader");
    passPixelShader = PixelShader("fxHeatHazePassPixelShader");
    BindDeclaration(kSpineElements, sizeof(SpineVertex), spineVertexShader);
    BindDeclaration(kFinElements, sizeof(FinVertex), finVertexShader);
    BindDeclaration(kPassElements, sizeof(kPassVertices[0]), passVertexShader);

    intensityTarget = nullptr;
    FitIntensityTarget(this);
    perturbationAsset = static_cast<TextureAsset*>(GetNamedAsset("fxHeatHazePerturbationTexture"));
    TextureResource_D3DTexture(perturbationAsset, &perturbationTexture);
    lastUpdateTime = 0.0f;
}

// 0x82321A68
FxHeatHaze::~FxHeatHaze()
{
    DestroyNodes(firstNode);
    if (perturbationAsset)
    {
        Asset_Release(perturbationAsset);
        perturbationAsset = nullptr;
        perturbationTexture = nullptr;
    }
    if (intensityTarget)
    {
        D3DResource_Release(intensityTarget);
        intensityTarget = nullptr;
    }
    ReleaseShader(spineVertexShader);
    ReleaseShader(finVertexShader);
    ReleaseShader(intensityPixelShader);
    ReleaseShader(passVertexShader);
    ReleaseShader(passPixelShader);
}

// 0x82321A10, FxHeatHaze's deleting destructor: the body above, then Mem_Free.

// 0x82321B70. The instance goes last on the list. The Xbox leaves isOnScreen unset until FxHeatHazeInstance_Cull.
EffectInstance* FxHeatHaze::CreateInstance(void*, Effect* effect, float time, const AssetId*, void*)
{
    auto* const instance = new FxHeatHazeInstance;
    if (instance)
    {
        instance->ownerEffect = effect;
        instance->finVertexShader = finVertexShader;
        instance->spineVertexShader = spineVertexShader;
        instance->halfWidth = 0.75f;
        instance->length = 2.0f;
        instance->lastPosition = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        instance->lastDrawTime = 0.0f;
        instance->previousDrawTime = 0.0f;
        instance->stretch = 1.0f;
        instance->isOnScreen = 0;
    }
    AppendNode(firstNode, instance);
    lastUpdateTime = time;
    return instance;
}

// 0x821B16D0
int32_t FxHeatHaze::HasAnythingToDraw(uint32_t viewport)
{
    return firstNode && FxHeatHaze_CullInstances(this, viewport) ? 1 : 0;
}

// 0x821B1958. Draws the instances' intensity into intensityTarget, resolves it, then offsets the frame by it and the
// perturbation texture in one pass over the screen, putting back the states it changed.
void FxHeatHaze::DrawLate(float, uint32_t viewport)
{
    if (!firstNode || !FxHeatHaze_CullInstances(this, viewport))
        return;

    FitIntensityTarget(this);
    D3DDevice* device = g_device;
    const D3DViewport view{static_cast<uint32_t>(static_cast<int64_t>(device->viewport[0])),
                           static_cast<uint32_t>(static_cast<int64_t>(device->viewport[1])),
                           static_cast<uint32_t>(static_cast<int64_t>(device->viewport[2])),
                           static_cast<uint32_t>(static_cast<int64_t>(device->viewport[3])), device->viewport[4],
                           device->viewport[5]};
    D3DTexture* const frame = PostProcess_GetCurrentViewportCopy(static_cast<int32_t>(viewport));
    D3DTexture intensity;
    PostProcess_LargeBufferTexture(&intensity, view.width, view.height, kScreenTarget, 0, nullptr);
    D3DSurface* const target = g_device->renderTarget;
    if (target)
        D3DResource_AddRef(target);

    const auto top = static_cast<int32_t>(g_displaySettings.height * 112 / kLayoutHeight); // none is drawn above it
    const D3DRect rect{0, top, static_cast<int32_t>(g_displaySettings.width),
                       static_cast<int32_t>(g_displaySettings.height)};
    device = g_device;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetPixelShader(g_device, intensityPixelShader);
    D3DDevice_SetRenderTarget(g_device, 0, intensityTarget);
    D3DDevice_SetViewport(g_device, &view);
    D3DDevice_Clear(g_device, 1, &rect, 1, 0, 0.0f, 0, false);

    device = g_device;
    const uint32_t savedBlendOpAlpha = (device->blendModes >> 21) & 7;
    const uint32_t savedSrcBlendAlpha = (device->blendModes >> 16) & 0x1F;
    const uint32_t savedDestBlendAlpha = (device->blendModes >> 24) & 0x1F;
    const uint32_t savedDepthWrite = (device->depthStencil >> 2) & 1;
    const uint32_t savedCullMode = device->rasterMode & 7;
    const uint32_t fetch0Low = (device->fetchConstants[0][0] >> 10) & 7;
    const uint32_t fetch0High = (device->fetchConstants[0][0] >> 13) & 7;
    const uint32_t fetch2Low = (device->fetchConstants[2][0] >> 10) & 7;
    const uint32_t fetch2High = (device->fetchConstants[2][0] >> 13) & 7;
    const uint32_t savedAlphaBlend = device->blendEnable >> 31;
    const uint32_t savedDepthTest = device->depthEnabled;
    const uint32_t savedColourWriteMask = device->colourWriteMask;
    SetCullMode(device, 0);
    SetDepthWrite(g_device, 0);
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    D3DDevice_SetBlendOpAlpha(g_device, 3);
    D3DDevice_SetSrcBlendAlpha(g_device, 1);
    D3DDevice_SetDestBlendAlpha(g_device, 1); // the Xbox's r4 is still 1 from the call before
    SetColourWriteEnable(g_device, 15);
    g_device->scissorTest = 1;
    D3DDevice_SetScissorRect(g_device, &g_device->scissorRect);
    D3DDevice_SetScissorRect(g_device, &rect);
    FxHeatHaze_SetShaderConstants(viewport, lastUpdateTime);
    for (Node* node = firstNode; node; node = node->next)
        FxHeatHazeInstance_Render(static_cast<FxHeatHazeInstance*>(node->instance));

    const D3DPoint point{0, g_displaySettings.height == 480 ? 0 : top};
    D3DDevice_Resolve(g_device, 0, &rect, &intensity, &point, 0, 0, nullptr, 0.0f, 0, nullptr);
    D3DDevice_SetTexture(g_device, 0, frame, SamplerBit(0));
    D3DDevice_SetTexture(g_device, 1, &intensity, SamplerBit(1));
    D3DDevice_SetTexture(g_device, 2, perturbationTexture, SamplerBit(2));
    SetFetchBits(g_device, 0, 10, 2);
    SetFetchBits(g_device, 0, 13, 2);
    SetFetchBits(g_device, 2, 10, 1);
    SetFetchBits(g_device, 2, 13, 1);
    D3DDevice_SetVertexShader(g_device, passVertexShader);
    D3DDevice_SetPixelShader(g_device, passPixelShader);
    D3DDevice_SetRenderTarget(g_device, 0, target);
    D3DDevice_SetViewport(g_device, &view);
    D3DResource_Release(target);

    D3DDevice_SetAlphaBlendEnable(g_device, savedAlphaBlend);
    D3DDevice_SetBlendOpAlpha(g_device, savedBlendOpAlpha);
    D3DDevice_SetSrcBlendAlpha(g_device, savedSrcBlendAlpha);
    D3DDevice_SetDestBlendAlpha(g_device, savedDestBlendAlpha);
    device = g_device;
    device->depthEnabled = 0;
    device->depthStencil &= ~2u;
    device->dirtyStates |= 0x20800;
    SetColourWriteEnable(g_device, 7);
    D3DDevice_SetScissorRect(g_device, &rect);
    D3DDevice_DrawVerticesUP(g_device, kRectList, 3, kPassVertices, sizeof(kPassVertices[0]));

    SetFetchBits(g_device, 0, 10, fetch0Low);
    SetFetchBits(g_device, 0, 13, fetch0High);
    SetFetchBits(g_device, 2, 10, fetch2Low);
    SetFetchBits(g_device, 2, 13, fetch2High);
    g_device->scissorTest = 0;
    D3DDevice_SetScissorRect(g_device, &g_device->scissorRect);
    SetColourWriteEnable(g_device, savedColourWriteMask);
    SetDepthWrite(g_device, savedDepthWrite);
    SetDepthTest(g_device, savedDepthTest);
    SetCullMode(g_device, savedCullMode);
    D3DDevice_SetTexture(g_device, 1, nullptr, SamplerBit(1));
}

// 0x821B1888
bool FxHeatHaze_CullInstances(FxHeatHaze* system, uint32_t viewport)
{
    if (SplitScreen())
        return false;
    const Matrix44& view = ViewMatrix(viewport);
    const Matrix44& projection = ProjectionMatrix(viewport);
    bool any = false;
    for (EffectRenderer::Node* node = system->firstNode; node; node = node->next)
    {
        if (FxHeatHazeInstance_Cull(static_cast<FxHeatHazeInstance*>(node->instance), &view, &projection))
            any = true;
    }
    return any;
}

// 0x821B1710. The Xbox takes the distance from a reciprocal square root estimate.
bool FxHeatHazeInstance_Cull(FxHeatHazeInstance* instance, const Matrix44* view, const Matrix44* projection)
{
    constexpr float kBehind = 10.0f;   // flt_821089C0
    constexpr float kFar = 80.0f;      // flt_82100028
    constexpr float kOffScreen = 1.5f; // flt_821080B4
    instance->isOnScreen = 0;
    const Effect* const effect = instance->ownerEffect;
    if (!EffectShown(effect))
        return false;
    const Vec4& p = effect->placedPosition;
    const Matrix44& v = *view;
    const auto lane = [](const Matrix44& m, const Vec4& q, float Vec4::*c) {
        return q.x * (m.r[0].*c) + (q.y * (m.r[1].*c) + (q.z * (m.r[2].*c) + (m.r[3].*c)));
    };
    const Vec4 eye{lane(v, p, &Vec4::x), lane(v, p, &Vec4::y), lane(v, p, &Vec4::z), lane(v, p, &Vec4::w)};
    if (eye.z > kBehind)
        return false;
    if (std::sqrt(eye.x * eye.x + eye.y * eye.y + eye.z * eye.z) > kFar)
        return false;
    const Matrix44& m = *projection;
    const float clipX = lane(m, eye, &Vec4::x);
    const float clipY = lane(m, eye, &Vec4::y);
    const float clipW = lane(m, eye, &Vec4::w);
    if (clipW == 0.0f)
        return false;
    const float inverse = 1.0f / clipW;
    const float x = inverse * clipX;
    const float y = inverse * clipY;
    if (x < -kOffScreen || x > kOffScreen || y < -kOffScreen || y > kOffScreen)
        return false;
    instance->isOnScreen = 1;
    return true;
}

// 0x82321288. A quad down the spine, then a cross of two fins a stretch long that grows with the effect's speed and
// fades its intensity (pixel constant 193); the Xbox leaves that constant's y, z and w unset.
void FxHeatHazeInstance_Render(FxHeatHazeInstance* instance)
{
    constexpr float kMinElapsed = 0.0001f; // flt_82100058
    constexpr float kSpeedScale = 3.0f;    // flt_8210219C
    constexpr float kMaxChange = 0.25f;    // flt_82108AAC
    constexpr float kFlat = 0.01f;         // flt_821051C0
    constexpr float kRoot2 = 1.4142135f;   // flt_8210A220
    if (!instance->isOnScreen)
        return;
    const Effect* const effect = instance->ownerEffect;
    if (!EffectShown(effect))
        return;

    const Vec4& p = effect->placedPosition;
    const float elapsed = instance->lastDrawTime - instance->previousDrawTime;
    float stretch = 1.0f;
    if (elapsed > kMinElapsed)
    {
        const float dx = p.x - instance->lastPosition.x;
        const float dy = p.y - instance->lastPosition.y;
        const float dz = p.z - instance->lastPosition.z;
        stretch = std::sqrt(dx * dx + (dz * dz + dy * dy)) / (elapsed * kSpeedScale);
    }
    const float previous = instance->stretch;
    if (stretch < previous)
    {
        if (previous - stretch > kMaxChange)
            stretch = previous - kMaxChange;
    }
    else if (stretch - previous > kMaxChange)
    {
        stretch = previous + kMaxChange;
    }
    if (stretch < 1.0f)
        stretch = 1.0f;
    D3DDevice* device = g_device;
    device->pixelConstant193[0] = effect->strength / stretch;
    device->pixelConstant193[1] = 0.0f;
    device->pixelConstant193[2] = 0.0f;
    device->pixelConstant193[3] = 0.0f;
    device->dirtyPixelConstants |= 0x8000;
    instance->stretch = stretch;
    instance->lastPosition = effect->placedPosition;

    const Vec4& a = effect->placedAxis;
    const float w = instance->halfWidth;
    const float h = instance->length;
    const SpineVertex spine[4] = {
        {{p.x, p.y, p.z}, {a.x, a.y, a.z}, {0.0f, -w}},
        {{p.x, p.y, p.z}, {a.x, a.y, a.z}, {h, -w}},
        {{p.x, p.y, p.z}, {a.x, a.y, a.z}, {h, w}},
        {{p.x, p.y, p.z}, {a.x, a.y, a.z}, {0.0f, w}},
    };
    D3DDevice_SetVertexShader(g_device, instance->spineVertexShader);
    device = g_device;
    if (void* const vertices = D3DDevice_BeginVertices(device, kQuadList, 4, sizeof(SpineVertex)))
    {
        std::memcpy(vertices, spine, sizeof(spine));
        device->commandPosition = device->verticesEnd;
    }

    // Sideways of the axis in its y-z plane, then the axis crossed with that.
    float sy = 0.0f;
    float sz = 1.0f;
    if (!(a.y < kFlat && a.y > -kFlat && a.z < kFlat && a.z > -kFlat))
    {
        const Vec4 side = Vec3_Normalize(Vec4{0.0f, -a.z, a.y, 0.0f});
        sy = side.y;
        sz = side.z;
    }
    const Vec4 n = Vec3_Normalize(Vec4{a.z * sy - a.y * sz, a.x * sz, -(a.x * sy), 0.0f});
    const float ws = w * sy * kRoot2;
    const float wz = w * sz * kRoot2;
    const float hx = a.x * h * 0.5f;
    const float hy = h * a.y * 0.5f;
    const float hz = a.z * h * 0.5f;
    const float nx = w * n.x * kRoot2;
    const float ny = n.y * w * kRoot2;
    const float nz = n.z * w * kRoot2;
    const FinVertex fins[4] = {
        {{p.x + hx, (p.y + ws) + hy, (p.z + wz) + hz}, {-1.0f, -1.0f}},
        {{(nx + p.x) + hx, (ny + p.y) + hy, (nz + p.z) + hz}, {1.0f, -1.0f}},
        {{p.x + hx, (p.y + hy) - ws, (p.z + hz) - wz}, {1.0f, 1.0f}},
        {{(p.x + hx) - nx, (p.y + hy) - ny, (p.z + hz) - nz}, {-1.0f, 1.0f}},
    };
    D3DDevice_SetVertexShader(g_device, instance->finVertexShader);
    device = g_device;
    if (void* const vertices = D3DDevice_BeginVertices(device, kQuadList, 4, sizeof(FinVertex)))
    {
        std::memcpy(vertices, fins, sizeof(fins));
        device->commandPosition = device->verticesEnd;
    }
}

// 0x82321C90. Pixel constant 192 is the time tripled; the Xbox leaves its y, z and w unset.
void FxHeatHaze_SetShaderConstants(uint32_t viewport, float time)
{
    Matrix44 view = ViewMatrix(viewport);
    Matrix44 projection = ProjectionMatrix(viewport);
    Matrix44 both;
    Matrix4_MultiplyUnaligned(&both.r[0].x, &view.r[0].x, &projection.r[0].x);
    view = Matrix44_Transpose(view);
    projection = Matrix44_Transpose(projection);
    both = Matrix44_Transpose(both);
    D3DDevice_SetVertexShaderConstantF(g_device, 192, &view.r[0].x, 4, 0x8000);
    D3DDevice_SetVertexShaderConstantF(g_device, 196, &projection.r[0].x, 4, 0x4000);
    D3DDevice_SetVertexShaderConstantF(g_device, 200, &both.r[0].x, 4, 0x2000);
    D3DDevice* const device = g_device;
    device->pixelConstant192[0] = time * 3.0f;
    device->pixelConstant192[1] = 0.0f;
    device->pixelConstant192[2] = 0.0f;
    device->pixelConstant192[3] = 0.0f;
    device->dirtyPixelConstants |= 0x8000;
}

// 0x82323C90
int32_t FxLaserInstance::SetParameter(int32_t param, uintptr_t value)
{
    const float bits = std::bit_cast<float>(static_cast<uint32_t>(value));
    switch (param)
    {
    case 4:
        beamLength = bits;
        break;
    case 7:
        endTime = lastUpdateTime + bits;
        ownerEffect->isActive = 1;
        break;
    default:
        return EffectInstance::SetParameter(param, value);
    }
    EffectInstance_RecordParameter(this, param, value, -1);
    return 0;
}

// 0x823232A0
FxLaserInstance::~FxLaserInstance()
{
    for (FxLaserPulse* pulse = firstPulse; pulse;)
    {
        FxLaserPulse* const next = pulse->next;
        Mem_Free(pulse);
        pulse = next;
    }
    firstPulse = nullptr;
}

// 0x82323248, FxLaserInstance's deleting destructor: the body above, then Mem_Free.

// 0x82321DD0
FxLaser::FxLaser(EffectManager* manager) : EffectRenderer(manager)
{
    glowVertexShader = VertexShader("fxLaserGlowVertexShader");
    glowPixelShader = PixelShader("fxLaserGlowPixelShader");
    glowCapVertexShader = VertexShader("fxLaserGlowCapVertexShader");
    glowCapPixelShader = PixelShader("fxLaserGlowCapPixelShader");
    beamVertexShader = VertexShader("fxLaserBeamVertexShader");
    beamPixelShader = PixelShader("fxLaserBeamPixelShader");
    muzzleVertexShader = VertexShader("fxLaserBeamMuzzleVertexShader");
    muzzlePixelShader = PixelShader("fxLaserBeamMuzzlePixelShader");
    pulsePixelShader = PixelShader("fxLaserPulsePixelShader");
    pulseTexture = static_cast<TextureAsset*>(GetNamedAsset("fxLaserPulseTexture"));
    beamTexture = static_cast<TextureAsset*>(GetNamedAsset("fxLaserBeamTexture"));
    muzzleTexture = static_cast<TextureAsset*>(GetNamedAsset("fxLaserBeamMuzzleTexture"));
    BindDeclaration(kLaserGlowElements, sizeof(kLaserGlowVertices[0]), glowVertexShader, glowCapVertexShader);
    BindDeclaration(kLaserBeamElements, sizeof(kLaserBeamVertices[0]), beamVertexShader, muzzleVertexShader);
}

// 0x823220F0
FxLaser::~FxLaser()
{
    DestroyNodes(firstNode);
    ReleaseShader(glowVertexShader);
    ReleaseShader(glowPixelShader);
    ReleaseShader(glowCapVertexShader);
    ReleaseShader(glowCapPixelShader);
    ReleaseShader(beamVertexShader);
    ReleaseShader(beamPixelShader);
    ReleaseShader(muzzleVertexShader);
    ReleaseShader(muzzlePixelShader);
    ReleaseShader(pulsePixelShader);
    for (TextureAsset** texture : {&pulseTexture, &beamTexture, &muzzleTexture})
    {
        if (*texture)
        {
            Asset_Release(*texture);
            *texture = nullptr;
        }
    }
}

// 0x82322098, FxLaser's deleting destructor: the body above, then Mem_Free.

// 0x82322258. The instance goes first on the list.
EffectInstance* FxLaser::CreateInstance(void*, Effect* effect, float time, const AssetId*, void*)
{
    auto* const instance = new FxLaserInstance;
    if (instance)
    {
        instance->ownerEffect = effect;
        instance->glowVertexShader = glowVertexShader;
        instance->glowPixelShader = glowPixelShader;
        instance->glowCapVertexShader = glowCapVertexShader;
        instance->glowCapPixelShader = glowCapPixelShader;
        instance->beamVertexShader = beamVertexShader;
        instance->beamPixelShader = beamPixelShader;
        instance->muzzleVertexShader = muzzleVertexShader;
        instance->muzzlePixelShader = muzzlePixelShader;
        instance->lastUpdateTime = time;
        instance->lastPulseTime = time;
        instance->beamLength = 100.0f;
        instance->endTime = 999999.0f;
        instance->firstPulse = nullptr;
    }
    PushNode(firstNode, instance);
    return instance;
}

// 0x82322340
void FxLaser::Update(GameWorld*, float time)
{
    for (Node* node = firstNode; node; node = node->next)
        FxLaserInstance_Update(static_cast<FxLaserInstance*>(node->instance), time);
}

// 0x82322390. Nothing with exactly one camera.
int32_t FxLaser::HasAnythingToDraw(uint32_t)
{
    int32_t cameras = 0;
    for (const Camera* camera : g_viewportCameras)
    {
        if (camera)
            ++cameras;
    }
    if (cameras == 1)
        return 0;
    for (Node* node = firstNode; node; node = node->next)
    {
        if (node->instance->ownerEffect->isActive)
            return 1;
    }
    return 0;
}

// 0x82322418. Beams and pulses only, putting back the states it changed.
void FxLaser::DrawEarly(float time, uint32_t viewport)
{
    if (!firstNode)
        return;
    D3DDevice* device = g_device;
    const uint32_t savedAlphaBlend = device->blendEnable >> 31;
    const uint32_t savedSeparateAlphaBlend = (device->blendEnable >> 30) & 1;
    const uint32_t savedSrcBlendAlpha = (device->blendModes >> 16) & 0x1F;
    const uint32_t savedBlendOpAlpha = (device->blendModes >> 21) & 7;
    const uint32_t savedDestBlendAlpha = (device->blendModes >> 24) & 0x1F;
    const uint32_t savedCullMode = device->rasterMode & 7;
    const uint32_t savedDepthWrite = (device->depthStencil >> 2) & 1;
    const uint32_t savedAlphaTest = (device->alphaTest >> 3) & 1;
    const uint32_t savedDepthTest = device->depthEnabled;
    const uint32_t fetch0Low = (device->fetchConstants[0][0] >> 10) & 7;
    const uint32_t fetch0High = (device->fetchConstants[0][0] >> 13) & 7;
    SetLaserShaderConstants(viewport, time);

    device = g_device;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    SetDepthTest(g_device, 1);
    SetDepthWrite(g_device, 0);
    SetAlphaTest(g_device, 1);
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    D3DDevice_SetSrcBlendAlpha(g_device, 1); // the Xbox's r4 is still 1 from the call before, here and next
    D3DDevice_SetDestBlendAlpha(g_device, 1);
    D3DDevice_SetBlendOpAlpha(g_device, 0);
    D3DDevice_SetSeparateAlphaBlendEnable(g_device, 1);
    SetStencilTest(g_device, 0);
    SetCullMode(g_device, 2);
    D3DTexture* texture = nullptr;
    TextureResource_D3DTexture(beamTexture, &texture);
    D3DDevice_SetTexture(g_device, 0, texture, SamplerBit(0));
    TextureResource_D3DTexture(muzzleTexture, &texture);
    D3DDevice_SetTexture(g_device, 1, texture, SamplerBit(1));
    for (Node* node = firstNode; node; node = node->next)
    {
        if (node->instance->ownerEffect->isActive)
            FxLaserInstance_RenderBeam(static_cast<FxLaserInstance*>(node->instance));
    }
    D3DDevice_SetVertexShader(g_device, beamVertexShader);
    D3DDevice_SetPixelShader(g_device, pulsePixelShader);
    TextureResource_D3DTexture(pulseTexture, &texture);
    D3DDevice_SetTexture(g_device, 0, texture, SamplerBit(0));
    for (Node* node = firstNode; node; node = node->next)
    {
        if (node->instance->ownerEffect->isActive)
            FxLaserInstance_RenderPulses(static_cast<FxLaserInstance*>(node->instance));
    }

    SetCullMode(g_device, savedCullMode);
    SetDepthTest(g_device, savedDepthTest);
    SetDepthWrite(g_device, savedDepthWrite);
    SetAlphaTest(g_device, savedAlphaTest);
    D3DDevice_SetAlphaBlendEnable(g_device, savedAlphaBlend);
    D3DDevice_SetSeparateAlphaBlendEnable(g_device, savedSeparateAlphaBlend);
    D3DDevice_SetSrcBlendAlpha(g_device, savedSrcBlendAlpha);
    D3DDevice_SetDestBlendAlpha(g_device, savedDestBlendAlpha);
    D3DDevice_SetBlendOpAlpha(g_device, savedBlendOpAlpha);
    SetFetchBits(g_device, 0, 10, fetch0Low);
    SetFetchBits(g_device, 0, 13, fetch0High);
}

// 0x82322A98. The glows over PostProcess_GetViewportDepth's texture, then the beams and pulses, putting back the states it
// changed.
void FxLaser::DrawLate(float time, uint32_t viewport)
{
    if (!firstNode)
        return;
    D3DDevice* device = g_device;
    const uint32_t savedAlphaBlend = device->blendEnable >> 31;
    const uint32_t bits0 = device->blendModes & 0x1F;
    const uint32_t bits8 = (device->blendModes >> 8) & 0x1F;
    const uint32_t savedCullMode = device->rasterMode & 7;
    const uint32_t savedDepthWrite = (device->depthStencil >> 2) & 1;
    const uint32_t bits2934Low = (device->depthStencil >> 8) & 7;
    const uint32_t bits2934High = (device->depthStencil >> 14) & 7;
    const uint32_t savedAlphaTest = (device->alphaTest >> 3) & 1;
    const uint32_t savedDepthTest = device->depthEnabled;
    const uint32_t byte0 = device->stencilMasks & 0xFF;
    const uint32_t byte8 = (device->stencilMasks >> 8) & 0xFF;
    const uint32_t byte16 = (device->stencilMasks >> 16) & 0xFF;
    const uint32_t fetch0Low = (device->fetchConstants[0][0] >> 10) & 7;
    const uint32_t fetch0High = (device->fetchConstants[0][0] >> 13) & 7;
    SetDepthWrite(device, 0);
    SetAlphaTest(g_device, 0);
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    SetLaserShaderConstants(viewport, time);

    device = g_device;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    SetDepthTest(g_device, 0);
    SetStencilTest(g_device, 1);
    SetCullMode(g_device, 6);
    D3DDevice_SetTexture(g_device, 0, PostProcess_GetViewportDepth(), SamplerBit(0));
    for (Node* node = firstNode; node; node = node->next)
    {
        if (node->instance->ownerEffect->isActive)
            FxLaserInstance_RenderGlow(static_cast<FxLaserInstance*>(node->instance));
    }

    SetDepthTest(g_device, 1);
    SetStencilTest(g_device, 0);
    SetCullMode(g_device, 2);
    D3DTexture* texture = nullptr;
    TextureResource_D3DTexture(beamTexture, &texture);
    D3DDevice_SetTexture(g_device, 0, texture, SamplerBit(0));
    TextureResource_D3DTexture(muzzleTexture, &texture);
    D3DDevice_SetTexture(g_device, 1, texture, SamplerBit(1));
    for (Node* node = firstNode; node; node = node->next)
    {
        if (node->instance->ownerEffect->isActive)
            FxLaserInstance_RenderBeam(static_cast<FxLaserInstance*>(node->instance));
    }
    D3DDevice_SetVertexShader(g_device, beamVertexShader);
    D3DDevice_SetPixelShader(g_device, pulsePixelShader);
    TextureResource_D3DTexture(pulseTexture, &texture);
    D3DDevice_SetTexture(g_device, 0, texture, SamplerBit(0));
    for (Node* node = firstNode; node; node = node->next)
    {
        if (node->instance->ownerEffect->isActive)
            FxLaserInstance_RenderPulses(static_cast<FxLaserInstance*>(node->instance));
    }

    SetCullMode(g_device, savedCullMode);
    SetDepthTest(g_device, savedDepthTest);
    SetDepthWrite(g_device, savedDepthWrite);
    SetAlphaTest(g_device, savedAlphaTest);
    D3DDevice_SetAlphaBlendEnable(g_device, savedAlphaBlend);
    D3DDevice_SetSrcBlend(g_device, bits0);
    D3DDevice_SetDestBlend(g_device, bits8);
    SetStencilFunctionOrPassOp(g_device, 8, bits2934Low);
    SetStencilFunctionOrPassOp(g_device, 14, bits2934High);
    SetStencilByteAtShift(g_device, 0, byte0);
    SetStencilByteAtShift(g_device, 8, byte8);
    SetStencilByteAtShift(g_device, 16, byte16);
    SetFetchBits(g_device, 0, 10, fetch0Low);
    SetFetchBits(g_device, 0, 13, fetch0High);
}

// 0x82323308. The Xbox doesn't check the new pulse's allocation.
void FxLaserInstance_Update(FxLaserInstance* instance, float time)
{
    constexpr float kRate = std::bit_cast<float>(0x405ED917u);        // flt_821071AC, about 3.482 a second
    constexpr float kLengthScale = std::bit_cast<float>(0x3F9FDF38u); // flt_8210A408
    constexpr float kLength = std::bit_cast<float>(0x410C0419u);      // flt_821071B0
    constexpr float kWidthScale = std::bit_cast<float>(0x3E0F5C29u);  // flt_82106E74
    constexpr float kWidth = std::bit_cast<float>(0x3E53F7CFu);       // flt_821071B8
    constexpr float kSpeedScale = std::bit_cast<float>(0x41F9F9DCu);  // flt_8210A40C
    constexpr float kSpeed = std::bit_cast<float>(0x42898189u);       // flt_821071C0
    constexpr float kAlphaScale = std::bit_cast<float>(0x3E1FBE78u);  // flt_8210A410
    constexpr float kAlpha = std::bit_cast<float>(0x3F27AE14u);       // flt_821071C8
    const float step = time - instance->lastUpdateTime;
    const float sinceLast = time - instance->lastPulseTime;
    FxLaserPulse* previous = nullptr;
    for (FxLaserPulse* pulse = instance->firstPulse; pulse;)
    {
        const float length = pulse->length;
        const float fadeStart = instance->beamLength - length * 2.0f;
        pulse->distance = pulse->speed * step + pulse->distance;
        if (pulse->distance > fadeStart)
        {
            if (pulse->distance > instance->beamLength - length)
            {
                FxLaserPulse* const next = pulse->next;
                if (pulse == instance->firstPulse)
                    instance->firstPulse = next;
                else
                    previous->next = next;
                Mem_Free(pulse);
                pulse = next;
                continue;
            }
            pulse->alpha = (1.0f - (pulse->distance - fadeStart) / length) * pulse->fullAlpha;
        }
        previous = pulse;
        pulse = pulse->next;
    }

    if (Random() <= sinceLast * kRate)
    {
        instance->lastPulseTime = time;
        auto* const pulse = static_cast<FxLaserPulse*>(Mem_Alloc(sizeof(FxLaserPulse)));
        pulse->distance = 0.0f;
        pulse->length = Random() * kLengthScale + kLength;
        pulse->width = Random() * kWidthScale + kWidth;
        pulse->speed = Random() * kSpeedScale + kSpeed;
        const float alpha = Random() * kAlphaScale + kAlpha;
        pulse->alpha = alpha;
        pulse->fullAlpha = alpha;
        pulse->next = instance->firstPulse;
        instance->firstPulse = pulse;
    }
    if (time >= instance->endTime)
        instance->ownerEffect->isActive = 0;
    instance->lastUpdateTime = time;
}

// 0x82323558. A box around the muzzle, then its cap behind, both on the effect's axis and normalised basis.
void FxLaserInstance_RenderGlow(FxLaserInstance* instance)
{
    constexpr float kGlowScale = 1.5f; // flt_821080B4
    constexpr float kRadius = 0.1f;    // flt_820FF3BC
    const Effect* const effect = instance->ownerEffect;
    const Vec4& a = effect->placedAxis;
    const Vec4& p = effect->placedPosition;
    Vec4 w;
    Vec4 u;
    LaserBasis(a, w, u);
    w = NormalizeOrZero(w);
    u = NormalizeOrZero(u);
    SetStencilFunctionOrPassOp(g_device, 8, 7);
    SetStencilFunctionOrPassOp(g_device, 14, 2);
    SetStencilByteAtShift(g_device, 0, 8);
    SetStencilByteAtShift(g_device, 8, 8);
    SetStencilByteAtShift(g_device, 16, 8);
    const float vs[16] = {w.x, u.x, a.x, p.x, w.y, u.y, a.y, p.y,
                          w.z, u.z, a.z, p.z, instance->beamLength * kGlowScale, kRadius, 0.0f, 0.0f};
    const float ps[8] = {a.x, a.y, a.z, 1.0f, p.x, p.y, p.z, 1.0f};
    D3DDevice_SetSrcBlend(g_device, 1);
    D3DDevice_SetDestBlend(g_device, 1); // the Xbox's r4 is still 1 from the call before
    D3DDevice_SetVertexShader(g_device, instance->glowVertexShader);
    D3DDevice_SetPixelShader(g_device, instance->glowPixelShader);
    D3DDevice_SetVertexShaderConstantF(g_device, 192, vs, 4, 0x8000);
    D3DDevice_SetPixelShaderConstantF(g_device, 197, ps, 2, 0x4000);
    D3DDevice_DrawVerticesUP(g_device, kQuadList, 24, kLaserGlowVertices, sizeof(kLaserGlowVertices[0]));

    SetStencilFunctionOrPassOp(g_device, 8, 5);
    SetStencilFunctionOrPassOp(g_device, 14, 0);
    D3DDevice_SetVertexShader(g_device, instance->glowCapVertexShader);
    D3DDevice_SetPixelShader(g_device, instance->glowCapPixelShader);
    D3DDevice_DrawVerticesUP(g_device, kQuadList, 24, kLaserGlowCapVertices, sizeof(kLaserGlowCapVertices[0]));
}

// 0x823238C8. The beam's quad, then the muzzle's, on the effect's axis and unnormalised basis.
void FxLaserInstance_RenderBeam(FxLaserInstance* instance)
{
    constexpr float kRadius = 0.1f; // flt_820FF3BC
    const Effect* const effect = instance->ownerEffect;
    const Vec4& a = effect->placedAxis;
    const Vec4& p = effect->placedPosition;
    Vec4 w;
    Vec4 u;
    LaserBasis(a, w, u);
    const float vs[16] = {w.x, u.x, a.x, p.x, w.y, u.y, a.y, p.y, w.z, u.z, a.z, p.z, instance->beamLength, kRadius, 0.0f, 0.0f};
    D3DDevice_SetSrcBlend(g_device, 6);
    D3DDevice_SetDestBlend(g_device, 7);
    D3DDevice_SetVertexShaderConstantF(g_device, 192, vs, 4, 0x8000);
    D3DDevice_SetVertexShader(g_device, instance->beamVertexShader);
    D3DDevice_SetPixelShader(g_device, instance->beamPixelShader);
    D3DDevice_DrawVerticesUP(g_device, kQuadList, 4, kLaserBeamVertices, sizeof(kLaserBeamVertices[0]));
    D3DDevice_SetVertexShader(g_device, instance->muzzleVertexShader);
    D3DDevice_SetPixelShader(g_device, instance->muzzlePixelShader);
    D3DDevice_DrawVerticesUP(g_device, kQuadList, 4, kLaserMuzzleVertices, sizeof(kLaserMuzzleVertices[0]));
}

// 0x82323A88. Each pulse as the beam's quad moved up the axis, its alpha in pixel constant 197, whose y, z and w the
// Xbox leaves unset; the shaders are the system's.
void FxLaserInstance_RenderPulses(FxLaserInstance* instance)
{
    constexpr float kRadius = 0.1f; // flt_820FF3BC
    const Effect* const effect = instance->ownerEffect;
    const Vec4& a = effect->placedAxis;
    const Vec4& p = effect->placedPosition;
    Vec4 w;
    Vec4 u;
    LaserBasis(a, w, u);
    float vs[16] = {w.x, u.x, a.x, p.x, w.y, u.y, a.y, p.y, w.z, u.z, a.z, p.z, instance->beamLength, kRadius, 0.0f, 0.0f};
    D3DDevice_SetSrcBlend(g_device, 6);
    D3DDevice_SetDestBlend(g_device, 7);
    for (const FxLaserPulse* pulse = instance->firstPulse; pulse; pulse = pulse->next)
    {
        vs[3] = pulse->distance * a.x + p.x;
        vs[7] = pulse->distance * a.y + p.y;
        vs[11] = a.z * pulse->distance + p.z;
        vs[12] = pulse->length;
        vs[13] = pulse->width;
        D3DDevice_SetVertexShaderConstantF(g_device, 192, vs, 4, 0x8000);
        D3DDevice* const device = g_device;
        device->pixelConstant197[0] = pulse->alpha;
        device->pixelConstant197[1] = 0.0f;
        device->pixelConstant197[2] = 0.0f;
        device->pixelConstant197[3] = 0.0f;
        device->dirtyPixelConstants |= 0x4000;
        D3DDevice_DrawVerticesUP(g_device, kQuadList, 4, kLaserBeamVertices, sizeof(kLaserBeamVertices[0]));
    }
}

// 0x8232D640 is the deleting form of FxPropellerBlurInstance's defaulted destructor.

// 0x822009A8
int32_t FxPropellerBlurInstance::SetParameter(int32_t param, uintptr_t value)
{
    constexpr float kMaxBlur = 0.95f; // flt_820FF558
    const float bits = std::bit_cast<float>(static_cast<uint32_t>(value));
    switch (param)
    {
    case 9:
        blurAmount = bits;
        if (bits < 0.0f)
            blurAmount = -bits;
        if (blurAmount > kMaxBlur)
            blurAmount = kMaxBlur;
        break;
    case 10:
        radius = bits;
        if (bits < 0.0f)
            radius = 0.0f;
        break;
    default:
        return EffectInstance::SetParameter(param, value);
    }
    EffectInstance_RecordParameter(this, param, value, -1);
    return 0;
}

// 0x8232D3D8
FxPropellerBlur::FxPropellerBlur(EffectManager* manager) : EffectRenderer(manager)
{
    blurVertexShader = VertexShader("fxPropellerBlurVertexShader");
    blurPixelShader = PixelShader("fxPropellerBlurPixelShader");
    BindDeclaration(kPropellerElements, sizeof(kPropellerVertices[0]), blurVertexShader);
}

// 0x8232D510
FxPropellerBlur::~FxPropellerBlur()
{
    DestroyNodes(firstNode);
    ReleaseShader(blurVertexShader);
    ReleaseShader(blurPixelShader);
}

// 0x8232D4B8, FxPropellerBlur's deleting destructor: the body above, then Mem_Free.

// 0x8232D5B0. The instance goes first on the list.
EffectInstance* FxPropellerBlur::CreateInstance(void* asset, Effect* effect, float, const AssetId*, void*)
{
    auto* const instance = new FxPropellerBlurInstance;
    if (instance)
    {
        instance->ownerEffect = effect;
        instance->blurAmount = 0.0f;
        instance->radius = 0.0f;
        instance->isReversed = asset != nullptr;
    }
    PushNode(firstNode, instance);
    return instance;
}

// 0x82272648
int32_t FxPropellerBlur::HasAnythingToDraw(uint32_t)
{
    for (Node* node = firstNode; node; node = node->next)
    {
        const auto* const instance = static_cast<const FxPropellerBlurInstance*>(node->instance);
        if (instance->ownerEffect->isActive && instance->blurAmount != 0.0f)
            return 1;
    }
    return 0;
}

// 0x821ED138. Draws each instance over the frame's texture, putting back the states it changed.
void FxPropellerBlur::DrawLate(float, uint32_t viewport)
{
    if (!firstNode)
        return;
    D3DDevice_SetShaderGPRAllocation(g_device, 0, 16, 112);
    D3DDevice* device = g_device;
    const uint32_t savedAlphaBlend = device->blendEnable >> 31;
    const uint32_t savedCullMode = device->rasterMode & 7;
    const uint32_t savedDepthWrite = (device->depthStencil >> 2) & 1;
    const uint32_t savedAlphaTest = (device->alphaTest >> 3) & 1;
    const uint32_t savedDepthTest = device->depthEnabled;
    const uint32_t fetch0Low = (device->fetchConstants[0][0] >> 10) & 7;
    const uint32_t fetch0High = (device->fetchConstants[0][0] >> 13) & 7;
    SetCullMode(device, 6);
    SetDepthTest(g_device, 1);
    SetDepthWrite(g_device, 0);
    SetAlphaTest(g_device, 0);
    D3DDevice_SetAlphaBlendEnable(g_device, 0);
    SetColourWriteEnable(g_device, 7);

    const Matrix44 view = ViewMatrix(viewport);
    const Matrix44 projection = ProjectionMatrix(viewport);
    Matrix44 both;
    Matrix4_MultiplyUnaligned(&both.r[0].x, &view.r[0].x, &projection.r[0].x);
    const Matrix44 transposed = Matrix44_Transpose(both);
    D3DDevice_SetVertexShaderConstantF(g_device, 196, &transposed.r[0].x, 4, 0x4000);
    device = g_device;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(g_device, blurVertexShader);
    D3DDevice_SetPixelShader(g_device, blurPixelShader);
    D3DDevice_SetTexture(g_device, 0, PostProcess_GetCurrentViewportCopy(static_cast<int32_t>(viewport)), SamplerBit(0));
    for (Node* node = firstNode; node; node = node->next)
        FxPropellerBlurInstance_Render(static_cast<FxPropellerBlurInstance*>(node->instance), &view, &both);

    SetCullMode(g_device, savedCullMode);
    SetDepthTest(g_device, savedDepthTest);
    SetDepthWrite(g_device, savedDepthWrite);
    SetAlphaTest(g_device, savedAlphaTest);
    D3DDevice_SetAlphaBlendEnable(g_device, savedAlphaBlend);
    SetColourWriteEnable(g_device, 15);
    SetFetchBits(g_device, 0, 10, fetch0Low);
    SetFetchBits(g_device, 0, 13, fetch0High);
    D3DDevice_SetShaderGPRAllocation(g_device, 0, 64, 64);
}

// 0x821F0568. The axes are the laser's, normalised and scaled by the radius, and the effect's axis scaled too; the
// blur fades in over the first 10 units in front of the camera.
void FxPropellerBlurInstance_Render(FxPropellerBlurInstance* instance, const Matrix44* view, const Matrix44* viewProjection)
{
    constexpr float kFadeRate = 0.1f; // flt_820FF3BC
    // flt_8210A368 to flt_8210A378 and flt_82109FC0: the taps' weights, 2, 1, 6, 5, 4 and 3 twenty-firsts.
    constexpr float kWeights[6] = {std::bit_cast<float>(0x3DC30C31u), std::bit_cast<float>(0x3D430C31u),
                                   std::bit_cast<float>(0x3E924925u), std::bit_cast<float>(0x3E73CF3Du),
                                   std::bit_cast<float>(0x3E430C31u), std::bit_cast<float>(0x3E124925u)};
    const Effect* const effect = instance->ownerEffect;
    if (!effect->isActive || instance->blurAmount == 0.0f)
        return;

    const Vec4& a = effect->placedAxis;
    const Vec4& p = effect->placedPosition;
    const float scale = instance->radius;
    Vec4 w;
    Vec4 u;
    LaserBasis(a, w, u);
    w = NormalizeOrZero(w);
    u = NormalizeOrZero(u);
    const Vec4 columns[3] = {Vec4{w.x * scale, w.y * scale, w.z * scale, 0.0f},
                             Vec4{u.x * scale, u.y * scale, u.z * scale, 0.0f},
                             Vec4{a.x * scale, a.y * scale, a.z * scale, 0.0f}};
    const float* const v = &view->r[0].x;
    const float* const b = &viewProjection->r[0].x;
    const float depth = p.x * v[2] + (p.z * v[10] + v[6] * p.y) + v[14];
    const float ahead = -depth * kFadeRate;
    const float fade = ahead - 1.0f >= 0.0f ? 1.0f : ahead;

    const float vs[16] = {columns[0].x, columns[1].x, columns[2].x, p.x, columns[0].y, columns[1].y, columns[2].y, p.y,
                          columns[0].z, columns[1].z, columns[2].z, p.z, 0.0f,         0.0f,         0.0f,         0.0f};
    float ps[24];
    for (int row = 0; row < 4; ++row)
    {
        for (int column = 0; column < 3; ++column)
        {
            const Vec4& c = columns[column];
            ps[row * 4 + column] = c.x * b[row] + c.y * b[4 + row] + c.z * b[8 + row];
        }
        ps[row * 4 + 3] = p.x * b[row] + p.y * b[4 + row] + p.z * b[8 + row] + b[12 + row];
    }
    const float blur = fade * instance->blurAmount;
    ps[16] = instance->blurAmount;
    ps[17] = instance->isReversed ? -1.0f : 1.0f;
    ps[18] = blur * kWeights[0];
    ps[19] = blur * kWeights[1];
    ps[20] = blur * kWeights[2] + (1.0f - blur);
    ps[21] = blur * kWeights[3];
    ps[22] = blur * kWeights[4];
    ps[23] = blur * kWeights[5];
    D3DDevice_SetVertexShaderConstantF(g_device, 192, vs, 4, 0x8000);
    D3DDevice_SetPixelShaderConstantF(g_device, 192, ps, 6, 0xC000);
    D3DDevice* const device = g_device;
    if (void* const vertices = D3DDevice_BeginVertices(device, kQuadList, 4, sizeof(kPropellerVertices[0])))
    {
        std::memcpy(vertices, kPropellerVertices, sizeof(kPropellerVertices));
        device->commandPosition = device->verticesEnd;
    }
}

// 0x8231E5C8. Each of the effect's segmentCount sectors gets ringCount rings of two triangles, widest in the middle by
// the bulge, then a triangle each in the top and bottom caps; the Xbox's stack point table has room for 61 sectors.
FxFuelInstance::FxFuelInstance(Effect* effect, float time)
{
    constexpr float kTwoPi = 6.2831855f; // flt_8210987C
    constexpr float kHalfRoot2 = 0.70710677f;
    constexpr float kRoot2 = 1.4142135f;
    ownerEffect = effect;
    skipsNextDraw[0] = 1;
    skipsNextDraw[1] = 1;
    lastDrawTime = time;
    fillLevel = 1.0f;
    const uint32_t sectors = effect->segmentCount;
    const uint32_t rings = effect->ringCount;
    const uint32_t sectorVertices = 6 * (rings + 1);
    triangleCount = sectors * 2 * (rings + 1);
    vertexBuffer = D3DDevice_CreateVertexBuffer(36 * triangleCount, 4, 0);

    float sine = 0.0f;
    float cosine = 0.0f;
    Math_SinCos(kTwoPi / static_cast<float>(sectors), &sine, &cosine);
    std::vector<float> points(2 * (sectors ? sectors : 1));
    points[0] = 0.0f;
    points[1] = -1.0f;
    for (uint32_t i = 1; i < sectors; ++i)
    {
        const float x = points[2 * i - 2];
        const float y = points[2 * i - 1];
        points[2 * i] = x * cosine - y * sine;
        points[2 * i + 1] = x * sine + y * cosine;
    }

    const float step = 2.0f / static_cast<float>(rings);
    const float heightStep = effect->extentY * 2.0f / static_cast<float>(rings);
    const uint32_t base = Caff_Address(vertexBuffer->data);
    vertices = static_cast<float*>(D3DResource_Lock(vertexBuffer, 10, 0, base, 0, base, vertexBuffer->size, 0, 0x3000000));
    // The bulge's scale at height t of -1 to 1: 1 at the ends, 1 + bulge * (sqrt(2) - 1) in the middle.
    auto bulge = [effect](float t) {
        // 0x82C0F578 and 0x82237890 are the CRT's asin and cos.
        const float angle = std::asin(std::fabs(t) * kHalfRoot2);
        return (std::cos(angle) * kRoot2 - 1.0f) * effect->bulge + 1.0f;
    };
    for (uint32_t i = 0; i < sectors; ++i)
    {
        const uint32_t next = i >= sectors - 1 ? 0 : i + 1;
        const float cx = points[2 * i];
        const float cy = points[2 * i + 1];
        const float nx = points[2 * next];
        const float ny = points[2 * next + 1];
        float* const first = vertices + 3 * sectorVertices * i;
        float* v = first;
        float y = effect->extentY;
        float t = 1.0f;
        for (uint32_t ring = 0; ring < rings; ++ring)
        {
            const float lower = t - step;
            const float s1 = bulge(t);
            const float s2 = bulge(lower);
            const float y2 = y - heightStep;
            v[0] = cx * effect->extentX * s1;
            v[1] = y;
            v[2] = effect->extentZ * cy * s1;
            v[3] = nx * effect->extentX * s1;
            v[4] = y;
            v[5] = ny * effect->extentZ * s1;
            v[6] = nx * effect->extentX * s2;
            v[7] = y2;
            v[8] = ny * effect->extentZ * s2;
            v[9] = v[0];
            v[10] = y;
            v[11] = v[2];
            v[12] = v[6];
            v[13] = y2;
            v[14] = v[8];
            v[15] = cx * effect->extentX * s2;
            v[16] = y2;
            v[17] = effect->extentZ * cy * s2;
            t = lower;
            y = y2;
            v += 18;
        }
        const float h = effect->extentY;
        const float caps[18] = {0.0f,     h, 0.0f,     first[3], h,  first[5], first[0], h,  first[2],
                                0.0f,     -h, 0.0f,    first[0], -h, first[2], first[3], -h, first[5]};
        std::memcpy(v, caps, sizeof(caps));
    }
    D3DResource_Unlock(vertexBuffer, Caff_Address(vertexBuffer->data), 0);
}

// 0x822345D0
int32_t FxFuelInstance::SetParameter(int32_t param, uintptr_t value)
{
    if (param != 11)
        return EffectInstance::SetParameter(param, value);
    fillLevel = std::bit_cast<float>(static_cast<uint32_t>(value));
    EffectInstance_RecordParameter(this, 11, value, -1);
    return 0;
}

// 0x8231EBB8
FxFuelInstance::~FxFuelInstance()
{
    if (vertexBuffer)
    {
        D3DResource_Release(vertexBuffer);
        vertexBuffer = nullptr;
    }
}

// 0x8231EB60, FxFuelInstance's deleting destructor: the body above, then Mem_Free.

// 0x8231E360
FxFuel::FxFuel(EffectManager* manager) : EffectRenderer(manager)
{
    fuelVertexShader = VertexShader("fxFuelVertexShader");
    fuelPixelShader = PixelShader("fxFuelPixelShader");
    BindDeclaration(kFuelElements, 12, fuelVertexShader);
}

// 0x8231E498
FxFuel::~FxFuel()
{
    DestroyNodes(firstNode);
    ReleaseShader(fuelVertexShader);
    ReleaseShader(fuelPixelShader);
}

// 0x8231E440, FxFuel's deleting destructor: the body above, then Mem_Free.

// 0x8231E538. The instance goes first on the list.
EffectInstance* FxFuel::CreateInstance(void*, Effect* effect, float time, const AssetId*, void*)
{
    auto* const instance = new FxFuelInstance(effect, time);
    PushNode(firstNode, instance);
    return instance;
}

// 0x821EF768. Draws each instance not marked to skip this viewport, putting back the states it changed.
void FxFuel::DrawLate(float time, uint32_t viewport)
{
    if (!firstNode)
        return;
    D3DDevice* device = g_device;
    const uint32_t savedCullMode = device->rasterMode & 7;
    const uint32_t bits0 = device->blendModes & 0x1F;
    const uint32_t bits8 = (device->blendModes >> 8) & 0x1F;
    const uint32_t savedAlphaBlend = device->blendEnable >> 31;
    const uint32_t savedDepthTest = device->depthEnabled;
    const uint32_t savedDepthWrite = (device->depthStencil >> 2) & 1;
    const uint32_t savedColourWriteMask = device->colourWriteMask;
    const uint32_t savedAlphaTest = (device->alphaTest >> 3) & 1;
    SetDepthTest(device, 1);
    SetDepthWrite(g_device, 1);
    SetAlphaTest(g_device, 0);
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    D3DDevice_SetSrcBlend(g_device, 6);
    D3DDevice_SetDestBlend(g_device, 7);

    const Matrix44 view = ViewMatrix(viewport);
    const Matrix44 projection = ProjectionMatrix(viewport);
    Matrix44 both;
    Matrix4_MultiplyUnaligned(&both.r[0].x, &view.r[0].x, &projection.r[0].x);
    const Matrix44 transposed = Matrix44_Transpose(both);
    D3DDevice_SetVertexShaderConstantF(g_device, 192, &transposed.r[0].x, 4, 0x8000);
    device = g_device;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(g_device, fuelVertexShader);
    D3DDevice_SetPixelShader(g_device, fuelPixelShader);
    for (Node* node = firstNode; node; node = node->next)
    {
        auto* const instance = static_cast<FxFuelInstance*>(node->instance);
        instance->lastDrawTime = time;
        if (instance->skipsNextDraw[viewport])
            instance->skipsNextDraw[viewport] = 0;
        else
            FxFuelInstance_Render(instance, viewport);
    }

    SetCullMode(g_device, savedCullMode);
    SetDepthTest(g_device, savedDepthTest);
    SetDepthWrite(g_device, savedDepthWrite);
    SetColourWriteEnable(g_device, savedColourWriteMask);
    SetAlphaTest(g_device, savedAlphaTest);
    D3DDevice_SetAlphaBlendEnable(g_device, savedAlphaBlend);
    D3DDevice_SetSrcBlend(g_device, bits0);
    D3DDevice_SetDestBlend(g_device, bits8);
}

// 0x821F5570. The fill height is where the fill level falls between the lowest and highest vertex along the effect's
// placedXAxis to placedPosition y terms; pixel constant 192's other three floats come from a register LTCG kept at 0.
void FxFuelInstance_Render(FxFuelInstance* instance, uint32_t viewport)
{
    constexpr float kAlphaScale = 0.6f; // 0x3F19999A
    constexpr float kDarken = 0.8f;     // 0x3F4CCCCD
    constexpr float kByte = 1.0f / 255.0f;
    const Effect* const effect = instance->ownerEffect;
    if (!EffectShown(effect))
        return;
    if (effect->vehicle && effect->vehicle->hiddenCount)
        return;

    const Vec4 axis{effect->placedXAxis.y, effect->placedYAxis.y, effect->placedAxis.y, effect->placedPosition.y};
    float min = 0.0f;
    float max = 0.0f;
    FxFuel_ProjectVerticesMinMax(axis, instance->vertices, instance->triangleCount * 3, &min, &max);
    const float vs[12] = {effect->placedXAxis.x, effect->placedYAxis.x, effect->placedAxis.x, effect->placedPosition.x,
                          effect->placedXAxis.y, effect->placedYAxis.y, effect->placedAxis.y, effect->placedPosition.y,
                          effect->placedXAxis.z, effect->placedYAxis.z, effect->placedAxis.z, effect->placedPosition.z};
    D3DDevice_SetVertexShaderConstantF(g_device, 196, vs, 3, 0x4000);
    D3DDevice* device = g_device;
    device->pixelConstant192[0] = (max - min) * instance->fillLevel + min;
    device->pixelConstant192[1] = 0.0f;
    device->pixelConstant192[2] = 0.0f;
    device->pixelConstant192[3] = 0.0f;
    device->dirtyPixelConstants |= 0x8000;

    const float alpha = (viewport ? effect->secondViewportAlpha : effect->firstViewportAlpha) * kAlphaScale;
    const uint32_t blue = effect->colour & 0xFF;
    const float r = static_cast<float>((effect->colour >> 16) & 0xFF) * kByte;
    const float g = static_cast<float>((effect->colour >> 8) & 0xFF) * kByte;
    const float b = static_cast<float>(blue) * kByte;
    SetColourWriteEnable(g_device, blue == 255 ? 15 : 7);
    D3DDevice_SetStreamSource(g_device, 0, instance->vertexBuffer, 0, 12, 1);

    device = g_device;
    device->pixelConstant193[0] = r * kDarken;
    device->pixelConstant193[1] = g * kDarken;
    device->pixelConstant193[2] = b * kDarken;
    device->pixelConstant193[3] = alpha;
    device->dirtyPixelConstants |= 0x8000;
    SetCullMode(g_device, 6);
    D3DDevice_DrawVertices(g_device, kTriangleList, 0, instance->triangleCount * 3);

    device = g_device;
    device->pixelConstant193[0] = r;
    device->pixelConstant193[1] = g;
    device->pixelConstant193[2] = b;
    device->pixelConstant193[3] = alpha;
    device->dirtyPixelConstants |= 0x8000;
    SetCullMode(g_device, 2);
    D3DDevice_DrawVertices(g_device, kTriangleList, 0, instance->triangleCount * 3);
}

// 0x8231EC08. Starts from FLT_MAX and -FLT_MAX, so no vertices gives those back.
void FxFuel_ProjectVerticesMinMax(const Vec4& vector, const float* vertices, uint32_t count, float* min, float* max)
{
    float low = std::bit_cast<float>(0x7F7FFFFFu);  // flt_821098B0
    float high = std::bit_cast<float>(0xFF7FFFFFu); // flt_82109974
    const uint32_t stride = count <= 150 ? 2 : 6;
    for (uint32_t i = 0; i < count; i += stride)
    {
        const float* const v = vertices + 3 * i;
        const float d = v[0] * vector.x + v[1] * vector.y + v[2] * vector.z + vector.w;
        low = d < low ? d : low;
        high = d > high ? d : high;
    }
    *min = low;
    *max = high;
}

// 0x8231B0A8
FxEMPInstance::FxEMPInstance(Effect* effect, float time)
{
    ownerEffect = effect;
    lastDrawTime = time;
    backRandomA = Random();
    backRandomB = Random();
    frontRandomA = Random();
    frontRandomB = Random();
    size = 30.0f;
    pulseStartTime = 0.0f;
    pulseDuration = 0.0f;
}

// 0x8231B1B0 is the deleting form of FxEMPInstance's defaulted destructor.

// 0x8231B508
int32_t FxEMPInstance::SetParameter(int32_t param, uintptr_t value)
{
    const float bits = std::bit_cast<float>(static_cast<uint32_t>(value));
    if (param == 7)
    {
        if (pulseStartTime + pulseDuration < lastDrawTime)
        {
            pulseStartTime = lastDrawTime;
            pulseDuration = bits;
            ownerEffect->isActive = 1;
            EffectInstance_RecordParameter(this, 7, value, -1);
        }
        return 0;
    }
    if (param != 10)
        return EffectInstance::SetParameter(param, value);
    if (pulseDuration + pulseStartTime < lastDrawTime)
    {
        size = bits;
        EffectInstance_RecordParameter(this, 10, value, -1);
    }
    return 0;
}

// 0x8231A8D0
FxEMP::FxEMP(EffectManager* manager) : EffectRenderer(manager)
{
    empVertexShader = VertexShader("fxEMPVertexShader");
    frontPixelShader = PixelShader("fxEMPPixelShader");
    backPixelShader = PixelShader("fxEMPBackPixelShader");
    electricityTexture = static_cast<TextureAsset*>(GetNamedAsset("fxEMPElectricityTexture"));
    BindDeclaration(kEmpElements, sizeof(kEmpVertices[0]), empVertexShader);
}

// 0x8231AA58
FxEMP::~FxEMP()
{
    DestroyNodes(firstNode);
    ReleaseShader(empVertexShader);
    ReleaseShader(frontPixelShader);
    ReleaseShader(backPixelShader);
    if (electricityTexture)
    {
        Asset_Release(electricityTexture);
        electricityTexture = nullptr;
    }
}

// 0x8231AA00, FxEMP's deleting destructor: the body above, then Mem_Free.

// 0x8231AB20. The instance goes first on the list.
EffectInstance* FxEMP::CreateInstance(void*, Effect* effect, float time, const AssetId*, void*)
{
    auto* const instance = new FxEMPInstance(effect, time);
    PushNode(firstNode, instance);
    return instance;
}

// 0x8231ABB0
int32_t FxEMP::HasAnythingToDraw(uint32_t)
{
    for (Node* node = firstNode; node; node = node->next)
    {
        if (node->instance->ownerEffect->isActive)
            return 1;
    }
    return 0;
}

// 0x8231AC00. Draws each instance over the frame's texture and the electricity, putting back the states it changed.
void FxEMP::DrawLate(float time, uint32_t viewport)
{
    if (!firstNode)
        return;
    D3DDevice* device = g_device;
    const uint32_t bits0 = device->blendModes & 0x1F;
    const uint32_t bits8 = (device->blendModes >> 8) & 0x1F;
    const uint32_t savedCullMode = device->rasterMode & 7;
    const uint32_t savedDepthWrite = (device->depthStencil >> 2) & 1;
    const uint32_t savedAlphaTest = (device->alphaTest >> 3) & 1;
    const uint32_t savedAlphaBlend = device->blendEnable >> 31;
    const uint32_t savedDepthTest = device->depthEnabled;
    const uint32_t fetch1Low = (device->fetchConstants[1][0] >> 10) & 7;
    const uint32_t fetch1High = (device->fetchConstants[1][0] >> 13) & 7;
    SetCullMode(device, 0);
    SetDepthTest(g_device, 1);
    SetDepthWrite(g_device, 0);
    SetAlphaTest(g_device, 0);
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    D3DDevice_SetSrcBlend(g_device, 6);
    D3DDevice_SetDestBlend(g_device, 7);
    D3DDevice_SetSeparateAlphaBlendEnable(g_device, 1);
    D3DDevice_SetBlendFactor(g_device, 0x0F000000);
    D3DDevice_SetSrcBlendAlpha(g_device, 12);
    D3DDevice_SetDestBlendAlpha(g_device, 1);
    D3DDevice_SetBlendOpAlpha(g_device, 0);

    const Matrix44 view = ViewMatrix(viewport);
    const Matrix44 projection = ProjectionMatrix(viewport);
    const Matrix44 transposed = Matrix44_Transpose(projection);
    D3DDevice_SetVertexShaderConstantF(g_device, 192, &transposed.r[0].x, 4, 0x8000);
    const float* const p = &projection.r[0].x;
    device = g_device;
    device->pixelConstant192[0] = p[10];
    device->pixelConstant192[1] = p[14];
    device->pixelConstant192[2] = p[11];
    device->pixelConstant192[3] = p[15];
    device->dirtyPixelConstants |= 0x8000;
    device = g_device;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(g_device, empVertexShader);
    D3DDevice_SetTexture(g_device, 0, PostProcess_GetCurrentViewportCopy(static_cast<int32_t>(viewport)), SamplerBit(0));
    D3DTexture* texture = nullptr;
    TextureResource_D3DTexture(electricityTexture, &texture);
    D3DDevice_SetTexture(g_device, 1, texture, SamplerBit(1));
    SetFetchBits(g_device, 1, 10, 0);
    SetFetchBits(g_device, 1, 13, 0);
    for (Node* node = firstNode; node; node = node->next)
        FxEMPInstance_Render(static_cast<FxEMPInstance*>(node->instance), time, &view, backPixelShader, frontPixelShader);

    SetCullMode(g_device, savedCullMode);
    SetDepthTest(g_device, savedDepthTest);
    SetDepthWrite(g_device, savedDepthWrite);
    SetAlphaTest(g_device, savedAlphaTest);
    D3DDevice_SetAlphaBlendEnable(g_device, savedAlphaBlend);
    D3DDevice_SetSrcBlend(g_device, bits0);
    D3DDevice_SetDestBlend(g_device, bits8);
    D3DDevice_SetSeparateAlphaBlendEnable(g_device, 0);
    SetFetchBits(g_device, 1, 10, fetch1Low);
    SetFetchBits(g_device, 1, 13, fetch1High);
}

// 0x8231B1F8. The pulse grows with its age and fades over its second half; pixel constant 193 is set twice, the
// second time over the first.
void FxEMPInstance_Render(FxEMPInstance* instance, float time, const Matrix44* view, D3DPixelShader* back,
                          D3DPixelShader* front)
{
    constexpr float kHalf = 0.5f; // flt_82000B88
    constexpr float kTwo = 2.0f;  // flt_820FF0B0
    const float end = instance->pulseStartTime + instance->pulseDuration;
    const float elapsed = time - instance->lastDrawTime;
    instance->lastDrawTime = time;
    Effect* const effect = instance->ownerEffect;
    if (end <= time || !effect->isActive)
    {
        effect->isActive = 0;
        return;
    }
    if (elapsed > 0.0f)
    {
        instance->backRandomA = Random();
        instance->backRandomB = Random();
        instance->frontRandomA = Random();
        instance->frontRandomB = Random();
    }

    const Vec4& a = effect->placedPosition;
    const Vec4* const r = view->r;
    const float position[3] = {a.x * r[0].x + (a.y * r[1].x + (a.z * r[2].x + r[3].x)),
                               a.x * r[0].y + (a.y * r[1].y + (a.z * r[2].y + r[3].y)),
                               a.x * r[0].z + (a.y * r[1].z + (a.z * r[2].z + r[3].z))};
    const float age = (time - instance->pulseStartTime) / instance->pulseDuration;
    const float size = instance->size * age;
    float fade = kHalf;
    if (!(age < kHalf))
        fade = (kHalf - (age - kHalf)) * kTwo * kHalf;

    const float vs[8] = {position[0], position[1], position[2], 1.0f, size, 0.0f, 0.0f, 0.0f};
    D3DDevice_SetVertexShaderConstantF(g_device, 196, vs, 2, 0x4000);
    const float ps[8] = {size, position[2], instance->backRandomA, instance->backRandomB, fade, 0.0f, 0.0f, 0.0f};
    D3DDevice_SetPixelShaderConstantF(g_device, 193, ps, 2, 0x8000);
    D3DDevice_SetPixelShader(g_device, back);
    D3DDevice* device = g_device;
    if (void* const vertices = D3DDevice_BeginVertices(device, kQuadList, 4, sizeof(kEmpVertices[0])))
    {
        std::memcpy(vertices, kEmpVertices, sizeof(kEmpVertices));
        device->commandPosition = device->verticesEnd;
    }

    device = g_device;
    device->pixelConstant193[0] = size;
    device->pixelConstant193[1] = position[2];
    device->pixelConstant193[2] = instance->frontRandomA;
    device->pixelConstant193[3] = instance->frontRandomB;
    device->dirtyPixelConstants |= 0x8000;
    D3DDevice_SetPixelShader(g_device, front);
    device = g_device;
    if (void* const vertices = D3DDevice_BeginVertices(device, kQuadList, 4, sizeof(kEmpVertices[0])))
    {
        std::memcpy(vertices, kEmpVertices, sizeof(kEmpVertices));
        device->commandPosition = device->verticesEnd;
    }
}

// 0x8232E890
FxGravityGunInstance::FxGravityGunInstance(Effect* effect, int32_t lit)
{
    ownerEffect = effect;
    isElectric = lit;
    ribbonPointCount = 0;
    stripScroll = 0.0f;
    stripPointCount = 0;
    stripPointLimit = 0;
    fadeUpdateCount = 0;
    lightHandle = -1;
    glowTexture = nullptr;
    boltTexture = nullptr;
    if (!lit)
        return;
    AssetId id;
    if (NamedAssets_Find("gravityGunTexture", &id))
        glowTexture = static_cast<TextureRecord*>(Asset_Get(&id, 0));
    if (NamedAssets_Find("electricbolt", &id))
        boltTexture = static_cast<TextureRecord*>(Asset_Get(&id, 0));
}

// 0x8232F2F8
int32_t FxGravityGunInstance::SetParameter(int32_t param, uintptr_t value)
{
    if (param == 7)
    {
        ownerEffect->isActive = 1;
        isFading = 0;
    }
    else if (param == 13)
    {
        isFading = 1;
    }
    else
    {
        return EffectInstance::SetParameter(param, value);
    }
    EffectInstance_RecordParameter(this, param, value, 0);
    return 0;
}

// 0x8232E9C8. The light goes back to the environment of the world whose manager drew it.
FxGravityGunInstance::~FxGravityGunInstance()
{
    if (glowTexture)
    {
        Asset_Release(glowTexture);
        glowTexture = nullptr;
    }
    if (boltTexture)
    {
        Asset_Release(boltTexture);
        boltTexture = nullptr;
    }
    if (lightHandle != -1)
    {
        const auto* const system = static_cast<const EffectRenderer*>(ownerEffect->system);
        FxGravityGun_RemoveEntry(system->manager->world->environment, lightHandle);
    }
}

// 0x8232E970, FxGravityGunInstance's deleting destructor: the body above, then Mem_Free.

// 0x8232E758
FxGravityGun::~FxGravityGun()
{
    DestroyNodes(firstNode);
}

// 0x8232E700, FxGravityGun's deleting destructor: the body above, then Mem_Free.

// 0x8232E7D0. The instance goes first on the list.
EffectInstance* FxGravityGun::CreateInstance(void*, Effect* effect, float, const AssetId*, void*)
{
    auto* const instance = new FxGravityGunInstance(effect, 0);
    PushNode(firstNode, instance);
    return instance;
}

// 0x82267990
void FxGravityGun::Update(GameWorld* world, float time)
{
    hasActiveInstance = 0;
    for (Node* node = firstNode; node; node = node->next)
    {
        if (node->instance->ownerEffect->isActive)
        {
            FxGravityGunInstance_Update(static_cast<FxGravityGunInstance*>(node->instance), world, time);
            hasActiveInstance = 1;
        }
    }
}

// 0x8226B9C0. Leaves the states it sets but for rasterMode's low bits, colourWriteMask and bit 30. The Xbox passes
// ViewportView_SetTransformConstants no slot of its own; the viewport, still in its r5, is taken.
void FxGravityGun::DrawLate(float, uint32_t viewport)
{
    if (!firstNode || !hasActiveInstance)
        return;
    D3DDevice* const device = g_device;
    const uint32_t savedCullMode = device->rasterMode & 7;
    SetCullMode(device, 0);
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    D3DDevice_SetSrcBlend(g_device, 6);
    D3DDevice_SetDestBlend(g_device, 7);
    SetAlphaTest(g_device, 0);
    SetDepthWrite(g_device, 0);
    SetStencilTest(g_device, 0);
    ViewportView_SetTransformConstants(g_device, nullptr, viewport);
    const Matrix44 transposed = Matrix44_Transpose(ViewMatrix(viewport));
    D3DDevice_SetVertexShaderConstantF(g_device, 4, &transposed.r[0].x, 3, 1ull << 62);
    D3DDevice_SetTexture(g_device, 0, PostProcess_GetCurrentViewportCopy(static_cast<int32_t>(viewport)), SamplerBit(0));
    for (Node* node = firstNode; node; node = node->next)
        FxGravityGunInstance_Render(static_cast<FxGravityGunInstance*>(node->instance));

    SetCullMode(g_device, savedCullMode);
    SetColourWriteEnable(g_device, 15);
    D3DDevice_SetSeparateAlphaBlendEnable(g_device, 0);
}

// 0x8232EA58. The new light's position and colour are v77, the zero vector; both are set below before it's drawn.
void FxGravityGunInstance_Update(FxGravityGunInstance* instance, GameWorld* world, float time)
{
    constexpr float kBack = -1.5f;                                      // flt_8210221C
    constexpr float kScrollStep = std::bit_cast<float>(0x3F133333u);    // flt_82109F34, 0.575
    constexpr double kAlmostHalf = std::bit_cast<double>(0x3FDFFFFFF543388Full); // dbl_82109918
    constexpr float kFadeFrames = 30.0f;                                // flt_821024E0
    constexpr float kFadeScroll = 0.075f;                               // flt_820FF51C
    constexpr float kLightRadius = 8.0f;                                // flt_820FED64
    constexpr float kLightRamp = 10.0f;                                 // flt_821089C0
    constexpr float kLightScale = 0.4f;                                 // flt_82100528
    if (time == instance->lastUpdateTime)
        return;
    instance->lastUpdateTime = time;
    Effect* const effect = instance->ownerEffect;
    if (instance->isFading)
    {
        instance->stripPointLimit = instance->stripPointLimit - 1 < 0 ? 0 : instance->stripPointLimit - 1;
        instance->ribbonPointCount = instance->ribbonPointCount - 1 < 0 ? 0 : instance->ribbonPointCount - 1;
        if (instance->stripPointCount >= instance->stripPointLimit)
            instance->stripPointCount = instance->stripPointLimit;
        ++instance->fadeUpdateCount;
        instance->stripScroll =
            Math_Remap(static_cast<float>(instance->fadeUpdateCount), 0.0f, kFadeFrames, 1.0f, 0.0f) * kFadeScroll +
            instance->stripScroll;
        if (instance->ribbonPointCount == 0 && instance->stripPointCount == 0)
        {
            effect->isActive = 0;
            if (instance->lightHandle != -1)
            {
                FxGravityGun_RemoveEntry(world->environment, instance->lightHandle);
                instance->lightHandle = -1;
            }
        }
    }
    else
    {
        if (instance->fadeUpdateCount > 0)
        {
            instance->ribbonPointCount = 0;
            instance->stripPointCount = 0;
            if (instance->isElectric && instance->lightHandle == -1)
            {
                const Vec4 zero{};
                instance->lightHandle = FxGravityGun_AddEntry(world->environment, &zero, &zero, 1.0f, kLightRadius, 0);
            }
        }
        std::memmove(&instance->originTrail[1], &instance->originTrail[0], sizeof(Vec4) * 49);
        std::memmove(&instance->backTrail[1], &instance->backTrail[0], sizeof(Vec4) * 49);
        const Vec4& a = effect->placedPosition;
        const Vec4& b = effect->placedAxis;
        instance->originTrail[0] = a;
        instance->backTrail[0] = Vec4{b.x * kBack + a.x, b.y * kBack + a.y, b.z * kBack + a.z, b.w * kBack + a.w};
        if (instance->ribbonPointCount < 8)
            ++instance->ribbonPointCount;
        if (instance->stripPointCount < 50)
            ++instance->stripPointCount;
        instance->fadeUpdateCount = 0;
        instance->stripPointLimit = 50;
        const float scroll = instance->stripScroll + kScrollStep;
        const float whole = static_cast<float>(std::nearbyint(static_cast<double>(scroll) - kAlmostHalf));
        instance->stripScroll = static_cast<float>(static_cast<double>(scroll) - static_cast<double>(whole));
        if (instance->lightHandle != -1)
        {
            WorldEnvironment* const environment = world->environment;
            WorldEnvironmentLight& light = environment->lights[environment->lightOfHandle[instance->lightHandle]];
            light.position = a;
            light.hasChanged = 1;
        }
    }

    if (instance->lightHandle == -1)
        return;
    const float scale =
        Math_Remap(static_cast<float>(instance->stripPointCount), 0.0f, kLightRamp, 0.0f, kLightScale);
    WorldEnvironment* const environment = world->environment;
    WorldEnvironmentLight& light = environment->lights[environment->lightOfHandle[instance->lightHandle]];
    // flt_8210050C and flt_820FF3BC: an orange of 1, 0.7, 0.1.
    light.color = Vec4{1.0f * scale, 0.7f * scale, 0.1f * scale, 0.0f * scale};
    light.hasChanged = 1;
}

// 0x8232ED98. The ribbon runs Catmull-Rom curves through both trails, four steps a point, each vertex pair carrying
// the direction from the last; the first pair's is v77, zero.
void FxGravityGunInstance_Render(FxGravityGunInstance* instance)
{
    constexpr float kStep = 0.25f;                   // flt_82108AAC
    constexpr float kMainWidth = std::bit_cast<float>(0x3E23D70Au); // flt_82102F0C, 0.16
    constexpr float kBoltWidth = 0.05f;              // flt_82108A2C
    constexpr float kBoltOffset = 1.5f;              // flt_821080B4, and flt_8210221C its negative
    if (instance->ribbonPointCount > 1)
    {
        D3DDevice_SetPixelShader(g_device, g_pixelShaders[32]); // "swordtrail"
        D3DDevice* device = g_device;
        device->vertexDeclaration = g_vertexDeclarations[23].declaration; // dword_82D9BAAC
        device->dirtyStates |= 0x80000;
        D3DDevice_SetVertexShader(g_device, g_vertexShaders[28]); // "swordtrail"
        SetColourWriteEnable(g_device, 7);
        D3DDevice_SetSeparateAlphaBlendEnable(g_device, 0);

        RibbonVertex vertices[56];
        uint32_t count = 0;
        if (instance->ribbonPointCount > 2)
        {
            Vec4 a0 = instance->originTrail[0];
            Vec4 a1 = instance->originTrail[0];
            Vec4 a2 = instance->originTrail[1];
            Vec4 a3 = instance->originTrail[2];
            Vec4 b0 = instance->backTrail[0];
            Vec4 b1 = instance->backTrail[0];
            Vec4 b2 = instance->backTrail[1];
            Vec4 b3 = instance->backTrail[2];
            for (int32_t segment = 0; segment < instance->ribbonPointCount - 1; ++segment)
            {
                for (int32_t step = 0; step < 4; ++step)
                {
                    const float t = static_cast<float>(step) * kStep;
                    const uint32_t color =
                        FxGravityGun_GetRibbonColour(4 * instance->ribbonPointCount - 4, 4 * segment + step);
                    const Vec4 a = Vec4_CatmullRom(a0, a1, a2, a3, t);
                    Vec4 direction{};
                    if (count > 1)
                    {
                        const float* const before = vertices[count - 2].position;
                        direction = NormalizeOrZero(Vec4{a.x - before[0], a.y - before[1], a.z - before[2], 0.0f});
                    }
                    FxGravityGun_PutRibbonVertex(&vertices[count], &a, &direction, color);
                    const Vec4 b = Vec4_CatmullRom(b0, b1, b2, b3, t);
                    FxGravityGun_PutRibbonVertex(&vertices[count + 1], &b, &direction, color);
                    count += 2;
                }
                a0 = a1;
                b0 = b1;
                a1 = a2;
                b1 = b2;
                a2 = a3;
                b2 = b3;
                if (instance->ribbonPointCount > segment + 3)
                {
                    b3 = instance->backTrail[segment + 3];
                    a3 = instance->originTrail[segment + 3];
                }
            }
        }
        else
        {
            const Vec4& a0 = instance->originTrail[0];
            const Vec4& a1 = instance->originTrail[1];
            const Vec4 direction = NormalizeOrZero(Vec4{a1.x - a0.x, a1.y - a0.y, a1.z - a0.z, 0.0f});
            for (int32_t point = 0; point < instance->ribbonPointCount; ++point)
            {
                const uint32_t color = FxGravityGun_GetRibbonColour(instance->ribbonPointCount, point);
                FxGravityGun_PutRibbonVertex(&vertices[count], &instance->backTrail[point], &direction, color);
                FxGravityGun_PutRibbonVertex(&vertices[count + 1], &instance->originTrail[point], &direction, color);
                count += 2;
            }
        }
        D3DDevice_DrawVerticesUP(g_device, kTriangleStrip, count, vertices, sizeof(RibbonVertex));
    }

    if (!instance->isElectric || instance->stripPointCount <= 1)
        return;
    D3DDevice_SetPixelShader(g_device, g_dxt1AsAlphaPixelShader);
    D3DDevice_SetVertexShader(g_device, g_vertexShaders[0]);
    D3DDevice* device = g_device;
    device->vertexDeclaration = g_positionTextureColourDecl;
    device->dirtyStates |= 0x80000;
    SetColourWriteEnable(g_device, 15);
    D3DDevice_SetSeparateAlphaBlendEnable(g_device, 1);
    D3DDevice_SetBlendOpAlpha(g_device, 0);
    D3DDevice_SetSrcBlendAlpha(g_device, 12);
    D3DDevice_SetDestBlendAlpha(g_device, 7);
    SetFetchBits(g_device, 0, 10, 0);
    SetFetchBits(g_device, 0, 13, 0);
    D3DDevice_SetBlendFactor(g_device, 0x64000000);
    TextureRecord_BindToSampler(instance->glowTexture, 0);
    FxGravityGunInstance_RenderStrip(instance, 0xFF7016, kMainWidth, 0.0f);
    D3DDevice_SetBlendFactor(g_device, 0xB4000000);
    D3DDevice_SetPixelShader(g_device, g_textureDiffusePixelShader);
    TextureRecord_BindToSampler(instance->boltTexture, 0);
    FxGravityGunInstance_RenderStrip(instance, 0xA0A070, kBoltWidth, -kBoltOffset);
    FxGravityGunInstance_RenderStrip(instance, 0xA0A070, kBoltWidth, kBoltOffset);
}

// 0x8232F6C0
uint32_t FxGravityGun_GetRibbonColour(int32_t count, int32_t index)
{
    constexpr float kFadeIn = 1.6f;   // flt_821080E4
    constexpr float kFull = 0.9f;     // flt_820FF150
    constexpr float kAlpha = 255.0f;  // flt_8210002C
    const float along = static_cast<float>(count - index - 1) / static_cast<float>(count - 1);
    const float in = along * kFadeIn;
    const float ramp = Math_Remap(along, kFull, 1.0f, 1.0f, 0.0f);
    const float clamped = in - 1.0f >= 0.0f ? 1.0f : in;
    const auto alpha = static_cast<uint8_t>(static_cast<int64_t>(ramp * clamped * kAlpha));
    return (static_cast<uint32_t>(alpha) << 24) | 0xFFFFFF;
}

// 0x8232F778
void* FxGravityGun_PutRibbonVertex(void* vertex, const Vec4* position, const Vec4* direction, uint32_t color)
{
    auto* const out = static_cast<RibbonVertex*>(vertex);
    out->position[0] = position->x;
    out->position[1] = position->y;
    out->position[2] = position->z;
    out->direction[0] = direction->x;
    out->direction[1] = direction->y;
    out->direction[2] = direction->z;
    out->color = color;
    return vertex;
}

// 0x8232F360. Four Catmull-Rom steps a trail point, each two vertices across the curve and the camera's forward; the
// point before the first is its reflection, made with v65, the sign mask.
void FxGravityGunInstance_RenderStrip(FxGravityGunInstance* instance, uint32_t rgb, float width, float offset)
{
    constexpr float kGrowth = 0.01f;      // flt_821051C0
    constexpr float kTwo = 2.0f;          // flt_820FF0B0
    constexpr float kScrollStep = 0.125f; // flt_82104B34
    constexpr float kStep = 0.25f;        // flt_82108AAC
    constexpr float kAgeStart = 10.0f;    // flt_821089C0
    constexpr float kAgeEnd = 50.0f;      // flt_8210387C
    constexpr float kAlpha = 128.0f;      // flt_8210984C
    auto* out = static_cast<StripVertex*>(
        D3DDevice_BeginVertices(g_device, kTriangleStrip, instance->stripPointCount * 8, sizeof(StripVertex)));
    if (!out)
        return;
    Vec4 p0 = instance->originTrail[0];
    Vec4 p1 = instance->originTrail[0];
    Vec4 p2 = instance->originTrail[1];
    Vec4 p3 = instance->stripPointCount > 2 ? instance->originTrail[2] : instance->originTrail[1];
    float scroll = instance->stripScroll;
    const float growth = width * kGrowth;
    float halfWidth = static_cast<float>(instance->fadeUpdateCount) * growth + width;
    Vec4 previous{p1.x * kTwo - p2.x, p1.y * kTwo - p2.y, p1.z * kTwo - p2.z, p1.w * kTwo - p2.w};
    const Vec4& forward = g_cameraForward;
    for (int32_t segment = 0; segment < instance->stripPointCount; ++segment)
    {
        const float along = static_cast<float>(segment);
        for (int32_t step = 0; step < 4; ++step)
        {
            halfWidth = growth + halfWidth;
            scroll = scroll + kScrollStep;
            const float t = static_cast<float>(step) * kStep;
            const float age = (along + t) * kTwo + static_cast<float>(instance->fadeUpdateCount);
            auto alpha = static_cast<uint8_t>(
                static_cast<int64_t>(Math_Remap(age, kAgeStart, kAgeEnd, kAlpha, 0.0f)));
            if (segment < 4)
                alpha = static_cast<uint8_t>(static_cast<int64_t>(static_cast<float>(alpha) * along * kStep));
            else if (segment >= instance->stripPointCount - 4)
                alpha = static_cast<uint8_t>(static_cast<int64_t>(
                    static_cast<float>(instance->stripPointCount - segment - 1) * static_cast<float>(alpha) * kStep));
            const uint32_t color = (static_cast<uint32_t>(alpha) << 24) | rgb;

            const Vec4 p = Vec4_CatmullRom(p0, p1, p2, p3, t);
            const Vec4 d = NormalizeOrZero(Vec4{p.x - previous.x, p.y - previous.y, p.z - previous.z, 0.0f});
            previous = p;
            const Vec4 side{(d.y * forward.z - d.z * forward.y) * halfWidth,
                            (d.z * forward.x - d.x * forward.z) * halfWidth,
                            (d.x * forward.y - d.y * forward.x) * halfWidth, 0.0f};
            const Vec4 centre{side.x * offset + p.x, side.y * offset + p.y, side.z * offset + p.z, 0.0f};
            out[0] = StripVertex{{centre.x - side.x, centre.y - side.y, centre.z - side.z}, {scroll, 0.0f}, color};
            out[1] = StripVertex{{centre.x + side.x, centre.y + side.y, centre.z + side.z}, {scroll, 1.0f}, color};
            out += 2;
        }
        p0 = p1;
        p1 = p2;
        p2 = p3;
        if (instance->stripPointCount > segment + 3)
            p3 = instance->originTrail[segment + 3];
    }
    D3DDevice* const device = g_device;
    device->commandPosition = device->verticesEnd;
}

// 0x823319F8
FxWaterpump::FxWaterpump(EffectManager* manager) : EffectRenderer(manager), waterBodies(nullptr)
{
    pumpVertexShader = VertexShader("fxWaterpumpVertexShader");
    pumpPixelShader = PixelShader("fxWaterpumpPixelShader");
    BindDeclaration(kWaterpumpElements, 24, pumpVertexShader);
    const D3DSurfaceParameters parameters{1824, 0, 0};
    pumpTarget = D3DDevice_CreateSurface(512, 512, kWaterpumpTarget, 0, &parameters);
}

// 0x82331B48. The Xbox frees only the nodes here, not their instances.
FxWaterpump::~FxWaterpump()
{
    for (Node* head : {firstNode, waterBodies})
    {
        while (head)
        {
            Node* const next = head->next;
            Mem_Free(head);
            head = next;
        }
    }
    firstNode = nullptr;
    waterBodies = nullptr;
    ReleaseShader(pumpVertexShader);
    ReleaseShader(pumpPixelShader);
    if (pumpTarget)
    {
        D3DResource_Release(pumpTarget);
        pumpTarget = nullptr;
    }
}

// 0x82331AF0, FxWaterpump's deleting destructor: the body above, then Mem_Free.
// 0x822FF690 is the deleting form of FxWaterpumpInstance's defaulted destructor.

// 0x82331BF8. The instance goes first on the list.
EffectInstance* FxWaterpump::CreateInstance(void* asset, Effect* effect, float time, const AssetId*, void*)
{
    auto* const instance = new FxWaterpumpInstance;
    if (instance)
    {
        instance->creationTime = time;
        instance->ownerEffect = effect;
        instance->addsWater = asset != nullptr;
    }
    PushNode(firstNode, instance);
    return instance;
}

// 0x822FF020
FxCAO::FxCAO(EffectManager* manager) : EffectRenderer(manager)
{
    quadVertexShader = VertexShader("fxCAOVertexShader");
    quadPixelShader = PixelShader("fxCAOPixelShader");
    BindDeclaration(kCaoElements, sizeof(CaoVertex), quadVertexShader);
    defaultTexture = static_cast<TextureAsset*>(GetNamedAsset("fxCAODefaultTexture"));
}

// 0x822FF178. Each instance's own texture is released with it, but not the default.
FxCAO::~FxCAO()
{
    for (Node* node = firstNode; node;)
    {
        if (auto* const instance = static_cast<FxCAOInstance*>(node->instance))
        {
            if (instance->texture && instance->texture != defaultTexture)
            {
                Asset_Release(instance->texture);
                instance->texture = nullptr;
            }
            delete instance;
            node->instance = nullptr;
        }
        Node* const next = node->next;
        Mem_Free(node);
        node = next;
    }
    firstNode = nullptr;
    ReleaseShader(quadVertexShader);
    ReleaseShader(quadPixelShader);
    if (defaultTexture)
    {
        Asset_Release(defaultTexture);
        defaultTexture = nullptr;
    }
}

// 0x822FF120, FxCAO's deleting destructor: the body above, then Mem_Free.

// 0x822FF260. The instance goes first on the list.
EffectInstance* FxCAO::CreateInstance(void* asset, Effect* effect, float, const AssetId*, void*)
{
    auto* const instance = new FxCAOInstance;
    if (instance)
    {
        instance->texture = asset ? static_cast<TextureAsset*>(asset) : defaultTexture;
        instance->ownerEffect = effect;
    }
    PushNode(firstNode, instance);
    return instance;
}

// 0x822FF2E8. EffectRenderer::RemoveInstance, releasing the instance's own texture first.
bool FxCAO::RemoveInstance(Effect* effect)
{
    Node* previous = nullptr;
    Node* node = firstNode;
    if (!node)
        return false;
    while (node->instance->ownerEffect->id != effect->id)
    {
        previous = node;
        node = node->next;
        if (!node)
            return false;
    }
    if (previous)
        previous->next = node->next;
    else
        firstNode = node->next;
    auto* const instance = static_cast<FxCAOInstance*>(node->instance);
    if (instance->texture && instance->texture != defaultTexture)
    {
        Asset_Release(instance->texture);
        instance->texture = nullptr;
    }
    delete instance;
    Mem_Free(node);
    return true;
}

// 0x822FF3E0. Draws each instance with D3DDevice_SetDepthBias's value set, putting back the states it changed.
void FxCAO::DrawLate(float, uint32_t viewport)
{
    if (!firstNode)
        return;
    D3DDevice* device = g_device;
    const uint32_t bits0 = device->blendModes & 0x1F;
    const uint32_t savedCullMode = device->rasterMode & 7;
    const uint32_t bits8 = (device->blendModes >> 8) & 0x1F;
    const uint32_t savedAlphaBlend = device->blendEnable >> 31;
    const uint32_t savedDepthWrite = (device->depthStencil >> 2) & 1;
    D3DDevice_SetDepthBias(device, 0.00001f); // flt_82109B08
    SetCullMode(g_device, 0);
    D3DDevice_SetSrcBlend(g_device, 0);
    D3DDevice_SetDestBlend(g_device, 4);
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    SetDepthWrite(g_device, 0);

    const Matrix44 view = ViewMatrix(viewport);
    const Matrix44 projection = ProjectionMatrix(viewport);
    Matrix44 both;
    Matrix4_MultiplyUnaligned(&both.r[0].x, &view.r[0].x, &projection.r[0].x);
    const Matrix44 transposed = Matrix44_Transpose(both);
    D3DDevice_SetVertexShaderConstantF(g_device, 192, &transposed.r[0].x, 4, 0x8000);
    device = g_device;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(g_device, quadVertexShader);
    D3DDevice_SetPixelShader(g_device, quadPixelShader);
    for (Node* node = firstNode; node; node = node->next)
    {
        if (node->instance)
            FxCAOInstance_Draw(static_cast<FxCAOInstance*>(node->instance));
    }

    D3DDevice_SetDepthBias(g_device, 0.0f);
    SetCullMode(g_device, savedCullMode);
    D3DDevice_SetSrcBlend(g_device, bits0);
    D3DDevice_SetDestBlend(g_device, bits8);
    D3DDevice_SetAlphaBlendEnable(g_device, savedAlphaBlend);
    SetDepthWrite(g_device, savedDepthWrite);
}

// 0x822FF6D8. The quad's corners are the origin less and plus placedXAxis by extentX, and placedAxis by extentZ.
void FxCAOInstance_Draw(FxCAOInstance* instance)
{
    const Effect* const effect = instance->ownerEffect;
    if (!(effect->wasPlaced || effect->skipsPlacement) || !effect->isActive)
        return;
    const Vec4& c = effect->placedPosition;
    const Vec4 a{effect->placedXAxis.x * effect->extentX, effect->placedXAxis.y * effect->extentX, effect->placedXAxis.z * effect->extentX,
                 0.0f};
    const Vec4 b{effect->placedAxis.x * effect->extentZ, effect->placedAxis.y * effect->extentZ, effect->placedAxis.z * effect->extentZ,
                 0.0f};
    const CaoVertex quad[4] = {
        {{c.x - a.x - b.x, c.y - a.y - b.y, c.z - a.z - b.z}, {0.0f, 0.0f}},
        {{c.x + a.x - b.x, c.y + a.y - b.y, c.z + a.z - b.z}, {1.0f, 0.0f}},
        {{c.x + a.x + b.x, c.y + a.y + b.y, c.z + a.z + b.z}, {1.0f, 1.0f}},
        {{c.x - a.x + b.x, c.y - a.y + b.y, c.z - a.z + b.z}, {0.0f, 1.0f}}};
    if (instance->texture)
    {
        D3DTexture* texture;
        TextureResource_D3DTexture(instance->texture, &texture);
        D3DDevice_SetTexture(g_device, 0, texture, SamplerBit(0));
    }
    D3DDevice* const device = g_device;
    if (void* const vertices = D3DDevice_BeginVertices(device, kQuadList, 4, sizeof(CaoVertex)))
    {
        std::memcpy(vertices, quad, sizeof(quad));
        device->commandPosition = device->verticesEnd;
    }
}

// 0x821CAFA8
void D3DDevice_SetDepthBias(D3DDevice* device, float value)
{
    const bool hasFrontDepthBias = device->slopeDepthBias != 0.0f || value != 0.0f;
    device->rasterMode = (device->rasterMode & ~0x800u) | (hasFrontDepthBias ? 0x800u : 0u);
    const bool hasBackDepthBias = device->backSlopeDepthBias != 0.0f || value != 0.0f;
    device->depthBias = value;
    device->backDepthBias = value;
    device->rasterMode = (device->rasterMode & ~0x1000u) | (hasBackDepthBias ? 0x1000u : 0u);
    device->dirtyMiscStates |= (1ull << 44) | (1ull << 42);
    device->dirtyStates |= 0x40;
}

// 0x8232C850
bool EffectRenderer_RemoveSortedInstance(EffectSortedNode*& head, Effect* effect)
{
    EffectSortedNode* previous = nullptr;
    EffectSortedNode* node = head;
    if (!node)
        return false;
    while (node->instance->ownerEffect->id != effect->id)
    {
        previous = node;
        node = node->next;
        if (!node)
            return false;
    }
    if (previous)
        previous->next = node->next;
    else
        head = node->next;
    delete node->instance;
    Mem_Free(node);
    return true;
}

// 0x8232C900
int32_t EffectRenderer_HasActiveSortedInstance(const EffectSortedNode* head)
{
    for (const EffectSortedNode* node = head; node; node = node->next)
    {
        if (node->instance->ownerEffect->isActive)
            return 1;
    }
    return 0;
}

// 0x8232CE28. The Xbox passes the system, and keeps the last z only while the order holds.
void EffectRenderer_SortInstancesByDepth(EffectSortedNode*& head, uint32_t viewport)
{
    const Matrix44 view = ViewMatrix(viewport);
    bool sorted = true;
    float last = 0.0f;
    for (EffectSortedNode* node = head; node; node = node->next)
    {
        const Vec4& a = node->instance->ownerEffect->placedPosition;
        const float z = a.x * view.r[0].z + (a.z * view.r[2].z + a.y * view.r[1].z) + view.r[3].z;
        node->viewDepth = z;
        if (node == head || last <= z)
            last = z;
        else
            sorted = false;
    }
    if (!sorted)
        head = EffectRenderer_QuickSortInstances(head, nullptr);
}

// 0x8231BDA0. The pivot is the first z, or the first different one when that is lower; the Xbox passes the system.
EffectSortedNode* EffectRenderer_QuickSortInstances(EffectSortedNode* head, EffectSortedNode** tail)
{
    if (!head || !head->next)
        return head;
    float pivot = 0.0f;
    bool split = false;
    for (EffectSortedNode* node = head; node && !split; node = node->next)
    {
        if (node == head)
            pivot = node->viewDepth;
        else if (!(pivot >= node->viewDepth))
            split = true;
        else if (!(node->viewDepth >= pivot))
        {
            pivot = node->viewDepth;
            split = true;
        }
    }
    if (!split)
        return head;

    EffectSortedNode* low = nullptr;
    EffectSortedNode* lowTail = nullptr;
    EffectSortedNode* high = nullptr;
    EffectSortedNode* highTail = nullptr;
    for (EffectSortedNode* node = head; node; node = node->next)
    {
        if (node->viewDepth > pivot)
        {
            if (high)
                highTail->next = node;
            else
                high = node;
            highTail = node;
        }
        else
        {
            if (low)
                lowTail->next = node;
            else
                low = node;
            lowTail = node;
        }
    }
    lowTail->next = nullptr;
    highTail->next = nullptr;
    if (tail)
        *tail = highTail;
    EffectSortedNode* const sortedLow = EffectRenderer_QuickSortInstances(low, &lowTail);
    EffectSortedNode* const sortedHigh = EffectRenderer_QuickSortInstances(high, tail);
    lowTail->next = sortedHigh;
    return sortedLow;
}

// 0x8232CF30 is the deleting form of FxOrbInstance's defaulted destructor.

// 0x8232D120
int32_t FxOrbInstance::SetParameter(int32_t param, uintptr_t value)
{
    const float bits = std::bit_cast<float>(static_cast<uint32_t>(value));
    if (param == 7)
    {
        if (pulseStartTime + pulseDuration < lastDrawTime)
        {
            pulseStartTime = lastDrawTime;
            pulseDuration = bits;
            ownerEffect->isActive = 1;
            EffectInstance_RecordParameter(this, 7, value, -1);
        }
        return 0;
    }
    if (param == 10)
    {
        size = bits;
        EffectInstance_RecordParameter(this, 10, value, -1);
        return 0;
    }
    if (param == 14)
    {
        std::memcpy(colour, reinterpret_cast<const void*>(value), sizeof(colour));
        EffectInstance_RecordParameter(this, 14, value, 16);
        return 0;
    }
    return EffectInstance::SetParameter(param, value);
}

// 0x8232C560
FxOrb::FxOrb(EffectManager* manager) : EffectSystem(manager), firstNode(nullptr)
{
    orbVertexShader = VertexShader("fxOrbVertexShader");
    frontPixelShader = PixelShader("fxOrbPixelShader");
    backPixelShader = PixelShader("fxOrbBackPixelShader");
    BindDeclaration(kOrbElements, sizeof(kOrbVertices[0]), orbVertexShader);
}

// 0x8232C6C8
FxOrb::~FxOrb()
{
    for (EffectSortedNode* node = firstNode; node;)
    {
        if (node->instance)
        {
            delete node->instance;
            node->instance = nullptr;
        }
        EffectSortedNode* const next = node->next;
        Mem_Free(node);
        node = next;
    }
    firstNode = nullptr;
    ReleaseShader(orbVertexShader);
    ReleaseShader(frontPixelShader);
    ReleaseShader(backPixelShader);
}

// 0x8232C670, FxOrb's deleting destructor: the body above, then Mem_Free.

// 0x8232C780. The instance goes first on the list; the Xbox leaves its node's z unset until the next sort.
EffectInstance* FxOrb::CreateInstance(void*, Effect* effect, float time, const AssetId*, void*)
{
    auto* const instance = new FxOrbInstance;
    if (instance)
    {
        instance->ownerEffect = effect;
        instance->lastDrawTime = time;
        instance->size = 1.0f;
        instance->pulseStartTime = 0.0f;
        instance->pulseDuration = 0.0f;
        instance->colour[0] = 1.0f;
        instance->colour[1] = 1.0f;
        instance->colour[2] = 1.0f;
        instance->colour[3] = 0.5f;
    }
    auto* const node = static_cast<EffectSortedNode*>(Mem_Alloc(sizeof(EffectSortedNode)));
    node->instance = instance;
    node->viewDepth = 0.0f;
    node->next = firstNode;
    firstNode = node;
    return instance;
}

// 0x8232C950. Sorts, then draws each shown instance over the frame, putting back the states it changed. The Xbox
// passes Bit30 the 1 left in r4 by the call before.
void FxOrb::DrawLate(float time, uint32_t viewport)
{
    if (!firstNode)
        return;
    EffectRenderer_SortInstancesByDepth(firstNode, viewport);
    D3DDevice* device = g_device;
    const uint32_t bits0 = device->blendModes & 0x1F;
    const uint32_t bits8 = (device->blendModes >> 8) & 0x1F;
    const uint32_t savedSrcBlendAlpha = (device->blendModes >> 16) & 0x1F;
    const uint32_t savedDestBlendAlpha = (device->blendModes >> 24) & 0x1F;
    const uint32_t savedAlphaBlend = device->blendEnable >> 31;
    const uint32_t savedSeparateAlphaBlend = (device->blendEnable >> 30) & 1;
    const uint32_t savedCullMode = device->rasterMode & 7;
    const uint32_t savedDepthWrite = (device->depthStencil >> 2) & 1;
    const uint32_t savedAlphaTest = (device->alphaTest >> 3) & 1;
    const uint32_t savedDepthTest = device->depthEnabled;
    const uint32_t blend = D3DDevice_GetBlendFactor(device);
    const uint32_t fetch1Low = (device->fetchConstants[1][0] >> 10) & 7;
    const uint32_t fetch1High = (device->fetchConstants[1][0] >> 13) & 7;
    SetCullMode(device, 0);
    SetDepthTest(g_device, 1);
    SetDepthWrite(g_device, 0);
    SetAlphaTest(g_device, 0);
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    D3DDevice_SetSeparateAlphaBlendEnable(g_device, 1);
    D3DDevice_SetSrcBlend(g_device, 6);
    D3DDevice_SetDestBlend(g_device, 7);
    D3DDevice_SetSrcBlendAlpha(g_device, 12);
    D3DDevice_SetDestBlendAlpha(g_device, 7);
    D3DDevice_SetBlendFactor(g_device, 0x3F000000);

    const Matrix44 view = ViewMatrix(viewport);
    const Matrix44 projection = ProjectionMatrix(viewport);
    const Matrix44 transposed = Matrix44_Transpose(projection);
    D3DDevice_SetVertexShaderConstantF(g_device, 192, &transposed.r[0].x, 4, 0x8000);
    const float* const p = &projection.r[0].x;
    device = g_device;
    device->pixelConstant192[0] = p[10];
    device->pixelConstant192[1] = p[14];
    device->pixelConstant192[2] = p[11];
    device->pixelConstant192[3] = p[15];
    device->dirtyPixelConstants |= 0x8000;
    device = g_device;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(g_device, orbVertexShader);
    D3DDevice_SetTexture(g_device, 0, PostProcess_GetCurrentViewportCopy(static_cast<int32_t>(viewport)), SamplerBit(0));
    SetFetchBits(g_device, 1, 10, 0);
    SetFetchBits(g_device, 1, 13, 0);
    for (EffectSortedNode* node = firstNode; node; node = node->next)
    {
        auto* const instance = static_cast<FxOrbInstance*>(node->instance);
        instance->lastDrawTime = time;
        if (instance->ownerEffect->isActive)
            FxOrbInstance_Render(instance, &view, viewport, backPixelShader, frontPixelShader);
    }

    SetCullMode(g_device, savedCullMode);
    SetDepthTest(g_device, savedDepthTest);
    SetDepthWrite(g_device, savedDepthWrite);
    SetAlphaTest(g_device, savedAlphaTest);
    D3DDevice_SetAlphaBlendEnable(g_device, savedAlphaBlend);
    D3DDevice_SetSeparateAlphaBlendEnable(g_device, savedSeparateAlphaBlend);
    D3DDevice_SetSrcBlend(g_device, bits0);
    D3DDevice_SetDestBlend(g_device, bits8);
    D3DDevice_SetSrcBlendAlpha(g_device, savedSrcBlendAlpha);
    D3DDevice_SetDestBlendAlpha(g_device, savedDestBlendAlpha);
    D3DDevice_SetBlendFactor(g_device, blend);
    SetFetchBits(g_device, 1, 10, fetch1Low);
    SetFetchBits(g_device, 1, 13, fetch1High);
}

// 0x8232CF78
void FxOrbInstance_Render(FxOrbInstance* instance, const Matrix44* view, uint32_t viewport, D3DPixelShader* back,
                          D3DPixelShader* front)
{
    const Effect* const effect = instance->ownerEffect;
    if (!effect->shownInViewport[viewport])
        return;
    const Vec4& a = effect->placedPosition;
    const Vec4* const r = view->r;
    const float position[3] = {a.x * r[0].x + (a.y * r[1].x + (a.z * r[2].x + r[3].x)),
                               a.x * r[0].y + (a.y * r[1].y + (a.z * r[2].y + r[3].y)),
                               a.x * r[0].z + (a.y * r[1].z + (a.z * r[2].z + r[3].z))};
    const float vs[8] = {position[0], position[1], position[2], 1.0f, instance->size, 0.0f, 0.0f, 0.0f};
    D3DDevice_SetVertexShaderConstantF(g_device, 196, vs, 2, 0x4000);
    const float ps[8] = {instance->size,    position[2],        0.0f,
                         0.0f,               instance->colour[0], instance->colour[1],
                         instance->colour[2], instance->colour[3]};
    D3DDevice_SetPixelShaderConstantF(g_device, 193, ps, 2, 0x8000);
    for (D3DPixelShader* const shader : {back, front})
    {
        D3DDevice_SetPixelShader(g_device, shader);
        D3DDevice* const device = g_device;
        if (void* const vertices = D3DDevice_BeginVertices(device, kQuadList, 4, sizeof(kOrbVertices[0])))
        {
            std::memcpy(vertices, kOrbVertices, sizeof(kOrbVertices));
            device->commandPosition = device->verticesEnd;
        }
    }
}

// 0x826355E8
uint32_t D3DDevice_GetBlendFactor(const D3DDevice* device)
{
    const auto byte = [](float value) {
        return static_cast<uint32_t>(static_cast<int64_t>(value * 255.0f + 0.5f)) & 0xFF;
    };
    return (byte(device->blendFactor[3]) << 24) | (byte(device->blendFactor[0]) << 16) | (byte(device->blendFactor[1]) << 8) |
           byte(device->blendFactor[2]);
}

// 0x8231A1F8
FxElectricSparkInstance::~FxElectricSparkInstance()
{
    if (lightHandle != -1)
    {
        FxGravityGun_RemoveEntry(ownerWorld->environment, lightHandle);
        lightHandle = -1;
    }
}

// 0x8231A1A0, FxElectricSparkInstance's deleting destructor: the body above, then Mem_Free.

FxElectricSpark::FxElectricSpark(EffectManager* manager) : EffectRenderer(manager)
{
    sparkTexture = static_cast<TextureRecord*>(GetNamedAsset("electricsparktexture"));
}

// 0x82319DC8
FxElectricSpark::~FxElectricSpark()
{
    DestroyNodes(firstNode);
    if (sparkTexture)
    {
        Asset_Release(sparkTexture);
        sparkTexture = nullptr;
    }
}

// 0x82319D70, FxElectricSpark's deleting destructor: the body above, then Mem_Free.

// 0x82319E58. The instance goes first on the list.
EffectInstance* FxElectricSpark::CreateInstance(void*, Effect* effect, float time, const AssetId*, void*)
{
    constexpr float kFirstFlash = 0.3f; // flt_821003F8
    auto* const instance = new FxElectricSparkInstance;
    if (instance)
    {
        instance->flashTimeLeft = 0.0f;
        instance->ownerEffect = effect;
        instance->creationTime = time;
        instance->lightHandle = -1;
        instance->ownerWorld = manager->world;
        instance->flashDelay = Random() * kFirstFlash;
    }
    PushNode(firstNode, instance);
    return instance;
}

// 0x82319F60. Once per new time: updates the shown instances, and puts out the lights of the hidden ones.
void FxElectricSpark::Update(GameWorld*, float time)
{
    if (time == lastUpdateTime)
        return;
    const float step = time - lastUpdateTime;
    lastUpdateTime = time;
    anyFlashing = 0;
    for (Node* node = firstNode; node; node = node->next)
    {
        auto* const instance = static_cast<FxElectricSparkInstance*>(node->instance);
        if (instance->ownerEffect->isActive)
            anyFlashing |= static_cast<uint8_t>(FxElectricSpark_UpdateInstance(instance, step));
        else if (instance->lightHandle != -1)
        {
            FxGravityGun_RemoveEntry(instance->ownerWorld->environment, instance->lightHandle);
            instance->lightHandle = -1;
        }
    }
}

// 0x8231A008. Only while something flashes; puts back rasterMode's low bits, and SetStateBits8 to 7.
void FxElectricSpark::DrawLate(float, uint32_t viewport)
{
    if (!firstNode || !anyFlashing || !sparkTexture)
        return;
    D3DDevice* const device = g_device;
    const uint32_t savedCullMode = device->rasterMode & 7;
    SetCullMode(device, 0);
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    SetDepthTest(g_device, 1);
    SetDepthWrite(g_device, 0);
    D3DDevice_SetSrcBlend(g_device, 6);
    D3DDevice_SetDestBlend(g_device, 1);
    D3DDevice_SetPixelShader(g_device, g_textureConstantPixelShader);
    D3DDevice* const current = g_device;
    current->vertexDeclaration = g_positionTextureDecl;
    current->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(g_device, g_textureVertexShader);
    ViewportView_SetTransformConstants(g_device, nullptr, viewport);
    TextureRecord_BindToSampler(sparkTexture, 0);
    for (Node* node = firstNode; node; node = node->next)
        FxElectricSpark_RenderInstance(static_cast<FxElectricSparkInstance*>(node->instance), viewport);

    SetCullMode(g_device, savedCullMode);
    D3DDevice_SetDestBlend(g_device, 7);
}

// 0x8231A250. The light is blue-white (unk_821688D0), at 2 and 3 for AddEntry's two values.
int32_t FxElectricSpark_UpdateInstance(FxElectricSparkInstance* instance, float step)
{
    Vec4 color{0.4f, 0.4f, 1.0f, 0.0f};
    WorldEnvironment* const environment = instance->ownerWorld->environment;
    if (instance->lightHandle == -1)
    {
        if (instance->flashDelay <= 0.0f)
        {
            instance->flashDelay = Random() * 0.1f + 0.1f;           // flt_820FF3BC
            instance->flashTimeLeft = Random() * 0.19999999f + 0.3f; // flt_82109F38, flt_821003F8
            instance->lightHandle =
                FxGravityGun_AddEntry(environment, &instance->ownerEffect->placedPosition, &color, 2.0f, 3.0f, 0);
        }
        instance->flashDelay -= step;
    }
    else
    {
        if (instance->flashTimeLeft > 0.0f)
        {
            const float brightness = Random() * 0.5f + 0.5f; // flt_82000B88
            WorldEnvironmentLight& light = environment->lights[environment->lightOfHandle[instance->lightHandle]];
            light.color = Vec4{color.x * brightness, color.y * brightness, color.z * brightness, 0.0f};
            light.hasChanged = 1;
            WorldEnvironmentLight& again = environment->lights[environment->lightOfHandle[instance->lightHandle]];
            again.position = instance->ownerEffect->placedPosition;
            again.hasChanged = 1;
        }
        else
        {
            FxGravityGun_RemoveEntry(environment, instance->lightHandle);
            instance->lightHandle = -1;
        }
        instance->flashTimeLeft -= step;
    }
    return instance->lightHandle != -1;
}

// 0x8231A498. The quad runs from the origin along the jittered axis, a fifth of its length to either side across it
// and the camera's forward; the Xbox divides by that cross's length unchecked.
void FxElectricSpark_RenderInstance(FxElectricSparkInstance* instance, uint32_t viewport)
{
    if (instance->lightHandle == -1)
        return;
    const ViewportView& slot = g_viewportViews[viewport];
    const Vec4 forward = slot.isActive ? slot.forward : g_cameraForward;
    const Effect* const effect = instance->ownerEffect;

    const float r1 = Random();
    const float r2 = Random();
    const float r3 = Random();
    const float r4 = Random();
    Vec4 axis = effect->placedAxis;
    axis.y = r2 * 0.4f + axis.y - 0.2f; // flt_82100528, flt_82100488
    axis.x = r1 * 0.4f + axis.x - 0.2f;
    const float length = r4 * 0.40000004f + 0.8f; // flt_8210A2C0, flt_82108A34
    axis.z = r3 * 0.4f + axis.z - 0.2f;
    const float width = length * 0.4f;
    const Vec4 direction = NormalizeOrZero(Vec4{axis.x, axis.y, axis.z, 0.0f});

    D3DDevice* device = g_device;
    device->pixelConstant0[3] = 1.0f;
    device->pixelConstant0[0] = Random() * 0.19999999f + 0.8f; // flt_82109F38, flt_82108A34
    device->pixelConstant0[1] = Random() * 0.19999999f + 0.8f;
    device->pixelConstant0[2] = Random() * 0.19999999f + 0.8f;
    device->dirtyPixelConstants |= 1ull << 63;

    const Vec4 across{forward.y * direction.z - forward.z * direction.y,
                      forward.z * direction.x - forward.x * direction.z,
                      forward.x * direction.y - forward.y * direction.x, 0.0f};
    const float acrossLength = std::sqrt(across.x * across.x + across.y * across.y + across.z * across.z);
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    const bool flip = static_cast<int32_t>(g_randomSeed) > 0;
    const float scale = length / acrossLength * 0.2f;
    const Vec4 side{across.x * scale, across.y * scale, across.z * scale, 0.0f};
    const Vec4 along{direction.x * width, direction.y * width, direction.z * width, 0.0f};

    device = g_device;
    auto* const vertices = static_cast<CaoVertex*>(D3DDevice_BeginVertices(device, kQuadList, 4, sizeof(CaoVertex)));
    if (!vertices)
        return;
    const Vec4& o = effect->placedPosition;
    const Vec4 left{o.x - side.x, o.y - side.y, o.z - side.z, 0.0f};
    const Vec4 right{o.x + side.x, o.y + side.y, o.z + side.z, 0.0f};
    const float u0 = flip ? 1.0f : 0.0f;
    const float u1 = flip ? 0.0f : 1.0f;
    vertices[0] = CaoVertex{{left.x, left.y, left.z}, {u0, 1.0f}};
    vertices[1] = CaoVertex{{right.x, right.y, right.z}, {u1, 1.0f}};
    vertices[2] = CaoVertex{{right.x + along.x, right.y + along.y, right.z + along.z}, {u1, 0.0f}};
    vertices[3] = CaoVertex{{left.x + along.x, left.y + along.y, left.z + along.z}, {u0, 0.0f}};
    device->commandPosition = device->verticesEnd;
}

// 0x8231BEE8. It also hides its effect.
FxEnergyShieldInstance::FxEnergyShieldInstance(Effect* effect, float time)
{
    ownerEffect = effect;
    lastDrawTime = time;
    randoms[0] = Random();
    randoms[1] = Random();
    randoms[2] = Random();
    randoms[3] = Random();
    size = 6.0f;
    unk10 = 0.0f;
    unk14 = 0.0f;
    effect->strength = 0.0f;
    effect->isActive = 0;
    shieldCharge = 0.0f;
    shownAmount = 0.0f;
    isFlickering = 0;
    flickerOn = 1;
}

// 0x8231C018 is the deleting form of FxEnergyShieldInstance's defaulted destructor.

// 0x8231C488
int32_t FxEnergyShieldInstance::SetParameter(int32_t param, uintptr_t value)
{
    constexpr float kChargeScale = 0.25f; // flt_82108AAC
    constexpr float kChargeMax = 3.0f;    // flt_8210219C
    const float bits = std::bit_cast<float>(static_cast<uint32_t>(value));
    switch (param)
    {
    case 5:
        ownerEffect->isActive = 0;
        ownerEffect->strength = 0.0f;
        shieldCharge = 0.0f;
        shownAmount = 0.0f;
        isFlickering = 0;
        EffectInstance_RecordParameter(this, 5, 0, 0);
        return 0;
    case 10:
        size = bits;
        EffectInstance_RecordParameter(this, 10, value, -1);
        return 0;
    case 16:
        if (bits > 0.0f)
        {
            const float charge = bits * kChargeScale + shieldCharge;
            shieldCharge = charge - kChargeMax >= 0.0f ? kChargeMax : charge;
        }
        EffectInstance_RecordParameter(this, 16, value, -1);
        return 0;
    case 17:
        flickerOn = 1;
        isFlickering = 1;
        EffectInstance_RecordParameter(this, 17, 0, 0);
        return 0;
    default:
        return EffectInstance::SetParameter(param, value);
    }
}

// 0x8231C060. The step is the time since the last draw.
void FxEnergyShieldInstance_Update(FxEnergyShieldInstance* instance, float time)
{
    constexpr float kRate = 6.0f;        // flt_82108A18
    constexpr float kBrightness = 0.35f; // flt_820FF1F0
    constexpr float kFlicker = 0.75f;    // flt_8210045C
    constexpr float kDrain = 2.0f;       // flt_820FF0B0
    const float step = time - instance->lastDrawTime;
    if (instance->shieldCharge < 0.0f)
        instance->shieldCharge = 0.0f;
    const float charge = instance->shieldCharge;
    if (charge > 0.0f && instance->shownAmount < 1.0f)
    {
        instance->shownAmount = step * kRate + instance->shownAmount;
        if (instance->shownAmount > 1.0f)
            instance->shownAmount = 1.0f;
    }
    if (charge == 0.0f && instance->shownAmount > 0.0f)
    {
        instance->shownAmount = instance->shownAmount - step * kRate;
        if (instance->shownAmount < 0.0f)
            instance->shownAmount = 0.0f;
    }
    Effect* const effect = instance->ownerEffect;
    if (instance->shownAmount > 0.0f)
    {
        effect->strength = instance->shownAmount * kBrightness;
        effect->isActive = 1;
        if (instance->isFlickering)
        {
            if (Random() <= Frame_ShareOver(kFlicker, step))
                instance->flickerOn = instance->flickerOn == 0;
            if (!instance->flickerOn)
                effect->strength = 0.0f;
        }
    }
    else
    {
        effect->isActive = 0;
        instance->isFlickering = 0;
    }
    instance->shieldCharge = instance->shieldCharge - step * kDrain;
}

// 0x8231C1B0. Pixel constant 193 takes randoms's first two values for the back pass and its last two for the front.
void FxEnergyShieldInstance_Render(FxEnergyShieldInstance* instance, float time, const Matrix44* view,
                                   D3DPixelShader* back, D3DPixelShader* front)
{
    const Effect* const effect = instance->ownerEffect;
    const float last = instance->lastDrawTime;
    instance->lastDrawTime = time;
    if (!effect->wasPlaced && !effect->skipsPlacement)
        return;
    if (!effect->isActive || effect->strength == 0.0f)
        return;
    if (time - last > 0.0f)
    {
        instance->randoms[0] = Random();
        instance->randoms[1] = Random();
        instance->randoms[2] = Random();
        instance->randoms[3] = Random();
    }
    const Vec4& a = effect->placedPosition;
    const Vec4* const r = view->r;
    const float position[3] = {a.x * r[0].x + (a.y * r[1].x + (a.z * r[2].x + r[3].x)),
                               a.x * r[0].y + (a.y * r[1].y + (a.z * r[2].y + r[3].y)),
                               a.x * r[0].z + (a.y * r[1].z + (a.z * r[2].z + r[3].z))};
    const float vs[8] = {position[0], position[1], position[2], 1.0f, instance->size, 0.0f, 0.0f, 0.0f};
    D3DDevice_SetVertexShaderConstantF(g_device, 196, vs, 2, 0x4000);
    const float ps[8] = {instance->size,  position[2], instance->randoms[0], instance->randoms[1],
                         effect->strength, 0.0f,        0.0f,               0.0f};
    D3DDevice_SetPixelShaderConstantF(g_device, 193, ps, 2, 0x8000);

    D3DDevice_SetPixelShader(g_device, back);
    D3DDevice* device = g_device;
    if (void* const vertices = D3DDevice_BeginVertices(device, kQuadList, 4, sizeof(kEnergyShieldVertices[0])))
    {
        std::memcpy(vertices, kEnergyShieldVertices, sizeof(kEnergyShieldVertices));
        device->commandPosition = device->verticesEnd;
    }
    device = g_device;
    device->pixelConstant193[0] = instance->size;
    device->pixelConstant193[1] = position[2];
    device->pixelConstant193[2] = instance->randoms[2];
    device->pixelConstant193[3] = instance->randoms[3];
    device->dirtyPixelConstants |= 0x8000;
    D3DDevice_SetPixelShader(g_device, front);
    device = g_device;
    if (void* const vertices = D3DDevice_BeginVertices(device, kQuadList, 4, sizeof(kEnergyShieldVertices[0])))
    {
        std::memcpy(vertices, kEnergyShieldVertices, sizeof(kEnergyShieldVertices));
        device->commandPosition = device->verticesEnd;
    }
}

// 0x8231B5A8
FxEnergyShield::FxEnergyShield(EffectManager* manager) : EffectSystem(manager), firstNode(nullptr)
{
    shieldVertexShader = VertexShader("fxEMPVertexShader");
    frontPixelShader = PixelShader("fxEMPPixelShader");
    backPixelShader = PixelShader("fxEMPBackPixelShader");
    shieldTexture = static_cast<TextureAsset*>(GetNamedAsset("fxEnergyShieldTexture"));
    BindDeclaration(kEnergyShieldElements, sizeof(kEnergyShieldVertices[0]), shieldVertexShader);
}

// 0x8231B730
FxEnergyShield::~FxEnergyShield()
{
    for (EffectSortedNode* node = firstNode; node;)
    {
        if (node->instance)
        {
            delete node->instance;
            node->instance = nullptr;
        }
        EffectSortedNode* const next = node->next;
        Mem_Free(node);
        node = next;
    }
    firstNode = nullptr;
    ReleaseShader(shieldVertexShader);
    ReleaseShader(frontPixelShader);
    ReleaseShader(backPixelShader);
    if (shieldTexture)
    {
        Asset_Release(shieldTexture);
        shieldTexture = nullptr;
    }
}

// 0x8231B6D8, FxEnergyShield's deleting destructor: the body above, then Mem_Free.

// 0x8231B7F8. The instance goes first on the list; the Xbox leaves its node's z unset until the next sort.
EffectInstance* FxEnergyShield::CreateInstance(void*, Effect* effect, float time, const AssetId*, void*)
{
    auto* const instance = new FxEnergyShieldInstance(effect, time);
    auto* const node = static_cast<EffectSortedNode*>(Mem_Alloc(sizeof(EffectSortedNode)));
    node->instance = instance;
    node->viewDepth = 0.0f;
    node->next = firstNode;
    firstNode = node;
    return instance;
}

// 0x8231B888
void FxEnergyShield::Update(GameWorld*, float time)
{
    for (EffectSortedNode* node = firstNode; node; node = node->next)
        FxEnergyShieldInstance_Update(static_cast<FxEnergyShieldInstance*>(node->instance), time);
}

// 0x8231B8C0. Sorts, then draws each instance over the frame with the shield texture on sampler 1; the Xbox passes
// Bit30 the 1 left in r4 and leaves the blend value it sets.
void FxEnergyShield::DrawLate(float time, uint32_t viewport)
{
    if (!firstNode)
        return;
    EffectRenderer_SortInstancesByDepth(firstNode, viewport);
    D3DDevice* device = g_device;
    const uint32_t bits0 = device->blendModes & 0x1F;
    const uint32_t bits8 = (device->blendModes >> 8) & 0x1F;
    const uint32_t savedSrcBlendAlpha = (device->blendModes >> 16) & 0x1F;
    const uint32_t savedBlendOpAlpha = (device->blendModes >> 21) & 7;
    const uint32_t savedDestBlendAlpha = (device->blendModes >> 24) & 0x1F;
    const uint32_t savedAlphaBlend = device->blendEnable >> 31;
    const uint32_t savedSeparateAlphaBlend = (device->blendEnable >> 30) & 1;
    const uint32_t savedCullMode = device->rasterMode & 7;
    const uint32_t savedDepthWrite = (device->depthStencil >> 2) & 1;
    const uint32_t savedAlphaTest = (device->alphaTest >> 3) & 1;
    const uint32_t savedDepthTest = device->depthEnabled;
    const uint32_t fetch1Low = (device->fetchConstants[1][0] >> 10) & 7;
    const uint32_t fetch1High = (device->fetchConstants[1][0] >> 13) & 7;
    SetCullMode(device, 0);
    SetDepthTest(g_device, 1);
    SetDepthWrite(g_device, 0);
    SetAlphaTest(g_device, 0);
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    D3DDevice_SetSeparateAlphaBlendEnable(g_device, 1);
    D3DDevice_SetSrcBlend(g_device, 6);
    D3DDevice_SetDestBlend(g_device, 7);
    D3DDevice_SetSrcBlendAlpha(g_device, 12);
    D3DDevice_SetDestBlendAlpha(g_device, 1);
    D3DDevice_SetBlendOpAlpha(g_device, 0);
    D3DDevice_SetBlendFactor(g_device, 0x1F000000);

    const Matrix44 view = ViewMatrix(viewport);
    const Matrix44 projection = ProjectionMatrix(viewport);
    const Matrix44 transposed = Matrix44_Transpose(projection);
    D3DDevice_SetVertexShaderConstantF(g_device, 192, &transposed.r[0].x, 4, 0x8000);
    const float* const p = &projection.r[0].x;
    device = g_device;
    device->pixelConstant192[0] = p[10];
    device->pixelConstant192[1] = p[14];
    device->pixelConstant192[2] = p[11];
    device->pixelConstant192[3] = p[15];
    device->dirtyPixelConstants |= 0x8000;
    device = g_device;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(g_device, shieldVertexShader);
    D3DDevice_SetTexture(g_device, 0, PostProcess_GetCurrentViewportCopy(static_cast<int32_t>(viewport)), SamplerBit(0));
    D3DTexture* texture = nullptr;
    TextureResource_D3DTexture(shieldTexture, &texture);
    D3DDevice_SetTexture(g_device, 1, texture, SamplerBit(1));
    SetFetchBits(g_device, 1, 10, 0);
    SetFetchBits(g_device, 1, 13, 0);
    for (EffectSortedNode* node = firstNode; node; node = node->next)
        FxEnergyShieldInstance_Render(static_cast<FxEnergyShieldInstance*>(node->instance), time, &view, backPixelShader, frontPixelShader);

    SetCullMode(g_device, savedCullMode);
    SetDepthTest(g_device, savedDepthTest);
    SetDepthWrite(g_device, savedDepthWrite);
    SetAlphaTest(g_device, savedAlphaTest);
    D3DDevice_SetAlphaBlendEnable(g_device, savedAlphaBlend);
    D3DDevice_SetSeparateAlphaBlendEnable(g_device, savedSeparateAlphaBlend);
    D3DDevice_SetSrcBlend(g_device, bits0);
    D3DDevice_SetDestBlend(g_device, bits8);
    D3DDevice_SetSrcBlendAlpha(g_device, savedSrcBlendAlpha);
    D3DDevice_SetDestBlendAlpha(g_device, savedDestBlendAlpha);
    D3DDevice_SetBlendOpAlpha(g_device, savedBlendOpAlpha);
    SetFetchBits(g_device, 1, 10, fetch1Low);
    SetFetchBits(g_device, 1, 13, fetch1High);
}

// 0x8232E430
int32_t FxSmokeSphereInstance::SetParameter(int32_t param, uintptr_t value)
{
    if (param != 5)
        return EffectInstance::SetParameter(param, value);
    ownerEffect->isActive = 1;
    startTime = std::bit_cast<float>(static_cast<uint32_t>(value));
    EffectInstance_RecordParameter(this, 5, value, -1);
    return 0;
}

// 0x8232E178 is the deleting form: the destructor and Mem_Free.
// 0x8232E1D0
FxSmokeSphereInstance::~FxSmokeSphereInstance()
{
    for (FxSmokeSpherePuff* puff = firstPuff; puff;)
    {
        FxSmokeSpherePuff* const next = puff->next;
        Mem_Free(puff);
        puff = next;
    }
    firstPuff = nullptr;
}

// 0x8232E238. The Xbox doesn't check the puffs' allocations.
void FxSmokeSphereInstance_Update(FxSmokeSphereInstance* instance, float time)
{
    constexpr float kShowTime = 20.0f;    // flt_821024E4
    constexpr float kPuffEvery = 1.0f;    // flt_82000C1C
    constexpr float kPuffSpacingSq = 4.0f; // flt_821089D8
    constexpr float kPuffLife = 10.0f;    // flt_821089C0
    constexpr float kGrowth = 2.0f;       // flt_820FF0B0
    constexpr float kDensity = 0.45f;     // flt_82DA32C0, in .data but never written
    constexpr float kThinning = 0.045f;   // flt_8210A404
    Effect* const effect = instance->ownerEffect;
    if (effect->isActive && time - instance->startTime > kShowTime)
        effect->isActive = 0;
    const auto newPuff = [&](FxSmokeSpherePuff* next) {
        auto* const puff = static_cast<FxSmokeSpherePuff*>(Mem_Alloc(sizeof(FxSmokeSpherePuff)));
        puff->creationTime = time;
        puff->position = instance->ownerEffect->placedPosition;
        puff->radius = 1.0f;
        puff->density = kDensity;
        puff->next = next;
        instance->firstPuff = puff;
    };
    if (!instance->firstPuff)
    {
        if (effect->isActive)
            newPuff(nullptr);
        return;
    }

    if (effect->isActive)
    {
        const FxSmokeSpherePuff* const newest = instance->firstPuff;
        bool add = time - newest->creationTime > kPuffEvery;
        if (!add)
        {
            const Vec4& a = effect->placedPosition;
            const float dx = a.x - newest->position.x;
            const float dy = a.y - newest->position.y;
            const float dz = a.z - newest->position.z;
            add = dx * dx + dy * dy + dz * dz > kPuffSpacingSq;
        }
        if (add)
            newPuff(instance->firstPuff);
    }
    FxSmokeSpherePuff* previous = nullptr;
    for (FxSmokeSpherePuff* puff = instance->firstPuff; puff;)
    {
        const float age = time - puff->creationTime;
        if (age > kPuffLife)
        {
            FxSmokeSpherePuff* const next = puff->next;
            if (previous)
                previous->next = next;
            else
                instance->firstPuff = next;
            Mem_Free(puff);
            puff = next;
            continue;
        }
        puff->radius = age * kGrowth + 1.0f;
        puff->density = kDensity - age * kThinning;
        previous = puff;
        puff = puff->next;
    }
}

// 0x8232DA68
FxSmokeSphere::FxSmokeSphere(EffectManager* manager) : EffectRenderer(manager)
{
    smokeVertexShader = VertexShader("fxSmokeSphereVertexShader");
    smokePixelShader = PixelShader("fxSmokeSpherePixelShader");
    BindDeclaration(kSmokeSphereElements, sizeof(kSmokeSphereVertices[0]), smokeVertexShader);
}

// 0x8232DBA0
FxSmokeSphere::~FxSmokeSphere()
{
    DestroyNodes(firstNode);
    ReleaseShader(smokeVertexShader);
    ReleaseShader(smokePixelShader);
}

// 0x8232DB48, FxSmokeSphere's deleting destructor: the body above, then Mem_Free.

// 0x8232DC40. The instance goes first on the list.
EffectInstance* FxSmokeSphere::CreateInstance(void*, Effect* effect, float time, const AssetId*, void*)
{
    auto* const instance = new FxSmokeSphereInstance;
    if (instance)
    {
        instance->ownerEffect = effect;
        instance->startTime = time;
        instance->firstPuff = nullptr;
    }
    PushNode(firstNode, instance);
    return instance;
}

// 0x8232DCE0
void FxSmokeSphere::Update(GameWorld*, float time)
{
    for (Node* node = firstNode; node; node = node->next)
        if (node->instance)
            FxSmokeSphereInstance_Update(static_cast<FxSmokeSphereInstance*>(node->instance), time);
}

// 0x8232DD38. Adds up how deep the camera is in each instance's puffs, each instance's share kept under 0.9, and
// past 0.01 draws that over the screen; the Xbox takes each distance from the reciprocal square root estimate.
void FxSmokeSphere::DrawLate(float, uint32_t viewport)
{
    constexpr float kInstanceMax = 0.9f; // flt_820FF150
    constexpr float kThreshold = 0.01f;  // flt_821051C0
    if (!firstNode)
        return;
    const Matrix44 view = ViewMatrix(viewport);
    const Vec4* const r = view.r;
    const float camera[3] = {-(r[0].x * r[3].x + (r[0].z * r[3].z + r[0].y * r[3].y)),
                             -(r[1].x * r[3].x + (r[1].z * r[3].z + r[1].y * r[3].y)),
                             -(r[2].x * r[3].x + (r[2].z * r[3].z + r[2].y * r[3].y))};
    float total = 0.0f;
    for (Node* node = firstNode; node; node = node->next)
    {
        const auto* const instance = static_cast<const FxSmokeSphereInstance*>(node->instance);
        if (!instance)
            continue;
        float depth = 0.0f;
        if (const FxSmokeSpherePuff* puff = instance->firstPuff)
        {
            for (; puff; puff = puff->next)
            {
                const float dx = camera[0] - puff->position.x;
                const float dy = camera[1] - puff->position.y;
                const float dz = camera[2] - puff->position.z;
                const float inside = 1.0f - std::sqrt(dx * dx + dy * dy + dz * dz) / puff->radius;
                if (inside > 0.0f)
                    depth = puff->density * inside + depth;
            }
            if (!(depth < kInstanceMax))
                depth = kInstanceMax;
        }
        total = depth + total;
    }
    if (total < kThreshold)
        return;

    D3DDevice* device = g_device;
    const uint32_t savedCullMode = device->rasterMode & 7;
    const uint32_t savedDepthWrite = (device->depthStencil >> 2) & 1;
    const uint32_t savedAlphaTest = (device->alphaTest >> 3) & 1;
    const uint32_t savedDepthTest = device->depthEnabled;
    const uint32_t savedColourWriteMask = device->colourWriteMask;
    const uint32_t savedAlphaBlend = device->blendEnable >> 31;
    const uint32_t bits0 = device->blendModes & 0x1F;
    const uint32_t bits8 = (device->blendModes >> 8) & 0x1F;
    SetCullMode(device, 0);
    SetDepthTest(g_device, 0);
    SetDepthWrite(g_device, 0);
    SetColourWriteEnable(g_device, 7);
    SetAlphaTest(g_device, 0);
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    D3DDevice_SetSrcBlend(g_device, 6);
    D3DDevice_SetDestBlend(g_device, 7);
    device = g_device;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(g_device, smokeVertexShader);
    D3DDevice_SetPixelShader(g_device, smokePixelShader);
    device = g_device;
    device->pixelConstant192[0] = total;
    device->pixelConstant192[1] = 0.0f;
    device->pixelConstant192[2] = 0.0f;
    device->pixelConstant192[3] = 0.0f;
    device->dirtyPixelConstants |= 0x8000;
    D3DDevice_DrawVerticesUP(g_device, kRectList, 3, kSmokeSphereVertices, sizeof(kSmokeSphereVertices[0]));

    SetCullMode(g_device, savedCullMode);
    SetDepthTest(g_device, savedDepthTest);
    SetDepthWrite(g_device, savedDepthWrite);
    SetColourWriteEnable(g_device, savedColourWriteMask);
    SetAlphaTest(g_device, savedAlphaTest);
    D3DDevice_SetAlphaBlendEnable(g_device, savedAlphaBlend);
    D3DDevice_SetSrcBlend(g_device, bits0);
    D3DDevice_SetDestBlend(g_device, bits8);
}

// 0x8231E2F0 is the deleting form of FxFootPrintInstance's defaulted destructor.

// 0x8231E340
int32_t FxFootPrintInstance::SetParameter(int32_t param, uintptr_t value)
{
    constexpr int32_t kStep = 21;
    if (param != kStep)
        return EffectInstance::SetParameter(param, value);
    isPrintDue = 1;
    return 0;
}

// 0x8231E098. The Xbox reads the world's quadLists unchecked; the first kind 9 list on it is shared, or one is made.
FxFootPrint::FxFootPrint(EffectManager* manager, GameWorld* world) : EffectRenderer(manager)
{
    constexpr int32_t kFootPrintKind = 9;
    constexpr uint32_t kFootPrintSlots = 24;
    AssetId vertexShader;
    AssetId pixelShader;
    AssetId normalMap;
    AssetId occlusionMap;
    NamedAssets_Find("fxFootPrintVertexShader", &vertexShader);
    NamedAssets_Find("fxFootPrintPixelShader", &pixelShader);
    NamedAssets_Find("fxFootPrintNormalMap", &normalMap);
    NamedAssets_Find("fxFootPrintOcclusionMap", &occlusionMap);
    QuadList** const chain = &world->quadLists->quadLists;
    QuadList* list = *chain;
    while (list && list->kind != kFootPrintKind)
        list = list->next;
    quadList = list;
    if (!list)
        quadList = DecalBatch_CreateAppend(chain, kFootPrintKind, kFootPrintSlots, &vertexShader, &pixelShader, nullptr,
                                        &normalMap, &occlusionMap);
}

// 0x8231E180 is the deleting form: the destructor and Mem_Free.
// 0x8231E1D8. The list stays the world's.
FxFootPrint::~FxFootPrint()
{
    DestroyNodes(firstNode);
    quadList = nullptr;
}

// 0x8231E258
EffectInstance* FxFootPrint::CreateInstance(void*, Effect* effect, float, const AssetId*, void*)
{
    auto* const instance = new FxFootPrintInstance;
    if (instance)
    {
        instance->ownerEffect = effect;
        instance->isPrintDue = 0;
        instance->quadList = quadList;
    }
    PushNode(firstNode, instance);
    return instance;
}

// 0x821BF4B0
void FxFootPrint::StepAfterPhysics(float, float, GameWorld* world)
{
    for (Node* node = firstNode; node; node = node->next)
        FxFootPrintInstance_PlaceDuePrint(static_cast<FxFootPrintInstance*>(node->instance), world);
}

// 0x821BF260. The footprint sits 0.022 off the hit along its normal, a little deeper at random; the Xbox reads the
// first result's record without looking at the count.
void FxFootPrintInstance_PlaceDuePrint(FxFootPrintInstance* instance, GameWorld* world)
{
    constexpr float kAbove = 0.15f;         // flt_821003D8
    constexpr float kBelow = 0.75f;         // flt_8210045C
    constexpr float kLift = 0.022f;         // 0x8210A0EC
    constexpr float kSizeScale = 0.01f;     // flt_821051C0
    constexpr float kDurationBase = 2.75f;  // flt_821023B8
    constexpr float kDurationSpread = 0.5f; // flt_82000B88
    constexpr uint32_t kGroundMask = 4;
    constexpr float kUvs[8] = {0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.9999f, 0.0f, 0.9999f}; // flt_820F83C8
    if (!instance->isPrintDue)
        return;
    const Effect* const effect = instance->ownerEffect;
    const Vec4 from{effect->placedPosition.x, effect->placedPosition.y + kAbove, effect->placedPosition.z, 0.0f};
    Vec4 to{effect->placedPosition.x, effect->placedPosition.y - kBelow, effect->placedPosition.z, 0.0f};
    WorldQuery* const query = WorldQueries_ClaimQuery(world->queries);
    query->ignored.count = 0;
    query->ignored.end = query->ignored.data;
    if (WorldQuery_CastRay(query, &from, &to, kGroundMask, 0, 0))
    {
        const auto* const hit = reinterpret_cast<const CastHit*>(query->results[0].hits->begin);
        switch (hit->surface)
        {
        case 1:
        case 3:
        case 5:
        case 8:
        case 13:
        case 15:
        case 16:
        case 19:
        case 20:
        case 21:
        {
            const Vec4 normal = hit->normal;
            const Vec4 point{normal.x * kLift + hit->position.x, normal.y * kLift + hit->position.y,
                             normal.z * kLift + hit->position.z, normal.w * kLift + hit->position.w};
            const float duration = Random() * kDurationSpread + kDurationBase;
            DecalBatch_AddFacingQuadWithUvs(world, instance->quadList, &normal, &effect->placedYAxis, &point, kUvs,
                                              effect->extentX * kSizeScale, effect->extentY * kSizeScale,
                                              effect->extentZ * kSizeScale, duration);
            break;
        }
        default:
            break;
        }
    }
    query->ignored.count = 0;
    query->ignored.end = query->ignored.data;
    query->world->objectGrid.slotsInUse[query->slot] = 0;
    instance->isPrintDue = 0;
}

FxElectricBoltInstance::FxElectricBoltInstance(Effect* effect, GameWorld* world)
{
    constexpr float kFirstPause = 2.0f; // flt_820FF0B0
    ownerEffect = effect;
    ownerWorld = world;
    isShown = 1;
    otherEnd = nullptr;
    brightness = 0.0f;
    burstTimeLeft = 0.0f;
    pauseTimeLeft = Random() * kFirstPause;
    burstTime = 0.0f;
    glowScroll = 0.0f;
    sound.emitter = nullptr;
    sound.workspace = 0xFFFFFFFF;
    sound.source = -1;
}

// 0x82319D48
int32_t FxElectricBoltInstance::SetParameter(int32_t param, uintptr_t value)
{
    if (param != 0)
        return EffectInstance::SetParameter(param, value);
    isShown = value != 0;
    return 1;
}

// 0x82319CF0
FxElectricBoltInstance::~FxElectricBoltInstance()
{
    if (AudioEmitter_IsPlaying(&sound))
        AudioEmitter_Release(&sound, true, 0);
}

// 0x82319C98, FxElectricBoltInstance's deleting destructor: the body above, then Mem_Free.

FxElectricBolt::FxElectricBolt(EffectManager* manager) : EffectRenderer(manager)
{
    boltTexture = static_cast<TextureRecord*>(GetNamedAsset("electricbolt"));
    glowTexture = static_cast<TextureRecord*>(GetNamedAsset("gravityGunTexture"));
}

// 0x82319A88
FxElectricBolt::~FxElectricBolt()
{
    DestroyNodes(firstNode);
    if (boltTexture)
    {
        Asset_Release(boltTexture);
        boltTexture = nullptr;
    }
    if (glowTexture)
    {
        Asset_Release(glowTexture);
        glowTexture = nullptr;
    }
}

// 0x82319A30, FxElectricBolt's deleting destructor: the body above, then Mem_Free.

// 0x82319B28. The new end goes first on the list; the Xbox writes a to bursts through it unchecked, and leaves the node
// unchecked too.
FxElectricBoltInstance* FxElectricBolt_AddInstance(FxElectricBolt* system, Effect* effect, const void* a, int32_t b,
                                                   uint32_t color, int32_t bursts)
{
    auto* const instance = new FxElectricBoltInstance(effect, system->manager->world);
    instance->modelInstance = a;
    instance->boltIndex = b;
    instance->colour = color;
    instance->arcsInBursts = bursts;
    FxElectricBoltInstance* older = nullptr;
    for (EffectRenderer::Node* node = system->firstNode; node; node = node->next)
    {
        auto* const other = static_cast<FxElectricBoltInstance*>(node->instance);
        if (other->modelInstance == a && other->boltIndex == b)
        {
            older = other;
            break;
        }
    }
    PushNode(system->firstNode, instance);
    if (older)
        older->otherEnd = instance;
    return instance;
}

// 0x821B7D08. Once per new time.
void FxElectricBolt::Update(GameWorld*, float time)
{
    if (time == lastUpdateTime)
        return;
    const float step = time - lastUpdateTime;
    lastUpdateTime = time;
    anyArcing = 0;
    for (Node* node = firstNode; node; node = node->next)
        anyArcing |= FxElectricBoltInstance_Update(static_cast<FxElectricBoltInstance*>(node->instance), step);
}

// 0x8223BF50. Only while an end arcs; puts back rasterMode's low bits and bit 30, leaving the rest.
void FxElectricBolt::DrawLate(float, uint32_t viewport)
{
    if (!firstNode || !anyArcing || !boltTexture)
        return;
    D3DDevice* const device = g_device;
    const uint32_t savedCullMode = device->rasterMode & 7;
    SetCullMode(device, 0);
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    SetDepthTest(g_device, 1);
    SetDepthWrite(g_device, 0);
    D3DDevice_SetBlendOp(g_device, 0);
    D3DDevice_SetSrcBlend(g_device, 6);
    D3DDevice_SetDestBlend(g_device, 7);
    D3DDevice_SetSeparateAlphaBlendEnable(g_device, 1);
    D3DDevice_SetBlendOpAlpha(g_device, 0);
    D3DDevice_SetSrcBlendAlpha(g_device, 12);
    D3DDevice_SetDestBlendAlpha(g_device, 7);
    D3DDevice_SetBlendFactor(g_device, 0x50FFFFFF);
    SetFetchBits(g_device, 0, 10, 0);
    SetFetchBits(g_device, 1, 10, 2);
    D3DDevice_SetPixelShader(g_device, g_textureDiffusePixelShader);
    D3DDevice* const current = g_device;
    current->vertexDeclaration = g_positionTextureColourDecl;
    current->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(g_device, g_vertexShaders[0]);
    ViewportView_SetTransformConstants(g_device, nullptr, viewport);
    for (Node* node = firstNode; node; node = node->next)
    {
        auto* const instance = static_cast<FxElectricBoltInstance*>(node->instance);
        if (instance->isArcing)
            FxElectricBoltInstance_Render(instance, glowTexture, boltTexture);
    }

    SetCullMode(g_device, savedCullMode);
    D3DDevice_SetSeparateAlphaBlendEnable(g_device, 0);
}

// 0x821B79E8. An end with no other end only returns its flag. A burst's brightness ramps up over its first sixth of a
// time unit.
uint8_t FxElectricBoltInstance_Update(FxElectricBoltInstance* instance, float step)
{
    constexpr float kBurstBase = 0.6f;                                        // flt_82102F50
    constexpr float kBurstSpread = 1.4f;                                      // flt_820FF1D0
    constexpr float kPauseSpread = 4.0f;                                      // flt_821089D8
    constexpr float kBrightnessSpread = std::bit_cast<float>(0x3ECCCCCCu);    // flt_8210A098, just under 0.4
    constexpr float kBrightnessBase = 0.3f;                                   // flt_821003F8
    constexpr float kRampRate = 6.0f;                                         // flt_82108A18
    constexpr float kScrollRate = 1.5f;                                       // flt_821080B4
    if (!instance->otherEnd)
        return instance->isArcing;
    uint8_t arcing;
    if (instance->arcsInBursts && !(instance->burstTimeLeft > 0.0f))
    {
        if (instance->pauseTimeLeft > step)
        {
            instance->pauseTimeLeft -= step;
            if (AudioEmitter_IsPlaying(&instance->sound))
                AudioEmitter_Release(&instance->sound, true, 0);
        }
        else
        {
            instance->burstTimeLeft = Random() * kBurstSpread + kBurstBase;
            instance->burstTime = 0.0f;
            instance->pauseTimeLeft = Random() * kPauseSpread + 1.0f;
            if (!AudioEmitter_IsPlaying(&instance->sound))
            {
                const Vec4& a = instance->ownerEffect->placedPosition;
                const Vec4& b = instance->otherEnd->ownerEffect->placedPosition;
                const Vec4 middle{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f,
                                  (a.w + b.w) * 0.5f}; // flt_82000B88
                GameWorld* const world = instance->ownerWorld;
                AudioEmitter_PlayCue(&world->audioWorkspace, &instance->sound, &world->objectHolder->boltCue, nullptr, 0, &middle,
                                     nullptr, 1.0f);
            }
        }
        arcing = 0;
    }
    else
    {
        instance->textureOffset = Random();
        const float brightness = Random() * kBrightnessSpread + kBrightnessBase;
        instance->brightness = brightness;
        if (instance->arcsInBursts)
        {
            instance->burstTime += step;
            const float held = instance->burstTime - instance->burstTimeLeft >= 0.0f ? instance->burstTimeLeft : instance->burstTime;
            const float ramp = held * kRampRate - 1.0f >= 0.0f ? 1.0f : held * kRampRate;
            instance->brightness = ramp * brightness;
        }
        for (int32_t i = 0; i < 8; ++i)
        {
            instance->firstBoltWidths[i] = Random() * 2.0f - 1.0f; // flt_820FF0B0
            instance->secondBoltWidths[i] = Random() * 2.0f - 1.0f;
        }
        instance->glowScroll += step * kScrollRate;
        if (instance->glowScroll >= 1.0f)
            instance->glowScroll -= 1.0f;
        instance->ownerEffect->isActive = 1;
        instance->burstTimeLeft -= step;
        arcing = 1;
    }
    instance->isArcing = arcing;
    return arcing;
}

// 0x8223BBA0. Each bolt is a strip of ten steps, its eight inner pairs widened by the end's random widths and
// coloured with its brightness; the end pairs keep colour as it is.
void FxElectricBoltInstance_Render(FxElectricBoltInstance* instance, TextureRecord* glow, TextureRecord* bolt)
{
    constexpr float kGlowWidth = std::bit_cast<float>(0x3E23D70Au); // flt_82102F0C, 0.16
    constexpr float kBoltWidth = std::bit_cast<float>(0x3C75C28Fu); // flt_82109D80, 0.015 of the length
    constexpr float kStep = 0.1f;                                    // flt_820FF3BC, splatted into unk_82E309F0
    constexpr float kUStep = 0.4f;                                   // flt_82100528
    constexpr float kSpread = 2.5f;                                  // flt_82104B04
    constexpr float kAlpha = 255.0f;                                 // flt_8210002C
    if (!instance->isShown || !instance->otherEnd)
        return;
    const Vec4& a = instance->ownerEffect->placedPosition;
    const Vec4& b = instance->otherEnd->ownerEffect->placedPosition;
    const Vec4 across{b.x - a.x, b.y - a.y, b.z - a.z, b.w - a.w};
    const Vec4& forward = g_cameraForward;
    const Vec4 side = NormalizeOrZero(Vec4{forward.y * across.z - forward.z * across.y,
                                           forward.z * across.x - forward.x * across.z,
                                           forward.x * across.y - forward.y * across.x, 0.0f});
    const Vec4 glowSide{side.x * kGlowWidth, side.y * kGlowWidth, side.z * kGlowWidth, side.w * kGlowWidth};
    TextureRecord_BindToSampler(glow, 0);
    FxElectricBoltInstance_RenderGlow(instance, a, b, glowSide);
    FxElectricBoltInstance_RenderGlow(instance, a, b, Vec4{-glowSide.x, -glowSide.y, -glowSide.z, -glowSide.w});
    TextureRecord_BindToSampler(bolt, 0);

    const float length = std::sqrt(across.x * across.x + across.y * across.y + across.z * across.z);
    const auto alpha = static_cast<uint8_t>(static_cast<int64_t>(instance->brightness * kAlpha));
    const uint32_t color = (static_cast<uint32_t>(alpha) << 24) | instance->colour;
    const float halfWidth = length * kBoltWidth;
    const Vec4 width{side.x * halfWidth, side.y * halfWidth, side.z * halfWidth, side.w * halfWidth};
    const Vec4 step{across.x * kStep, across.y * kStep, across.z * kStep, across.w * kStep};
    for (int32_t index = 0; index < 2; ++index)
    {
        auto* out = static_cast<StripVertex*>(
            D3DDevice_BeginVertices(g_device, kTriangleStrip, 20, sizeof(StripVertex)));
        if (!out)
            continue;
        const float* const widths = index == 0 ? instance->firstBoltWidths : instance->secondBoltWidths;
        out[0] = StripVertex{{a.x - width.x, a.y - width.y, a.z - width.z}, {instance->textureOffset, 0.0f}, instance->colour};
        out[1] = StripVertex{{a.x + width.x, a.y + width.y, a.z + width.z}, {instance->textureOffset, 1.0f}, instance->colour};
        out += 2;
        float u = instance->textureOffset + kUStep;
        Vec4 point = a;
        for (int32_t i = 0; i < 8; ++i)
        {
            point = Vec4{point.x + step.x, point.y + step.y, point.z + step.z, point.w + step.w};
            const float spread = widths[i] * kSpread;
            const Vec4 offset{width.x * spread + width.x, width.y * spread + width.y, width.z * spread + width.z,
                              0.0f};
            out[0] = StripVertex{{point.x - offset.x, point.y - offset.y, point.z - offset.z}, {u, 0.0f}, color};
            out[1] = StripVertex{{point.x + offset.x, point.y + offset.y, point.z + offset.z}, {u, 1.0f}, color};
            out += 2;
            u += kUStep;
        }
        out[0] = StripVertex{{b.x - width.x, b.y - width.y, b.z - width.z}, {u, 0.0f}, instance->colour};
        out[1] = StripVertex{{b.x + width.x, b.y + width.y, b.z + width.z}, {u, 1.0f}, instance->colour};
        D3DDevice* const device = g_device;
        device->commandPosition = device->verticesEnd;
    }
}

// 0x8223C390. The band's middle pair is a tenth in from a and a tenth past b; its u of 3.6 out of 4 puts it at 0.9 of
// the way, but the Xbox adds the tenth to b. Only those two inner vertices on the line carry the alpha.
void FxElectricBoltInstance_RenderGlow(FxElectricBoltInstance* instance, const Vec4& a, const Vec4& b, const Vec4& side)
{
    constexpr float kBrightness = 0.7f; // flt_8210050C
    constexpr float kAlpha = 255.0f;    // flt_8210002C
    constexpr float kStep = 0.1f;       // flt_820FF3BC
    constexpr float kInnerU = 0.4f;     // flt_82100528
    constexpr float kOuterU = 3.6f;     // flt_82102BB8
    constexpr float kEndU = 4.0f;       // flt_821089D8
    const Vec4 across{b.x - a.x, b.y - a.y, b.z - a.z, b.w - a.w};
    const auto alpha = static_cast<uint8_t>(static_cast<int64_t>(instance->brightness * kBrightness * kAlpha));
    const uint32_t edge = instance->colour & 0xFFFF00FF;
    const uint32_t middle = (static_cast<uint32_t>(alpha) << 24) | instance->colour;
    auto* const out =
        static_cast<StripVertex*>(D3DDevice_BeginVertices(g_device, kTriangleStrip, 8, sizeof(StripVertex)));
    if (!out)
        return;
    const Vec4 near{across.x * kStep + a.x, across.y * kStep + a.y, across.z * kStep + a.z, 0.0f};
    const Vec4 far{across.x * kStep + b.x, across.y * kStep + b.y, across.z * kStep + b.z, 0.0f};
    const float u = instance->glowScroll;
    out[0] = StripVertex{{a.x - side.x, a.y - side.y, a.z - side.z}, {u, 0.0f}, edge};
    out[1] = StripVertex{{a.x, a.y, a.z}, {u, 1.0f}, edge};
    out[2] = StripVertex{{near.x - side.x, near.y - side.y, near.z - side.z}, {u + kInnerU, 0.0f}, edge};
    out[3] = StripVertex{{near.x, near.y, near.z}, {u + kInnerU, 1.0f}, middle};
    out[4] = StripVertex{{far.x - side.x, far.y - side.y, far.z - side.z}, {u + kOuterU, 0.0f}, edge};
    out[5] = StripVertex{{far.x, far.y, far.z}, {u + kOuterU, 1.0f}, middle};
    out[6] = StripVertex{{b.x - side.x, b.y - side.y, b.z - side.z}, {u + kEndU, 0.0f}, edge};
    out[7] = StripVertex{{b.x, b.y, b.z}, {u + kEndU, 1.0f}, edge};
    D3DDevice* const device = g_device;
    device->commandPosition = device->verticesEnd;
}

namespace
{
// The manager's system in the slot, made the first time, which the effect then belongs to.
template <typename System, typename... Args>
System* EffectSystemFor(EffectManager* manager, size_t slot, Effect* effect, Args... args)
{
    if (!manager->systems[slot])
        manager->systems[slot] = new System(manager, args...);
    effect->system = manager->systems[slot];
    return static_cast<System*>(manager->systems[slot]);
}
} // namespace

// 0x82318C88. The Xbox also drops a system pointer under 0x40000000 as bad, gives each CreateInstance r6 as it was,
// and past type 17 reads instanceBlock unset; a failed effect's asset is neither released nor kept.
Effect* EffectManager_CreateEffectOfType(EffectManager* manager, uint32_t type, void* asset, void* params, bool heldByModel,
                                         bool heldBySpawner, int32_t flags, float time, void* modelInstance,
                                         const ModelEffectDesc* modelEntry)
{
    constexpr float kNoDuration = -1.0f; // flt_820FF2E8
    void* const set = reinterpret_cast<void*>(static_cast<uintptr_t>(1)); // the propeller and waterpump flags
    if (manager->blocksSpawning)
        return nullptr;
    Effect* const effect = Effect_Alloc(params, static_cast<uint32_t>(flags), time, kNoDuration, nullptr, nullptr);
    effect->heldByModel = heldByModel;
    effect->heldBySpawner = heldBySpawner;
    effect->isFinished = 0;
    effect->asset = nullptr;
    effect->manager = manager;

    EffectInstance* instance = nullptr;
    EffectList* list = nullptr;
    switch (type)
    {
    case 0: // "null"
    {
        effect->system = nullptr;
        auto* const none = new NullEffectInstance;
        none->ownerEffect = effect;
        instance = none;
        list = &manager->nullEffects;
        break;
    }
    case 1: // "heathaze"
        instance = EffectSystemFor<FxHeatHaze>(manager, 5, effect)->CreateInstance(nullptr, effect, time, nullptr, nullptr);
        list = &manager->secondPassEffects;
        break;
    case 2: // "laserbeam"
        instance = EffectSystemFor<FxLaser>(manager, 6, effect)->CreateInstance(nullptr, effect, time, nullptr, nullptr);
        list = &manager->secondPassEffects;
        break;
    case 3: // "propellerblur"
    case 4: // "propellerblurreversed"
        instance = EffectSystemFor<FxPropellerBlur>(manager, 7, effect)
                       ->CreateInstance(type == 4 ? set : nullptr, effect, time, nullptr, nullptr);
        list = &manager->secondPassEffects;
        break;
    case 5: // "fuel"
        instance = EffectSystemFor<FxFuel>(manager, 8, effect)->CreateInstance(nullptr, effect, time, nullptr, nullptr);
        list = &manager->firstPassEffects;
        break;
    case 6: // "emp"
        instance = EffectSystemFor<FxEMP>(manager, 9, effect)->CreateInstance(nullptr, effect, time, nullptr, nullptr);
        list = &manager->secondPassEffects;
        break;
    case 7: // "swordtrail"
    case 8: // "swordtrailelectric"
    {
        // The Xbox links the node unchecked, even without an instance.
        auto* const system = EffectSystemFor<FxGravityGun>(manager, 10, effect);
        auto* const trail = new FxGravityGunInstance(effect, type == 8);
        PushNode(system->firstNode, trail);
        instance = trail;
        list = &manager->secondPassEffects;
        break;
    }
    case 9:  // "addwater"
    case 10: // "removewater"
        instance = EffectSystemFor<FxWaterpump>(manager, 11, effect)
                       ->CreateInstance(type == 9 ? set : nullptr, effect, time, nullptr, nullptr);
        list = &manager->secondPassEffects;
        break;
    case 11: // "orb"
        instance = EffectSystemFor<FxOrb>(manager, 12, effect)->CreateInstance(nullptr, effect, time, nullptr, nullptr);
        list = &manager->secondPassEffects;
        break;
    case 12: // "electricspark"
        instance = EffectSystemFor<FxElectricSpark>(manager, 13, effect)->CreateInstance(nullptr, effect, time, nullptr, nullptr);
        list = &manager->firstPassEffects;
        break;
    case 13: // "footprint"
        instance = EffectSystemFor<FxFootPrint>(manager, 14, effect, manager->world)
                       ->CreateInstance(nullptr, effect, time, nullptr, nullptr);
        list = &manager->secondPassEffects;
        break;
    case 14: // "cao"
        instance = EffectSystemFor<FxCAO>(manager, 15, effect)->CreateInstance(asset, effect, time, nullptr, nullptr);
        list = &manager->secondPassEffects;
        break;
    case 15: // "energyshield"
        instance = EffectSystemFor<FxEnergyShield>(manager, 17, effect)->CreateInstance(nullptr, effect, time, nullptr, nullptr);
        list = &manager->firstPassEffects;
        break;
    case 16: // "smokesphere"
        instance = EffectSystemFor<FxSmokeSphere>(manager, 18, effect)->CreateInstance(nullptr, effect, time, nullptr, nullptr);
        list = &manager->secondPassEffects;
        break;
    case 17: // "electricbolt", reading modelEntry unchecked as the Xbox does
    {
        const auto* const block = static_cast<const EffectSpawnBlock*>(params);
        instance = FxElectricBolt_AddInstance(EffectSystemFor<FxElectricBolt>(manager, 20, effect), effect,
                                                       modelInstance, static_cast<int32_t>(block->boltIndex), block->boltColour,
                                                       modelEntry->arcsInBursts);
        list = &manager->firstPassEffects;
        break;
    }
    default:
        break;
    }
    effect->instanceBlock = instance;

    if (!instance)
    {
        Mem_Free(effect);
        return nullptr;
    }
    if (list->head)
        list->tail->next = effect;
    else
        list->head = effect;
    list->tail = effect;
    effect->id = manager->nextEffectId++;
    effect->instance = instance;
    return effect;
}
