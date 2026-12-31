#include "game/health_indicator.h"

#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/string_util.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/entity.h"
#include "game/hud_draw.h"
#include "game/ingame_scenes.h"
#include "game/loading_screen.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/transitions.h"
#include "game/world_clock.h"
#include "game/worlds.h"
#include "libraries/xui.h"

namespace
{
constexpr float kHalf = 0.5f;          // flt_82000B88
constexpr float kAlphaScale = 255.0f;  // flt_8210002C
constexpr int kBanjoHealthInDone = 3;
constexpr int kBanjoHealthOutDone = 6;

enum BanjoHealthState : int32_t
{
    kShowing = 0,
    kHiding = 1,
    kHidden = 2,
    kShown = 3,
};

enum BanjoHealthRequest : int32_t
{
    kRequestShow = 0,
    kRequestHide = 1,
    kRequestNone = 4,
};

// The table at 0x82D8B5C4: the gauge's named frames, found into BanjoHealthIndicator::frames.
const char16_t* const kBanjoHealthFrames[kBanjoHealthFrameCount] = {
    u"DoNothing",
    u"BanjoHealthIndicatorTransInStart",
    u"BanjoHealthIndicatorTransInEnd",
    u"BanjoHealthIndicatorTransInDone",
    u"BanjoHealthIndicatorTransOutStart",
    u"BanjoHealthIndicatorTransOutEnd",
    u"BanjoHealthIndicatorTransOutDone",
};

const TextureRecord* LoadTexture(const char* name)
{
    AssetId id{};
    NamedAssets_Find(name, &id);
    return static_cast<const TextureRecord*>(Asset_Get(&id, 0));
}

void ReleaseTexture(const TextureRecord*& texture)
{
    if (texture)
    {
        Asset_Release(const_cast<TextureRecord*>(texture));
        texture = nullptr;
    }
}

// Whether the world's HUD may draw: no cutscene running and no transition under way.
bool HudShown(const GameWorld* world)
{
    return !world->holds.holdCounts[1] && world->holds.releaseTimers[1] <= 0.0f && Transitions_IsIdle();
}
} // namespace

// 0x825BDE68
int32_t HealthIndicator_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new HealthIndicator();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825BDEE8
int32_t HealthIndicator::ProcessMessage(XuiMessage* message)
{
    if (message->id)
        return UIScene::ProcessMessage(message);
    return HealthIndicator_c_Render(this, &message->isHandled);
}

// 0x825BDF00
int32_t HealthIndicator::OnInit(const void*)
{
    XuiElementGetChildById(object, u"hudHealthIdIndicator", &healthIdIndicator);
    XuiElementGetChildById(object, u"hudHealthIndicator", &healthIndicator);
    usesSceneStacks = 0;
    return 1;
}

// The vtable holds UIScene_SaveSceneIndex itself.
void* HealthIndicator::SaveState()
{
    return UIScene_SaveSceneIndex(this);
}

// 0x825BDF60. A health bar on healthIndicator and a texture on healthIdIndicator, each centred and scaled to its width.
// The Xbox passes both draws a null texture and traps reading its width; the port skips them.
int32_t HealthIndicator_c_Render(HealthIndicator* scene, int32_t* handled)
{
    const GameWorld* const world = g_app->activeWorld;
    const TextureRecord* const texture = nullptr;
    if (HudShown(world) && texture != nullptr)
    {
        float position[2];
        float width = 0.0f;
        float height = 0.0f;
        const float canvasLeft = Layout_MenuCanvasLeft();
        XuiElement_GetAbsolutePosition(scene->healthIndicator, position);
        XuiSend_XM_GET_BOUNDS(scene->healthIndicator, &width, &height);
        Render_DrawHealthIcon(width * kHalf + position[0] + canvasLeft, height * kHalf + position[1],
                                        width / static_cast<float>(TextureRecord_GetWidth(texture)), 255, 0.0f, texture);

        XuiElement_GetAbsolutePosition(scene->healthIdIndicator, position);
        XuiSend_XM_GET_BOUNDS(scene->healthIdIndicator, &width, &height);
        Render_DrawTextureScaledAt(width * kHalf + position[0] + canvasLeft, height * kHalf + position[1],
                                   width / static_cast<float>(TextureRecord_GetWidth(texture)), texture);
    }
    *handled = 1;
    return 0;
}

// 0x825A57F8
int32_t BanjoHealthIndicator_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new BanjoHealthIndicator();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825A5898
int32_t BanjoHealthIndicator::ProcessMessage(XuiMessage* message)
{
    if (message->id)
        return UIScene::ProcessMessage(message);
    return BanjoHealthIndicator_c_Render(this, &message->isHandled);
}

// 0x825A5948
int32_t BanjoHealthIndicator::OnInit(const void*)
{
    XuiElementGetChildById(object, u"hudHealthIndicator", &healthIndicator);
    containerBack = LoadTexture("banjoHealthIndicatorContainerBack");
    containerFront = LoadTexture("banjoHealthIndicatorContainerFront");
    fluidColour = LoadTexture("banjoHealthIndicatorFluidColour");
    fluidSurface = LoadTexture("banjoHealthIndicatorFluidSurface");
    bubble = LoadTexture("banjoHealthIndicatorBubble");
    usesSceneStacks = 0;
    return 1;
}

// 0x825A58B0
void BanjoHealthIndicator::OnDestroy()
{
    ReleaseTexture(containerBack);
    ReleaseTexture(containerFront);
    ReleaseTexture(fluidColour);
    ReleaseTexture(fluidSurface);
    ReleaseTexture(bubble);
}

// 0x821C5288. Finds the named frames once, then moves the state on when a transition reaches its last frame.
void BanjoHealthIndicator::Update(float)
{
    if (!framesFound)
    {
        framesFound = 1;
        for (int i = 0; i < kBanjoHealthFrameCount; ++i)
        {
            if (XuiElementFindNamedFrame(object, kBanjoHealthFrames[i], &frames[i]) < 0)
            {
                framesFound = 0;
                break;
            }
        }
    }
    BanjoHealthIndicator_c_UpdateHealth(this);
    if (!framesFound)
        return;
    XuiTimeline* timeline = nullptr;
    if (XuiElementGetTimeline(object, &timeline) < 0 || timeline->reachedFrame < 0)
        return;
    const char16_t* const frame = timeline->namedFrames[timeline->reachedFrame].name;
    if (state == kShowing)
    {
        if (WString_Compare(kBanjoHealthFrames[kBanjoHealthInDone], frame) == 0)
            state = kShown;
    }
    else if (state == kHiding)
    {
        if (WString_Compare(kBanjoHealthFrames[kBanjoHealthOutDone], frame) == 0)
            state = kHidden;
    }
}

// The vtable holds UIScene_SaveSceneIndex itself.
void* BanjoHealthIndicator::SaveState()
{
    return UIScene_SaveSceneIndex(this);
}

// 0x8225A7E8. The gauge over the element, at the element's opacity, while the HUD shows and the scene isn't hidden.
int32_t BanjoHealthIndicator_c_Render(BanjoHealthIndicator* scene, int32_t* handled)
{
    const GameWorld* const world = g_app->activeWorld;
    if (world && HudShown(world) && !scene->hideCount)
    {
        float position[2];
        float width = 0.0f;
        float height = 0.0f;
        float opacity = 0.0f;
        XuiElement_GetAbsolutePosition(scene->healthIndicator, position);
        XuiSend_XM_GET_BOUNDS(scene->healthIndicator, &width, &height);
        if (XuiElementGetOpacity(scene->healthIndicator, &opacity) >= 0 && opacity > 0.0f)
        {
            const auto alpha = static_cast<uint8_t>(static_cast<int64_t>(opacity * kAlphaScale));
            BanjoHealthIndicator_DrawGauge(static_cast<int32_t>(position[0] + Layout_MenuCanvasLeft()),
                                               static_cast<int32_t>(position[1]), static_cast<int32_t>(width), alpha, scene->health, scene->containerBack,
                                               scene->containerFront, scene->fluidColour, scene->fluidSurface, scene->bubble,
                                               scene->pulses, world->clock.time);
        }
    }
    *handled = 1;
    return 0;
}

// 0x821C5388
void BanjoHealthIndicator_c_UpdateHealth(BanjoHealthIndicator* scene)
{
    GameWorld* const world = g_app->activeWorld;
    Profile* const player =
        scene->userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
    if (player && !player->isAI)
    {
        Entity* const avatar =
            static_cast<uint32_t>(player->padIndex) < 4 ? world->players[player->padIndex].entity : nullptr;
        if (avatar)
        {
            WorldMessageHealth message{};
            WorldMessage_Init(&message, kObjMsgObjectGetHealth);
            reinterpret_cast<WorldEntityObject*>(avatar)->HandleMessage(&message);
            const float health = message.health;
            const float previous = scene->previousHealth;
            scene->health = health;
            if (health < previous)
                scene->request = kRequestShow;
            else if (scene->state == kShown && health == 1.0f)
                scene->request = kRequestHide;
            scene->pulses = health == 0.0f || health > previous ? 1 : 0;
            scene->previousHealth = health;
        }
    }

    if (scene->request == kRequestShow)
    {
        if (scene->state == kHidden)
        {
            scene->state = kShowing;
            if (scene->framesFound)
                XuiElementPlayTimeline(scene->object, scene->frames[1], scene->frames[1], scene->frames[2], 0, 0);
        }
        else if (scene->state == kShowing || scene->state == kShown)
        {
            scene->request = kRequestNone;
        }
    }
    else if (scene->request == kRequestHide)
    {
        if (scene->state == kShown)
        {
            scene->state = kHiding;
            if (scene->framesFound)
                XuiElementPlayTimeline(scene->object, scene->frames[4], scene->frames[4], scene->frames[5], 0, 0);
        }
        else if (scene->state == kHiding || scene->state == kHidden)
        {
            scene->request = kRequestNone;
        }
    }
}
