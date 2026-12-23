#include <cstdint>
#include <string>

#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/math.h"
#include "game/app.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_world_of_sport.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/font_renderer.h"
#include "game/global_shaders.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/model_instance.h"
#include "game/post_process.h"
#include "libraries/d3d.h"

using namespace avatars_misc;

namespace
{
constexpr uint32_t kTextureFormat = 0x18280186;
constexpr uint32_t kTextureWidth = 512;
constexpr uint32_t kTextureHeight = 256;
constexpr uint32_t kGridWidth = 64;
constexpr uint32_t kGridHeight = 32;
constexpr uint32_t kClearAll = 0xF;

EntityWorldOfSportScoreboard* Scoreboard(Entity* entity)
{
    return static_cast<EntityWorldOfSportScoreboard*>(entity);
}

constexpr uint64_t SamplerBit(uint32_t sampler)
{
    return (1ull << 63) >> (sampler + 32);
}

uint32_t Truncate(float value)
{
    return static_cast<uint32_t>(static_cast<int64_t>(value));
}

// Sets the 3-bit fields at bits 10 and 13 of the sampler's fetch word 0 to 0.
void ClearFetchBits10And13(D3DDevice* device, uint32_t sampler)
{
    device->fetchConstants[sampler][0] &= ~0xFC00u;
    device->dirtyFetchConstants |= SamplerBit(sampler);
}

// Draws the characters that fit from the first one on, then scrolls the text on.
void DrawScrollingText(EntityWorldOfSportScoreboard* entity)
{
    constexpr uint32_t kMostCharacters = 64;
    constexpr float kRightEdge = 35.0f; // flt_82DA28A0
    constexpr float kTop = 0.1f;
    constexpr float kTextScale = 40.0f;
    constexpr float kScrollSpeed = 20.0f;
    void* const dc = g_app->deviceContext;
    GameFontRenderer* const renderer = UISystem_Get();
    GameFontChar characters[kMostCharacters];
    XuiCharMetrics metrics;
    uint32_t count = 0;
    int32_t next = entity->firstCharacter;
    float x = static_cast<float>(static_cast<int32_t>(entity->firstCharacterX * 2.0f)) * 0.5f;
    do
    {
        const char16_t character = entity->text[next];
        characters[count] = {character, 0, 0xFFFFFFFF, x, kTop};
        GameFontRenderer_GetCharMetrics(renderer, entity->font, character, &metrics);
        ++next;
        ++count;
        x += metrics.advance;
    } while (next < entity->characterCount && x <= kRightEdge && count < kMostCharacters);

    const D3DRect rect{0, 0, static_cast<int32_t>(kGridWidth), static_cast<int32_t>(kGridHeight)};
    const Matrix44 matrix = Matrix44_Scaling(kTextScale, kTextScale, 1.0f);
    GameFontRenderer_Unknown8(renderer, entity->font, characters, count, &rect, dc, &matrix);

    entity->firstCharacterX -= entity->frameTime * kScrollSpeed;
    GameFontRenderer_GetCharMetrics(renderer, entity->font, entity->text[entity->firstCharacter], &metrics);
    if (entity->firstCharacterX < -metrics.advance)
    {
        ++entity->firstCharacter;
        if (entity->firstCharacter < entity->characterCount)
        {
            entity->firstCharacterX += metrics.advance;
        }
        else
        {
            entity->firstCharacter = 0;
            entity->firstCharacterX = kRightEdge;
        }
    }
}
} // namespace

// 0x82436310
void EntityAvatarWorldOfSportScoreboard_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityWorldOfSportScoreboard);
    sizes->paramsSize = sizeof(EntityAvatarWorldOfSportScoreboardParams);
}

// 0x82436328
const ObjectClass* EntityAvatarWorldOfSportScoreboard_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarWorldOfSportScoreboard_GetSize;
        table.init = EntityAvatarWorldOfSportScoreboard_Init;
        table.destroy = EntityAvatarWorldOfSportScoreboard_Destroy;
        table.step = EntityAvatarWorldOfSportScoreboard_Slot5;
        return table;
    }();
    return &objectClass;
}

// 0x824363B0
int32_t EntityAvatarWorldOfSportScoreboard_Init(Object* object, const ObjCreateParams* createParams)
{
    EntityWorldOfSportScoreboard* const entity = Scoreboard(AsEntity(object));
    const auto* const params = static_cast<const EntityAvatarWorldOfSportScoreboardParams*>(createParams);
    if (entity->model)
    {
        entity->boardTexture =
            D3DDevice_CreateTexture(kTextureWidth, kTextureHeight, 1, 1, 0, kTextureFormat, 0, 3);
        Model(entity)->renderGraph->attachmentTexture = entity->boardTexture;
    }
    if (GameText_GetIngame("scoreboard", entity->text, kScoreboardTextLength, 0))
    {
        entity->characterCount = static_cast<int32_t>(std::char_traits<char16_t>::length(entity->text));
    }
    else
    {
        entity->text[0] = 0;
        entity->characterCount = 0;
    }
    entity->firstCharacterX = 0.0f;
    entity->lightTexture = static_cast<TextureRecord*>(Asset_Get(&params->lightTexture, 0));
    const XuiTypeface typeface{u"Common Arial", u"assetMan://aid_xuifont_common_arial", nullptr, 0.0f, nullptr};
    GameFontRenderer_CreateFont(UISystem_Get(), &typeface, 12.0f, 0, 0, &entity->font);
    return 1;
}

// 0x824364C8
void EntityAvatarWorldOfSportScoreboard_Destroy(Object* object)
{
    EntityWorldOfSportScoreboard* const entity = Scoreboard(AsEntity(object));
    if (entity->boardTexture)
        Resource_UnbindAndRelease(&entity->boardTexture);
    if (entity->lightTexture)
        Asset_Release(entity->lightTexture);
    GameFontRenderer_ReleaseFont(UISystem_Get(), entity->font);
}

// 0x82436530
void EntityAvatarWorldOfSportScoreboard_Slot5(Entity* entity, GameWorld* world)
{
    EntityAvatarWorldOfSportScoreboard_RenderTexture(Scoreboard(entity));
    avatar_Slot5(entity, world);
}

// 0x82436578. The text at a light to a texel, then the lights through it.
void EntityAvatarWorldOfSportScoreboard_RenderTexture(EntityWorldOfSportScoreboard* entity)
{
    constexpr uint32_t kTriangleList = 4;
    constexpr uint32_t kVertexStride = 24;
    D3DDevice* const device = g_device;
    const float* const old = device->viewport;
    const D3DViewport oldViewport{Truncate(old[0]), Truncate(old[1]), Truncate(old[2]),
                                  Truncate(old[3]), old[4],           old[5]};

    D3DTexture grid;
    PostProcess_LargeBufferTexture(&grid, kGridWidth, kGridHeight, kTextureFormat, 0, nullptr);
    D3DViewport viewport{0, 0, kGridWidth, kGridHeight, 1.0f, 0.0f};
    D3DDevice_SetViewport(device, &viewport);
    D3DDevice_Clear(device, 0, nullptr, kClearAll, 0, 1.0f, 0, false);
    D3DDevice_SetTexture(device, 0, nullptr, SamplerBit(0));
    D3DDevice_SetTexture(device, 1, nullptr, SamplerBit(1));
    if (entity->characterCount > 0)
        DrawScrollingText(entity);
    D3DDevice_Resolve(device, 0, nullptr, &grid, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);

    viewport.width = kTextureWidth;
    viewport.height = kTextureHeight;
    D3DDevice_SetViewport(device, &viewport);
    D3DDevice_Clear(device, 0, nullptr, kClearAll, 0, 1.0f, 0, false);
    device->vertexDeclaration = g_position2TextureX2Decl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, g_textureX2ScreenVertexShader);
    D3DDevice_SetPixelShader(device, g_scoreboardPixelShader);
    D3DDevice_SetTexture(device, 0, &grid, SamplerBit(0));
    Common_util_821EC7E8(entity->lightTexture, 1);
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    D3DDevice_SetStateBit31(device, 0);
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    device->depthEnabled = 0;
    device->depthStencil &= ~2u;
    device->dirtyStates |= 0x20800;
    ClearFetchBits10And13(device, 0);
    D3DDevice_SetSamplerMinFilter(device, 0, 0);
    D3DDevice_SetSamplerMagFilter(device, 0, 0);
    ClearFetchBits10And13(device, 1);
    if (auto* const vertices =
            static_cast<float(*)[6]>(D3DDevice_BeginVertices(device, kTriangleList, 3, kVertexStride)))
    {
        // Each a position, then the texture coordinates of the grid and of the light.
        constexpr float kVertices[3][6] = {
            {-1.0f, -1.0f, 0.0f, 2.0f, 0.0f, 0.0f},
            {3.0f, -1.0f, 2.0f, 2.0f, 128.0f, 0.0f},
            {-1.0f, 3.0f, 0.0f, 0.0f, 0.0f, 64.0f},
        };
        for (int32_t i = 0; i < 3; ++i)
        {
            for (int32_t j = 0; j < 6; ++j)
                vertices[i][j] = kVertices[i][j];
        }
        device->commandPosition = device->verticesEnd;
        D3DDevice_Resolve(device, 0, nullptr, entity->boardTexture, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);
    }
    D3DDevice_SetViewport(device, &oldViewport);
    D3DDevice_SetTexture(device, 0, nullptr, SamplerBit(0));
}
