#include "game/app.h"

#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string_view>

#include "core/array.h"
#include "core/asset_id.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/frame_timer.h"
#include "core/string_util.h"
#include "game/asset_handlers.h"
#include "game/camera.h"
#include "game/challenges.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/game_mode.h"
#include "game/html_text.h"
#include "game/ingame_scenes.h"
#include "game/ingame_view.h"
#include "game/klungos_arcade.h"
#include "game/klungos_dlc_game.h"
#include "game/loading_screen.h"
#include "game/main_menu.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/ui_controls.h"
#include "game/transitions.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "libraries/xui.h"
#include "platform/platform.h"

void* g_sceneBaseClass;         // 0x82E0BC40
void* g_sceneClass;             // 0x82E0BC44
int32_t g_worldInputBlockCount; // 0x82E19A14

namespace
{
SceneTableBucket* SceneBucket(const App* app, uint32_t sceneId)
{
    return app->sceneTable->buckets[sceneId >> 16];
}
} // namespace

// 0x823B7BD8. Destroys the scene, or plays its back transition; false when it isn't open.
bool App_CloseScene(App* app, const uint32_t* sceneId, int32_t destroy)
{
    const uint32_t id = *sceneId;
    if (id == kNoScene)
        return false;
    const SceneTableEntry* entry = SceneTable_Find(SceneBucket(app, id), id);
    if (!entry || !entry->object)
        return false;
    if (destroy)
    {
        XuiDestroyObject(entry->object);
    }
    else
    {
        XuiScene_SkipNavigationTransitions(entry->object);
        XuiScene_PlayTransBackFrom(entry->object);
    }
    return true;
}

// 0x822290B8
void* App_FindScene(App* app, uint32_t sceneId)
{
    if (sceneId == kNoScene)
        return nullptr;
    const SceneTableEntry* entry = SceneTable_Find(SceneBucket(app, sceneId), sceneId);
    return entry ? entry->object : nullptr;
}

// 0x825B2970. Closes the scene the handle names, if it's still open, and clears the handle.
void UIScene_CloseSceneHandle(UIScene* scene, uint32_t* sceneId, int32_t destroy)
{
    if (*sceneId == kNoScene || !App_FindScene(scene->app, *sceneId))
        return;
    App_CloseScene(scene->app, sceneId, destroy);
    *sceneId = kNoScene;
}

// 0x823B3868. Loads the scene with the app's params, adds it under the child element or the scene, and
// navigates to it.
void UIScene_LoadChildScene(UIScene* scene, const char16_t* childId, int32_t sceneIndex, uint32_t* sceneId,
                            uint8_t slot, uintptr_t ownerWorld, uint32_t secondBackScene, uint32_t firstBackScene, const void* initData,
                            uint32_t drawsOncePerFrame)
{
    void* child = nullptr;
    bool named = false;
    if (childId && *childId)
    {
        XuiElementGetChildById(scene->object, childId, &child);
        named = true;
    }
    SceneOpenParams params;
    params.slot = slot;
    params.ownerWorld = ownerWorld;
    params.childSceneId = static_cast<int32_t>(scene->childSceneId);
    params.initData = initData;
    params.hasOwnRenderPass = 0;
    params.drawsOncePerFrame = drawsOncePerFrame;
    params.atBottom = 0;
    void* object = nullptr;
    *sceneId = App_LoadScene(scene->app, sceneIndex, &object, &params, secondBackScene, firstBackScene);
    XuiElementAddChild(named ? child : scene->object, object);
    XuiSceneNavigateFirst(scene->app->canvas, object, slot);
    scene->app->lastFrameCounter = platform::QueryCounter();
}

// 0x825B2B78. Loads the child scene for the player's pad unless the handle names one already; with hold set
// the scene's hideCount goes up.
UIScene* UIScene_LoadChildSceneIfNeeded(UIScene* scene, const char16_t* childId, int32_t sceneIndex,
                                        uint32_t* sceneId, Profile* player, int32_t hold, const void* initData,
                                        uint32_t secondBackScene, uint32_t firstBackScene)
{
    App* const app = scene->app;
    if (*sceneId == kNoScene)
    {
        UIScene_LoadChildScene(scene, childId, sceneIndex, sceneId, static_cast<uint8_t>(player->padIndex),
                               reinterpret_cast<uintptr_t>(g_uiWorld), secondBackScene, firstBackScene, initData, 1);
    }
    void* const object = App_FindScene(app, *sceneId);
    if (!object)
        return nullptr;
    UIScene* const found = UIScene_FromObject(object);
    if (hold)
        ++found->hideCount;
    return found;
}

// 0x823B37F0. Destroys the child scene, and its own children first.
void UIScene_CloseChildScene(UIScene* scene)
{
    const uint32_t id = scene->childSceneId;
    if (id == kNoScene || (id & 0xFFFF0000) >= 0x6B0000)
        return;
    UIScene* const child = UIScene_FromObject(App_FindScene(scene->app, id));
    UIScene_CloseChildScene(child);
    App_CloseScene(child->app, &child->sceneId, 1);
    scene->childSceneId = kNoScene;
}

// 0x823B37A0. Destroys the scene, with its child scenes or forgetting them.
void UIScene_Destroy(UIScene* scene, int32_t closeChildren)
{
    if (closeChildren)
        UIScene_CloseChildScene(scene);
    else
        scene->childSceneId = kNoScene;
    App_CloseScene(scene->app, &scene->sceneId, 1);
}

// 0x823B36D0. Closes the child scene, then the scene: at state 5 it's destroyed, at 3 or 4 left alone.
bool UIScene_Close(UIScene* scene)
{
    UIScene_CloseChildScene(scene);
    const int32_t state = scene->transitionState;
    if (state == 5)
    {
        App_CloseScene(scene->app, &scene->sceneId, 1);
        return true;
    }
    if (state == 3 || state == 4)
        return true;
    XuiScene_SkipNavigationTransitions(scene->object);
    return XuiScene_PlayTransBackFrom(scene->object) >= 0;
}

// 0x823B3630. With a child scene, navigates back to it; otherwise closes the scene.
bool UIScene_GoBack(UIScene* scene)
{
    constexpr uint8_t kFocusUser = 253;
    const uint32_t id = scene->childSceneId;
    if (id == kNoScene || (id & 0xFFFF0000) >= 0x6B0000)
        return UIScene_Close(scene);
    void* const child = App_FindScene(scene->app, id);
    UIScene_FromObject(child);
    XuiScene_ExchangeBackScene(scene->object, child);
    void* const back = XuiScene_GetBackScene(scene->object);
    const int32_t result = back ? XuiScene_NavigateBackTo(scene->object, back, kFocusUser) : 1;
    return result >= 0;
}

// 0x823B2BA0. Builds message 0 with the 20 bytes of data pointing back at the object.
void XuiMessage_InitDefaultRender(XuiMessage* message, XuiRenderData* data, void* object)
{
    XuiMessage_Init(message, 0);
    XuiObject_XuiMessageSetData(message, data, sizeof(XuiRenderData));
    data->deviceContext = object;
    data->colourWriteMask = 0;
    data->colour = -1;
    data->blendMode = 1;
    data->renderFlags = 0;
}

// 0x82247D30
UIScene* App_FindSceneInstance(SceneTable* table, uint32_t sceneId)
{
    if (sceneId == kNoScene)
        return nullptr;
    const SceneTableEntry* entry = SceneTable_Find(table->buckets[sceneId >> 16], sceneId);
    if (!entry || !entry->object)
        return nullptr;
    return UIScene_FromObject(entry->object);
}

// 0x823B7E50. Sends the message to each child that isn't a scene, and on into the children of XuiGroups.
void App_SendToChildScenes(void* object, XuiMessage* message)
{
    void* child = nullptr;
    XuiElementGetFirstChild(object, &child);
    if (!XuiHandleIsValid(child))
        return;
    void* last = nullptr;
    XuiElementGetLastChild(object, &last);
    void* sceneClass;
    if (g_sceneClass)
    {
        sceneClass = g_sceneBaseClass;
    }
    else
    {
        g_sceneClass = XuiFindClass(u"XuiClass_Scene");
        sceneClass = XuiFindClass(u"XuiScene");
        g_sceneBaseClass = sceneClass;
    }
    while (XuiHandleIsValid(child))
    {
        void* next = nullptr;
        XuiElementGetNext(child, &next);
        if (!XuiClassDerivesFrom(XuiGetObjectClass(child), sceneClass))
        {
            XuiSendMessage(child, message);
            if (XuiGetObjectClass(child) == XuiFindClass(u"XuiGroup"))
                App_SendToChildScenes(child, message);
        }
        if (child == last)
            break;
        child = next;
    }
}

// 0x823B7660. Sends g_transitionScene's scene message 0x08000001 and hands it a keystroke.
// Then advances XUI's timelines and runs its timers.
void LoadingScreen_PumpUi(App* app)
{
    if (g_transitionScene != -1)
    {
        UIScene* scene = App_FindSceneInstance(app->sceneTable, g_transitionScene);
        struct
        {
            XuiMessage message;
            uint32_t data;
        } message;
        std::memset(&message, 0, sizeof(message));
        XuiMessage_Init(&message.message, 0x08000001);
        XuiObject_XuiMessageSetData(&message.message, &message.data, 4);
        message.message.isWorldStopped = 0;
        message.data = 0x0B0B0B0B;

        void* handle = scene->object;
        if (XuiHandleIsValid(handle) && !scene->isDestroyed)
        {
            XuiSendMessage(handle, &message.message);
            if (XuiHandleIsValid(handle))
            {
                App_SendToChildScenes(handle, &message.message);
                const uint8_t user = scene->userIndex;
                void* focus = user == kSharedSceneSlot ? XuiElementGetSharedFocus() : XuiElementGetUserFocus(user);
                if (focus)
                {
                    platform::Keystroke keystroke;
                    const uint32_t flags = (user == kSharedSceneSlot ? 0x40000000u : 0u) | 1u;
                    int32_t handled = platform::GetKeystroke(user, flags, &keystroke) == 0;
                    if (handled)
                    {
                        if (keystroke.flags & 1)
                            handled = app->FilterKeystroke(&keystroke);
                        if (handled)
                        {
                            if (keystroke.virtualKey && !(keystroke.flags & 4))
                            {
                                XuiKeystrokeMessage key;
                                XuiMsgInit_FromKeystroke(&key, &keystroke, focus, 0);
                                XuiBroadcastMessage(handle, &key.message);
                                handled = key.message.isKeyConsumed == 0;
                            }
                            if (handled)
                                XuiInput_SendKeystroke(&keystroke);
                        }
                    }
                }
            }
        }
    }
    const float milliseconds = g_frameTime * 1000.0f;
    if (!(milliseconds <= 0.0f))
        XuiTimelines_Advance(milliseconds);
    XuiTimersRun();
}

// 0x821D7858. Pass 1 runs SceneTableEntry_DrawAtWorldPoint on each scene; pass 0 draws them through deviceContext, scaled from
// 1280x720.
void App_DrawScenes(App* app, uint32_t pass, bool firstGroup)
{
    if (pass == 1)
    {
        SceneTable_ForEach(app->sceneTable, SceneTableEntry_DrawAtWorldPoint, app);
        return;
    }
    if (pass != 0)
        return;

    D3DDevice* device = g_device;
    D3DSurface* target = device->renderTarget;
    if (target)
        D3DResource_AddRef(target);
    D3DSurfaceDesc desc;
    D3DSurface_GetDesc(target, &desc);
    D3DResource_Release(target);
    D3DDevice_SetSeparateAlphaBlendEnable(device, 0);
    XuiRender_Begin(app->deviceContext, 0);

    Matrix44 saved;
    ComObject_CallVf24(app->deviceContext, &saved);
    // The canvas is as high as the target and in the middle of its width. The menus of Klungo's games go with their
    // cabinet, which covers the picture.
    const bool isInCabinet = g_klungosArcade || g_klungosDLC;
    const float scale = isInCabinet ? Layout_CoveringScale()
                                    : static_cast<float>(desc.height) * (1.0f / static_cast<float>(kLayoutHeight));
    Matrix44 view = Matrix44_Scaling(scale, scale, 1.0f);
    view.r[3].x = (static_cast<float>(desc.width) - static_cast<float>(kMenuCanvasWidth) * scale) * 0.5f;
    view.r[3].y = (static_cast<float>(desc.height) - static_cast<float>(kLayoutHeight) * scale) * 0.5f;
    ComObject_CallVf23(app->deviceContext, &view);
    XuiRender_SetCanvas(app->deviceContext, view, static_cast<float>(kMenuCanvasWidth) * scale);
    SceneTable_ForEach(app->sceneTable, firstGroup ? Scene_DrawIfInFirstGroup : Scene_DrawIfInSecondGroup, app);
    XuiRender_SetCanvas(app->deviceContext, view, 0.0f);
    ComObject_CallVf23(app->deviceContext, &saved);
    XuiRender_End(app->deviceContext);
    D3DDevice_SetViewportEnabled(device, 1);
}

// 0x823B3950. Puts the scene's renderWidth x renderHeight rect at its point on screen, by its aligns, and returns the
// camera's distance to the point. The Xbox refines a reciprocal square root estimate once for it.
float UIScene_GetWorldPointRect(UIScene* scene, int32_t* rect)
{
    float screen[2];
    Viewport_ProjectToScreen(&scene->worldPoint.x, screen, &scene->isPointOnScreen, 0, 0, 1.0f, 1.0f, 0.0f, 0);
    float x = 0.0f;
    float y = 0.0f;
    if (scene->isPointOnScreen)
    {
        y = screen[1];
        x = screen[0];
    }
    const Vec4 camera = g_currentCamera ? g_currentCamera->position : Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    const float dx = camera.x - scene->worldPoint.x;
    const float dy = camera.y - scene->worldPoint.y;
    const float dz = camera.z - scene->worldPoint.z;
    const float lengthSq = dx * dx + dy * dy + dz * dz;
    const float distance = lengthSq == 0.0f ? lengthSq : std::sqrt(lengthSq);

    switch (scene->horizontalAlign)
    {
    case 0:
        rect[0] = static_cast<int32_t>(x);
        break;
    case 1:
        rect[0] = static_cast<int32_t>(x - static_cast<float>(static_cast<uint32_t>(scene->renderWidth) >> 1));
        break;
    case 2:
        rect[0] = static_cast<int32_t>(x - static_cast<float>(static_cast<uint32_t>(scene->renderWidth)));
        break;
    default:
        break;
    }
    rect[2] = scene->renderWidth + rect[0];
    switch (scene->verticalAlign)
    {
    case 0:
        rect[1] = static_cast<int32_t>(y);
        break;
    case 1:
        rect[1] = static_cast<int32_t>(y - static_cast<float>(static_cast<uint32_t>(scene->renderHeight) >> 1));
        break;
    case 2:
        rect[1] = static_cast<int32_t>(y - static_cast<float>(static_cast<uint32_t>(scene->renderHeight)));
        break;
    default:
        break;
    }
    rect[3] = scene->renderHeight + rect[1];
    return distance;
}

// 0x8223D808. Draws the scene's own render pass at its point on screen while the point is visible.
void UIScene_DrawAtWorldPoint(UIScene* scene)
{
    if (scene->skipsDrawing || scene->transitionState == 5 || !scene->hasOwnRenderPass || !scene->isPointOnScreen)
        return;
    D3DTexture* const texture = scene->renderTexture;
    int32_t rect[4] = {};
    const float distance = UIScene_GetWorldPointRect(scene, rect);
    Render_DrawTextureAtDepth(rect, texture, g_projectionMatrix, distance);
}

// 0x823B7F68
void SceneTableEntry_DrawAtWorldPoint(void* entry, void*)
{
    const SceneTableEntry* scene = static_cast<const SceneTableEntry*>(entry);
    if (XuiHandleIsValid(scene->object) && !scene->isRemoved)
        UIScene_DrawAtWorldPoint(UIScene_FromObject(scene->object));
}

// 0x823B7C68. Closes the scene when it belongs to the context.
void UIScene_CloseIfOfWorld(void* entry, void* context)
{
    const SceneTableEntry* scene = static_cast<const SceneTableEntry*>(entry);
    if (!XuiHandleIsValid(scene->object) || scene->isRemoved)
        return;
    UIScene* const instance = UIScene_FromObject(scene->object);
    if (instance->ownerWorld != reinterpret_cast<uintptr_t>(context))
        return;
    instance->childSceneId = 0xFFFFFFFF;
    App_CloseScene(instance->app, &instance->sceneId, 1);
}

// 0x823B7CE8. Hands the world to each live scene's OnWorldReturned.
void Scene_OnWorldReturned(void* entry, void* context)
{
    const SceneTableEntry* scene = static_cast<const SceneTableEntry*>(entry);
    if (!XuiHandleIsValid(scene->object) || scene->isRemoved)
        return;
    UIScene_FromObject(scene->object)->OnWorldReturned(reinterpret_cast<uintptr_t>(context));
}

// 0x823B7D58. Tells each live scene that the world was left.
void Scene_OnWorldLeft(void* entry, void* context)
{
    const SceneTableEntry* scene = static_cast<const SceneTableEntry*>(entry);
    if (!XuiHandleIsValid(scene->object) || scene->isRemoved)
        return;
    UIScene_FromObject(scene->object)->OnWorldLeft(reinterpret_cast<uintptr_t>(context));
}

// 0x823B7DC8. Sends the message to the scene, then to its child scenes if the scene is still there.
void App_SendToScene(void* entry, void* context)
{
    const SceneTableEntry* scene = static_cast<const SceneTableEntry*>(entry);
    auto* message = static_cast<XuiMessage*>(context);
    if (!XuiHandleIsValid(scene->object) || scene->isRemoved)
        return;
    XuiSendMessage(scene->object, message);
    if (XuiHandleIsValid(scene->object) && !scene->isRemoved)
        App_SendToChildScenes(scene->object, message);
}

namespace
{
// The body both draw callbacks share: an XUI render message to each drawable scene.
void SendRenderMessage(const SceneTableEntry* entry)
{
    if (!XuiHandleIsValid(entry->object) || entry->isRemoved)
        return;
    UIScene* scene = UIScene_FromObject(entry->object);
    if (scene->skipsDrawing || scene->transitionState == 5 || scene->hasOwnRenderPass)
        return;
    XuiMessage message;
    XuiRenderData data;
    XuiMessage_InitDefaultRender(&message, &data, scene->app->deviceContext);
    XuiSendMessage(scene->object, &message);
}

bool SceneFlag(const SceneTableEntry* entry)
{
    return g_xuiScenes[entry->id >> 16].drawsInSecondGroup != 0;
}
} // namespace

// 0x823B7FB8. Draws the scenes whose XuiSceneDesc::drawsInSecondGroup is clear.
void Scene_DrawIfInFirstGroup(void* entry, void*)
{
    const SceneTableEntry* scene = static_cast<const SceneTableEntry*>(entry);
    if (!SceneFlag(scene))
        SendRenderMessage(scene);
}

// 0x823B8070. Draws the scenes whose XuiSceneDesc::drawsInSecondGroup is set.
void Scene_DrawIfInSecondGroup(void* entry, void*)
{
    const SceneTableEntry* scene = static_cast<const SceneTableEntry*>(entry);
    if (SceneFlag(scene))
        SendRenderMessage(scene);
}

// 0x82228ED0
UIScene* UIScene_FromObject(void* object)
{
    if (!g_sceneClass)
    {
        g_sceneClass = XuiFindClass(u"XuiClass_Scene");
        g_sceneBaseClass = XuiFindClass(u"XuiScene");
    }
    UIScene* scene = nullptr;
    XuiCpp_InstanceFromHandle(object, reinterpret_cast<void**>(&scene));
    return scene;
}

// 0x823B31F0
void UIScene_UnregisterFocus(UIScene* scene)
{
    if (!scene->isOnSceneStacks)
        return;
    SceneStacks_Remove(scene->app->sceneStacks, scene->sceneId, scene->userIndex);
    scene->isOnSceneStacks = 0;
}

// 0x823B3180. A player's scene only goes on the stacks while Profile_FindLocal finds that player.
void UIScene_RegisterFocus(UIScene* scene)
{
    if (scene->isOnSceneStacks)
        return;
    const uint8_t slot = scene->userIndex;
    if (slot != kSharedSceneSlot && !Profile_FindLocal(slot))
        return;
    SceneStacks_Push(scene->app->sceneStacks, scene->sceneId, slot, scene->atBottom);
    scene->isOnSceneStacks = 1;
}

// 0x82247880. Tells every scene whether the world's stopped, updates the three stacks, then XUI's timelines and timers.
void App_Update(App* app)
{
    const bool worldStopped = !(app->activeWorld && app->activeWorld->state == 1) && app->ignoresStoppedWorld == 0;
    struct
    {
        XuiMessage message;
        uint32_t data;
    } message;
    std::memset(&message, 0, sizeof(message));
    XuiMessage_Init(&message.message, 0x08000001);
    XuiObject_XuiMessageSetData(&message.message, &message.data, 4);
    message.message.isWorldStopped = worldStopped;
    message.data = 0x0B0B0B0B;
    SceneTable_ForEach(app->sceneTable, App_SendToScene, &message.message);

    if (!app->holdsSceneStacks && !g_levelLoadState)
    {
        if (app->stackUpdateDelay > 0.0f)
        {
            if (app->activeWorld)
                app->stackUpdateDelay -= g_frameTime;
        }
        else
        {
            for (uint32_t i = 0; i < kSceneStackCount; ++i)
                App_UpdateStack(app, i, worldStopped);
        }
    }

    const float milliseconds = g_frameTime * 1000.0f;
    if (!(milliseconds <= 0.0f))
        XuiTimelines_Advance(milliseconds);
    XuiTimersRun();
    SceneStacks_Update(app->sceneStacks, nullptr);
    ViewportLayoutStack_Update(app->layoutStack, g_frameTime);
}

// 0x823B7A60. Creates the XUI scene with params, or defaults, as its init data; returns its id.
// secondBackScene and firstBackScene become its back scenes 1 and 0.
uint32_t App_LoadScene(App* app, int32_t scene, void** object, SceneOpenParams* params, uint32_t secondBackScene, uint32_t firstBackScene)
{
    SceneOpenParams* init = params;
    if (!params)
    {
        init = static_cast<SceneOpenParams*>(Mem_Alloc(sizeof(SceneOpenParams)));
        init->childSceneId = 0;
        init->initData = nullptr;
        init->slot = kSharedSceneSlot;
        init->ownerWorld = 0;
        init->hasOwnRenderPass = 0;
    }
    init->app = app;
    char16_t scenePath[264];
    char16_t basePath[296];
    XuiAsset_GetPaths(&g_xuiScenes[scene], init->ownerWorld, basePath, scenePath);
    XuiSceneCreate(basePath, scenePath, init, object);
    if (!params)
        Mem_Free(init);
    if (firstBackScene)
        XuiSceneSetBackScene(*object, 0, firstBackScene);
    if (secondBackScene)
        XuiSceneSetBackScene(*object, 1, secondBackScene);
    return UIScene_FromObject(*object)->sceneId;
}

// 0x823B7B50. Loads the scene, navigates to it from canvas and records the time; returns its id.
uint32_t App_OpenScene(App* app, int32_t scene, const void* initData, uint32_t slot, uintptr_t ownerWorld, uint32_t secondBackScene,
                       uint32_t firstBackScene, uint32_t drawsOncePerFrame, uint32_t atBottom)
{
    SceneOpenParams params;
    params.initData = initData;
    params.ownerWorld = ownerWorld;
    params.slot = static_cast<uint8_t>(slot);
    params.childSceneId = -1;
    params.hasOwnRenderPass = 0;
    params.drawsOncePerFrame = drawsOncePerFrame;
    params.atBottom = atBottom;
    void* object = nullptr;
    const uint32_t id = App_LoadScene(app, scene, &object, &params, secondBackScene, firstBackScene);
    XuiSceneNavigateFirst(app->canvas, object, static_cast<uint8_t>(slot));
    app->lastFrameCounter = platform::QueryCounter();
    return id;
}

// 0x82228C08. Calls the callback on every entry of every bucket; removals wait for the walk to end.
void SceneTable_ForEach(SceneTable* table, SceneTableCallback callback, void* context)
{
    for (int i = 0; i < kSceneTableBuckets; ++i)
    {
        SceneTableBucket* bucket = table->buckets[i];
        const Array* entries = bucket->entries;
        ++bucket->walking;
        for (uint8_t* entry = entries->begin; entry < entries->end; entry += entries->elementSize)
            callback(entry, context);
        SceneTableBucket_EndWalk(bucket);
    }
}

// 0x82228C88. Once the last walk ends, drops the entries removed during it, noting their numbers, and re-sorts.
void SceneTableBucket_EndWalk(SceneTableBucket* bucket)
{
    if (--bucket->walking)
        return;
    Array* const removed = bucket->removed;
    if (!Array_Count(removed))
        return;

    auto* const first = reinterpret_cast<SceneTableEntry**>(removed->begin);
    auto* const last = reinterpret_cast<SceneTableEntry**>(removed->end);
    const uint16_t entrySize = bucket->entries->elementSize;
    for (SceneTableEntry** it = first; it < last; ++it)
    {
        SceneTableEntry* const entry = *it;
        auto* const node = static_cast<SceneTableFreeNumber*>(Mem_Alloc(sizeof(SceneTableFreeNumber)));
        node->number = entry->id & 0xFFFF;
        if (!bucket->firstFreeNumber)
            bucket->firstFreeNumber = node;
        if (bucket->lastFreeNumber)
            bucket->lastFreeNumber->next = node;
        bucket->lastFreeNumber = node;
        node->next = nullptr;
        entry->object = nullptr;
        Array_RemoveElement(bucket->entries, entry);

        // The later removed entries moved down by one.
        for (SceneTableEntry** later = it + 1; later < last; ++later)
        {
            if (entry < *later)
                *later = reinterpret_cast<SceneTableEntry*>(reinterpret_cast<uint8_t*>(*later) - entrySize);
        }
    }
    removed->end = removed->begin;

    if (bucket->sorted)
        Array_Sort(bucket->entries, GameApp_CompareHandles);
}

// 0x823BADC0. Orders scene table entries by id.
int GameApp_CompareHandles(const void* a, const void* b)
{
    const uint32_t left = *static_cast<const uint32_t*>(a);
    const uint32_t right = *static_cast<const uint32_t*>(b);
    if (left == right)
        return 0;
    return left >= right ? 1 : -1;
}

// 0x82228E38. A binary search when the bucket is sorted, otherwise a linear one.
SceneTableEntry* SceneTable_Find(SceneTableBucket* bucket, uint32_t sceneId)
{
    const Array* entries = bucket->entries;
    if (bucket->sorted)
    {
        // Array_BinarySearch with an unsigned ascending comparator.
        if (entries->end <= entries->begin)
            return nullptr;
        int32_t low = 0;
        int32_t high = static_cast<int32_t>(Array_Count(entries)) - 1;
        while (low <= high)
        {
            const int32_t middle = (low + high) / 2;
            auto* entry = reinterpret_cast<SceneTableEntry*>(entries->begin + entries->elementSize * middle);
            if (entry->id == sceneId)
                return entry;
            if (entry->id < sceneId)
                low = middle + 1;
            else
                high = middle - 1;
        }
        return nullptr;
    }
    for (uint8_t* entry = entries->begin; entry < entries->end; entry += entries->elementSize)
    {
        if (reinterpret_cast<SceneTableEntry*>(entry)->id == sceneId)
            return reinterpret_cast<SceneTableEntry*>(entry);
    }
    return nullptr;
}

namespace
{
// Inlined in SceneStacks_StackFor and SceneStacks_Remove: whether the profile is one of the session's players.
bool IsSessionPlayer(const Profile* profile)
{
    if (!profile)
        return false;
    for (int32_t i = 0; i < g_session.playerCount; ++i)
    {
        if (g_session.players[i] == profile)
            return true;
    }
    return false;
}

bool SceneFlag(uint32_t sceneId)
{
    return g_xuiScenes[sceneId >> 16].blocksWorldInput != 0;
}
} // namespace

// 0x823BA600. The stack of the slot's session player, or the shared stack 2.
int32_t SceneStacks_StackFor(uint8_t slot)
{
    Profile* profile = Profile_FindLocal(slot);
    if (IsSessionPlayer(profile))
        return static_cast<int32_t>(Player_SlotFromController(profile));
    return 2;
}

// 0x823BA8B0. Pushes the scene onto the slot's stack, or onto all three for slot 255.
void SceneStacks_Push(SceneStacks* stacks, uint32_t sceneId, uint8_t slot, uint32_t atBottom)
{
    const int32_t target = slot == kSharedSceneSlot ? 2 : SceneStacks_StackFor(slot);
    for (int32_t i = 0; i < kSceneStackCount; ++i)
    {
        if (slot != kSharedSceneSlot && i != target)
            continue;
        if (atBottom)
        {
            *static_cast<uint32_t*>(Array_InsertAt(&stacks->stacks[i], 0)) = sceneId;
            if (stacks->broadcastIndices[i] > 0)
                ++stacks->broadcastIndices[i];
        }
        else
        {
            void* element = Array_Push(&stacks->stacks[i]);
            std::memcpy(element, &sceneId, stacks->stacks[i]->elementSize);
        }
    }
    if (SceneFlag(sceneId))
    {
        ++stacks->blockingSceneCount;
        if (!stacks->blocksWorldInput && stacks->blockingSceneCount == 1)
        {
            stacks->blocksWorldInput = 1;
            ++g_worldInputBlockCount;
        }
    }
    SceneStacks_Update(stacks, nullptr);
    if (slot != kSharedSceneSlot)
        stacks->slotStacks[slot] = target;
}

// 0x823BA9D8. Removes the scene from the slot's stack, or from all three for slot 255.
// When it was on top of a stack (or that stack lacked it), the stacks are updated with its object.
void SceneStacks_Remove(SceneStacks* stacks, uint32_t sceneId, uint8_t slot)
{
    int32_t target;
    if (slot == kSharedSceneSlot)
        target = 2;
    else if (IsSessionPlayer(Profile_FindLocal(slot)))
        target = SceneStacks_StackFor(slot);
    else
        target = stacks->slotStacks[slot];

    bool update = false;
    for (int32_t i = 0; i < kSceneStackCount; ++i)
    {
        if (i != target && slot != kSharedSceneSlot)
            continue;
        Array* stack = stacks->stacks[i];
        bool top = true;
        for (int32_t index = static_cast<int32_t>(Array_Count(stack)) - 1; index >= 0; --index)
        {
            uint8_t* element = stack->begin + stack->elementSize * index;
            if (*reinterpret_cast<uint32_t*>(element) == sceneId)
            {
                if (index < stacks->broadcastIndices[i])
                    --stacks->broadcastIndices[i];
                Array_RemoveElement(stack, element);
                break;
            }
            top = false;
        }
        update = update || top;
    }
    if (SceneFlag(sceneId))
    {
        --stacks->blockingSceneCount;
        if (stacks->blocksWorldInput && stacks->blockingSceneCount == 0)
        {
            stacks->blocksWorldInput = 0;
            --g_worldInputBlockCount;
        }
    }
    if (!update)
        return;
    void* object = nullptr;
    if (sceneId != kNoScene)
    {
        const SceneTableEntry* entry = SceneTable_Find(stacks->sceneTable->buckets[sceneId >> 16], sceneId);
        if (entry)
            object = entry->object;
    }
    SceneStacks_Update(stacks, object);
}

// 0x823BA7A8. Broadcasts the message to the slot's stack from the top down, isForTopScene set for the top scene only.
// broadcastIndices tracks the scene being sent to; returns the message's isKeyConsumed.
int32_t App_BroadcastToSceneStack(SceneStacks* stacks, XuiMessage* message, uint8_t slot)
{
    if (slot != kSharedSceneSlot && !Profile_FindLocal(slot))
        slot = kSharedSceneSlot;
    const int32_t i = slot == kSharedSceneSlot ? 2 : SceneStacks_StackFor(slot);
    message->isForTopScene = 1;
    const Array* const stack = stacks->stacks[i];
    stacks->broadcastIndices[i] = static_cast<int32_t>(Array_Count(stack)) - 1;
    while (stacks->broadcastIndices[i] >= 0)
    {
        const Array* const current = stacks->stacks[i];
        uint32_t sceneId;
        std::memcpy(&sceneId, current->begin + current->elementSize * stacks->broadcastIndices[i], sizeof(sceneId));
        if (sceneId != kNoScene)
        {
            const SceneTableEntry* const entry = SceneTable_Find(stacks->sceneTable->buckets[sceneId >> 16], sceneId);
            if (entry && entry->object)
                XuiBroadcastMessage(entry->object, message);
        }
        message->isForTopScene = 0;
        --stacks->broadcastIndices[i];
    }
    stacks->broadcastIndices[i] = -1;
    return message->isKeyConsumed;
}

// 0x82247D88. Hands the focused scene on top of the stack a keystroke, unless a message box blocks the stack.
// Its own keys go to the app's FilterKeystroke first, then down the stack.
void App_UpdateStack(App* app, uint32_t index, bool worldStopped)
{
    SceneStacks* const stacks = app->sceneStacks;
    const uint32_t modals = stacks->modalCount;
    if (modals && !(stacks->modals[modals - 1].mask & (1 << index)))
        return;
    uint32_t i = index;
    if (index < 2 && !Session_GetLocalPlayerInSlot(index, false))
        i = 2;
    const Array* const stack = stacks->stacks[i];
    uint32_t sceneId = kNoScene;
    if (stack->end != stack->begin)
        std::memcpy(&sceneId, stack->end - stack->elementSize, sizeof(sceneId));
    if (sceneId == kNoScene)
        return;
    const UIScene* const scene = App_FindSceneInstance(app->sceneTable, sceneId);
    if (!scene)
        return;
    const uint8_t user = scene->userIndex;
    void* const focus = user == kSharedSceneSlot ? XuiElementGetSharedFocus() : XuiElementGetUserFocus(user);
    if (!focus)
        return;
    platform::Keystroke keystroke;
    const uint32_t flags = (user == kSharedSceneSlot ? 0x40000000u : 0u) | 1u;
    int32_t handled = platform::GetKeystroke(user, flags, &keystroke) == 0;
    if (!handled)
        return;
    if (keystroke.flags & 1)
        handled = app->FilterKeystroke(&keystroke);
    if (!handled)
        return;
    if (keystroke.virtualKey && !(keystroke.flags & 4))
    {
        XuiKeystrokeMessage key;
        XuiMsgInit_FromKeystroke(&key, &keystroke, focus, worldStopped);
        handled = App_BroadcastToSceneStack(stacks, &key.message, user) == 0;
    }
    if (handled)
        XuiInput_SendKeystroke(&keystroke);
}

// 0x822486C8. Gives each stack's top scene its player's focus when the focus isn't in it already, or is in object.
// The shared stack takes it only while its top scene tops every player stack, and the player stacks only otherwise.
void SceneStacks_Update(SceneStacks* stacks, void* object)
{
    constexpr int32_t kSharedStack = 2;
    constexpr uint8_t kAnyUser = 255;
    const auto top = [](const Array* stack) {
        return reinterpret_cast<const uint32_t*>(stack->end - stack->elementSize);
    };

    const Array* shared = stacks->stacks[kSharedStack];
    bool sharedOnTop = shared->end != shared->begin;
    if (sharedOnTop)
    {
        const uint32_t sharedTop = *top(shared);
        for (int32_t i = 0; i < kSceneStackCount; ++i)
        {
            if (i == kSharedStack)
                continue;
            const Array* stack = stacks->stacks[i];
            if (stack->end == stack->begin)
            {
                sharedOnTop = false;
                break;
            }
            sharedOnTop = sharedOnTop && *top(stack) == sharedTop;
        }
    }

    for (int32_t i = kSharedStack; i >= 0; --i)
    {
        const Array* stack = stacks->stacks[i];
        if (stack->end == stack->begin)
        {
            stacks->lastTopScenes[i] = -1;
            continue;
        }
        if (i != kSharedStack && !Session_GetLocalPlayerInSlot(i, false))
            continue;
        const uint32_t sceneId = *top(stack);
        uint8_t user = kAnyUser;
        bool take = sharedOnTop;
        if (i != kSharedStack)
        {
            const int32_t pad = Session_GetLocalPlayerInSlot(i, false)->padIndex;
            user = static_cast<uint8_t>(pad);
            if (pad != kAnyUser)
                take = Profile_FindLocal(pad) && !sharedOnTop;
        }
        if (!take)
            continue;

        void* topObject = nullptr;
        if (sceneId != kNoScene)
        {
            const SceneTableEntry* entry = SceneTable_Find(stacks->sceneTable->buckets[sceneId >> 16], sceneId);
            topObject = entry ? entry->object : nullptr;
        }
        bool refocus = true;
        if (void* focus = XuiElementGetUserFocus(user))
        {
            if (object)
                refocus = XuiElement_HasDescendant(object, focus) != 0;
            else
                refocus = !(topObject == focus || XuiElement_HasDescendant(topObject, focus));
        }
        if (!refocus)
            continue;
        UIScene* scene = App_FindSceneInstance(stacks->sceneTable, sceneId);
        if (scene && scene->userIndex == user && !XuiElement_FocusForUser(scene->object, user) && stacks->onFocusTaken)
            stacks->onFocusTaken(stacks->lastTopScenes[i], sceneId, stacks->focusContext);
        stacks->lastTopScenes[i] = static_cast<int32_t>(sceneId);
    }
}

// 0x823B8348. Closes the in-game scenes of each local player the entry's viewports belong to.
void IngameView_CloseViewportScenes(ViewportLayoutStack* owner, ViewportLayoutEntry* entry)
{
    // Scene handles in the order they're closed, as indices into IngameView::sceneIds.
    static constexpr uint8_t kCloseOrder[] = {0,  1,  3,  2,  4,  6,  7,  10, 11, 12, 13, 16, 17, 18, 19,
                                              20, 22, 23, 25, 26, 8,  9,  21, 5,  14, 15, 24, 27, 28, 29};
    for (uint32_t i = 0; i < entry->viewportCount; ++i)
    {
        const ViewportLayoutEntry* top = ViewportLayoutStack_GetTop(owner);
        Profile* player = Session_GetLocalPlayerInSlot(top->playerSlots[i], false);
        if (!player)
            continue;
        IngameView* view = IngameView_FromPlayer(owner, entry, player);
        if (!view)
            continue;
        for (const uint8_t index : kCloseOrder)
            UIScene_CloseSceneHandle(view, &view->sceneIds[index], 1);
    }
}

// 0x82D90C50
XuiPackageSlot g_xuiPackages[kXuiPackageCount] = {
    {"BanjoX_ProjectMenu", nullptr, 1, nullptr, 0, "banjox_projectmenu", 0, 0},
    {"BanjoX_Skins", nullptr, 1, nullptr, 0, "banjox_skins", 0, 0},
    {"BanjoX_Ingame", nullptr, 0, nullptr, 0, "banjox_ingame", 0, 0},
    {"BanjoX_Core", nullptr, 1, nullptr, 0, "banjox_core", 0, 0},
    {"BanjoX_CoreMP", nullptr, 0, nullptr, 0, "banjox_coremp", 0, 0},
    {"BanjoX_Frontend", nullptr, 0, nullptr, 0, "banjox_frontend", 0, 0},
    {"BanjoX_Garage", nullptr, 0, nullptr, 0, "banjox_garage", 0, 0},
    {"BanjoX_Challenge", nullptr, 0, nullptr, 0, "banjox_challenge", 0, 0},
    {"BanjoX_ShowdownTown", nullptr, 0, nullptr, 0, "banjox_showdowntown", 0, 0},
    {"BanjoX_Intros", nullptr, 0, nullptr, 0, "banjox_intros", 0, 0},
    {"BanjoX_Quiz", nullptr, 0, nullptr, 0, "banjox_quiz", 0, 0},
    {"BanjoX_TU15", nullptr, 1, nullptr, 0, "banjoxdlc_tu15", 0, 0},
    {"BanjoXDLC_KlungosDLC", nullptr, 0, nullptr, 0, "banjoxdlc_klungosdlc", 0, 0},
    {"BanjoXDLC_Skins", nullptr, 1, nullptr, 0, "banjoxdlc_skins", 0, 0},
    {"BanjoXDLC_MP", nullptr, 0, nullptr, 0, "banjoxdlc_mp", 0, 0},
    {"BanjoXDLC_Ingame", nullptr, 0, nullptr, 0, "banjoxdlc_ingame", 0, 0},
    {"ProjectMenu", nullptr, 1, nullptr, 0, "common_projectmenu", 0, 0},
    {"Shared", nullptr, 1, nullptr, 0, "common_shared", 0, 0},
    {"Skins", nullptr, 1, nullptr, 0, "common_skins", 0, 0},
};

// 0x82D98728
XuiAssetDesc g_skinAsset = {2, 0xB, "generated", 2, "", 1};

// 0x82D98940
XuiAssetDesc g_typefaceAssets[2] = {
    {3, 0x11, "digistrip", 1, "Common DigiStrip", std::bit_cast<uint32_t>(0.2f)},
    {3, 0x11, "arial", 1, "Common Arial", 0},
};

namespace
{
constexpr int32_t kUnexpected = static_cast<int32_t>(0x8000FFFF);     // E_UNEXPECTED
constexpr int32_t kInvalidArgument = static_cast<int32_t>(0x80070057); // E_INVALIDARG
constexpr int32_t kOutOfMemory = static_cast<int32_t>(0x8007000E);     // E_OUTOFMEMORY
constexpr int32_t kNoResourcePath = static_cast<int32_t>(0x80300012);
constexpr uint32_t kSkinChangedMessage = 9;
constexpr uint32_t kSeekSet = 1;
constexpr uint32_t kSeekCurrent = 2;
constexpr uint32_t kSeekEnd = 4;

// A scene table bucket's first entry's id, or kNoScene when it's empty.
uint32_t FirstSceneId(const SceneTableBucket* bucket)
{
    const Array* const entries = bucket->entries;
    if (entries->end == entries->begin)
        return kNoScene;
    const auto* const first = reinterpret_cast<const SceneTableEntry*>(entries->begin);
    return first ? first->id : kNoScene;
}

// Parses the hex number after the prefix; false when there's none.
bool ParseHexHandle(const char16_t* text, uint32_t* value)
{
    *value = 0;
    const char16_t* c = text;
    for (;; ++c)
    {
        uint32_t digit;
        if (*c >= u'0' && *c <= u'9')
            digit = *c - u'0';
        else if (*c >= u'A' && *c <= u'F')
            digit = *c - u'A' + 10u;
        else if (*c >= u'a' && *c <= u'f')
            digit = *c - u'a' + 10u;
        else
            break;
        *value = *value * 16 + digit;
    }
    return c != text || !*text; // empty text counts as 0, as swscanf's EOF did
}

bool HasPrefix(const char16_t* text, std::u16string_view prefix)
{
    return std::u16string_view(text).substr(0, prefix.size()) == prefix;
}
} // namespace

// 0x823BADF0. Makes the 107 buckets, each with a sorted array of 12-byte entries and one of removed pointers.
SceneTable* SceneTable_Create(SceneTable* table)
{
    table->buckets = static_cast<SceneTableBucket**>(Mem_Alloc(sizeof(SceneTableBucket*) * kSceneTableBuckets));
    for (int i = 0; i < kSceneTableBuckets; ++i)
    {
        auto* const bucket = static_cast<SceneTableBucket*>(Mem_Alloc(sizeof(SceneTableBucket)));
        if (bucket)
        {
            bucket->entries = Array_Create(sizeof(SceneTableEntry), 10);
            bucket->entries->growBy = 10;
            bucket->removed = Array_Create(sizeof(SceneTableEntry*), 10);
            bucket->walking = 0;
            bucket->sorted = 1;
            bucket->firstFreeNumber = nullptr;
            bucket->lastFreeNumber = nullptr;
        }
        table->buckets[i] = bucket;
    }
    return table;
}

// 0x823BAE98. Closes the bucket's scenes through the global app, first entry first, until none is left or one
// won't close.
void SceneStack_CloseAllScenes(SceneTable* table, int32_t bucket)
{
    uint32_t sceneId = FirstSceneId(table->buckets[bucket]);
    while (sceneId != kNoScene)
    {
        const uint32_t closing = sceneId;
        App_CloseScene(g_app, &sceneId, 1);
        sceneId = FirstSceneId(table->buckets[bucket]);
        if (sceneId == closing)
            break;
    }
}

// 0x823BACF8. Zeroes the bucket's entries inside a walk, so ending it drops the removed ones, then frees the
// list of free numbers.
void SceneTableBucket_Clear(SceneTableBucket* bucket)
{
    Array* const entries = bucket->entries;
    ++bucket->walking;
    std::memset(entries->begin, 0, entries->end - entries->begin);
    SceneTableBucket_EndWalk(bucket);
    while (SceneTableFreeNumber* const node = bucket->firstFreeNumber)
    {
        if (bucket->firstFreeNumber == bucket->lastFreeNumber)
            bucket->lastFreeNumber = nullptr;
        bucket->firstFreeNumber = node->next;
        node->next = nullptr;
        Mem_Free(node);
    }
}

// 0x823B6EE8. The XUI module's part sets the counter's frequency and start, and owns the renderer.
App::App()
{
    canvas = nullptr;
    deviceContext = nullptr;
    isInitialised = 0;
    ownsDeviceContext = 1;
    unk18 = 0;
    hasSkinVisuals = 0;
    hasDefaultTypeface = 0;
    unk38 = 0;
    void* const table = Mem_Alloc(sizeof(SceneTable));
    sceneTable = table ? SceneTable_Create(static_cast<SceneTable*>(table)) : nullptr;

    auto* const stacks = static_cast<SceneStacks*>(Mem_Alloc(sizeof(SceneStacks)));
    if (stacks)
    {
        stacks->blocksWorldInput = 0;
        stacks->blockingSceneCount = 0;
        for (int i = 0; i < kSceneStackCount; ++i)
        {
            stacks->lastTopScenes[i] = -1;
            stacks->stacks[i] = Array_Create(sizeof(uint32_t), 10);
            stacks->broadcastIndices[i] = -1;
        }
        stacks->sceneTable = sceneTable;
        stacks->onFocusTaken = nullptr;
        stacks->focusContext = nullptr;
        stacks->modalCount = 0;
        for (int32_t& slot : stacks->slotStacks)
            slot = 2;
    }
    sceneStacks = stacks;

    auto* const owner = static_cast<ViewportLayoutStack*>(Mem_Alloc(sizeof(ViewportLayoutStack)));
    if (owner)
    {
        InlineArray_Init(&owner->entries, sizeof(ViewportLayoutEntry), 3, 0);
        owner->app = this;
    }
    layoutStack = owner;
    awaitsSkinVisuals = 1;
    activeWorld = nullptr;
    holdsSceneStacks = 0;
    ignoresStoppedWorld = 0;
    stackUpdateDelay = 0.0f;
}

// 0x8255C0A8 is the deleting form: the destructor and Mem_Free.
// 0x823B7058. Closes and frees the scene table, then the stacks and the owner, and unloads every package. The
// Xbox frees only the first two stacks.
App::~App()
{
    SceneTable* const table = sceneTable;
    for (int i = 0; i < kSceneTableBuckets; ++i)
        SceneStack_CloseAllScenes(table, i);
    if (table)
    {
        for (int i = 0; i < kSceneTableBuckets; ++i)
        {
            SceneTableBucket* const bucket = table->buckets[i];
            if (!bucket)
                continue;
            SceneTableBucket_Clear(bucket);
            Mem_Free(bucket->entries);
            bucket->entries = nullptr;
            Mem_Free(bucket->removed);
            bucket->removed = nullptr;
            Mem_Free(bucket);
        }
        if (table->buckets)
            Mem_Free(table->buckets);
        Mem_Free(table);
    }
    if (SceneStacks* const stacks = sceneStacks)
    {
        for (int i = 0; i < 2; ++i)
            Mem_Free(stacks->stacks[i]);
        Mem_Free(stacks);
    }
    if (ViewportLayoutStack* const owner = layoutStack)
    {
        InlineArray_Free(&owner->entries);
        Mem_Free(owner);
    }
    holdsSceneStacks = 0;
    stackUpdateDelay = 0.0f;
    for (int i = 0; i < kXuiPackageCount; ++i)
        XuiPackage_Unload(i);
}

// 0x823B7550. XUI's HTML classes, the buttons and the loading scene, then the game's.
int32_t App::RegisterXuiClasses()
{
    XuiHtmlRegister();
    XuiClass_Button_c_RegisterClasses();
    Common_Shared_Loading_RegisterClasses();
    RegisterGameClasses();
    return 0;
}

// 0x826B9BD0
int32_t App::FilterKeystroke(platform::Keystroke*)
{
    return 1;
}

// 0x824E3AD0
void App::OnStarted() {}

// 0x824E3AD0
void App::OnShutdown() {}

// 0x8255BFF0
int32_t GameApp::RegisterGameClasses()
{
    IngameAll_RegisterClasses();
    return MainMenu_RegisterClasses();
}

// 0x8255C018
int32_t GameApp::UnregisterGameClasses()
{
    IngameAll_UnregisterClasses();
    return MainMenu_UnregisterClasses();
}

namespace
{
// Unregisters the classes in order, giving the last one's result.
template <size_t Count>
int32_t UnregisterXuiClassList(const char16_t* const (&names)[Count])
{
    int32_t result = 0;
    for (const char16_t* const name : names)
        result = XuiUnregisterClass(name);
    return result;
}
} // namespace

// 0x823B75A0. The status dial's class stays registered.
int32_t App::UnregisterXuiClasses()
{
    static constexpr const char16_t* kNames[] = {
        u"XuiClass_Button_c",         u"XuiClass_DynamicTexture_c", u"XuiClassList_c",
        u"XuiClass_Scene",            u"XuiClass_MessageBox",       u"XuiClass_SpeechBubble",
        u"XuiClass_FaceButtonMenu_c", u"XuiClass_Slider_c",         u"Common_Shared_Loading",
        u"CommonSharedVideo",
    };
    XuiHtmlControl_UnregisterClasses();
    UnregisterXuiClassList(kNames);
    UnregisterGameClasses();
    return 0;
}

// 0x825A5398
int32_t IngameAll_UnregisterClasses()
{
    static constexpr const char16_t* kNames[] = {
        u"IngameAll",
        u"FaceButtonMenu_c",
        u"Ingame_FullButtonMenu_c",
        u"Frontend_FullButtonMenu_c",
        u"Ingame_DialogDisplay_c",
        u"Frontend_DialogDisplay_c",
        u"Frontend_MultiPlayer_MenuTipsDialog_c",
        u"LoadVehicleDisplay_ListVehicles_c",
        u"LoadVehicleDisplay_ListComponents_c",
        u"LoadVehicleDisplay_ListCategories_c",
        u"IngameLoadVehicleDisplay_c",
        u"FrontendLoadVehicleDisplay_c",
        u"TextDisplay_c",
        u"RewindDial_c",
        u"VehicleDials_c",
        u"CrossHair_c",
        u"IngameLoading_c",
        u"Map_c",
        u"MPPlayerText_c",
        u"EditorDisplay_c",
        u"ComponentInfoDisplay_ListCategories_c",
        u"ComponentInfoDisplay_ListSettings_c",
        u"ComponentInfoDisplay_ListComponents_c",
        u"ComponentInfoDisplay_c",
        u"HealthIndicator_c",
        u"BanjoHealthIndicator_c",
        u"InfoPointDisplay_c",
        u"MPTimer_c",
        u"ComboLock_c",
        u"NotesDisplay_c",
        u"FinishPositions_c",
        u"PortalInfo_c",
        u"ReturnUI_c",
        u"BoggysGym_c",
        u"TrophyThomas_c",
        u"TrophyThomas_ListChallenges",
        u"TrophyThomas_ListToolBar",
        u"WarpPadMenu_c",
        u"WarpPadMenu_ListWarpPads",
        u"HumbaShop_c",
        u"JinjoBingo_c",
        u"BingoSquare",
        u"KlungosArcadeSplashScreen_c",
        u"KlungosArcadeMainMenu_c",
        u"KlungosArcadeLevelMenu_c",
        u"KlungosArcadeCredits_c",
        u"KlungosArcadeLevelWon_c",
        u"KlungosArcadeGamePaused_c",
        u"KlungosDLCSplashScreen_c",
        u"KlungosDLCMainMenu_c",
        u"KlungosDLCLevelMenu_c",
        u"KlungosDLCCredits_c",
        u"KlungosDLCLevelWon_c",
        u"KlungosDLCGamePaused_c",
        u"CommonShop",
        u"CommonShop_MenuList",
        u"ChallengeInfo_c",
        u"ChallengeStartDisplay_c",
        u"ChalScoreTime_c",
        u"ScoreTimeAward_c",
        u"ChallengeCountdown_c",
        u"MultiPlayerCollectPoints_c",
        u"GaragePreviewer_c",
        u"GaragePartsDisplay_c",
        u"GaragePartsDisplay_ListClasses_c",
        u"GaragePartsDisplay_ListEntries_c",
        u"GaragePaintsDisplay_c",
        u"GaragePaintsDisplay_ListColours_c",
        u"GarageBlueprintsDisplay_c",
        u"GarageGuidesDisplay_c",
        u"GarageModeDisplay_c",
        u"IntroMovieDisplay_NuttyAcres_c",
        u"IntroMovieDisplay_CPU_c",
        u"IntroMovieDisplay_Banjoland_c",
        u"IntroMovieDisplay_WorldOfSport_c",
        u"IntroMovieDisplay_Terrorium_c",
        u"IntroMovieDisplay_SpiralMountain_c",
        u"IntroMovieDisplay_ShowdownTown_c",
        u"IntroMovieDisplay_DLC1_c",
        u"Xui_IngameContainer_c",
        u"Xui_IngameContainer_SP",
        u"Xui_IngameContainer_MPHorz",
        u"Xui_IngameContainer_MPVert",
        u"ListMsgBox_c",
        u"FrontendListMsgBox_c",
        u"ListMsgBox_List_c",
        u"Ingame_MsgBox_c",
        u"Frontend_MsgBox_c",
        u"Xui_IngameView_SP_c",
        u"Xui_IngameView_MPHorz_c",
        u"Xui_IngameView_MPVert_c",
    };
    return UnregisterXuiClassList(kNames);
}

// 0x82570A78
int32_t MultiPlayerMenu_c_UnregisterClasses()
{
    static constexpr const char16_t* kNames[] = {
        u"MultiPlayerMenu_c",
        u"MultiPlayerMenu_MainMenu_c",
        u"MultiPlayerMenu_NetworkMenu_c",
        u"MultiPlayerMenu_MatchTypeMenu_c",
        u"MultiPlayerMenu_AdvancedOptionsMenu_c",
        u"MultiPlayerMenu_MatchMakingOptionsMenu_c",
        u"MultiPlayerMenu_PrivateSeriesTypeMenu_c",
        u"MultiPlayerMenu_SpecificChallengeMenu_c",
        u"MultiPlayerMenu_SeriesSpecificChallengeMenu_c",
        u"MultiPlayerMenu_VehicleTypeMenu_c",
        u"MultiPlayerMenu_TeamPlayMenu_c",
        u"MultiPlayerMenu_ChallengeTypeMenu_c",
        u"MultiPlayerMenu_PartyList_c",
        u"MultiPlayerMenu_FriendsList_c",
        u"MultiPlayerMenu_MatchList_c",
        u"MultiPlayerMenu_StartLobby_c",
        u"MultiPlayerMenu_PrivateCustomSeriesMenu_c",
        u"MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c",
        u"MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c",
        u"MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c",
        u"MultiPlayerMenu_ComponentOptionsMenu_c",
    };
    return UnregisterXuiClassList(kNames);
}

// 0x8255DA58. The multiplayer menu's classes go between MultiPlayerDuringChallenge and MultiPlayerPostGameResults.
int32_t MainMenu_UnregisterClasses()
{
    static constexpr const char16_t* kBefore[] = {
        u"MainMenu",
        u"MainMenuMultiPlayer_c",
        u"Pause",
        u"Pause_ToolBarList",
        u"Pause_GameSettingsMenuList",
        u"Pause_PhotosAndVideosMenuList",
        u"Pause_PlayerList",
        u"ChallengeSelect",
        u"ChallengeSelect_ListChallenges",
        u"ComponentSelection",
        u"ComponentSelection_ListComponents",
        u"MultiPlayerPause",
        u"MultiPlayerDuringChallenge",
    };
    static constexpr const char16_t* kAfter[] = {
        u"MultiPlayerPostGameResults",
        u"FakePauseScreen",
        u"Photos",
        u"Photos_PhotoAlbum",
        u"VehicleTypeList",
        u"PictureTypeList",
        u"PhotoDownload_LevelList",
        u"PhotoDownload_SearchWho",
        u"PhotoDownload_Age",
        u"PhotoDownload_Rating",
        u"Photo_Rating",
        u"Replays",
        u"Replays_Album",
        u"Replays_Upload",
        u"Replays_Friends",
        u"StartMenu",
        u"StartMenu_ToolBarList",
        u"StartMenu_SinglePlayer",
        u"StartMenu_MultiPlayer",
        u"StartMenu_PhotosAndVideos_c",
        u"MultiPlayerLoading_c",
        u"MultiPlayerMenu_GameInfo_c",
        u"MultiPlayerMenu_GameInfo_ComponentOptionsList_c",
        u"MultiPlayerMenu_MatchStarting_c",
        u"MultiPlayerResults",
        u"MultiPlayerTeamResults_List",
        u"MultiPlayerPlayerResults_List",
        u"MultiPlayerSeriesPlayerResults_List",
        u"MultiPlayerSeriesTeamResults_List",
        u"StartScreen",
        u"LoadingTips",
        u"MultiPlayerCoopResults",
        u"MultiPlayerCoopResults_List",
        u"AudioSettings",
        u"ControlSettings",
        u"DisplaySettings",
        u"GameInformation",
        u"GameInformationMenuList",
        u"WorldToolBar",
        u"LeaderboardSelectionList",
        u"Leaderboard",
        u"GameStatsList",
        u"ShowdownTownDetailedStatsList",
        u"ProgressBox",
    };
    UnregisterXuiClassList(kBefore);
    MultiPlayerMenu_c_UnregisterClasses();
    return UnregisterXuiClassList(kAfter);
}

// 0x8255BFB0
void GameApp::OnStarted()
{
    HtmlText_Init();
}

// The vtable holds HtmlText_Shutdown itself here.
void GameApp::OnShutdown()
{
    HtmlText_Shutdown();
}

// 0x8255C040
void GameApp_Create(void*, App** app)
{
    *app = new GameApp();
}

// 0x823B6AC0. With the renderer its own, makes the device context and initialises XUI; then registers the
// classes and makes the canvas, uninitialising on failure.
int32_t GameApp_InitXui(App* app)
{
    if (app->ownsDeviceContext)
    {
        if (!app->deviceContext)
        {
            const int32_t result = XuiRenderCreateDC(&app->deviceContext);
            if (result < 0)
                return result;
        }
        XuiInitParams params = {};
        params.size = 12;
        const int32_t result = XuiInit(&params);
        if (result < 0)
        {
            XuiRenderDestroyDC(app->deviceContext);
            app->deviceContext = nullptr;
            return result;
        }
    }
    app->isInitialised = 1;
    int32_t result = app->RegisterXuiClasses();
    if (result >= 0)
    {
        result = app->CreateMainCanvas();
        if (result >= 0)
            return 0;
    }
    app->Uninit();
    return result;
}

// 0x823B7188. XUI's texture loader: a name holding "aid" is a texture of the packages, "dbtexture://" a texture
// asset's address and "d3dtexture://" a D3D texture's.
int32_t GameApp_LoadTexture(void*, const char16_t* name, XuiTextureInfo* info, D3DTexture** texture)
{
    const std::u16string_view path(name);
    const size_t aid = path.find(u"aid");
    if (aid != std::u16string_view::npos)
    {
        char assetName[128];
        WString_ToAscii(assetName, name + aid, sizeof(assetName));
        assetName[sizeof(assetName) - 1] = '\0';
        AssetId id = AssetId_FromName(assetName, 0);
        TextureRecord* const record = XuiPackage_FindTexture(&id);
        D3DTexture* found = nullptr;
        TextureResource_D3DTexture(reinterpret_cast<const TextureAsset*>(record), &found);
        *texture = found;
        info->width = TextureRecord_GetWidth(record);
        info->height = TextureRecord_GetHeight(record);
        uint32_t format = 0;
        TextureRecord_GetFormat(record, &format);
        info->format = format;
    }
    else
    {
        D3DTexture* found = nullptr;
        uint32_t handle = 0;
        if (HasPrefix(name, u"dbtexture://"))
        {
            if (ParseHexHandle(name + std::char_traits<char16_t>::length(u"dbtexture://"), &handle))
                TextureResource_D3DTexture(reinterpret_cast<const TextureAsset*>(Caff_Pointer(handle)), &found);
        }
        else if (HasPrefix(name, u"d3dtexture://"))
        {
            if (ParseHexHandle(name + std::char_traits<char16_t>::length(u"d3dtexture://"), &handle))
                found = reinterpret_cast<D3DTexture*>(Caff_Pointer(handle));
        }
        if (found)
        {
            *texture = found;
            D3DResource_AddRef(found);
            XGTextureDesc desc;
            D3DTexture_WriteLevel(found, 0, &desc);
            info->format = desc.format;
            info->height = desc.height;
            info->width = desc.width;
        }
    }
    info->usage = 0;
    info->depth = 1;
    info->levelCount = 1;
    info->resourceType = 3;
    return 0;
}

// 0x823B6A40
int32_t XuiCanvas_BroadcastSkinChanged(void* canvas)
{
    XuiMessage message;
    XuiMessage_Init(&message, kSkinChangedMessage);
    return XuiBroadcastMessage(canvas, &message);
}

// 0x823B7338. Starts XUI on the device, sizes the canvas to the back buffer, reloads the loaded packages,
// registers the asset protocol, typefaces and video, then loads the skin. XUI is told of a 1280x720 back buffer.
bool GameApp_Start(App* app)
{
    D3DPresentParameters parameters;
    Display_BuildPresentParameters(&g_displaySettings, &parameters);
    parameters.backBufferWidth = kMenuCanvasWidth;
    parameters.backBufferHeight = kLayoutHeight;
    if (XuiRenderInitShared(g_device, &parameters, GameApp_LoadTexture) >= 0)
    {
        if (GameApp_InitXui(app) < 0)
            XuiRenderUninitShared();
    }
    XuiElementSetBounds(app->canvas, static_cast<float>(parameters.backBufferWidth),
                        static_cast<float>(parameters.backBufferHeight));

    for (int i = 0; i < kXuiPackageCount; ++i)
    {
        if (!g_xuiPackages[i].loadedData)
            continue;
        const char* const name = g_xuiPackages[i].loadedBy;
        XuiPackage_Unload(i);
        XuiPackage_Load(i, name);
    }

    if (AssetManagerProtocol* const protocol = new AssetManagerProtocol())
    {
        uint64_t unused = 0;
        if (XuiResourceRegisterProtocol(protocol, &unused) < 0)
            delete protocol;
    }
    for (int i = 0; i < 2; ++i)
        XuiTypeface_Register(app, i, i == 0);
    const int32_t video = XuiVideo_Register();

    char16_t prefix[260];
    char16_t basePath[264];
    char16_t scenePath[296];
    XuiAsset_GetPaths(&g_skinAsset, 0, basePath, scenePath);
    WString_Printf(prefix, 260, u"%hs", g_skinAsset.familyOrPrefix);
    XuiFreeVisuals(nullptr);
    int32_t skin = XuiLoadVisualFromBinary(basePath, prefix);
    if (skin >= 0)
    {
        skin = 0;
        app->hasSkinVisuals = 1;
    }
    if (g_skinAsset.fontSizeBits && skin >= 0)
        skin = XuiCanvas_BroadcastSkinChanged(app->canvas);
    if (app->hasSkinVisuals)
        app->awaitsSkinVisuals = 0;
    app->OnStarted();
    return video >= 0 && skin >= 0;
}

// 0x823B6570
void AssetManagerProtocol::AddRef()
{
    ++refCount;
}

// 0x823B6580
int32_t AssetManagerProtocol::Release()
{
    return --refCount;
}

// 0x823B6598
const char16_t* AssetManagerProtocol::GetName()
{
    return u"assetMan";
}

// 0x826B9BD0
int32_t AssetManagerProtocol::CanRegister()
{
    return 1;
}

// 0x823B65A8. Resets the references to one.
int32_t AssetManagerProtocol::OnRegister()
{
    refCount = 0;
    AddRef();
    return 0;
}

// 0x823B6498. Opens a stream over the asset the path names.
int32_t AssetManagerProtocol::Open(const char16_t* path, AssetStream** stream)
{
    *stream = nullptr;
    if (!path || !*path)
        return kNoResourcePath;
    char name[128];
    WString_ToAscii(name, path, sizeof(name));
    name[sizeof(name) - 1] = '\0';
    AssetId id = AssetId_FromName(name, 0);
    if (!id)
        return kInvalidArgument;
    AssetStream* const opened = new AssetStream(this, &id);
    if (!opened)
        return kOutOfMemory;
    AddRef();
    *stream = opened;
    return 0;
}

// 0x82A5A990
int32_t AssetManagerProtocol::vf6()
{
    return static_cast<int32_t>(0x80004001); // E_NOTIMPL
}

// 0x823B65E0. Holds the protocol and loads the asset; the stream starts with one reference.
// The only assets read this way are XUIZ packages, which keep the Xbox's byte order.
AssetStream::AssetStream(AssetManagerProtocol* protocol, const AssetId* id)
{
    ownerProtocol = protocol;
    refCount = 0;
    readPosition = 0;
    protocol->AddRef();
    assetId = *id;
    assetData = static_cast<const uint8_t*>(Asset_Get(&assetId, 0));
    assetSize = static_cast<uint32_t>(assetData[8]) << 24 | static_cast<uint32_t>(assetData[9]) << 16 |
            static_cast<uint32_t>(assetData[10]) << 8 | assetData[11];
    ++refCount;
}

// 0x823B6730
void AssetStream::AddRef()
{
    ++refCount;
}

// 0x823B6740
int32_t AssetStream::Release()
{
    const int32_t left = --refCount;
    if (!left)
        delete this;
    return left;
}

// 0x828C35C8
AssetManagerProtocol* AssetStream::GetProtocol()
{
    return ownerProtocol;
}

// 0x823B6790
int32_t AssetStream::SetProtocol(AssetManagerProtocol* protocol)
{
    ownerProtocol->Release();
    ownerProtocol = protocol;
    protocol->AddRef();
    return 0;
}

// 0x82B6D870
uint32_t AssetStream::GetTotalSize()
{
    return assetSize;
}

// 0x823B67F8
uint32_t AssetStream::GetRemaining()
{
    return assetSize - readPosition;
}

// 0x823B6858
int32_t AssetStream::Read(void* out, uint32_t size, uint32_t* read)
{
    const uint32_t remaining = GetRemaining();
    if (size >= remaining)
        size = remaining;
    std::memcpy(out, assetData + readPosition, size);
    readPosition += size;
    *read = size;
    return 0;
}

// 0x823B68C8
int32_t AssetStream::Seek(uint32_t origin, int32_t offset)
{
    int32_t position = offset;
    if (!(origin & kSeekSet))
    {
        if (origin & kSeekCurrent)
            position = static_cast<int32_t>(readPosition) + offset;
        else if (origin & kSeekEnd)
            position = static_cast<int32_t>(assetSize) - offset - 1;
        else
            return kInvalidArgument;
    }
    if (position < 0 || static_cast<int32_t>(assetSize) <= position)
        return kInvalidArgument;
    readPosition = static_cast<uint32_t>(position);
    return 0;
}

// 0x82656BD8
int32_t AssetStream::GetMemory(const uint8_t** data)
{
    *data = assetData;
    return 0;
}

// 0x823B6808
int32_t AssetStream::ReleaseMemory()
{
    if (!assetData)
        return kUnexpected;
    Asset_Release(const_cast<uint8_t*>(assetData));
    assetData = nullptr;
    return 0;
}

// 0x826B9BC8
int32_t AssetStream::vf10()
{
    return 0;
}

// 0x823B6690 is the deleting form: the destructor and Mem_Free.
// 0x823B66E0. Lets go of the protocol and the asset.
AssetStream::~AssetStream()
{
    ownerProtocol->Release();
    ReleaseMemory();
}
