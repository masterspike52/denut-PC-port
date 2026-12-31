#include "game/particle_render.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <iterator>

#include "core/sort.h"
#include "core/vector_constants.h"
#include "game/asset_handlers.h"
#include "game/billboards.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/engine.h"
#include "game/entity_math.h"
#include "game/global_shaders.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/vertex_word.h"
#include "game/world_effects.h"
#include "game/worlds.h"
#include "libraries/d3d.h"

ParticleDistance g_sortedParticles[512]; // 0x82DF0C90
int32_t g_drawingParticleArrows;         // 0x82DEB848

namespace
{
constexpr uint32_t kTriangleList = 4;
constexpr uint32_t kQuadList = 13;
constexpr uint64_t kSampler0 = 1ull << 31;
constexpr uint64_t kSampler1 = 1ull << 30;

// The emitter's states this file draws.
constexpr int32_t kStateSprites = 0;
constexpr int32_t kStateDualTexture = 1;
constexpr int32_t kStateSprites3d = 2;
constexpr int32_t kStateDualTexture3d = 3;
constexpr int32_t kStateDrawObject = 4;
constexpr int32_t kStateArrows = 6;
constexpr int32_t kStateModels = 7;

uint64_t SamplerBit(uint32_t sampler)
{
    return (1ull << 63) >> (sampler + 32);
}

// Sets the 3-bit fields at bits 10 and 13 of the sampler's fetch word 0, dirtying the sampler after each.
void SetSamplerAddressModes(D3DDevice* device, uint32_t sampler, uint32_t first, uint32_t second)
{
    uint32_t& fetch = device->fetchConstants[sampler][0];
    fetch = (fetch & ~0x1C00u) | ((first & 7) << 10);
    device->dirtyFetchConstants |= SamplerBit(sampler);
    fetch = (fetch & ~0xE000u) | ((second & 7) << 13);
    device->dirtyFetchConstants |= SamplerBit(sampler);
}

// Sets bits 23-24 of the sampler's fetch word 3 to 1.
void SetSamplerMipLinear(D3DDevice* device, uint32_t sampler)
{
    device->fetchConstants[sampler][3] = (device->fetchConstants[sampler][3] & ~0x01800000u) | 0x00800000u;
    device->dirtyFetchConstants |= SamplerBit(sampler);
}

// colourWriteMask, with colourWriteMasks's low 4 bits following it while renderTarget is set.
void SetColourWriteEnable(D3DDevice* device, uint32_t value)
{
    device->colourWriteMask = value;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | ((device->renderTarget ? value : 0u) & 0xF);
    device->dirtyStates |= 1ull << 37;
}

const Matrix44& ViewMatrix(int32_t viewport)
{
    const ViewportView& slot = g_viewportViews[viewport];
    return slot.isActive ? slot.view : g_viewMatrix;
}

const Matrix44& ProjectionMatrix(int32_t viewport)
{
    const ViewportView& slot = g_viewportViews[viewport];
    return slot.isActive ? slot.projection : g_projectionMatrix;
}

// The viewport's eye. Trap: without g_currentCamera the Xbox reads an uninitialised vector register; zero here.
Vec4 Eye(int32_t viewport)
{
    const ViewportView& slot = g_viewportViews[viewport];
    if (slot.isActive)
        return slot.eye;
    return g_currentCamera ? g_currentCamera->position : Vec4{0.0f, 0.0f, 0.0f, 0.0f};
}

float DistanceSq(const Vec4& a, const Vec4& b)
{
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

// XMLoadColor's (r, g, b, a) of the word as ARGB, turned one lane right: its bytes from the top, over 255.
Vec4 LoadColorTurned(uint32_t color)
{
    return {static_cast<float>(color >> 24) / 255.0f, static_cast<float>((color >> 16) & 0xFF) / 255.0f,
            static_cast<float>((color >> 8) & 0xFF) / 255.0f, static_cast<float>(color & 0xFF) / 255.0f};
}

// LoadColorTurned's inverse: each lane saturated, times 255 rounded to nearest even, x at the top.
uint32_t PackColorTurned(const Vec4& color)
{
    const auto byte = [](float value) {
        const float scaled = std::nearbyint(value * 255.0f);
        return static_cast<uint32_t>(std::clamp(scaled, 0.0f, 255.0f));
    };
    return (byte(color.x) << 24) | (byte(color.y) << 16) | (byte(color.z) << 8) | byte(color.w);
}

// IEEE half precision rounded to nearest even, as vpkd3d128's float16 pack gives it.
uint16_t FloatToHalf(float value)
{
    const uint32_t bits = std::bit_cast<uint32_t>(value);
    const uint32_t sign = (bits >> 16) & 0x8000u;
    const uint32_t biased = (bits >> 23) & 0xFFu;
    uint32_t mantissa = bits & 0x7FFFFFu;
    if (biased == 0xFFu)
        return static_cast<uint16_t>(sign | 0x7C00u | (mantissa ? 0x200u : 0u));
    const int32_t exponent = static_cast<int32_t>(biased) - 127 + 15;
    if (exponent >= 31)
        return static_cast<uint16_t>(sign | 0x7C00u);
    uint32_t shift = 13;
    uint32_t half = static_cast<uint32_t>(exponent) << 10;
    if (exponent <= 0)
    {
        if (exponent < -10)
            return static_cast<uint16_t>(sign);
        mantissa |= 0x800000u;
        shift = static_cast<uint32_t>(14 - exponent);
        half = 0;
    }
    half |= mantissa >> shift;
    const uint32_t rest = mantissa & ((1u << shift) - 1u);
    const uint32_t halfway = 1u << (shift - 1u);
    if (rest > halfway || (rest == halfway && (half & 1u)))
        ++half;
    return static_cast<uint16_t>(sign | half);
}

// A value in -1 to 1 as a 10-bit field, truncated.
uint32_t ToSigned10Bits(float value)
{
    return static_cast<uint32_t>(static_cast<int32_t>(value * 511.0f));
}

// The four corners of a sprite, each with its corner, axes, centre and colour.
void WriteSprite(ParticleSpriteVertex** cursor, float width, float height, const uint32_t* axes, const Vec4& centre,
                 uint16_t centreW, uint32_t color)
{
    const float corners[4][4] = {
        {-width, -height, 0.0f, 1.0f},
        {width, -height, 1.0f, 1.0f},
        {width, height, 1.0f, 0.0f},
        {-width, height, 0.0f, 0.0f},
    };
    ParticleSpriteVertex* const vertices = *cursor;
    for (int i = 0; i < 4; ++i)
    {
        ParticleSpriteVertex& vertex = vertices[i];
        vertex.corner[0] = VertexHalves(FloatToHalf(corners[i][0]), FloatToHalf(corners[i][1]));
        vertex.corner[1] = VertexHalves(FloatToHalf(corners[i][2]), FloatToHalf(corners[i][3]));
        vertex.axes[0] = axes[0];
        vertex.axes[1] = axes[1];
        vertex.axes[2] = axes[2];
        vertex.centre[0] = VertexHalves(FloatToHalf(centre.x), FloatToHalf(centre.y));
        vertex.centre[1] = VertexHalves(FloatToHalf(centre.z), centreW);
        vertex.colour = color;
    }
    *cursor = vertices + 4;
}

// A particle's size, width then height, from the emitter's scale and the oscillator under flag 1.
void ParticleSize(const ParticleEmitter* emitter, const Particle& particle, float* width, float* height)
{
    *width = emitter->scale * particle.radius;
    *height = emitter->aspectRatio * *width;
    if (particle.runningFlags & 1)
    {
        *width = particle.oscillator.values[0] * *width;
        *height = particle.oscillator.values[1] * *height;
    }
}

// A particle's angles, with the animated offsets under flag 2.
void ParticleAngles(const Particle& particle, float* angles)
{
    angles[0] = particle.angles[0];
    angles[1] = particle.angles[1];
    angles[2] = particle.angles[2];
    if (particle.runningFlags & 2)
    {
        angles[0] += particle.angleRangeX.current;
        angles[1] += particle.angleRangeY.current;
        angles[2] += particle.angleRangeZ.current;
    }
}

// Each animation frame's in-use particles, and the frames up to the last one used.
int32_t CountFrames(ParticleEmitter* emitter, uint8_t* counts)
{
    int32_t last = -1;
    const Particle* const particles = emitter->Particles();
    for (int32_t i = 0; i < emitter->capacity; ++i)
    {
        if (particles[i].nextFree != kParticleInUse)
            continue;
        const int32_t frame = static_cast<int32_t>(particles[i].frameRange.current);
        ++counts[frame];
        if (last < frame)
            last = frame;
    }
    return last + 1;
}

// The particle at index in draw order: from the sorted list under flag 0x400, else in place.
Particle* DrawnParticle(ParticleEmitter* emitter, int32_t index)
{
    return (emitter->flags & 0x400) ? g_sortedParticles[index].particle : &emitter->Particles()[index];
}

// The particle's matrix: scaled, turned by its angles as a normalized quaternion, then moved to the position. Trap:
// the Xbox picks the position's w through an uninitialised vector register; taken as zero, so w is the position's plus 1.
Matrix44 ParticleTransform(const Vec4& position, const Vec4& scale, const float* angles)
{
    const Matrix44 rotation = Matrix44_RotationQuaternion(Quat_Normalize(Quat_FromEuler(angles)));
    Matrix44 out = Matrix44_Multiply(Matrix44_Scaling(scale.x, scale.y, scale.z), rotation);
    out.r[3] = Vec4{position.x + out.r[3].x, position.y + out.r[3].y, position.z + out.r[3].z, position.w + out.r[3].w};
    return out;
}
} // namespace

// 0x82325260
int Sort_CompareFloatKeyDescending(const void* a, const void* b)
{
    const float first = static_cast<const ParticleDistance*>(a)->distanceSq;
    const float second = static_cast<const ParticleDistance*>(b)->distanceSq;
    return first < second ? 1 : -1;
}

// 0x823297E8
int ParticleEmitter_CompareDistance(const void* a, const void* b)
{
    const float first = static_cast<const ParticleDistance*>(a)->distanceSq;
    const float second = static_cast<const ParticleDistance*>(b)->distanceSq;
    return first - second >= 0.0f ? -1 : 1;
}

// 0x82248010
int32_t ParticleEmitterTable_Render(ParticleEmitterTable* table, GameWorld* world, int32_t viewport)
{
    int32_t drawn = 0;
    const Vec4 eye = Eye(viewport);
    int32_t count = 0;
    for (int32_t i = 0; i < table->count; ++i)
    {
        ParticleEmitter* const emitter = table->entries[i];
        if (!emitter)
            continue;
        ParticleEmitterDistance& entry = table->distances[count++];
        entry.emitter = emitter;
        entry.distance = DistanceSq(eye, emitter->position);
    }
    if (count > 1)
        Sort_Elements(table->distances, static_cast<size_t>(count), sizeof(ParticleEmitterDistance),
                      Sort_CompareFloatKeyDescending);
    for (int32_t i = 0; i < count; ++i)
        drawn += ParticleEmitter_Render(table->distances[i].emitter, world, viewport);
    Render_SetDepthMode(1, g_device);
    return drawn;
}

// 0x82325058. Draws the emitter if its box is in view and returns its particles in use.
int32_t ParticleEmitter_Render(ParticleEmitter* emitter, GameWorld* world, int32_t viewport)
{
    if (!Frustum_TestBox(&g_cameraFrustum, &emitter->boundsLow, &emitter->boundsHigh))
        return 0;
    emitter->awaitsDraw = 0;
    if (emitter->state == kStateDrawObject)
        return 0;

    int32_t inUse = 0;
    Particle* const particles = emitter->Particles();
    for (int32_t i = 0; i < emitter->capacity; ++i)
    {
        if (particles[i].nextFree == kParticleInUse)
            ++inUse;
    }
    if (inUse <= 0)
        return inUse;

    ParticleEmitter_SetRenderState(emitter, viewport);
    const uint32_t state = static_cast<uint32_t>(emitter->state);
    switch (state)
    {
    case kStateSprites:
    case kStateSprites3d:
        ParticleEmitter_RenderSprites(emitter, state == kStateSprites3d, viewport);
        break;
    case kStateDualTexture:
    case kStateDualTexture3d:
        ParticleEmitter_RenderDualTextureSprites(emitter, state == kStateDualTexture3d, viewport);
        break;
    default:
        for (int32_t i = 0; i < emitter->capacity; ++i)
        {
            Particle& particle = particles[i];
            if (particle.nextFree != kParticleInUse)
                continue;
            if (emitter->state == kStateArrows)
                Particle_RenderArrow(&particle);
            else if (emitter->state == kStateModels)
                Particle_RenderModel(&particle, world, viewport);
        }
        break;
    }

    if (static_cast<uint32_t>(emitter->state) < 4)
        D3DDevice_SetDestBlend(g_device, 7);
    else if (emitter->state == kStateArrows)
        g_drawingParticleArrows = 0;
    SetColourWriteEnable(g_device, 15);
    return inUse;
}

// 0x82324F58. Rebuilds the view, then sets the device up for the emitter's state.
void ParticleEmitter_SetRenderState(ParticleEmitter* emitter, int32_t viewport)
{
    Restart_Begin();
    Viewport_ApplyAspect();
    Restart_Finish();
    switch (static_cast<uint32_t>(emitter->state))
    {
    case kStateSprites:
    case kStateSprites3d:
        Sprites_SetRenderStates(emitter->flags & 0x200, 1, emitter->flags & 0x800, viewport);
        break;
    case kStateDualTexture:
    case kStateDualTexture3d:
        ParticleSprite_SetNormalMappedState(emitter->flags & 0x200, viewport);
        break;
    case kStateArrows:
        g_drawingParticleArrows = 1;
        Restart_Begin();
        Viewport_ApplyAspect();
        Restart_Finish();
        break;
    default:
        break;
    }
    Render_SetDepthMode(static_cast<int32_t>(emitter->depthMode), g_device);
    SetColourWriteEnable(g_device, 7);
}

// 0x82259630. The device state for "particlenormalmapped" sprites: two filtered samplers and the projection.
void ParticleSprite_SetNormalMappedState(int32_t additive, int32_t viewport)
{
    D3DDevice* device = g_device;
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    device = g_device;
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    D3DDevice_SetBlendOp(g_device, 0);
    D3DDevice_SetSrcBlend(g_device, 6);
    D3DDevice_SetDestBlend(g_device, 7);
    device = g_device;
    device->alphaReference = 5.0f / 255.0f; // flt_8210A24C
    device->dirtyStates |= 0x8000000;
    for (uint32_t sampler = 0; sampler < 2; ++sampler)
    {
        SetSamplerAddressModes(g_device, sampler, 2, 2);
        D3DDevice_SetSamplerMinFilter(g_device, sampler, 1);
        D3DDevice_SetSamplerMagFilter(g_device, sampler, 1);
        SetSamplerMipLinear(g_device, sampler);
    }
    if (additive)
        D3DDevice_SetDestBlend(g_device, 1);

    D3DDevice_SetVertexShader(g_device, g_particleNormalMapVertexShader);
    device = g_device;
    device->vertexDeclaration = g_halfPackedPositionColourDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetPixelShader(g_device, g_spriteNormalMapPixelShader);
    const Matrix44 constants = Matrix44_Transpose(ProjectionMatrix(viewport));
    D3DDevice_SetVertexShaderConstantF(g_device, 4, &constants.r[0].x, 4, 1ull << 62);
}

// 0x82329820. Lists the in-use particles in g_sortedParticles with their squared distance from the eye, nearest last,
// and returns how many. Trap: the Xbox sorts only when there are more than two.
int32_t ParticleEmitter_SortParticlesByDistance(ParticleEmitter* emitter, int32_t viewport)
{
    const Vec4 eye = Eye(viewport);
    int32_t count = 0;
    Particle* const particles = emitter->Particles();
    for (int32_t i = 0; i < emitter->capacity; ++i)
    {
        if (count >= static_cast<int32_t>(std::size(g_sortedParticles)))
            break;
        Particle& particle = particles[i];
        if (particle.nextFree != kParticleInUse)
            continue;
        g_sortedParticles[count].particle = &particle;
        g_sortedParticles[count].distanceSq = DistanceSq(eye, particle.position);
        ++count;
    }
    if (count > 2)
        Sort_Elements(g_sortedParticles, static_cast<size_t>(count), sizeof(ParticleDistance), ParticleEmitter_CompareDistance);
    return count;
}

// 0x82327EB0. Draws the particles as sprites, one quad list per animation frame; dual turns each by all three angles.
void ParticleEmitter_RenderSprites(ParticleEmitter* emitter, bool turnsAllAngles, int32_t viewport)
{
    D3DDevice* const device = g_device;
    uint8_t counts[32] = {};
    const int32_t frames = CountFrames(emitter, counts);
    const int32_t listed =
        (emitter->flags & 0x400) ? ParticleEmitter_SortParticlesByDistance(emitter, viewport) : emitter->capacity;

    if (emitter->flags & 0x800)
    {
        const Vec4& p = emitter->position;
        const Matrix44& m = ViewMatrix(viewport);
        device->vertexConstant0[0] = p.x * m.r[0].x + (p.y * m.r[1].x + (p.z * m.r[2].x + m.r[3].x));
        device->vertexConstant0[1] = p.x * m.r[0].y + (p.y * m.r[1].y + (p.z * m.r[2].y + m.r[3].y));
        device->vertexConstant0[2] = p.x * m.r[0].z + (p.y * m.r[1].z + (p.z * m.r[2].z + m.r[3].z));
        device->vertexConstant0[3] = p.x * m.r[0].w + (p.y * m.r[1].w + (p.z * m.r[2].w + m.r[3].w));
        device->dirtyVertexConstants |= 1ull << 63;
        TextureResource_BindToSampler(static_cast<const TextureAsset*>(emitter->secondTexture), 1, device);
    }

    const Vec4 ambient{g_environmentConstants.ambientColor.x + g_environmentConstants.lightColor.x, g_environmentConstants.ambientColor.y + g_environmentConstants.lightColor.y,
                       g_environmentConstants.ambientColor.z + g_environmentConstants.lightColor.z, g_environmentConstants.ambientColor.w + g_environmentConstants.lightColor.w};
    for (int32_t frame = 0; frame < frames; ++frame)
    {
        if (!counts[frame])
            continue;
        D3DTexture* first;
        TextureResource_D3DTexture(static_cast<const TextureAsset*>(emitter->texture), &first);
        D3DDevice_SetTexture(device, 0, first + frame, kSampler0);
        auto* cursor = static_cast<ParticleSpriteVertex*>(
            D3DDevice_BeginVertices(device, kQuadList, static_cast<uint32_t>(counts[frame]) * 4, 32));
        if (!cursor)
            continue;

        for (int32_t i = 0; i < listed; ++i)
        {
            const uint32_t flags = emitter->flags;
            Particle* const particle = DrawnParticle(emitter, i);
            if (particle->nextFree != kParticleInUse || static_cast<int32_t>(particle->frameRange.current) != frame)
                continue;

            float width;
            float height;
            ParticleSize(emitter, *particle, &width, &height);
            Vec4 color = LoadColorTurned(Color_PackFloat4ToU32(particle->colorFade.currentValues));
            if (flags & 0x100)
            {
                const Vec4& velocity = particle->velocity;
                const float length = std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y +
                                               velocity.z * velocity.z);
                if (length > 0.0f)
                {
                    const float inverse = 1.0f / length;
                    const Vec4 direction{velocity.x * inverse, velocity.y * inverse, velocity.z * inverse,
                                         velocity.w * inverse};
                    Particle_LightColour(&direction, particle, &color, &color, 0.4f); // flt_82100528
                }
                else
                {
                    color.x *= ambient.x;
                    color.y *= ambient.y;
                    color.z *= ambient.z;
                }
            }
            else if (!(flags & 0x20000))
            {
                color.x *= ambient.x;
                color.y *= ambient.y;
                color.z *= ambient.z;
            }
            const uint32_t rgba = PackColorTurned(color);
            float angles[3];
            ParticleAngles(*particle, angles);
            if (turnsAllAngles)
                ParticleSprite_WriteRotated(&cursor, &particle->position, width, height, angles, std::rotr(rgba, 8), viewport);
            else
                ParticleSprite_WriteBillboard(&cursor, &particle->position, width, height, angles[2], std::rotr(rgba, 8),
                                     (flags & 0x800) ? 1.0f / emitter->spatialSize : 0.0f, viewport);
        }
        device->commandPosition = device->verticesEnd;
    }
}

// 0x82328438. Draws the particles with their frame of both textures, normal mapped and unlit.
void ParticleEmitter_RenderDualTextureSprites(ParticleEmitter* emitter, bool turnsAllAngles, int32_t viewport)
{
    D3DDevice* const device = g_device;
    ParticleEmitter_SetLightingConstants(emitter, device, &ViewMatrix(viewport));
    uint8_t counts[32] = {};
    const int32_t frames = CountFrames(emitter, counts);
    const int32_t listed =
        (emitter->flags & 0x400) ? ParticleEmitter_SortParticlesByDistance(emitter, viewport) : emitter->capacity;

    for (int32_t frame = 0; frame < frames; ++frame)
    {
        if (!counts[frame])
            continue;
        D3DTexture* first;
        TextureResource_D3DTexture(static_cast<const TextureAsset*>(emitter->texture), &first);
        D3DDevice_SetTexture(device, 0, first + frame, kSampler0);
        TextureResource_D3DTexture(static_cast<const TextureAsset*>(emitter->secondTexture), &first);
        D3DDevice_SetTexture(device, 1, first + frame, kSampler1);
        auto* cursor = static_cast<ParticleSpriteVertex*>(
            D3DDevice_BeginVertices(device, kQuadList, static_cast<uint32_t>(counts[frame]) * 4, 32));
        if (!cursor)
            continue;

        for (int32_t i = 0; i < listed; ++i)
        {
            Particle* const particle = DrawnParticle(emitter, i);
            if (particle->nextFree != kParticleInUse || static_cast<int32_t>(particle->frameRange.current) != frame)
                continue;
            float width;
            float height;
            ParticleSize(emitter, *particle, &width, &height);
            float angles[3];
            ParticleAngles(*particle, angles);
            const uint32_t color = std::rotr(Color_PackFloat4ToU32(particle->colorFade.currentValues), 8);
            if (turnsAllAngles)
                ParticleSprite_WriteRotated(&cursor, &particle->position, width, height, angles, color, viewport);
            else
                ParticleSprite_WriteBillboard(&cursor, &particle->position, width, height, angles[2], color, 0.0f, viewport);
        }
        device->commandPosition = device->verticesEnd;
    }
}

// 0x823295C0. Pixel constants 1 to 5: the light's direction in view space, its colour, the ambient, a half vector
// between the flipped camera forward and the light, and the emitter's colour.
void ParticleEmitter_SetLightingConstants(const ParticleEmitter* emitter, D3DDevice* device, const Matrix44* view)
{
    const Matrix44& m = *view;
    const Vec4& light = g_environmentConstants.lightDirection;
    const Vec4 direction{light.x * m.r[0].x + (light.y * m.r[1].x + light.z * m.r[2].x),
                         light.x * m.r[0].y + (light.y * m.r[1].y + light.z * m.r[2].y),
                         light.x * m.r[0].z + (light.y * m.r[1].z + light.z * m.r[2].z),
                         light.x * m.r[0].w + (light.y * m.r[1].w + light.z * m.r[2].w)};
    const Vec4& colour = g_environmentConstants.lightColor;
    const Vec4& ambient = g_environmentConstants.ambientColor;
    const float constants[3][4] = {
        {direction.x, direction.y, direction.z, direction.w},
        {colour.x, colour.y, colour.z, colour.w},
        {ambient.x, ambient.y, ambient.z, ambient.w},
    };
    float* const targets[3] = {device->pixelConstant1, device->pixelConstant2, device->pixelConstant3};
    for (int i = 0; i < 3; ++i)
    {
        for (int j = 0; j < 4; ++j)
            targets[i][j] = constants[i][j];
        device->dirtyPixelConstants |= 1ull << 63;
    }

    const Vec4 half = Vec3_Normalize(Vec4{-g_cameraForward.x - direction.x, -g_cameraForward.y - direction.y,
                                          -g_cameraForward.z - direction.z, -g_cameraForward.w - direction.w});
    device->pixelConstant4[0] = half.x;
    device->pixelConstant4[1] = half.y;
    device->pixelConstant4[2] = half.z;
    device->pixelConstant4[3] = half.w;
    device->dirtyPixelConstants |= 1ull << 62;

    const Vec4 tint = LoadColorTurned(emitter->highlightColour);
    device->pixelConstant5[3] = emitter->highlightPower;
    device->pixelConstant5[0] = tint.x;
    device->pixelConstant5[1] = tint.y;
    device->pixelConstant5[2] = tint.z;
    device->dirtyPixelConstants |= 1ull << 62;
}

// 0x823535D0. Lights the colour: the light's colour by the wrapped facing of the normal, if any, plus the ambient.
void Particle_LightColour(const Vec4* normal, const Particle* particle, const Vec4* in, Vec4* out, float wrap)
{
    (void)particle;
    Vec4 light = g_environmentConstants.lightColor;
    if (normal)
    {
        const Vec4& direction = g_environmentConstants.lightDirection;
        const float facing =
            std::max(direction.x * normal->x + direction.y * normal->y + direction.z * normal->z, 0.0f);
        const float k = facing * (1.0f - wrap) + wrap;
        light.x *= k;
        light.y *= k;
        light.z *= k;
    }
    const Vec4& ambient = g_environmentConstants.ambientColor;
    light = Vec4{light.x + ambient.x, light.y + ambient.y, light.z + ambient.z, light.w + ambient.w};
    *out = Vec4{in->x * light.x, in->y * light.y, in->z * light.z, in->w};
}

// 0x822DDE98. A sprite facing the camera, turned by angle, its centre in view space with spatial as the fourth half.
void ParticleSprite_WriteBillboard(ParticleSpriteVertex** cursor, const Vec4* position, float width, float height, float angle,
                          uint32_t color, float spatial, int32_t viewport)
{
    float s;
    float c;
    Math_SinCos(angle, &s, &c);
    const uint32_t axes[3] = {ToSigned10Bits(c) - (ToSigned10Bits(s) << 10), ToSigned10Bits(s) - (ToSigned10Bits(-c) << 10), 0x1FF00000u};
    const Matrix44& m = ViewMatrix(viewport);
    const Vec4& p = *position;
    const Vec4 centre{m.r[0].x * p.x + m.r[1].x * p.y + m.r[2].x * p.z + m.r[3].x,
                      m.r[0].y * p.x + m.r[1].y * p.y + m.r[2].y * p.z + m.r[3].y,
                      m.r[0].z * p.x + m.r[1].z * p.y + m.r[2].z * p.z + m.r[3].z, 0.0f};
    WriteSprite(cursor, width, height, axes, centre, FloatToHalf(spatial), color);
}

// 0x822DEC78. A sprite turned by all three angles (pitch, yaw, roll) in view space. Traps: the Xbox leaves the centre's
// fourth half as uninitialised stack, zero here, and builds row 3 from an uninitialised register, taken as (0, 0, 0, 1).
void ParticleSprite_WriteRotated(ParticleSpriteVertex** cursor, const Vec4* position, float width, float height,
                          const float* angles, uint32_t color, int32_t viewport)
{
    float sp;
    float cp;
    float sy;
    float cy;
    float sr;
    float cr;
    Math_SinCos(angles[0], &sp, &cp);
    Math_SinCos(angles[1], &sy, &cy);
    Math_SinCos(angles[2], &sr, &cr);
    const Matrix44 rotation{{{cr * cy + sr * sp * sy, sr * cp, sr * sp * cy - cr * sy, 0.0f},
                             {cr * sp * sy - sr * cy, cr * cp, sr * sy + cr * sp * cy, 0.0f},
                             {cp * sy, -sp, cp * cy, 0.0f},
                             {0.0f, 0.0f, 0.0f, 1.0f}}};
    const Matrix44& view = ViewMatrix(viewport);
    const Matrix44 turned = Matrix44_Multiply(rotation, view);
    uint32_t axes[3];
    const float* const row0 = &turned.r[0].x;
    const float* const row1 = &turned.r[1].x;
    const float* const row2 = &turned.r[2].x;
    for (int j = 0; j < 3; ++j)
        axes[j] = ToSigned10Bits(row0[j]) - (((ToSigned10Bits(-row2[j]) << 10) + ToSigned10Bits(-row1[j])) << 10);
    const Vec4& p = *position;
    const Vec4 centre{p.x * view.r[0].x + p.y * view.r[1].x + p.z * view.r[2].x + view.r[3].x,
                      p.x * view.r[0].y + p.y * view.r[1].y + p.z * view.r[2].y + view.r[3].y,
                      p.x * view.r[0].z + p.y * view.r[1].z + p.z * view.r[2].z + view.r[3].z, 0.0f};
    WriteSprite(cursor, width, height, axes, centre, FloatToHalf(0.0f), color);
}

// 0x82328C48. A state 6 particle: a triangle at its position, faded out towards the tip.
void Particle_RenderArrow(Particle* particle)
{
    const ParticleEmitter* const emitter = particle->emitter;
    const uint32_t rgba = Color_PackFloat4ToU32(particle->colorFade.currentValues);
    float scale[2];
    scale[0] = scale[1] = emitter->scale * particle->radius;
    if (scale[0] == 0.0f)
        return;
    if (particle->runningFlags & 1)
    {
        scale[0] = particle->oscillator.values[0] * scale[0];
        scale[1] = particle->oscillator.values[1] * scale[1];
    }
    float angles[3];
    ParticleAngles(*particle, angles);
    if (emitter->state == kStateArrows)
        ParticleArrow_RenderAt(&particle->position, scale, angles, rgba, rgba & ~0xFFu);
}

// 0x82328D78. A state 7 particle: the emitter's model, tinted, scaled and turned at the particle's position.
void Particle_RenderModel(Particle* particle, GameWorld* world, int32_t viewport)
{
    ParticleEmitter* const emitter = particle->emitter;
    const float size = emitter->scale * particle->radius;
    Vec4 scale{size, size, size, 0.0f};
    if (size == 0.0f)
        return;
    if (particle->runningFlags & 1)
        scale = Vec4{particle->oscillator.values[0] * size, particle->oscillator.values[1] * size,
                     particle->oscillator.values[2] * size, 0.0f};
    float angles[3];
    ParticleAngles(*particle, angles);

    float tint[4];
    Color_UnpackArgb(Color_PackFloat4ToU32(particle->colorFade.currentValues), tint);
    ModelInstance_SetTintColor(emitter->model, tint);

    RenderFrameMessage message = {};
    message.drawContext = g_drawContexts[2];
    message.drawMode = 4;
    message.boneSlot = world->frameIndex;
    message.viewport = static_cast<uint32_t>(viewport);
    message.color = Vec4{kVecOne.x, kVecOne.y, kVecOne.z, kVecOne.w};
    RenderFrameMessage message2 = message;
    message2.drawMode = 8;

    const Matrix44 transform = ParticleTransform(particle->position, scale, angles);
    const Matrix44 context = g_drawContexts[2]->view;
    ModelObjectState_SelectLods(&particle->emitter->model->objectState, 0, &context, &transform, 10.0f, 16, 0); // flt_821089C0
    DrawContext_PrepareForMode(nullptr, g_drawContexts[2], 4);
    ModelInstance_Draw(particle->emitter->model, &message, &transform, 1, 0, viewport);
    ModelInstance_Draw(particle->emitter->model, &message2, &transform, 1, 0, viewport);
}

// 0x822DF4C0. The scale is (x, 1, y); a missing position or scale is zero and missing angles are none.
void ParticleArrow_RenderAt(const Vec4* position, const float* scale, const float* angles, uint32_t color,
                                 uint32_t color2)
{
    static constexpr float kNoAngles[3] = {0.0f, 0.0f, 0.0f}; // flt_82105ED0
    const Vec4 origin = position ? *position : Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    const Vec4 size = scale ? Vec4{scale[0], 1.0f, scale[1], 0.0f} : Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    ParticleArrow_RenderWithMatrix(color, color2, ParticleTransform(origin, size, angles ? angles : kNoAngles));
}

// 0x822DF3A8. A triangle pointing up y through "diffuse": its tip in color2, its base in color, both turned to ARGB.
void ParticleArrow_RenderWithMatrix(uint32_t color, uint32_t color2, Matrix44 matrix)
{
    struct Vertex
    {
        float x, y, z;
        uint32_t color;
    };
    const Vertex vertices[3] = {
        {0.0f, 1.5f, 0.0f, std::rotr(color2, 8)}, // flt_821080B4
        {1.0f, 0.0f, 0.0f, std::rotr(color, 8)},
        {-1.0f, 0.0f, 0.0f, std::rotr(color, 8)}, // flt_820FF2E8
    };
    D3DDevice* device = g_device;
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    device = g_device;
    device->vertexDeclaration = g_vertexDeclarations[9].declaration; // dword_82D9BA3C
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(g_device, g_vertexShaders[10]); // "diffuse"
    D3DDevice_SetPixelShader(g_device, g_pixelShaders[0]);    // "diffuse"
    Render_SetWorldViewProjection(&matrix);
    D3DDevice_DrawVerticesUP(g_device, kTriangleList, 3, vertices, sizeof(Vertex));
}

// 0x822DFB58. Vertex constants 0 to 3: the matrix, the view and the projection, transposed.
void Render_SetWorldViewProjection(const Matrix44* matrix)
{
    const Matrix44 view = matrix ? Matrix44_Multiply(*matrix, g_viewMatrix) : g_viewMatrix;
    const Matrix44 constants = Matrix44_Transpose(Matrix44_Multiply(view, g_projectionMatrix));
    D3DDevice_SetVertexShaderConstantF(g_device, 0, &constants.r[0].x, 4, 1ull << 63);
}
