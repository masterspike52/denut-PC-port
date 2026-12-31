#include "game/world_effects_texture.h"

#include "core/io/file_requests.h"
#include "core/vector_constants.h"
#include "game/asset_handlers.h"
#include "game/draw_context.h"
#include "game/entity_math.h"
#include "game/global_shaders.h"
#include "game/world_clock.h"
#include "libraries/d3d.h"

namespace
{
constexpr int32_t kTextureBucket = 15;
constexpr float kTextureTime = 0.3f; // flt_821003F8

struct TextureVertex
{
    float x, y, z, u, v;
};
} // namespace

// Inlined in 0x822623A8.
NodeTextureEffect::NodeTextureEffect(GameWorld* world, const AssetId* texture, const Vec4& position)
    : LinkedWorldObject(world, kTextureBucket), nodeTexture(static_cast<TextureAsset*>(Asset_Get(texture, 0))),
      duration(kTextureTime), timeLeft(kTextureTime), slotTimeLeft{}
{
    center = position;
}

// 0x82314B60
// 0x82314B08, the deleting form
NodeTextureEffect::~NodeTextureEffect()
{
    if (nodeTexture)
        WorldObjectHolder_HoldAsset(world->objectHolder, nodeTexture);
}

// 0x82314BB8. Runs by the world's clock, not the frame time; done once its time runs out.
int32_t NodeTextureEffect::Update(float, int32_t index)
{
    if (WorldClock_CountDown(&world->clock, &timeLeft))
        return 1;
    slotTimeLeft[index] = timeLeft;
    return 0;
}

// 0x82314C10. Alpha tested over 20/255 and added through "modulatetextureconstantdiffuse".
void NodeTextureEffect::BeginDraw(const RenderFrameMessage* message)
{
    constexpr uint64_t kSampler0 = 1ull << 31;
    D3DDevice* const device = message->drawContext->device;
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    D3DDevice_SetAlphaBlendEnable(device, 1);
    D3DDevice_SetSeparateAlphaBlendEnable(device, 0);
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    device->alphaReference = 20.0f / 255.0f; // flt_8210A250
    device->dirtyStates |= 0x8000000;
    D3DDevice_SetBlendOp(device, 0);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 1);
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    uint32_t& fetch = device->fetchConstants[0][0];
    fetch = (fetch & ~0x1C00u) | (1u << 11);
    device->dirtyFetchConstants |= kSampler0;
    fetch = (fetch & ~0xE000u) | (1u << 14);
    device->dirtyFetchConstants |= kSampler0;
    D3DDevice_SetVertexShader(device, g_textureVertexShader);
    device->vertexDeclaration = g_positionTextureDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetPixelShader(device, g_textureConstantPixelShader);
    TextureResource_BindToSampler(nodeTexture, 0, device);
}

// 0x82314D40. The quad about center, twice as bright as its texture, fading over the last 0.7 of its time.
void NodeTextureEffect::Draw(const RenderFrameMessage* message, int32_t slot)
{
    constexpr uint32_t kQuadList = 13;
    constexpr uint64_t kPixelConstants0To3 = 1ull << 63;
    constexpr float kHalfSize = 0.7f;   // flt_8210050C
    constexpr float kFadePart = 0.7f;   // flt_8210050C
    constexpr float kBrightness = 2.0f; // flt_820FF0B0
    constexpr Vec4 kUp{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w}; // v72
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    DrawContext_SetWorldViewProjection(context, nullptr);

    const Vec4 r = Vec3_Cross(context->viewDirection, kUp);
    const Vec4 u = Vec3_Cross(context->viewDirection, r);
    const Vec4 right{r.x * kHalfSize, r.y * kHalfSize, r.z * kHalfSize, 0.0f};
    const Vec4 up{u.x * kHalfSize, u.y * kHalfSize, u.z * kHalfSize, 0.0f};
    device->pixelConstant0[0] = kBrightness;
    device->pixelConstant0[1] = kBrightness;
    device->pixelConstant0[2] = kBrightness;
    device->pixelConstant0[3] = Math_Remap(slotTimeLeft[slot], 0.0f, duration * kFadePart, 0.0f, 1.0f);
    device->dirtyPixelConstants |= kPixelConstants0To3;

    auto* const vertices =
        static_cast<TextureVertex*>(D3DDevice_BeginVertices(device, kQuadList, 4, sizeof(TextureVertex)));
    if (!vertices)
        return;
    const auto corner = [&](float x, float y, float s, float t)
    {
        return TextureVertex{center.x + right.x * x + up.x * y, center.y + right.y * x + up.y * y,
                             center.z + right.z * x + up.z * y, s, t};
    };
    vertices[0] = corner(-1.0f, -1.0f, 0.0f, 0.0f);
    vertices[1] = corner(-1.0f, 1.0f, 0.0f, 1.0f);
    vertices[2] = corner(1.0f, 1.0f, 1.0f, 1.0f);
    vertices[3] = corner(1.0f, -1.0f, 1.0f, 0.0f);
    device->commandPosition = device->verticesEnd;
}
