#include "game/transitions.h"

#include <algorithm>
#include <bit>
#include <cstring>

#include "core/io/file_requests.h"
#include "core/string_util.h"
#include "core/thread_registry.h"
#include "core/vector_constants.h"
#include "game/anim_clip.h"
#include "game/anim_layers.h"
#include "game/anim_player.h"
#include "game/animation.h"
#include "game/audio.h"
#include "game/audio_main.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/engine.h"
#include "game/entity_math.h"
#include "game/game_globals.h"
#include "game/game_main.h"
#include "game/global_shaders.h"
#include "game/level_script.h"
#include "game/loading_screen.h"
#include "game/loading_tips.h"
#include "game/localization.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/post_process.h"
#include "game/session.h"
#include "game/speech_bubble.h"
#include "game/worlds.h"
#include "game/app.h"
#include "libraries/d3d.h"
#include "libraries/xui.h"
#include "platform/platform.h"

int32_t g_transitionHolds;              // 0x82E19EE0
int32_t g_previousTransitionHolds;      // 0x82E19EE4
ModelInstance* g_jiggyWallModel;        // 0x82E19EEC
AnimPlayer* g_jiggyWallPlayer;          // 0x82E19EF0
AssetId g_jiggyWallInAnim;              // 0x82E19EF4
AssetId g_jiggyWallLoopAnim;            // 0x82E19EF8
AssetId g_jiggyWallOutAnim;             // 0x82E19EFC
AssetId g_logAppearAnim;                // 0x82E19F00
AssetId g_logAppearSecondAnim;          // 0x82E19F04
AssetId g_logAppearThirdAnim;           // 0x82E19F08
AssetId g_logDisappearAnim;             // 0x82E19F0C
void* g_jiggyWallInEvents;              // 0x82E19F10
void* g_jiggyWallOutEvents;             // 0x82E19F14
void* g_jiggyWallLoopEvents;            // 0x82E19F18
void* g_logAppearEvents;                // 0x82E19F1C
void* g_logAppearSecondEvents;          // 0x82E19F20
void* g_logAppearThirdEvents;           // 0x82E19F24
void* g_logDisappearEvents;             // 0x82E19F28
ModelInstance* g_logModel;              // 0x82E19F3C
AnimPlayer* g_logPlayer;                // 0x82E19F40
ModelInstance* g_transitionModel;       // 0x82E19F2C
uint8_t g_transitionFrameTexture[0x34]; // 0x82E19F4C
int32_t g_transitionFrameCaptured;      // 0x82E19F80
int32_t g_transitionIsLoading;          // 0x82E19F84
int32_t g_transitionIsColourFade;       // 0x82E19F88
float g_transitionFade;                 // 0x82E19F8C
int32_t g_transitionCameIn;             // 0x82E19F90
int32_t g_transitionGoesOut;            // 0x82E19F94
int32_t g_transitionDone;               // 0x82E19F98
int32_t g_transitionShowsLog;           // 0x82E19F9C
int32_t g_transitionHidesTips;          // 0x82E19FA8
int32_t g_transitionScene;              // 0x82E19FB0
int32_t g_loadingTipsScene;             // 0x82E19FB4
float g_jiggyWallSpeed;                 // 0x82E19FB8
int32_t g_dropsNextTransition;          // 0x82E19EE8
uint8_t g_transitionAllowsLog;          // 0x82E1A0A8
void* g_loadingTipsBaseClass;           // 0x82E102F0
void* g_loadingTipsClass;               // 0x82E102F4
uint8_t g_transitionDucksActive;        // 0x82E1B384
uint32_t g_limitedDuck;                 // 0x82E1B388
uint32_t g_ambienceDuck;                // 0x82E1B38C
uint32_t g_cutsceneDuck;                // 0x82E1B390
uint32_t g_taskDuck;                    // 0x82E1B394
uint32_t g_pickupsDuck;                 // 0x82E1B398
int32_t g_usesMultiplayerTips;          // 0x82E1A840
AnimPlayer* g_transitionPlayer;         // 0x82E19F30
Animation* g_transitionAnim;            // 0x82E19F34
void* g_transitionEvents;               // 0x82E19F38
Animation* g_logAnim;                   // 0x82E19F44
void* g_logEvents;                      // 0x82E19F48
int32_t g_transitionLogDone;            // 0x82E19FA0
int32_t g_loadingTipsShown;             // 0x82E19FAC
void* g_transitionHoldCue;              // 0x82E1A0B0

namespace
{
constexpr int32_t kTipKeyLength = 32;
constexpr int32_t kTipLength = 2048;
constexpr float kSinglePlayerTips = 46.0f;
constexpr float kMultiplayerTips = 2.0f;
constexpr float kTipTime = 10.0f; // seconds each tip stays up

constexpr uint32_t kFormatA8R8G8B8 = 0x18280186;
constexpr float kHoldDuckTime = 0.5f;          // seconds the hold's category ducks take
constexpr float kWallSpeed = 4.5f;            // port only: at least, of the wall's way in and out

bool s_coversPlay; // port only: the loading screen shows over a game that goes on

// Finds an anim's events asset and loads it; null when the name is missing.
void* LoadEvents(const char* name)
{
    AssetId id;
    return NamedAssets_Find(name, &id) ? Asset_Get(&id, 0) : nullptr;
}

// Finds an anim and loads it; the anim stays resident and the data is dropped.
void LoadAnim(const char* name, AssetId* id)
{
    NamedAssets_Find(name, id);
    Asset_Get(id, 0);
}

// The game's inlined random number: an LCG step, its low 23 bits as a float in [0, 1).
float RandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    return std::bit_cast<float>((g_randomSeed & 0x7FFFFFu) | 0x3F800000u) - 1.0f;
}
} // namespace

// 0x82565E50. Shows a random tip, from the multiplayer ones while that front end is up, for ten seconds.
void LoadingTips_NextTip(LoadingTips* tips)
{
    const float roll = RandomUnit();
    char key[kTipKeyLength];
    if (g_usesMultiplayerTips)
        String_Printf(key, sizeof(key), "loadingtipsmp%d", static_cast<int32_t>(roll * kMultiplayerTips + 1.0f));
    else
        String_Printf(key, sizeof(key), "loadingtips%d", static_cast<int32_t>(roll * kSinglePlayerTips + 1.0f));

    char16_t tip[kTipLength];
    if (!GameText_GetFrontEnd(key, tip, kTipLength, 1))
        WString_Printf(tip, kTipLength, u"Can't look up loading tips (%hs)", key);

    char16_t text[kTipLength];
    WString_CopyS(text, kTipLength, tips->tipPrefix);
    WString_AppendS(text, kTipLength, tip);
    WString_AppendS(text, kTipLength, tips->tipPostfix);
    SpeechBubble_ShowSpeech(tips->speechBubble, text);
    tips->nextTipTime = kTipTime;
}

void Transitions_FitFrameTexture()
{
    D3DTexture header; // it takes the end of the large buffer
    const D3DTexture* const texture =
        PostProcess_LargeBufferTexture(&header, g_displaySettings.width, g_displaySettings.height, kFormatA8R8G8B8,
                                       g_largeBufferSize - g_screenBufferSize, nullptr);
    std::memcpy(g_transitionFrameTexture, texture, sizeof(g_transitionFrameTexture));
}

// 0x82558A80
void Transitions_Init()
{
    AssetId id;
    NamedAssets_Find("transition_jiggywall", &id);
    g_jiggyWallModel = ModelInstance_Create(&id, 0, 0, 0);
    g_jiggyWallPlayer = AnimPlayer_Create(g_jiggyWallModel);
    NamedAssets_Find("transition_logmodel", &id);
    g_logModel = ModelInstance_Create(&id, 0, 0, 0);
    g_logPlayer = AnimPlayer_Create(g_logModel);
    ModelAsset_DisableTopMips(g_jiggyWallModel->asset);
    ModelAsset_DisableTopMips(g_logModel->asset);

    LoadAnim("transition_jiggywall_into", &g_jiggyWallInAnim);
    LoadAnim("transition_jiggywall_loop", &g_jiggyWallLoopAnim);
    LoadAnim("transition_jiggywall_outof", &g_jiggyWallOutAnim);
    LoadAnim("transition_log_appear", &g_logAppearAnim);
    LoadAnim("transition_log_appear2", &g_logAppearSecondAnim);
    LoadAnim("transition_log_appear3", &g_logAppearThirdAnim);
    LoadAnim("transition_log_disappear", &g_logDisappearAnim);

    g_jiggyWallInEvents = LoadEvents("transition_jiggywall_into_events");
    g_jiggyWallOutEvents = LoadEvents("transition_jiggywall_outof_events");
    g_jiggyWallLoopEvents = LoadEvents("transition_jiggywall_loop_events");
    g_logAppearEvents = LoadEvents("transition_log_appear_events");
    g_logAppearSecondEvents = LoadEvents("transition_log_appear2_events");
    g_logAppearThirdEvents = LoadEvents("transition_log_appear3_events");
    g_logDisappearEvents = LoadEvents("transition_log_disappear_events");

    Transitions_FitFrameTexture();
    g_transitionCameIn = 1;
    g_transitionScene = -1;
    g_transitionDone = 1;
    g_transitionGoesOut = 1;
    g_loadingTipsScene = -1;
    g_isUpdatingTransitions = 0;
    g_frameCountdown = 0;
}

// 0x82211508
bool Game_IsLoading()
{
    if (!g_transitionIsColourFade)
    {
        if (g_transitionIsLoading)
            return true;
        if (!g_transitionModel)
            return false;
    }
    return g_transitionCameIn && !g_transitionGoesOut;
}

// 0x821CA6B8. Unheld, and with the log transition at state 1, or with no model transition.
bool Transitions_IsIdle()
{
    if (g_transitionHolds)
        return false;
    return g_transitionIsColourFade ? g_transitionDone == 1 : !g_transitionModel;
}

// 0x8229AE20. Ducks five categories to silence over half a second, once until RestoreAfterHold.
void Music_ResolveCategories()
{
    if (g_transitionDucksActive)
        return;
    g_limitedDuck = Audio_DuckCategory("Limited", 0.0f, kHoldDuckTime);
    g_ambienceDuck = Audio_DuckCategory("ambience", 0.0f, kHoldDuckTime);
    g_cutsceneDuck = Audio_DuckCategory("cutscene", 0.0f, kHoldDuckTime);
    g_taskDuck = Audio_DuckCategory("task", 0.0f, kHoldDuckTime);
    g_pickupsDuck = Audio_DuckCategory("pickups", 0.0f, kHoldDuckTime);
    g_transitionDucksActive = 1;
}

// 0x82558E88. Moves the main thread back to processor 1 and releases the five ducks over half a second.
void Transitions_RestoreAfterHold()
{
    constexpr uint32_t kMainThreadProcessor = 1;
    platform::SetThreadProcessor(g_threadRegistry.records[0].handle, kMainThreadProcessor);
    if (g_transitionDucksActive == 1)
    {
        Audio_ReleaseDuck(g_limitedDuck, kHoldDuckTime);
        Audio_ReleaseDuck(g_ambienceDuck, kHoldDuckTime);
        Audio_ReleaseDuck(g_cutsceneDuck, kHoldDuckTime);
        Audio_ReleaseDuck(g_taskDuck, kHoldDuckTime);
        Audio_ReleaseDuck(g_pickupsDuck, kHoldDuckTime);
        g_transitionDucksActive = 0;
    }
}

// 0x82558DC0. Holds the transition; the first hold moves the main thread to processor 4 and ducks the categories.
// A pending g_dropsNextTransition drops the new hold straight away.
void Transitions_Begin(int32_t hidesTips, int32_t isLoading)
{
    constexpr uint32_t kHoldProcessor = 4;
    if (!g_transitionAllowsLog && g_isNetworkReady)
        g_transitionAllowsLog = g_partyParty->isJoinPending;
    if (!g_transitionHolds)
    {
        platform::SetThreadProcessor(g_threadRegistry.records[0].handle, kHoldProcessor);
        Music_ResolveCategories();
        g_transitionIsLoading = isLoading;
        s_coversPlay = false;
    }
    const int32_t holds = g_transitionHolds + 1;
    g_transitionHidesTips = hidesTips;
    g_transitionHolds = holds;
    g_transitionIsColourFade = 0;
    g_jiggyWallSpeed = 1.0f;
    if (g_dropsNextTransition)
    {
        g_transitionHolds = holds - 1;
        if (holds == 1)
            Transitions_RestoreAfterHold();
        g_dropsNextTransition = 0;
    }
}

// 0x82558F28. Fades the log in while the transition is held and out once it's released.
void Transitions_UpdateLog(float frameTime)
{
    float value;
    if (g_transitionHolds > 0 && !g_previousTransitionHolds)
    {
        g_transitionGoesOut = 0;
        g_transitionCameIn = 0;
        g_transitionDone = 0;
        value = 0.0f;
    }
    else
    {
        if (!g_transitionHolds && g_previousTransitionHolds > 0)
        {
            g_transitionFade = 1.0f;
            g_transitionCameIn = 1;
            g_transitionGoesOut = 1;
            g_transitionDone = 0;
        }
        value = g_transitionFade;
        if (g_transitionCameIn)
        {
            if (!g_transitionGoesOut)
                return;
            value -= frameTime;
            g_transitionFade = value;
            if (value > 0.0f)
                return;
            g_transitionDone = 1;
            g_transitionAllowsLog = 1;
            g_transitionFade = 0.0f;
            return;
        }
    }
    value += frameTime;
    g_transitionFade = value;
    if (value < 1.0f)
        return;
    g_transitionCameIn = 1;
    g_transitionFade = 1.0f;
}

// 0x821CA5B8
void Transitions_Update(float frameTime)
{
    if (g_isUpdatingTransitions)
        return;
    g_isUpdatingTransitions = 1;

    if (!g_isStartingTransition)
    {
        if (g_transitionIsColourFade)
            Transitions_UpdateLog(frameTime);
        else
            Transitions_UpdateFade(frameTime);

        if (g_loadingTipsScene != -1)
        {
            void* object = App_FindScene(g_app, static_cast<uint32_t>(g_loadingTipsScene));
            if (!g_loadingTipsClass)
            {
                g_loadingTipsClass = XuiFindClass(u"LoadingTips");
                g_loadingTipsBaseClass = XuiFindClass(u"XuiScene");
            }
            void* instance;
            XuiCpp_InstanceFromHandle(object, &instance);
            LoadingTips* tips = static_cast<LoadingTips*>(instance);
            if (XuiElementIsShown(tips->object))
            {
                SpeechBubble_Update(tips->speechBubble, frameTime);
                if (tips->nextTipTime <= frameTime)
                    LoadingTips_NextTip(tips);
                else
                    tips->nextTipTime -= frameTime;
            }
        }
    }

    g_isUpdatingTransitions = 0;
}

// 0x82559AA8. Draws the other front buffer, resolves it to g_transitionFrameTexture and sets g_transitionFrameCaptured.
void Transitions_CaptureFrame()
{
    D3DDevice* const device = g_device;
    D3DViewport viewport;
    viewport.x = 0;
    viewport.y = 0;
    viewport.width = g_displaySettings.width;
    viewport.height = g_displaySettings.height;
    viewport.minZ = 1.0f;
    viewport.maxZ = 0.0f;
    D3DViewport saved;
    saved.x = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[0]));
    saved.y = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[1]));
    saved.width = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[2]));
    saved.height = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[3]));
    saved.minZ = device->viewport[4];
    saved.maxZ = device->viewport[5];
    D3DDevice_SetViewport(device, &viewport);
    D3DDevice_SetAlphaBlendEnable(g_device, 0);
    Render_DrawFullscreenTexture(g_frontBuffers[g_frontBufferIndex ^ 1]);
    D3DDevice_Resolve(g_device, 0, nullptr, g_transitionFrameTexture, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);
    D3DDevice_SetViewport(g_device, &saved);
    g_transitionFrameCaptured = 1;
}

// 0x82559790. Clears depth, then draws the model's graph in passes 4 and 8 from eye with a 55 degree right-handed
// projection (near 0.1, far 100).
void Transitions_DrawModel(ModelInstance* model, DrawContext* context, const Vec4& eye, const Vec4& target)
{
    D3DDevice_Clear(g_device, 0, nullptr, 0x10, 0, 0.0f, 0, false);
    D3DDevice* device = g_device;
    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x800;
    device->dirtyStates |= 0x20000;
    device = g_device;
    device->depthStencil = (device->depthStencil & ~0x70u) | 0x60u;
    device->dirtyStates |= 0x800;
    device->dirtyStates |= 0x20000;

    // The wall shows the last picture, so it's stretched over all of a wider one.
    const float wideAspect = model == g_jiggyWallModel ? 1.7777778f : Layout_Width() / static_cast<float>(kLayoutHeight);
    const float aspect = g_isWidescreen ? wideAspect : 1.3333334f;
    const Vec4 direction = {eye.x - target.x, eye.y - target.y, eye.z - target.z, eye.w - target.w};
    const Matrix44 view = Matrix44_LookTo(eye, direction, Vec4{0.0f, 1.0f, 0.0f, 0.0f});
    float sine = 0.0f;
    float cosine = 0.0f;
    Math_SinCosWrapped(&sine, &cosine, 0.47996557f);
    const float cotangent = cosine / sine;
    const Matrix44 projection = {{{cotangent / aspect, 0.0f, 0.0f, 0.0f},
                                  {0.0f, cotangent, 0.0f, 0.0f},
                                  {0.0f, 0.0f, -1.001001f, -1.0f},
                                  {0.0f, 0.0f, -0.1001001f, 0.0f}}};
    DrawContext_SetView(context, &view);
    DrawContext_SetProjection(context, &projection);

    ModelObjectState_UpdateShownObjects(&model->objectState, 0);
    ModelObjectState_SelectLods(&model->objectState, 0, &view, Matrix4_GetIdentity(), 10.0f, 0, 0xFFFFFFFFu);
    DrawContext_SetFixedLights(context, nullptr);
    constexpr int32_t kModes[] = {4, 8};
    for (const int32_t mode : kModes)
    {
        RenderFrameMessage message = {};
        message.drawContext = context;
        message.drawMode = mode;
        message.color = Vec4{kVecOne.x, kVecOne.y, kVecOne.z, kVecOne.w};
        message.tintPulse = 0.0f;
        DrawContext_PrepareForMode(nullptr, context, mode);
        ModelInstance_Draw(model, &message, Matrix4_GetIdentity(), 1, 0, -1);
    }
}

// 0x82257990. Draws the transition over the whole screen, then puts the device's viewport back.
void Transitions_Draw()
{
    D3DDevice* device = g_device;
    D3DViewport viewport;
    viewport.x = 0;
    viewport.y = 0;
    viewport.width = g_displaySettings.width;
    viewport.height = g_displaySettings.height;
    viewport.minZ = 1.0f;
    viewport.maxZ = 0.0f;
    D3DViewport saved;
    saved.x = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[0]));
    saved.y = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[1]));
    saved.width = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[2]));
    saved.height = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[3]));
    saved.minZ = device->viewport[4];
    saved.maxZ = device->viewport[5];
    D3DDevice_SetViewport(device, &viewport);

    if (g_transitionIsColourFade)
    {
        if (!(g_transitionFade <= 0.0f))
        {
            D3DDevice_SetVertexShader(g_device, g_positionVertexShader);
            D3DDevice_SetPixelShader(g_device, g_solidConstantPixelShader);
            device = g_device;
            device->depthEnabled = 0;
            device->depthStencil &= ~2u;
            device->dirtyStates |= 0x20800;
            D3DDevice_SetAlphaBlendEnable(g_device, 1);
            device = g_device;
            device->alphaTest &= ~8u;
            device->dirtyStates |= 0x40200;
            D3DDevice_SetBlendOp(g_device, 0);
            D3DDevice_SetSrcBlend(g_device, 6);
            D3DDevice_SetDestBlend(g_device, 7);
            device = g_device;
            device->pixelConstant0[0] = 0.0f;
            device->pixelConstant0[1] = 0.0f;
            device->pixelConstant0[2] = 0.0f;
            device->pixelConstant0[3] = g_transitionFade;
            device->dirtyPixelConstants |= 1ull << 63;
            Render_DrawFullscreenTriangleUnitUV(g_displaySettings.width, g_displaySettings.height, g_device);
        }
    }
    else if (g_transitionModel)
    {
        if (g_transitionIsLoading && !g_transitionCameIn)
        {
            if (g_transitionFrameCaptured)
                Render_DrawFullscreenTexture(reinterpret_cast<D3DTexture*>(g_transitionFrameTexture));
            else
                Transitions_CaptureFrame();
        }
        DrawContext* context = g_drawContexts[0];
        const Matrix44 savedView = context->view;
        const Matrix44 savedProjection = context->projection;
        // The second vector is v77, the zero vector (kVecZero).
        Transitions_DrawModel(g_transitionModel, context, Vec4{0.0f, 0.0f, 4.7f, 0.0f}, Vec4{});
        if (g_transitionShowsLog && g_transitionAllowsLog)
        {
            const Vec4 logEye = {0.124f, 3.37f, 0.95f, 0.0f};
            Transitions_DrawModel(g_logModel, context, logEye, Vec4{logEye.x, logEye.y, logEye.z - 1.0f, logEye.w});
        }
        DrawContext_SetOwnLights(context, 0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                                    nullptr, nullptr);
        DrawContext_SetView(context, &savedView);
        DrawContext_SetProjection(context, &savedProjection);
    }
    D3DDevice_SetViewport(g_device, &saved);
}

namespace
{
// One of the two model slots from 0x82E19F2C, 16 bytes each on the Xbox: 0 the jiggy wall, 1 the log.
struct TransitionSlot
{
    ModelInstance*& model;
    AnimPlayer*& player;
    Animation*& anim;
    void*& events;
};

TransitionSlot Slot(int32_t index)
{
    if (index)
        return {g_logModel, g_logPlayer, g_logAnim, g_logEvents};
    return {g_transitionModel, g_transitionPlayer, g_transitionAnim, g_transitionEvents};
}

// Sends the level script one of the transition's events; the Xbox hands it an unset buffer.
void SendScriptEvent(int32_t type)
{
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay)
        return;
    uint8_t unused[4] = {};
    script->recorder->RecordEvent(script, type, unused);
}

constexpr int32_t kCountdownFrames = 4;

// Port only: once a wall that nothing loads behind is in, it goes on as a loading screen does. What it uncovers can be
// a new place too, which is then drawn whole before the wall leaves.
void CoverPlay()
{
    if (g_transitionIsLoading || !g_transitionModel || !g_transitionCameIn || g_transitionGoesOut)
        return;
    g_transitionIsLoading = 1;
    g_frameCountdown = kCountdownFrames;
    s_coversPlay = true;
}
} // namespace

bool Transitions_CoversPlay()
{
    return s_coversPlay && g_transitionIsLoading;
}

// 0x82559BE0. Plays the cue of a sound event, types 26, 28, 30, 31 and 43.
void Transition_OnAnimEvent(const AnimMixEvent* event, int32_t index, float, void*, int32_t)
{
    const uint16_t type = event->type;
    if (type != 26 && type != 28 && type != 30 && type != 31 && type != 43)
        return;
    // The cue's hash follows the event header, at 0x14.
    const auto* const cue = reinterpret_cast<const uint32_t*>(reinterpret_cast<const uint8_t*>(event) + 0x14);
    LoadingScreen_PlayCue(*cue, static_cast<uint32_t>(index));
}

// 0x825595F0. Steps the slot's player, poses its model and fires its events once loading is up; true once its
// animation is done, or without one.
bool Transition_Step(float dt, int32_t index)
{
    const TransitionSlot slot = Slot(index);
    AnimPlayer_Step(slot.player, dt);
    AnimPlayer_ComputePose(slot.player);
    auto* const bones = static_cast<EntityBones*>(slot.model->boneSlots[0]);
    AnimPlayer_ApplyToModel(slot.player, bones->hasNoBones ? nullptr : bones->matrices);
    if (slot.events && g_loadingScreenReady)
        AnimEvents_Fire(slot.anim, 0, static_cast<const AnimMixEvent*>(slot.events), Transition_OnAnimEvent, nullptr);
    return slot.anim ? Animation_IsFinished(slot.anim) : true;
}

// 0x825596B8. Plays the anim on the slot's player with its events; slot 0 runs at g_jiggyWallSpeed once, then 1.
bool Transition_PlayAnimation(const AssetId* anim, void* events, int32_t mode, float fade, int32_t index)
{
    constexpr int32_t kPlayFlags = 0x12;
    // The Xbox plays both at 1, 1.3 seconds each, which is longer than most of what the port loads behind the wall.
    const bool isWallMoving = !index && (anim == &g_jiggyWallInAnim || anim == &g_jiggyWallOutAnim);
    const float speed = index ? 1.0f : isWallMoving ? std::max(g_jiggyWallSpeed, kWallSpeed) : g_jiggyWallSpeed;
    AnimRef ref;
    AnimRef_Init(&ref, anim);
    const TransitionSlot slot = Slot(index);
    slot.anim = Animation_Create(&ref, 0.0f, speed, mode);
    slot.events = events;
    if (!index)
        g_jiggyWallSpeed = 1.0f;
    if (slot.anim)
        AnimPlayer_Play(slot.player, slot.anim, fade, kPlayFlags);
    return Transition_Step(0.0f, index);
}

// 0x82559010. Starts the jiggy wall as the transition is first held, takes it out as it's released, and between
// those steps the wall and the log, looping the wall and laying a random log once it's in.
void Transitions_UpdateFade(float frameTime)
{
    constexpr uint32_t kHoldCue = 0x95410721;
    constexpr int32_t kTipsScene = 101;
    constexpr int32_t kTransitionScene = 96;
    constexpr float kFade = 0.2f;
    constexpr int32_t kScriptEventFadeIn = 103;
    constexpr int32_t kScriptEventFadeOut = 104;

    int32_t enabled = g_frameCountdownEnabled;
    int32_t taken = g_previousTransitionHolds;
    if (enabled && g_transitionHolds > 0 && taken > 0)
    {
        enabled = 0;
        g_frameCountdownEnabled = 0;
        CoverPlay();
        g_transitionGoesOut = 0;
        g_previousTransitionHolds = g_transitionHolds;
        taken = g_transitionHolds;
        g_transitionDone = 0;
        g_frameCountdown = g_transitionIsLoading ? kCountdownFrames : 0;
    }

    if (g_transitionHolds > 0 && !taken)
    {
        if (g_transitionAllowsLog)
        {
            // The Xbox passes whatever r4 holds as the workspace.
            const uint32_t cue = kHoldCue;
            g_transitionHoldCue = Audio_PlayCueHash(&cue, 0, 1.0f);
        }
        g_isStartingTransition = 1;
        if (g_transitionHidesTips)
            g_transitionScene = static_cast<int32_t>(App_OpenScene(g_app, kTransitionScene, nullptr, g_firstPlayerPad, 0, 0,
                                                                0, 0, 0));
        else
            g_loadingTipsScene = static_cast<int32_t>(App_OpenScene(g_app, kTipsScene, nullptr, g_firstPlayerPad,
                                                                0, 0, 0, 0, 0));
        g_transitionAnim = nullptr;
        g_transitionCameIn = 0;
        g_transitionGoesOut = 0;
        g_transitionPlayer = g_jiggyWallPlayer;
        g_transitionDone = 0;
        g_transitionShowsLog = 0;
        g_transitionLogDone = 0;
        g_transitionModel = g_jiggyWallModel;
        Transition_PlayAnimation(&g_jiggyWallInAnim, g_jiggyWallInEvents, 1, 0.0f, 0);
        g_isStartingTransition = 0;
        SendScriptEvent(kScriptEventFadeIn);
        g_frameCountdownEnabled = 0;
        g_previousTransitionHolds = g_transitionHolds;
        g_frameCountdown = g_transitionIsLoading ? kCountdownFrames : 0;
        return;
    }

    bool release;
    if (enabled)
    {
        release = g_frameCountdown == 0;
    }
    else if (!g_transitionHolds && taken > 0)
    {
        g_frameCountdownEnabled = 1;
        release = g_frameCountdown == 0;
    }
    else
    {
        release = false;
        g_frameCountdownEnabled = 0;
    }

    if (release)
    {
        if (g_transitionHoldCue)
        {
            Audio_StopCue(g_transitionHoldCue, 0);
            g_transitionHoldCue = nullptr;
        }
        if (g_transitionScene != -1)
        {
            const auto scene = static_cast<uint32_t>(g_transitionScene);
            App_CloseScene(g_app, &scene, 0);
            g_transitionScene = -1;
        }
        g_transitionIsLoading = 0;
        s_coversPlay = false;
        g_isStartingTransition = 1;
        Transition_PlayAnimation(&g_jiggyWallOutAnim, g_jiggyWallOutEvents, 1, kFade, 0);
        if (g_transitionLogDone)
            Transition_PlayAnimation(&g_logDisappearAnim, g_logDisappearEvents, 1, 0.0f, 1);
        g_transitionCameIn = 1;
        g_isStartingTransition = 0;
        g_transitionGoesOut = 1;
        g_transitionDone = 0;
        g_transitionFrameCaptured = 0;
        g_transitionShowsLog &= g_transitionLogDone;
        if (g_loadingTipsScene != -1)
        {
            g_loadingTipsShown = 0;
            const auto scene = static_cast<uint32_t>(g_loadingTipsScene);
            App_CloseScene(g_app, &scene, 1);
            g_loadingTipsScene = -1;
        }
        SendScriptEvent(kScriptEventFadeOut);
        g_frameCountdownEnabled = 0;
        g_previousTransitionHolds = g_transitionHolds;
        return;
    }

    if (!g_transitionModel)
        return;
    bool wallDone = true;
    bool logDone = true;
    ModelInstance_Update(g_transitionModel, &g_identityMatrix, -1, frameTime);
    if (g_transitionPlayer)
        wallDone = Transition_Step(frameTime, 0);
    if (g_logModel)
    {
        ModelInstance_Update(g_logModel, &g_identityMatrix, -1, frameTime);
        if (g_logPlayer)
        {
            logDone = Transition_Step(frameTime, 1);
            if (g_transitionCameIn)
                g_transitionLogDone |= logDone;
        }
    }

    if (!g_loadingTipsShown && g_transitionCameIn && !g_transitionGoesOut && logDone && g_loadingTipsScene != -1 && g_transitionAllowsLog)
    {
        g_loadingTipsShown = 1;
        void* const object = App_FindScene(g_app, static_cast<uint32_t>(g_loadingTipsScene));
        if (!g_loadingTipsClass)
        {
            g_loadingTipsClass = XuiFindClass(u"LoadingTips");
            g_loadingTipsBaseClass = XuiFindClass(u"XuiScene");
        }
        void* instance;
        XuiCpp_InstanceFromHandle(object, &instance);
        XuiElementSetShow(static_cast<LoadingTips*>(instance)->object, 1);
    }

    if (!wallDone)
        return;
    if (g_transitionCameIn)
    {
        g_transitionDone = 1;
        g_transitionModel = nullptr;
        g_transitionAllowsLog = 1;
        g_transitionPlayer = nullptr;
        g_transitionAnim = nullptr;
        return;
    }
    g_isStartingTransition = 1;
    Transition_PlayAnimation(&g_jiggyWallLoopAnim, g_jiggyWallLoopEvents, 0, kFade, 0);
    const float roll = RandomUnit();
    if (roll < 0.333f)
        Transition_PlayAnimation(&g_logAppearAnim, g_logAppearEvents, 1, 0.0f, 1);
    else if (roll < 0.667f)
        Transition_PlayAnimation(&g_logAppearSecondAnim, g_logAppearSecondEvents, 1, 0.0f, 1);
    else
        Transition_PlayAnimation(&g_logAppearThirdAnim, g_logAppearThirdEvents, 1, 0.0f, 1);
    g_isStartingTransition = 0;
    g_transitionCameIn = 1;
    g_transitionShowsLog = g_transitionHidesTips == 0;
    CoverPlay();
}
