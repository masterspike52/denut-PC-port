#include "game/hud_draw.h"

#include <cmath>

#include "core/array.h"
#include "core/block_pool.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/anim_events.h"
#include "game/asset_handlers.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/global_shaders.h"
#include "game/hud_indicators.h"
#include "game/info_point_display.h"
#include "game/level_shapes.h"
#include "game/post_process.h"
#include "game/profiles.h"
#include "game/screen_effects.h"
#include "game/session.h"
#include "game/worlds.h"
#include "libraries/d3d.h"

// FLOAT2 position, COLOR, FLOAT2 texcoord: g_position2ColourTextureDecl's layout.
struct ColorVertex
{
    float x;
    float y;
    uint32_t color;
    float u;
    float v;
};

namespace
{
constexpr float kPi = 3.1415927f;
constexpr float kTwoPi = 6.2831855f;
constexpr uint32_t kGaugeFormat = 0x18280186; // the pulse's render target and textures
constexpr int32_t kVehicleType = 267;

// FLOAT2 position, then four FLOAT2 texcoords: g_position2TextureX4Decl's layout.
struct LiquidVertex
{
    float x;
    float y;
    float uv[4][2];
};

// What the arrows' vertex shader reads: a corner and its texcoord.
struct ArrowVertex
{
    float x;
    float y;
    float u;
    float v;
};

// The arrow off screen, centred (unk_82D8C7F8).
constexpr ArrowVertex kArrowOffScreen[4] = {
    {-0.1f, 0.1f, 0.0f, 0.0f}, {0.1f, 0.1f, 1.0f, 0.0f}, {0.1f, -0.1f, 1.0f, 1.0f}, {-0.1f, -0.1f, 0.0f, 1.0f}};
// The arrow on screen hanging below the point (unk_82D8C838), for types without their own texture.
constexpr ArrowVertex kArrowBelow[4] = {
    {-0.1f, 0.0f, 0.0f, 0.0f}, {0.1f, 0.0f, 1.0f, 0.0f}, {0.1f, -0.2f, 1.0f, 1.0f}, {-0.1f, -0.2f, 0.0f, 1.0f}};
// Standing above the point (unk_82D8C878).
constexpr ArrowVertex kArrowAbove[4] = {
    {-0.1f, 0.2f, 0.0f, 0.0f}, {0.1f, 0.2f, 1.0f, 0.0f}, {0.1f, 0.0f, 1.0f, 1.0f}, {-0.1f, 0.0f, 0.0f, 1.0f}};

// objMsgId_Banjo_Vehicle_CheckInContainer, 20 bytes on the Xbox.
struct CheckInContainerMessage : WorldMessage
{
    void* body;        // 0x04, the body asked about
    Object* object;    // 0x08, or the object
    int32_t objectTag; // 0x0C, or the object tag
    int32_t isInside;  // 0x10, set when it's inside
};

// objMsgId_Avatar_GetDrawIndicator, 36 bytes on the Xbox.
struct DrawIndicatorMessage : WorldMessage
{
    int32_t usesMiddle;         // set by the asker
    int32_t showsHealth;   // 0x08, the type's
    int32_t indicatorType; // 0x0C, the type
    Vec4 position;         // 0x10, where the arrow points
    int32_t drawsArrow;    // 0x20, 1 unless the object hides its arrow
};

// objMsgId_Object_GetPosition, 32 bytes on the Xbox.
struct PositionMessage : WorldMessage
{
    int32_t wantsMiddle; // set by the asker
    uint8_t unk08[8];
    Vec4 position; // 0x10, the position
};

void Send(void* object, void* message)
{
    static_cast<WorldEntityObject*>(object)->HandleMessage(message);
}

uint64_t SamplerBit(uint32_t sampler)
{
    return (1ull << 63) >> (sampler + 32);
}

// What's left of value above the whole number it rounds down to, the Xbox's way.
float Fraction(float value)
{
    constexpr double kJustUnderHalf = 0.49999999; // dbl_82109918
    const float whole = static_cast<float>(std::nearbyint(static_cast<double>(value) - kJustUnderHalf));
    return static_cast<float>(static_cast<double>(value) - whole);
}

// The XMLoadColor of a 0xRRGGBBAA colour.
Vec4 LoadColor(uint32_t color)
{
    return {static_cast<float>(color >> 24) / 255.0f, static_cast<float>((color >> 16) & 0xFF) / 255.0f,
            static_cast<float>((color >> 8) & 0xFF) / 255.0f, static_cast<float>(color & 0xFF) / 255.0f};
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

void DisableDepthTest(D3DDevice* device)
{
    device->depthEnabled = 0;
    device->depthStencil &= ~2u;
    device->dirtyStates |= 0x20800;
}

void SetDeclaration(D3DDevice* device, D3DVertexDeclaration* declaration)
{
    device->vertexDeclaration = declaration;
    device->dirtyStates |= 0x80000;
}

void SetViewport(D3DDevice* device, uint32_t x, uint32_t y, uint32_t width, uint32_t height, float minZ, float maxZ)
{
    const D3DViewport viewport{x, y, width, height, minZ, maxZ};
    D3DDevice_SetViewport(device, &viewport);
}

// The states the HUD draws change and put back.
struct SavedStates
{
    uint32_t bits0;
    uint32_t bits8;
    uint32_t cullMode;
    uint32_t blendEnable;
    uint32_t depthWrite;
};

SavedStates SaveStates(const D3DDevice* device)
{
    return {device->blendModes & 0x1F, (device->blendModes >> 8) & 0x1F, device->rasterMode & 7, device->blendEnable >> 31,
            (device->depthStencil >> 2) & 1};
}

// The shaders and declaration, held while something else is bound.
struct SavedShaders
{
    void* vertexShader;
    void* pixelShader;
    D3DVertexDeclaration* declaration;
};

SavedShaders SaveShaders(const D3DDevice* device)
{
    const SavedShaders saved{device->vertexShader, device->pixelShader, device->vertexDeclaration};
    if (saved.vertexShader)
        D3DResource_AddRef(saved.vertexShader);
    if (saved.pixelShader)
        D3DResource_AddRef(saved.pixelShader);
    if (saved.declaration)
        D3DResource_AddRef(saved.declaration);
    return saved;
}

void RestoreShaders(D3DDevice* device, const SavedShaders& saved)
{
    D3DDevice_SetVertexShader(device, static_cast<D3DVertexShader*>(saved.vertexShader));
    D3DDevice_SetPixelShader(device, static_cast<D3DPixelShader*>(saved.pixelShader));
    SetDeclaration(device, saved.declaration);
    if (saved.vertexShader)
        D3DResource_Release(saved.vertexShader);
    if (saved.pixelShader)
        D3DResource_Release(saved.pixelShader);
    if (saved.declaration)
        D3DResource_Release(saved.declaration);
}

const TextureRecord* AsTexture(const void* asset)
{
    return static_cast<const TextureRecord*>(asset);
}
} // namespace

// 0x821C3C90
void HudIndicators_DrawViewport(void* worldPointer, uint32_t, uint32_t slot)
{
    auto* const world = static_cast<GameWorld*>(worldPointer);
    WorldLevel* const level = world->level;
    LevelDisplay* const display = level->display;
    ObjectHealthBadges_Draw(display->healthBadges, static_cast<int32_t>(slot), world->clock.time);

    const CrosshairCursor& cursor = display->cursors[slot];
    if (cursor.isShown)
        Render_DrawTextureScaledAt(cursor.x, cursor.y, 1.0f, display->crosshairTexture);

    HudIndicators* const indicators = &level->indicators;
    if (!indicators->isShown)
        return;
    Array* const sets = indicators->sets;
    auto** const end = reinterpret_cast<HudIndicatorSet**>(sets->end);
    for (auto** it = reinterpret_cast<HudIndicatorSet**>(sets->begin); it < end; ++it)
        HudIndicators_DrawSet(world, indicators, *it, slot);
}

// 0x821C3D38. Nothing draws during a cutscene or while the front dialog uses its own camera.
void HudIndicators_DrawSet(GameWorld* world, HudIndicators* indicators, HudIndicatorSet* set, uint32_t slot)
{
    if (world->cutscenePlayer->current)
        return;
    const RingQueue* const dialogs = world->level->dialogQueue->queue;
    if (dialogs)
    {
        const auto* const front = reinterpret_cast<const Dialog*>(RingQueue_Front(dialogs));
        if (front && front->usesCamera)
            return;
    }

    Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
    Entity* ride = nullptr;
    if (player && !player->isAI)
    {
        const uint32_t pad = static_cast<uint32_t>(player->padIndex);
        if (pad < 4)
        {
            if (Entity* const avatar = world->players[pad].entity)
                ride = avatar->ride;
        }
    }

    Array* const entries = set->entries[slot];
    if (!entries)
        return;
    auto* const begin = reinterpret_cast<HudIndicatorEntry*>(entries->begin);
    auto* const end = reinterpret_cast<HudIndicatorEntry*>(entries->end);
    switch (set->mode)
    {
    case 0: // every arrow, each icon by its range
        for (HudIndicatorEntry* entry = begin; entry < end; ++entry)
        {
            if (!entry->isHidden)
                HudIndicators_DrawArrow(world, indicators, entry, ride, slot);
            if (entry->icon && !entry->isHidden)
                HudIndicators_SetIconState(player, entry->icon, HudIndicatorEntry_IsIconInRange(entry, slot) != 0);
        }
        break;
    case 1: // the first only, its icon shown and the rest hidden
        if (begin == end)
            break;
        if (!begin->isHidden)
            HudIndicators_DrawArrow(world, indicators, begin, ride, slot);
        for (HudIndicatorEntry* entry = begin; entry < end; ++entry)
        {
            if (entry->icon)
                HudIndicators_SetIconState(player, entry->icon, entry == begin ? 1 : 0);
        }
        break;
    case 2: // the first's arrow, its icon shown, the second's at a quarter, the rest hidden
    {
        int32_t index = 0;
        for (HudIndicatorEntry* entry = begin; entry < end; ++entry, ++index)
        {
            if (index >= 2)
            {
                if (entry->icon)
                    HudIndicators_SetIconState(player, entry->icon, 0);
                continue;
            }
            if (index == 0 && !entry->isHidden)
                HudIndicators_DrawArrow(world, indicators, entry, ride, slot);
            if (entry->icon)
                HudIndicators_SetIconState(player, entry->icon, index ? 2 : 1);
        }
        break;
    }
    default:
        break;
    }
}

// 0x82512B98
int32_t HudIndicatorEntry_IsIconInRange(const HudIndicatorEntry* entry, uint32_t slot)
{
    const Camera* const camera = g_viewportCameras[slot];
    if (!camera)
        return 0;
    Vec4 position;
    if (entry->object)
    {
        PositionMessage message{};
        WorldMessage_Init(&message, kObjMsgObjectGetPosition);
        message.wantsMiddle = 1;
        Send(entry->object, &message);
        position = message.position;
    }
    else
    {
        position = entry->position;
    }
    const float dx = position.x - camera->position.x;
    const float dz = position.z - camera->position.z;
    return entry->iconRange == 0.0f || !(std::sqrt(dx * dx + dz * dz) > entry->iconRange);
}

// 0x82512C88. An object held in the ride's container gets no arrow; off screen the arrow turns to it and, without
// a texture of the type's own, bobs. The Xbox hands vertex constant 192's second half over uninitialised.
void HudIndicators_DrawArrow(GameWorld* world, HudIndicators* indicators,
                                       const HudIndicatorEntry* entry, Entity* ride, uint32_t slot)
{
    const HudIndicatorType& type = indicators->types[entry->type];
    const void* texture = type.arrowTexture;
    if (!texture)
    {
        if (!type.iconTexture)
            return;
        texture = indicators->defaultArrowTexture;
    }

    Vec4 position;
    if (entry->object)
    {
        if (ride && !type.showsHealth)
        {
            CheckInContainerMessage inside{};
            WorldMessage_Init(&inside, kObjMsgBanjoVehicleCheckInContainer);
            inside.object = entry->object;
            if (ride->containerCount)
                Send(ride, &inside);
            if (inside.isInside)
                return;
            for (Entity** it = ride->attached; it < ride->attachedEnd; ++it)
            {
                if (!(*it)->containerCount)
                    continue;
                Send(*it, &inside);
                if (inside.isInside)
                    return;
            }
        }
        DrawIndicatorMessage draw{};
        WorldMessage_Init(&draw, kObjMsgAvatarGetDrawIndicator);
        draw.usesMiddle = 1;
        draw.indicatorType = entry->type;
        draw.showsHealth = type.showsHealth;
        draw.drawsArrow = 1;
        Send(entry->object, &draw);
        if (!draw.drawsArrow)
            return;
        position = draw.position;
    }
    else
    {
        position = entry->position;
    }

    if (entry->arrowRange != 0.0f)
    {
        const Vec4& eye = g_currentCamera->position;
        const float dx = position.x - eye.x;
        const float dz = position.z - eye.z;
        if (std::sqrt(dx * dx + dz * dz) > entry->arrowRange)
            return;
    }

    // Into view space, as a point.
    const Matrix44& view = g_viewMatrix;
    float dir[4];
    dir[0] = position.x * view.r[0].x + position.y * view.r[1].x + position.z * view.r[2].x + view.r[3].x;
    dir[1] = position.x * view.r[0].y + position.y * view.r[1].y + position.z * view.r[2].y + view.r[3].y;
    dir[2] = position.x * view.r[0].z + position.y * view.r[1].z + position.z * view.r[2].z + view.r[3].z;
    dir[3] = position.x * view.r[0].w + position.y * view.r[1].w + position.z * view.r[2].w + view.r[3].w;

    D3DDevice* const device = g_device;
    const uint32_t viewportWidth = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[2]));
    const uint32_t viewportHeight = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[3]));
    const float width = static_cast<float>(viewportWidth) / Layout_PixelsPerUnit();
    const float height = static_cast<float>(viewportHeight) / Layout_PixelsPerUnit();
    const bool ownTexture = type.arrowTexture != nullptr;

    const float projectSize = (ownTexture ? indicators->ownArrowSize : indicators->onScreenArrowSize) * 0.2f;
    const bool split = CameraSystem_IsSplitScreen();
    float screen[4] = {};
    int32_t visible = 0;
    Viewport_ProjectToScreen(&position.x, screen, &visible, 1, static_cast<int32_t>(slot), 0.83f,
                             split ? 0.83f : 0.76f, projectSize, 1);
    const bool onScreen = visible != 0;
    const float time = world->clock.time;

    float angle;
    const ArrowVertex* vertices;
    float ndcX;
    float ndcY;
    if (onScreen)
    {
        angle = ownTexture ? 0.0f : kPi;
        vertices = ownTexture ? kArrowAbove : kArrowBelow;
        ndcX = screen[0] / width * 2.0f - 1.0f;
        ndcY = screen[1] / height * -2.0f + 1.0f;
    }
    else
    {
        const float squash = viewportHeight >= g_displaySettings.height ? 1.0f : 0.5f;
        dir[0] = height / width * squash * dir[0];
        dir[2] = 0.0f;
        const float inverse = 1.0f / std::sqrt(dir[0] * dir[0] + dir[1] * dir[1]);
        for (float& component : dir)
            component *= inverse;

        if (ownTexture)
        {
            angle = 0.0f;
        }
        else
        {
            const float lowered = dir[1] - -1.0f >= 0.0f ? dir[1] : -1.0f;
            const float cosine = lowered - 1.0f >= 0.0f ? 1.0f : lowered;
            angle = dir[0] > 0.0f ? Math_Acos(cosine) : -Math_Acos(cosine);
        }

        // Out to the square's edge: the larger of x outside [-1, 1] or else y.
        for (float& component : dir)
            component *= 1.4142135f;
        const float edgeComponent = dir[0] < -1.0f || dir[0] > 1.0f ? dir[0] : dir[1];
        const float toEdge = 1.0f / std::fabs(edgeComponent);
        for (float& component : dir)
            component *= toEdge;

        float top = split ? 0.83f : 0.76f;
        Viewport_ApplyAspect();
        float bottom = top;
        if (g_currentViewport.height < g_displaySettings.height)
        {
            // A half height viewport keeps its edge on the side away from the split.
            if (g_currentViewport.y)
            {
                bottom = 1.0f - (1.0f - top) * 2.0f;
            }
            else
            {
                bottom = top;
                top = 1.0f - (1.0f - top) * 2.0f;
            }
        }
        ndcX = dir[0] * 0.83f;
        ndcY = (dir[1] > 0.0f ? top : bottom) * dir[1];
        if (!ownTexture)
        {
            const float bob = std::fabs(Math_PolynomialSin(time * 5.0f));
            float sine;
            float cosine;
            Math_SinCos(angle, &sine, &cosine);
            ndcX -= sine * bob * 0.05f;
            ndcY -= cosine * bob * 0.05f;
        }
        vertices = kArrowOffScreen;
    }

    if (!texture)
        return;
    const SavedStates saved = SaveStates(device);
    const uint32_t savedColourWriteMask = device->colourWriteMask;

    float size = ownTexture ? indicators->ownArrowSize : onScreen ? indicators->onScreenArrowSize : indicators->offScreenArrowSize;
    if (split)
        size *= 0.6f;
    float constants[8] = {size, size, angle * 0.15915494f + 0.5f, width / height, ndcX, ndcY, 0.0f, 0.0f};
    D3DDevice_SetVertexShaderConstantF(device, 192, constants, 2, 0x8000);
    device->pixelConstant192[0] = time * 2.0f;
    device->pixelConstant192[1] = constants[1];
    device->pixelConstant192[2] = constants[2];
    device->pixelConstant192[3] = constants[3];
    device->dirtyPixelConstants |= 0x8000;

    D3DDevice_SetAlphaBlendEnable(device, 1);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    SetCullMode(device, 0);
    SetColourWriteEnable(device, 7);
    SetDepthWrite(device, 0);
    D3DDevice_SetSamplerMinFilter(device, 0, 1);
    D3DDevice_SetSamplerMagFilter(device, 0, 1);
    device->fetchConstants[0][3] = (device->fetchConstants[0][3] & ~0x01800000u) | (1u << 23);
    device->dirtyFetchConstants |= SamplerBit(0);
    SetDeclaration(device, nullptr);
    D3DDevice_SetVertexShader(device, indicators->arrowShader);
    D3DDevice_SetPixelShader(device, g_texturePixelShader);
    if (ownTexture)
        TextureRecord_BindFrame(AsTexture(texture), 0,
                           static_cast<uint8_t>(TextureAsset_GetFrameAt(static_cast<const TextureAsset*>(texture), time)));
    else
        TextureRecord_BindToSampler(AsTexture(texture), 0);
    D3DDevice_DrawVerticesUP(device, 13, 4, vertices, sizeof(ArrowVertex));

    if (!ownTexture && type.iconTexture)
    {
        D3DDevice_SetSrcBlend(device, 6);
        D3DDevice_SetDestBlend(device, 7);
        float iconScale = onScreen ? indicators->onScreenArrowSize / indicators->offScreenArrowSize : 1.0f;
        if (split)
            iconScale *= 0.6f;
        const float iconSize = indicators->iconSize * iconScale;
        constants[0] = iconSize;
        constants[1] = iconSize;
        constants[2] = 0.5f;
        float sine;
        float cosine;
        Math_SinCos(angle, &sine, &cosine);
        const float push = onScreen ? 2.8f : 0.6f;
        constants[4] = ndcX - indicators->iconOffset * sine * push;
        constants[5] = ndcY - indicators->iconOffset * cosine * push;
        const TextureRecord* const icon = AsTexture(type.iconTexture);
        if (type.showsHealth)
        {
            const int32_t x = static_cast<int32_t>(Math_Remap(constants[4], -1.0f, 1.0f, 0.0f, width));
            int32_t y = static_cast<int32_t>(Math_Remap(constants[5], -1.0f, 1.0f, height, 0.0f));
            const uint16_t iconWidth = TextureRecord_GetWidth(icon);
            const float shownWidth = indicators->iconSize * iconSize * 380.0f;
            if (onScreen)
                y = static_cast<int32_t>(static_cast<float>(y) - shownWidth * 0.32f);
            Render_DrawHealthIcon(static_cast<float>(x), static_cast<float>(y),
                                            shownWidth / static_cast<float>(iconWidth), 0xFF, entry->health, icon);
        }
        else
        {
            D3DDevice_SetVertexShaderConstantF(device, 192, constants, 2, 0x8000);
            TextureRecord_BindToSampler(icon, 0);
            D3DDevice_DrawVerticesUP(device, 13, 4, onScreen ? kArrowAbove : vertices, sizeof(ArrowVertex));
        }
    }

    SetDepthWrite(device, saved.depthWrite);
    SetColourWriteEnable(device, savedColourWriteMask);
    SetCullMode(device, saved.cullMode);
    D3DDevice_SetDestBlend(device, saved.bits8);
    D3DDevice_SetSrcBlend(device, saved.bits0);
    D3DDevice_SetAlphaBlendEnable(device, saved.blendEnable);
}

// 0x822677A8. A vehicle badge waits while its isFadedFirst is set.
void ObjectHealthBadges_Draw(ObjectHealthBadges* badges, int32_t viewport, float time)
{
    if (!badges->isShown)
        return;
    auto* const end = InlineArray_End<ObjectHealthBadge>(badges->badges);
    for (auto* badge = InlineArray_Begin<ObjectHealthBadge>(badges->badges); badge < end; ++badge)
    {
        const auto* const entity = reinterpret_cast<const Entity*>(badge->object);
        const bool ready = entity->type != kVehicleType || entity->isFadedFirst == 0;
        if (!badge->isOnScreen || badge->viewport != viewport || !ready)
            continue;
        if (badge->isGauge)
        {
            int32_t size = static_cast<int32_t>(badge->gaugeSize * badge->distanceScale);
            int32_t y = static_cast<int32_t>(badge->screenY);
            int32_t x = static_cast<int32_t>(badge->screenX);
            if (CameraSystem_IsSplitScreen())
            {
                x = static_cast<int32_t>(static_cast<float>(x) + static_cast<float>(size) * 0.15f);
                y = static_cast<int32_t>(static_cast<float>(y) + static_cast<float>(size) * 0.15f);
                size = static_cast<int32_t>(static_cast<float>(size) * 0.7f);
            }
            BanjoHealthIndicator_DrawGauge(
                x, y, size, static_cast<uint8_t>(static_cast<int64_t>(badge->alpha)), badge->health,
                AsTexture(badge->gaugeTextures[0]), AsTexture(badge->gaugeTextures[1]), AsTexture(badge->gaugeTextures[2]),
                AsTexture(badge->gaugeTextures[3]), AsTexture(badge->gaugeTextures[4]), static_cast<int32_t>(badge->pulses), time);
        }
        else
        {
            Render_DrawHealthIcon(badge->screenX, badge->screenY, badge->scale * badge->distanceScale,
                                            static_cast<int32_t>(badge->alpha), badge->health, badge->texture);
        }
    }
}

// 0x82556A50. The Xbox puts the depth surface back and releases it without checking it was set.
void Render_DrawHealthIcon(float x, float y, float scale, int32_t alpha, float health,
                                     const TextureRecord* texture)
{
    D3DDevice* const device = g_device;
    const SavedStates saved = SaveStates(device);
    const uint32_t savedColourWriteMask = device->colourWriteMask;
    SetSamplerAddressModes(device, 0, 2, 2);
    D3DDevice_SetSamplerMagFilter(device, 0, 1);
    D3DDevice_SetSamplerMinFilter(device, 0, 1);

    const float textureWidth = static_cast<float>(TextureRecord_GetWidth(texture));
    const float textureHeight = static_cast<float>(TextureRecord_GetHeight(texture));
    const float width = textureWidth * scale;
    const float height = textureHeight * scale;
    D3DViewport savedViewport;
    D3DDevice_GetViewport(device, &savedViewport);
    const float pixels = Layout_PixelsPerUnit();
    const int32_t left = static_cast<int32_t>((x - width * 0.5f) * pixels);
    const int32_t top = static_cast<int32_t>((y - height * 0.5f) * pixels);
    SetViewport(device, static_cast<uint32_t>(left < 0 ? 0 : left), static_cast<uint32_t>(top < 0 ? 0 : top),
                static_cast<uint32_t>(static_cast<int64_t>(width * pixels)),
                static_cast<uint32_t>(static_cast<int64_t>(height * pixels)), 1.0f, 0.0f);

    auto* const depth = static_cast<D3DSurface*>(device->depthStencilSurface);
    if (depth)
        D3DResource_AddRef(depth);
    D3DDevice_SetDepthStencilSurface(device, nullptr);

    const float rows[16] = {1.0f / textureWidth, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f / textureHeight, 0.0f, 0.0f,
                            0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    D3DDevice_SetVertexShaderConstantF(device, 0, rows, 4, 1ull << 63);
    for (float& component : device->pixelConstant0)
        component = 1.0f;
    device->dirtyPixelConstants |= 1ull << 63;

    TextureRecord_BindFrame(texture, 0, 0);
    D3DDevice_SetAlphaBlendEnable(device, 1);
    D3DDevice_SetSeparateAlphaBlendEnable(device, 0);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    SetCullMode(device, 0);
    SetColourWriteEnable(device, 7);
    SetDepthWrite(device, 0);
    DisableDepthTest(device);
    D3DDevice_SetClipPlaneEnable(device, 0);

    const SavedShaders shaders = SaveShaders(device);
    SetDeclaration(device, g_position2ColourTextureDecl);
    D3DDevice_SetVertexShader(device, g_vertexShaders[0]);
    D3DDevice_SetPixelShader(device, g_textureDiffusePixelShader);

    // The full part above the health's line, then the empty frame below it.
    const uint32_t color = (static_cast<uint32_t>(alpha) << 24) | 0xFFFFFF;
    const float line = (health - 0.5f) * textureHeight * scale * 2.0f;
    const float split = 1.0f - health;
    const ColorVertex full[4] = {{-width, height, color, 0.0f, 0.0f},
                                 {width, height, color, 1.0f, 0.0f},
                                 {width, line, color, 1.0f, split},
                                 {-width, line, color, 0.0f, split}};
    D3DDevice_DrawVerticesUP(device, 13, 4, full, sizeof(ColorVertex));
    const ColorVertex empty[4] = {{-width, line, color, 0.0f, split},
                                  {width, line, color, 1.0f, split},
                                  {width, -height, color, 1.0f, 1.0f},
                                  {-width, -height, color, 0.0f, 1.0f}};
    TextureRecord_BindFrame(texture, 0, 1);
    D3DDevice_DrawVerticesUP(device, 13, 4, empty, sizeof(ColorVertex));

    SetDepthWrite(device, saved.depthWrite);
    SetColourWriteEnable(device, savedColourWriteMask);
    SetCullMode(device, saved.cullMode);
    D3DDevice_SetDestBlend(device, saved.bits8);
    D3DDevice_SetSrcBlend(device, saved.bits0);
    D3DDevice_SetAlphaBlendEnable(device, saved.blendEnable);
    RestoreShaders(device, shaders);
    D3DDevice_SetTexture(device, 0, nullptr, SamplerBit(0));
    D3DDevice_SetDepthStencilSurface(device, depth);
    if (depth)
        D3DResource_Release(depth);
    D3DDevice_SetViewport(device, &savedViewport);
}

// 0x825570B8
void BanjoHealthIndicator_DrawGauge(int32_t x, int32_t y, int32_t size, uint8_t alpha, float health,
                                        const TextureRecord* under, const TextureRecord* over,
                                        const TextureRecord* liquid, const TextureRecord* liquid2,
                                        const TextureRecord* liquid3, int32_t pulse, float time)
{
    const auto toPixels = [](int32_t units) {
        return static_cast<int32_t>(static_cast<float>(units) * Layout_PixelsPerUnit());
    };
    x = toPixels(x);
    y = toPixels(y);
    size = toPixels(size);

    D3DDevice* const device = g_device;
    const SavedShaders shaders = SaveShaders(device);
    const SavedStates saved = SaveStates(device);
    D3DDevice_SetAlphaBlendEnable(device, 1);
    D3DDevice_SetSeparateAlphaBlendEnable(device, 0);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    SetCullMode(device, 0);
    DisableDepthTest(device);
    SetDepthWrite(device, 0);
    D3DDevice_SetSeparateAlphaBlendEnable(device, 1);
    D3DDevice_SetBlendOpAlpha(device, 4);
    D3DDevice_SetSrcBlendAlpha(device, 1);
    D3DDevice_SetDestBlendAlpha(device, 1);
    for (uint32_t sampler = 0; sampler < 2; ++sampler)
    {
        D3DDevice_SetSamplerMagFilter(device, sampler, 1);
        D3DDevice_SetSamplerMinFilter(device, sampler, 1);
    }
    SetSamplerAddressModes(device, 0, 2, 2);
    SetSamplerAddressModes(device, 1, 0, 0);
    SetSamplerAddressModes(device, 2, 0, 2);
    SetSamplerAddressModes(device, 3, 0, 0);

    // The unit square to clip space, y down.
    const float toClip[16] = {2.0f, 0.0f, 0.0f, -1.0f, 0.0f, -2.0f, 0.0f, 1.0f,
                              0.0f, 0.0f, -1.0f, -0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    D3DDevice_SetVertexShaderConstantF(device, 0, toClip, 4, 1ull << 63);
    D3DViewport savedViewport;
    D3DDevice_GetViewport(device, &savedViewport);
    SetViewport(device, static_cast<uint32_t>(x), static_cast<uint32_t>(y), static_cast<uint32_t>(size),
                static_cast<uint32_t>(size), 1.0f, 0.0f);

    float savedConstants[8];
    for (int i = 0; i < 4; ++i)
    {
        savedConstants[i] = device->pixelConstant0[i];
        savedConstants[4 + i] = device->pixelConstant1[i];
    }
    BanjoHealthIndicator_DrawTexturedQuad(under, alpha, nullptr, nullptr);
    BanjoHealthIndicator_DrawLiquid(under, liquid, liquid2, liquid3, alpha, health, time);
    BanjoHealthIndicator_DrawTexturedQuad(over, alpha, nullptr, nullptr);
    if (pulse)
    {
        // One beat every 0.7 seconds.
        const float phase =
            static_cast<float>(static_cast<double>(Fraction(time * 1.4285715f)) * static_cast<double>(0.7f));
        const float beat = (Math_PolynomialSin(phase * 1.4285715f * kTwoPi) + 1.0f) * 0.5f;
        BanjoHealthIndicator_DrawPulseGlow(over, x, y, size, beat, toClip);
    }
    D3DDevice_SetPixelShaderConstantF(device, 0, savedConstants, 2, 1ull << 63);

    SetDepthWrite(device, saved.depthWrite);
    SetCullMode(device, saved.cullMode);
    D3DDevice_SetDestBlend(device, saved.bits8);
    D3DDevice_SetSrcBlend(device, saved.bits0);
    D3DDevice_SetAlphaBlendEnable(device, saved.blendEnable);
    RestoreShaders(device, shaders);
    D3DDevice_SetViewport(device, &savedViewport);
}

// 0x82557628
void BanjoHealthIndicator_DrawTexturedQuad(const TextureRecord* texture, uint8_t alpha, const float* uvMin,
                                           const float* uvMax)
{
    D3DDevice* const device = g_device;
    SetDeclaration(device, g_position2ColourTextureDecl);
    D3DDevice_SetVertexShader(device, g_vertexShaders[0]);
    D3DDevice_SetPixelShader(device, g_textureDiffusePixelShader);
    if (texture)
        TextureRecord_BindToSampler(texture, 0);
    constexpr float kZero[2] = {0.0f, 0.0f};
    constexpr float kOne[2] = {1.0f, 1.0f};
    const float* const low = uvMin ? uvMin : kZero;
    const float* const high = uvMax ? uvMax : kOne;
    const uint32_t color = (static_cast<uint32_t>(alpha) << 24) | 0xFFFFFF;
    if (auto* const vertices = static_cast<ColorVertex*>(D3DDevice_BeginVertices(device, 6, 4, sizeof(ColorVertex))))
    {
        vertices[0] = {0.0f, 0.0f, color, low[0], high[1]};
        vertices[1] = {0.0f, 1.0f, color, low[0], low[1]};
        vertices[2] = {1.0f, 0.0f, color, high[0], high[1]};
        vertices[3] = {1.0f, 1.0f, color, high[0], low[1]};
        device->commandPosition = device->verticesEnd;
    }
}

// 0x825577E8. The liquid's colour runs from red when empty to yellow when full; its layers scroll with the time.
void BanjoHealthIndicator_DrawLiquid(const TextureRecord* mask, const TextureRecord* liquid,
                                      const TextureRecord* liquid2, const TextureRecord* liquid3, uint8_t alpha,
                                      float health, float time)
{
    D3DDevice* const device = g_device;
    SetDeclaration(device, g_position2TextureX4Decl);
    D3DDevice_SetVertexShader(device, g_textureX4VertexShader);
    D3DDevice_SetPixelShader(device, g_healthLiquidPixelShader);
    TextureRecord_BindToSampler(mask, 0);
    TextureRecord_BindToSampler(liquid, 1);
    TextureRecord_BindToSampler(liquid2, 2);
    TextureRecord_BindToSampler(liquid3, 3);

    const Vec4 color = LoadColor(ScreenEffects_LerpColor(0xFFFF00FF, 0xFF0000FF, health));
    device->pixelConstant0[0] = color.x;
    device->pixelConstant0[1] = color.y;
    device->pixelConstant0[2] = color.z;
    device->pixelConstant0[3] = static_cast<float>(alpha) * 0.0039215689f;
    device->dirtyPixelConstants |= 1ull << 63;

    // Each layer's offset loops over its own period: 1.9, 3 and 1.81 seconds.
    const auto loop = [time](float rate, float period) {
        return static_cast<float>(static_cast<double>(Fraction(time * rate)) * static_cast<double>(period)) * rate;
    };
    device->pixelConstant1[0] = loop(0.52631581f, 1.9f);
    device->pixelConstant1[1] = 0.0f;
    device->pixelConstant1[2] = 0.0f;
    device->pixelConstant1[3] = 0.0f;
    device->dirtyPixelConstants |= 1ull << 63;
    const float a = static_cast<float>(static_cast<double>(Fraction(time * 0.33333334f)) * 3.0) * 0.33333334f;
    const float b = loop(0.55248618f, 1.81f);

    auto* const vertices = static_cast<LiquidVertex*>(D3DDevice_BeginVertices(device, 6, 4, sizeof(LiquidVertex)));
    if (!vertices)
        return;
    const float surface = 1.0f - health;
    vertices[0] = {0.0f, surface, {{0.0f, surface}, {a, 0.0f}, {b + 1.0f, 0.0f}, {0.0f, 0.0f}}};
    vertices[1] = {1.0f, surface, {{1.0f, surface}, {a + 1.0f, 0.0f}, {b, 0.0f}, {1.0f, 0.0f}}};
    vertices[2] = {0.0f, 1.0f, {{0.0f, 1.0f}, {a, health}, {b + 1.0f, health}, {0.0f, health * 8.0f}}};
    vertices[3] = {1.0f, 1.0f, {{1.0f, 1.0f}, {a + 1.0f, health}, {b, health}, {1.0f, health * 8.0f}}};
    device->commandPosition = device->verticesEnd;
}

// 0x82557B48. Where the target was is put back and released, and the surface released, without null checks on
// the Xbox.
void BanjoHealthIndicator_DrawPulseGlow(const TextureRecord* texture, int32_t x, int32_t y, int32_t size,
                                               float pulse, const float* vertexConstants)
{
    D3DDevice* const device = g_device;
    const D3DSurfaceParameters parameters{0x600, 0, 0};
    D3DSurface* const surface = D3DDevice_CreateSurface(static_cast<uint32_t>(2 * size),
                                                        static_cast<uint32_t>(2 * size), kGaugeFormat, 0, &parameters);
    D3DSurface* const target = device->renderTarget;
    if (target)
        D3DResource_AddRef(target);
    auto* const depth = static_cast<D3DSurface*>(device->depthStencilSurface);
    if (depth)
        D3DResource_AddRef(depth);
    D3DDevice_SetRenderTarget(device, 0, surface);
    D3DDevice_SetDepthStencilSurface(device, nullptr);

    const int32_t half = size / 2;
    D3DTexture blurred{};
    PostProcess_LargeBufferTexture(&blurred, static_cast<uint32_t>(half), static_cast<uint32_t>(half), kGaugeFormat,
                                   0, nullptr);
    BanjoHealthIndicator_MakeGlowTexture(texture, pulse, size, &blurred);
    D3DDevice_SetRenderTarget(device, 0, target);
    D3DDevice_SetDepthStencilSurface(device, depth);
    if (target)
        D3DResource_Release(target);
    if (depth)
        D3DResource_Release(depth);
    if (surface)
        D3DResource_Release(surface);

    D3DDevice_SetTexture(device, 0, &blurred, SamplerBit(0));
    D3DViewport savedViewport;
    D3DDevice_GetViewport(device, &savedViewport);
    // Clipped to the screen's top left, cutting the texcoords to match.
    float uvMin[2] = {0.0f, 1.0f};
    float uvMax[2] = {1.0f, 0.0f};
    int32_t left = x - half;
    int32_t top = y - half;
    int32_t width = 2 * size;
    int32_t height = 2 * size;
    if (left < 0)
    {
        uvMin[0] = static_cast<float>(-left) / static_cast<float>(2 * size);
        width += left;
        left = 0;
    }
    if (top < 0)
    {
        uvMax[1] = static_cast<float>(-top) / static_cast<float>(2 * size);
        height += top;
        top = 0;
    }
    SetViewport(device, static_cast<uint32_t>(left), static_cast<uint32_t>(top), static_cast<uint32_t>(width),
                static_cast<uint32_t>(height), 1.0f, 0.0f);
    D3DDevice_SetVertexShaderConstantF(device, 0, vertexConstants, 4, 1ull << 63);
    D3DDevice_SetAlphaBlendEnable(device, 1);
    D3DDevice_SetSrcBlend(device, 1);
    D3DDevice_SetDestBlend(device, 1);
    DisableDepthTest(device);
    SetCullMode(device, 0);
    BanjoHealthIndicator_DrawTexturedQuad(nullptr, 0xFF, uvMin, uvMax);
    D3DDevice_SetTexture(device, 0, nullptr, SamplerBit(0));
    D3DDevice_SetViewport(device, &savedViewport);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
}

// 0x82557EA0
void BanjoHealthIndicator_MakeGlowTexture(const TextureRecord* texture, float pulse, int32_t size,
                                               D3DTexture* dest)
{
    D3DDevice* const device = g_device;
    D3DDevice_Clear(device, 0, nullptr, 0xF, 0, 1.0f, 0, false);
    D3DDevice_SetAlphaBlendEnable(device, 1);
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x200;
    device->dirtyStates |= 0x40000;

    D3DTexture full{};
    D3DTexture once{};
    PostProcess_LargeBufferTexture(&full, static_cast<uint32_t>(2 * size), static_cast<uint32_t>(2 * size),
                                   kGaugeFormat, 0, nullptr);
    PostProcess_LargeBufferTexture(&once, static_cast<uint32_t>(size), static_cast<uint32_t>(size), kGaugeFormat, 0,
                                   nullptr);
    TextureRecord_BindToSampler(texture, 0);
    const uint32_t color =
        (static_cast<uint32_t>(static_cast<uint8_t>(static_cast<int64_t>(pulse * 255.0f))) << 24) | 0xFFFFFF;
    if (auto* const vertices = static_cast<ColorVertex*>(D3DDevice_BeginVertices(device, 6, 4, sizeof(ColorVertex))))
    {
        vertices[0] = {0.25f, 0.25f, color, 0.0f, 1.0f};
        vertices[1] = {0.25f, 0.75f, color, 0.0f, 0.0f};
        vertices[2] = {0.75f, 0.25f, color, 1.0f, 1.0f};
        vertices[3] = {0.75f, 0.75f, color, 1.0f, 0.0f};
        device->commandPosition = device->verticesEnd;
    }
    D3DDevice_Resolve(device, 0, nullptr, &full, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);

    D3DViewport savedViewport;
    D3DDevice_GetViewport(device, &savedViewport);
    SetViewport(device, 0, 0, static_cast<uint32_t>(size), static_cast<uint32_t>(size), 1.0f, 0.0f);
    D3DDevice_SetAlphaBlendEnable(device, 0);
    D3DDevice_SetVertexShader(device, g_textureVertexShader);
    D3DDevice_SetPixelShader(device, g_gaussianBlurPixelShader);
    const float step = 1.0f / static_cast<float>(size);
    PostProcess_SetBox3x3Constants(device, step, step);
    D3DDevice_SetTexture(device, 0, &full, SamplerBit(0));
    Render_DrawFullscreenTriangleUnitUV(static_cast<uint32_t>(size), static_cast<uint32_t>(size), device);
    D3DDevice_Resolve(device, 0, nullptr, &once, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);

    D3DDevice_SetTexture(device, 0, &once, SamplerBit(0));
    const int32_t half = size / 2;
    const float halfStep = 1.0f / static_cast<float>(half);
    PostProcess_SetBox3x3Constants(device, halfStep, halfStep);
    SetViewport(device, 0, 0, static_cast<uint32_t>(half), static_cast<uint32_t>(half), 1.0f, 0.0f);
    Render_DrawFullscreenTriangleUnitUV(static_cast<uint32_t>(half), static_cast<uint32_t>(half), device);
    D3DDevice_Resolve(device, 0, nullptr, dest, nullptr, 0, 0, nullptr, 0.0f, 0, nullptr);
    D3DDevice_SetViewport(device, &savedViewport);
    D3DDevice_SetTexture(device, 0, nullptr, SamplerBit(0));
}

// 0x822EC770. The Xbox puts the depth surface back and releases it without checking it was set; the shaders it
// bound stay.
void Render_DrawTextureScaledAt(float x, float y, float scale, const TextureRecord* texture)
{
    D3DDevice* const device = g_device;
    const SavedStates saved = SaveStates(device);
    const uint32_t savedColourWriteMask = device->colourWriteMask;
    SetSamplerAddressModes(device, 0, 2, 2);
    D3DDevice_SetSamplerMagFilter(device, 0, 1);
    D3DDevice_SetSamplerMinFilter(device, 0, 1);

    x *= Layout_PixelsPerUnit();
    y *= Layout_PixelsPerUnit();
    scale *= Layout_PixelsPerUnit();
    const float width = static_cast<float>(TextureRecord_GetWidth(texture)) * scale;
    const float height = static_cast<float>(TextureRecord_GetHeight(texture)) * scale;
    SetViewport(device, static_cast<uint32_t>(static_cast<int64_t>(x - width * 0.5f)),
                static_cast<uint32_t>(static_cast<int64_t>(y - height * 0.5f)),
                static_cast<uint32_t>(static_cast<int32_t>(width)), static_cast<uint32_t>(static_cast<int32_t>(height)),
                1.0f, 0.0f);
    auto* const depth = static_cast<D3DSurface*>(device->depthStencilSurface);
    if (depth)
        D3DResource_AddRef(depth);
    D3DDevice_SetDepthStencilSurface(device, nullptr);

    constexpr float kIdentity[16] = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
                                     0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    D3DDevice_SetVertexShaderConstantF(device, 0, kIdentity, 4, 1ull << 63);
    for (float& component : device->pixelConstant0)
        component = 1.0f;
    device->dirtyPixelConstants |= 1ull << 63;
    D3DTexture* d3dTexture = nullptr;
    TextureResource_D3DTexture(reinterpret_cast<const TextureAsset*>(texture), &d3dTexture);
    D3DDevice_SetTexture(device, 0, d3dTexture, SamplerBit(0));

    D3DDevice_SetAlphaBlendEnable(device, 1);
    D3DDevice_SetSeparateAlphaBlendEnable(device, 0);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    SetCullMode(device, 0);
    SetColourWriteEnable(device, 7);
    SetDepthWrite(device, 0);
    DisableDepthTest(device);
    D3DDevice_SetClipPlaneEnable(device, 0);
    SetDeclaration(device, g_position2ColourTextureDecl);
    D3DDevice_SetVertexShader(device, g_vertexShaders[0]);
    D3DDevice_SetPixelShader(device, g_textureDiffusePixelShader);
    static const ColorVertex kQuad[4] = {{-1.0f, 1.0f, 0xFFFFFFFF, 0.0f, 0.0f},
                                         {1.0f, 1.0f, 0xFFFFFFFF, 1.0f, 0.0f},
                                         {1.0f, -1.0f, 0xFFFFFFFF, 1.0f, 1.0f},
                                         {-1.0f, -1.0f, 0xFFFFFFFF, 0.0f, 1.0f}};
    D3DDevice_DrawVerticesUP(device, 13, 4, kQuad, sizeof(ColorVertex));

    SetDepthWrite(device, saved.depthWrite);
    SetColourWriteEnable(device, savedColourWriteMask);
    SetCullMode(device, saved.cullMode);
    D3DDevice_SetDestBlend(device, saved.bits8);
    D3DDevice_SetSrcBlend(device, saved.bits0);
    D3DDevice_SetAlphaBlendEnable(device, saved.blendEnable);
    D3DDevice_SetTexture(device, 0, nullptr, SamplerBit(0));
    D3DDevice_SetDepthStencilSurface(device, depth);
    if (depth)
        D3DResource_Release(depth);
    SetViewport(device, 0, 0, g_displaySettings.width, g_displaySettings.height, 0.0f, 1.0f);
}

// 0x821FF250. The two halves of the dial's texture go through "statusdialcompose", whose vertex colour picks between
// them: full up to the needle, dim to the end of the band and nothing past it.
void StatusDial_ComposeTexture(StatusDial* dial)
{
    constexpr float kBandAngle = 1.2566371f; // a fifth of a turn
    constexpr int kMaxVertices = 60;         // 45 on the Xbox
    D3DDevice* const device = g_device;
    const SavedStates saved = SaveStates(device);
    const uint32_t savedColourWriteMask = device->colourWriteMask;
    SetSamplerAddressModes(device, 0, 2, 2);
    D3DDevice_SetSamplerMagFilter(device, 0, 1);
    D3DDevice_SetSamplerMinFilter(device, 0, 1);
    D3DViewport savedViewport;
    D3DDevice_GetViewport(device, &savedViewport);
    auto* const target = static_cast<D3DSurface*>(device->renderTarget);
    if (target)
        D3DResource_AddRef(target);
    auto* const depth = static_cast<D3DSurface*>(device->depthStencilSurface);
    if (depth)
        D3DResource_AddRef(depth);
    D3DDevice_SetRenderTarget(device, 0, dial->compositeSurface);
    D3DDevice_SetDepthStencilSurface(device, nullptr);

    const float rows[16] = {1.0f / dial->width, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f / dial->height, 0.0f, 0.0f,
                            0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    D3DDevice_Clear(device, 0, nullptr, 15, 0, 1.0f, 0, false);
    D3DDevice_SetVertexShaderConstantF(device, 0, rows, 4, 1ull << 63);

    D3DTexture* texture = nullptr;
    TextureResource_D3DTexture(dial->dialTexture, &texture);
    D3DDevice_SetTexture(device, 0, texture, SamplerBit(0));
    TextureResource_D3DTexture(dial->dialTexture, &texture);
    D3DDevice_SetTexture(device, 1, texture + 1, SamplerBit(1));

    ColorVertex vertices[kMaxVertices];
    ColorVertex* end = vertices;
    int32_t triangles = 0;
    float angle = dial->needle * kTwoPi - kPi;
    StatusDial_AddSliceTriangles(dial, &end, &triangles, 0xFFFFFFFF, -kPi, angle);
    if (dial->shadesToBandEnd)
    {
        const float bandEnd = static_cast<float>(dial->band + 1) * kBandAngle - kPi;
        StatusDial_AddSliceTriangles(dial, &end, &triangles, 0x60606060, angle, bandEnd);
        angle = bandEnd;
    }
    StatusDial_AddSliceTriangles(dial, &end, &triangles, 0, angle, kPi);

    D3DDevice_SetAlphaBlendEnable(device, 1);
    D3DDevice_SetSeparateAlphaBlendEnable(device, 0);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    SetCullMode(device, 0);
    SetColourWriteEnable(device, 15);
    SetDepthWrite(device, 0);
    DisableDepthTest(device);
    D3DDevice_SetClipPlaneEnable(device, 0);
    SetDeclaration(device, g_position2ColourTextureDecl);
    D3DDevice_SetVertexShader(device, g_vertexShaders[0]);
    D3DDevice_SetPixelShader(device, g_statusDialPixelShader);

    float brightness = 1.0f;
    if (dial->pulses)
    {
        const float phase = Fraction(dial->shownTime * 3.3333333f) * 0.3f * 3.3333333f;
        brightness = (Math_PolynomialSin(phase * kTwoPi) * 0.5f + 0.5f) * 3.0f + 1.0f;
    }
    for (float& component : device->pixelConstant0)
        component = brightness;
    device->dirtyPixelConstants |= 1ull << 63;
    D3DDevice_DrawVerticesUP(device, 4, static_cast<uint32_t>(3 * triangles), vertices, sizeof(ColorVertex));

    const D3DRect rect{0, 0, static_cast<int32_t>(dial->width), static_cast<int32_t>(dial->height)};
    D3DDevice_Resolve(device, 0, &rect, dial->compositeTexture, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);

    SetDepthWrite(device, saved.depthWrite);
    SetColourWriteEnable(device, savedColourWriteMask);
    SetCullMode(device, saved.cullMode);
    D3DDevice_SetDestBlend(device, saved.bits8);
    D3DDevice_SetSrcBlend(device, saved.bits0);
    D3DDevice_SetAlphaBlendEnable(device, saved.blendEnable);
    D3DDevice_SetTexture(device, 0, nullptr, SamplerBit(0));
    D3DDevice_SetTexture(device, 1, nullptr, SamplerBit(1));
    D3DDevice_SetRenderTarget(device, 0, target);
    D3DDevice_SetDepthStencilSurface(device, depth);
    if (target)
        D3DResource_Release(target);
    if (depth)
        D3DResource_Release(depth);
    D3DDevice_SetViewport(device, &savedViewport);
}

// 0x82200770. The slice's rim lies the dial's diagonal out, past the edges of its texture.
void StatusDial_AddSliceTriangles(const StatusDial* dial, ColorVertex** vertices, int32_t* triangles,
                                             uint32_t color, float from, float to)
{
    constexpr float kEighth = 0.7853982f;
    const auto rim = [dial, color](float angle) {
        const Vec4 point = Vector3_MoveAlongYaw(Vec4{0.0f, 0.0f, 0.0f, 0.0f}, angle, dial->diagonal);
        return ColorVertex{point.x, point.z, color, point.x / (dial->width * 2.0f) + 0.5f,
                           0.5f - point.z / (dial->height * 2.0f)};
    };
    ColorVertex* out = *vertices;
    ColorVertex last = rim(from);
    float angle = from;
    const auto addTriangle = [&](float next) {
        const ColorVertex vertex = rim(next);
        *out++ = {0.0f, 0.0f, color, 0.5f, 0.5f};
        *out++ = last;
        *out++ = vertex;
        last = vertex;
        angle = next;
        ++*triangles;
    };
    for (float next = from + kEighth - Fraction(from * 1.2732395f) * kEighth; to > next; next += kEighth)
        addTriangle(next);
    if (to - angle > 0.0f)
        addTriangle(to);
    *vertices = out;
}

// 0x82266CC0
void TextureRecord_BindFrame(const TextureRecord* texture, uint32_t sampler, uint32_t frame)
{
    if (texture->kind != 4)
    {
        TextureRecord_BindToSampler(texture, sampler);
        return;
    }
    const auto* const list = reinterpret_cast<const uint32_t*>(Caff_Pointer(texture->texture));
    D3DDevice_SetTexture(g_device, sampler, reinterpret_cast<D3DTexture*>(Caff_Pointer(list[frame])),
                         SamplerBit(sampler));
}
