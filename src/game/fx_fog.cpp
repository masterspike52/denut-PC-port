#include "game/fx_fog.h"

#include "game/camera.h"
#include "game/depth_of_field.h"
#include "game/display.h"
#include "game/entity_math.h"
#include "game/level_shapes.h"
#include "game/worlds.h"
#include "libraries/d3d.h"

// 0x82D9AE30
float g_fogTriangle[3][4] = {{-1.0f, 1.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 0.0f}, {-1.0f, -1.0f, 0.0f, 1.0f}};

namespace
{
constexpr uint32_t kRectList = 8;
constexpr uint64_t kSampler0 = 1ull << 31;
constexpr uint64_t kSampler1 = 1ull << 30;
constexpr uint64_t kSampler2 = 1ull << 29;
constexpr uint64_t kSampler3 = 1ull << 28;
constexpr uint64_t kSampler4 = 1ull << 27;
constexpr float kThird = 0.33333334f;

// Sets one 3-bit field of the sampler's fetch word 0 and dirties the sampler.
void SetFetchField(D3DDevice* device, uint32_t sampler, uint32_t shift, uint32_t value)
{
    uint32_t& fetch = device->fetchConstants[sampler][0];
    fetch = (fetch & ~(7u << shift)) | ((value & 7) << shift);
    device->dirtyFetchConstants |= (1ull << 63) >> (sampler + 32);
}

void PutConstant(float* dest, const Vec4& value)
{
    dest[0] = value.x;
    dest[1] = value.y;
    dest[2] = value.z;
    dest[3] = value.w;
}

// The eye position in world space from a view matrix's rows.
Vec4 EyeFromView(const Matrix44& view)
{
    const Vec4& r0 = view.r[0];
    const Vec4& r1 = view.r[1];
    const Vec4& r2 = view.r[2];
    const Vec4& r3 = view.r[3];
    return Vec4{-(r0.z * r3.z + (r3.y * r0.y + r3.x * r0.x)), -(r1.z * r3.z + (r3.x * r1.x + r1.y * r3.y)),
                -(r2.z * r3.z + (r3.x * r2.x + r2.y * r3.y)), 0.0f};
}

// Pixel shader constants 194 to 198: the projection's depth terms, its inverse scales with the time and the water
// height, then the view's first three rows with the eye in w.
void SetViewConstants(const Matrix44& view, const Matrix44& projection, float time, float height, const Vec4& eye)
{
    const float constants[5][4] = {
        {projection.r[2].z, -projection.r[3].z, -projection.r[2].w, projection.r[3].w},
        {1.0f / projection.r[0].x, 1.0f / projection.r[1].y, time * kThird, height},
        {view.r[0].x, view.r[0].y, view.r[0].z, eye.x},
        {view.r[1].x, view.r[1].y, view.r[1].z, eye.y},
        {view.r[2].x, view.r[2].y, view.r[2].z, eye.z},
    };
    D3DDevice_SetPixelShaderConstantF(g_device, 194, &constants[0][0], 5, 0xC000);
}

// The perturbation texture on sampler 3 and the caustics volume on sampler 4, with fetch fields 10 to 16 cleared.
void BindWaterTextures(const FxFog* fog)
{
    D3DDevice_SetTexture(g_device, 3, fog->perturbationTexture, kSampler3);
    D3DDevice_SetTexture(g_device, 4, static_cast<D3DTexture*>(fog->causticsTexture), kSampler4);
    SetFetchField(g_device, 4, 10, 0);
    SetFetchField(g_device, 4, 13, 0);
    SetFetchField(g_device, 4, 16, 0);
    D3DDevice_SetShaderGPRAllocation(g_device, 0, 16, 0x70);
}
} // namespace

// 0x8231DC90
Vec4 FxFog_GetWaterFogFactors()
{
    const Camera* const camera = g_currentCamera;
    const float nearPlane = camera->nearPlane;
    const float farPlane = camera->farPlane;
    const auto depth = [&](float distance) {
        const float clamped = distance - nearPlane >= 0.0f ? distance : nearPlane;
        return (1.0f - farPlane / clamped) * (nearPlane / (nearPlane - farPlane));
    };
    const auto span = [](float value) { return value - -1e-6f >= 0.0f ? -1e-6f : value; };
    const EnvironmentConstants& fog = g_environmentConstants;
    const float first = depth(fog.desaturateStart);
    const float second = depth(fog.waterFogValues[0]);
    const float inverseFirst = 1.0f / span(depth(fog.desaturateEnd) - first);
    const float inverseSecond = 1.0f / span(depth(fog.waterFogValues[1]) - second);
    return Vec4{fog.waterFogValues[3] * inverseSecond, -(inverseSecond * second), inverseFirst, -(inverseFirst * first)};
}

// 0x8231DDA8
void FxFog_GetRippleRotation(float angle, float* out)
{
    float sine;
    float cosine;
    Math_SinCos(angle * 0.5f, &sine, &cosine);
    const float half = cosine * 0.125f;
    out[6] = 0.0f;
    out[7] = 0.0f;
    out[0] = cosine * 0.25f;
    out[3] = cosine * 0.25f;
    out[1] = sine * 0.25f;
    out[2] = sine * -0.25f;
    out[4] = sine * 0.125f + half + 0.5f;
    out[5] = sine * -0.125f + half + 0.5f;
}

// 0x823A0B98
int32_t World_GetWaterHeight(GameWorld* world, const float* point, float* height,
                                         LevelWaterHit* hit)
{
    return world->water && LevelWater_GetHeight(world->water, point, height, hit, 0) ? 1 : 0;
}

// 0x821E6B70
int32_t FxFog_Render(GameWorld* world, int32_t viewport, D3DTexture* texture,
                                         D3DTexture* texture2)
{
    FxFog* const fog = world->fog;
    if (!fog)
        return 0;
    const EnvironmentConstants& env = g_environmentConstants;
    const float fogStart = env.fogAmount;
    const float waterFog = env.waterFogValues[2];
    if (fogStart == 0.0f && waterFog == 0.0f)
        return 0;

    const int32_t underwater = world->environment->isUnderwater[viewport];
    const int32_t tinted = world->environment->usesOtherWaterColor[viewport];
    const ViewportView& slot = g_viewportViews[viewport];
    const Matrix44& view = slot.isActive ? slot.view : g_viewMatrix;
    const Matrix44& projection = slot.isActive ? slot.projection : g_projectionMatrix;
    bool surface = false;
    if (!underwater)
    {
        const Vec4 eye = EyeFromView(view);
        const Vec4 ahead{eye.x + view.r[0].z * -2.0f, eye.y + view.r[1].z * -2.0f, eye.z + view.r[2].z * -2.0f, 0.0f};
        float eyeHeight = 0.0f;
        const bool eyeWater = world->water && LevelWater_GetHeight(world->water, &eye.x, &eyeHeight, nullptr, 0);
        float aheadHeight = 0.0f;
        Vec4 down{};
        Vec4 current{};
        LevelWaterHit hit{};
        const int32_t aheadWater = World_GetWaterAt(world, &ahead, &aheadHeight, &down, &current, &hit);
        if (eyeWater && aheadWater && !(eye.y - eyeHeight >= 1.0f))
        {
            // At the surface: the water and air fogs together, with the water's colour.
            D3DDevice* const device = g_device;
            PutConstant(device->pixelConstant224, hit.waterKind == 1 || tinted ? env.otherWaterFogColor : env.waterFogColor);
            device->dirtyPixelConstants |= 0x80;
            PutConstant(device->pixelConstant225, Vec4{waterFog, 0.0f, env.desaturation, 0.0f});
            device->dirtyPixelConstants |= 0x80;
            PutConstant(device->pixelConstant226, FxFog_GetWaterFogFactors());
            device->dirtyPixelConstants |= 0x80;
            PutConstant(device->pixelConstant227, env.fogColor);
            device->dirtyPixelConstants |= 0x80;
            PutConstant(device->pixelConstant228, Vec4{fogStart, 0.0f, env.desaturation, 0.0f});
            device->dirtyPixelConstants |= 0x40;
            PutConstant(device->pixelConstant229, Fog_GetDepthFactors());
            device->dirtyPixelConstants |= 0x40;
            float rotation[8];
            FxFog_GetRippleRotation(fog->time, rotation);
            D3DDevice_SetPixelShaderConstantF(g_device, 192, rotation, 2, 0x8000);
            SetViewConstants(view, projection, fog->time, eyeHeight, eye);
            const float swell = hit.body ? hit.body->sheet->swellHeight * kThird : 0.0f;
            const float level = eyeHeight >= aheadHeight ? aheadHeight - swell : eyeHeight - swell;
            PutConstant(g_device->pixelConstant200, Vec4{env.waterEffectColor.x, env.waterEffectColor.y, env.waterEffectColor.z, level});
            g_device->dirtyPixelConstants |= 0x2000;
            BindWaterTextures(fog);
            surface = true;
        }
        else
        {
            D3DDevice* const device = g_device;
            PutConstant(device->pixelConstant226, Fog_GetDepthFactors());
            device->dirtyPixelConstants |= 0x80;
            PutConstant(device->pixelConstant224, env.fogColor);
            device->dirtyPixelConstants |= 0x80;
            PutConstant(device->pixelConstant225, Vec4{fogStart, 0.0f, env.desaturation, 0.0f});
            device->dirtyPixelConstants |= 0x80;
        }
    }
    else
    {
        D3DDevice* const device = g_device;
        PutConstant(device->pixelConstant224, tinted ? env.otherWaterFogColor : env.waterFogColor);
        device->dirtyPixelConstants |= 0x80;
        PutConstant(device->pixelConstant225, Vec4{waterFog, 0.0f, env.desaturation, 0.0f});
        device->dirtyPixelConstants |= 0x80;
        PutConstant(device->pixelConstant226, FxFog_GetWaterFogFactors());
        device->dirtyPixelConstants |= 0x80;
        float rotation[8];
        FxFog_GetRippleRotation(fog->time, rotation);
        D3DDevice_SetPixelShaderConstantF(g_device, 192, rotation, 2, 0x8000);
        const Vec4 eye = EyeFromView(view);
        float height = 0.0f;
        if (!World_GetWaterHeight(world, &eye.x, &height, nullptr))
            height = 999999.0f;
        SetViewConstants(view, projection, fog->time, height, eye);
        PutConstant(g_device->pixelConstant200, env.waterEffectColor);
        g_device->dirtyPixelConstants |= 0x2000;
        BindWaterTextures(fog);
    }

    D3DDevice* const device = g_device;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(g_device, fog->vertexShader);
    D3DPixelShader* shader = fog->desaturateShader;
    if (underwater)
        shader = fog->waterEffectsShader;
    else if (surface)
        shader = fog->waterTransitionShader;
    else if (fog->skyMarksStencil)
        shader = fog->desaturateStencilShader;
    D3DDevice_SetPixelShader(g_device, shader);
    D3DDevice_SetTexture(g_device, 0, texture2, kSampler0);
    D3DTexture depthView;
    Render_GetDepthTextureAsColour(&depthView);
    D3DDevice_SetTexture(g_device, 1, &depthView, kSampler1);
    SetFetchField(g_device, 1, 10, 2);
    SetFetchField(g_device, 1, 13, 2);
    SetFetchField(g_device, 1, 16, 2);
    SetFetchField(g_device, 0, 10, 2);
    SetFetchField(g_device, 0, 13, 2);
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x20800;
    device->depthStencil |= 0x70;
    device->dirtyStates |= 0x20800;
    device->depthStencil |= 4;
    device->dirtyStates |= 0x800;
    device->halfPixelOffset &= ~1u;
    device->dirtyMiscStates |= 1ull << 35;
    D3DDevice_SetAlphaBlendEnable(g_device, 0);
    D3DDevice_SetTexture(g_device, 2, texture, kSampler2);
    SetFetchField(g_device, 2, 10, 2);
    SetFetchField(g_device, 2, 13, 2);
    D3DDevice_SetSamplerMinFilter(g_device, 2, 0);
    D3DDevice_SetSamplerMagFilter(g_device, 2, 0);

    // The viewport's part of the scene texture: across the full width when the split is stacked, else the full height.
    D3DViewport port;
    D3DDevice_GetViewport(g_device, &port);
    D3DSurfaceDesc desc;
    D3DTexture_GetLevelDesc(texture, 0, &desc);
    g_wantsStackedSplit = 1;
    float u0;
    float topV;
    float u1;
    float bottomV;
    if (g_splitIsStacked)
    {
        const float inverse = 1.0f / static_cast<float>(desc.height);
        u0 = 0.0f;
        u1 = 1.0f;
        topV = static_cast<float>(port.y) * inverse;
        bottomV = static_cast<float>(port.y + port.height) * inverse;
    }
    else
    {
        const float inverse = 1.0f / static_cast<float>(desc.width);
        topV = 0.0f;
        bottomV = 1.0f;
        u1 = static_cast<float>(port.x + port.width) * inverse;
        u0 = static_cast<float>(port.x) * inverse;
    }
    g_fogTriangle[2][2] = u0;
    g_fogTriangle[1][3] = topV;
    g_fogTriangle[0][3] = topV;
    g_fogTriangle[1][2] = u1;
    g_fogTriangle[2][3] = bottomV;
    g_fogTriangle[0][2] = u0;
    const float width = static_cast<float>(desc.width);
    const float height = static_cast<float>(desc.height);
    const float texelU = 1.0f / width;
    const float texelV = 1.0f / height;
    PutConstant(device->pixelConstant199, Vec4{u0, topV, u1 - texelU * 1.5f, bottomV - texelV * 1.5f});
    device->dirtyPixelConstants |= 0x4000;
    PutConstant(device->pixelConstant201, Vec4{(g_fogTriangle[1][2] - g_fogTriangle[0][2]) / width,
                                      (g_fogTriangle[2][3] - g_fogTriangle[0][3]) / height, texelU * g_fogTriangle[0][2],
                                      texelV * g_fogTriangle[0][3]});
    device->dirtyPixelConstants |= 0x2000;
    D3DDevice_DrawVerticesUP(g_device, kRectList, 3, g_fogTriangle, 16);
    D3DDevice_SetTexture(g_device, 0, nullptr, kSampler0);
    D3DDevice_SetTexture(g_device, 1, nullptr, kSampler1);
    D3DDevice_SetTexture(g_device, 2, nullptr, kSampler2);
    D3DDevice_SetTexture(g_device, 3, nullptr, kSampler3);
    D3DDevice_SetTexture(g_device, 4, nullptr, kSampler4);
    device->depthStencil = (device->depthStencil & ~0x70u) | 0x60u;
    device->dirtyStates |= 0x20800;
    D3DDevice_SetShaderGPRAllocation(g_device, 0, 32, 0x60);
    fog->time = world->clock.time;
    return 1;
}
