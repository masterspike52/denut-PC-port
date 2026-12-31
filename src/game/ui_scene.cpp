#include "game/app.h"

#include <cstring>

#include "core/array.h"
#include "core/frame_timer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/display.h"
#include "game/game_main.h"
#include "game/loading_screen.h"
#include "game/movie.h"
#include "game/profiles.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "libraries/xmedia.h"
#include "libraries/xui.h"

void* g_buttonBaseClass;
void* g_buttonClass;
void* g_sharedLoadingBaseClass;
void* g_sharedLoadingClass;
void* g_sharedVideoBaseClass;
void* g_sharedVideoClass;

namespace
{
constexpr int32_t kEFail = static_cast<int32_t>(0x80004005u);
constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);

constexpr uint32_t kMessageRender = 0;
constexpr uint32_t kMessageDestroy = 10;
constexpr uint32_t kMessageIsFocusTarget = 11;
constexpr uint32_t kMessageSetFocus = 12;
constexpr uint32_t kMessageKillFocus = 13;
constexpr uint32_t kMessageNotify = 14;
constexpr uint32_t kMessageResize = 16;
constexpr uint32_t kMessageInit = 19;
constexpr uint32_t kMessageTransitionStart = 29;
constexpr uint32_t kMessageTransitionEnd = 30;
constexpr uint32_t kMessageNavigate = 2022;
constexpr uint32_t kMessageUpdate = 0x08000001;
constexpr uint32_t kMessageWorld = 0x08000004;

constexpr int32_t kNotifyPress = 1;
constexpr int32_t kNotifyFocusMoved = 4;
constexpr int32_t kNotifyPressing = 7;
constexpr int32_t kKeyMenuA = 22592;

constexpr int32_t kStateShown = 0;
constexpr int32_t kStateGone = 5;

constexpr uint32_t kReleaseResources = 5;
constexpr uint32_t kRenderTargetFormat = 0x18280186; // A8R8G8B8
constexpr uint32_t kTextureType = 3;
constexpr int32_t kAlign = 32;

constexpr uint32_t kVideoTimer = 0x0B0B0B0B;
constexpr int32_t kPlayerStopped = 1;
constexpr int32_t kPlayerPlaying = 3;
constexpr int32_t kPlayerEnded = 7;

// Inlined at both of its uses: drops the scene's render pass and its texture.
void ReleaseRenderTarget(UIScene* scene)
{
    Device_UnbindTextures(g_device);
    // The Xbox hands the 60 bytes to DoNothing and never frees them.
    Mem_Free(scene->renderTarget);
    scene->renderTarget = nullptr;
    Resource_UnbindAndRelease(&scene->renderTexture);
}

// Inlined in both notify handlers: the XuiClass_Button_c class, found once.
void* ButtonClass()
{
    if (!g_buttonClass)
    {
        g_buttonClass = XuiFindClass(u"XuiClass_Button_c");
        g_buttonBaseClass = XuiFindClass(u"XuiButton");
    }
    return g_buttonClass;
}

// Inlined twice in SceneStacks_IsFocusTarget.
void* SceneObject(const SceneStacks* stacks, uint32_t sceneId)
{
    if (sceneId == kNoScene)
        return nullptr;
    const SceneTableEntry* const entry = SceneTable_Find(stacks->sceneTable->buckets[sceneId >> 16], sceneId);
    return entry ? entry->object : nullptr;
}

// Inlined in CommonSharedVideo_OnMovieStateChange: once the movie's done, tells the scene's params' callback.
void MovieEnded(const CommonSharedVideoContext* context)
{
    Movie* const movie = context->movie;
    if (!movie->isPlaying)
        return;
    movie->isPlaying = 0;
    if (context->onEnd)
        context->onEnd(context->endContext);
}
} // namespace

// 0x823B2C10. The Xbox stores an unset vector register into worldPoint and leaves hasChangedState unset.
UIScene::UIScene(int32_t sceneIndex)
{
    object = nullptr;
    this->sceneIndex = sceneIndex;
    initResult = 0;
    sceneId = kNoScene;
    childSceneId = kNoScene;
    isPointOnScreen = 1;
    usesSceneStacks = 1;
    worldPoint = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    transitionState = kStateGone;
    skipsDisabledControls = 0;
    skipsHiddenControls = 0;
    tabSceneIds = nullptr;
    hasOwnRenderPass = 0;
    renderTexture = nullptr;
    renderTarget = nullptr;
    renderWidth = 0;
    renderHeight = 0;
    isOnSceneStacks = 0;
    userIndex = kSharedSceneSlot;
    horizontalAlign = 0;
    verticalAlign = 0;
    lastNavigatedControl = nullptr;
    isPaused = 0;
    skipsDrawing = 0;
    ownerWorld = 0;
    isReady = 0;
    hideCount = 0;
    hadSelectionChange = 0;
    muteCount = 0;
    lastDrawFrame = 0;
    lastDrawWorld = nullptr;
    drawsOncePerFrame = 0;
    atBottom = 0;
    unk98 = 1.0f;
    unk9C = 1.0f;
    description = &g_xuiScenes[this->sceneIndex];
    isInitialised = 0;
    unkA4 = 0;
    isDestroyed = 0;
    app = g_app;
}

// 0x823B2D00
// 0x823B3B30 is the deleting form: this, then operator delete's Mem_Free.
UIScene::~UIScene()
{
    Device_UnbindTextures(g_device);
    if (renderTarget)
        ReleaseRenderTarget(this);
    isInitialised = 0;
}

// 0x823AF840
int32_t UIScene::ObjectProc(XuiMessage* message)
{
    return ProcessMessage(message);
}

// 0x82254F30. Handles the scene's XUI messages, passing the ones its class may care about to its slots.
int32_t UIScene::ProcessMessage(XuiMessage* message)
{
    const uint32_t id = message->id;
    switch (id)
    {
    case kMessageInit:
        return UIScene_OnInitMessage(this, static_cast<SceneOpenParams* const*>(message->payload), &message->isHandled);
    case kMessageDestroy:
        return UIScene_OnDestroy(this);
    case kMessageTransitionStart:
        return UIScene_OnTransitionStart(this, static_cast<const XuiTransitionData*>(message->payload));
    case kMessageTransitionEnd:
        switch (*static_cast<const int32_t*>(message->payload))
        {
        case 1:
        case 3:
            UIScene_SetState(this, kStateShown);
            break;
        case 2:
        case 4:
            UIScene_SetState(this, kStateGone);
            OnTransitionedOut();
            break;
        default:
            break;
        }
        return 0;
    case kMessageRender:
        if (isReady)
            return UIScene_SkipRender(this, &message->isHandled);
        message->isHandled = 1;
        return 0;
    default:
        break;
    }

    if (id == kMessageNotify)
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        if (notify->kind == kNotifyPress)
            return UIScene_OnPressNotify(this, notify->source, static_cast<const uint8_t*>(notify->payload),
                                         &message->isHandled);
        if (notify->kind == kNotifyPressing)
            return UIScene_OnPressingNotify(this, notify->source, static_cast<XuiPressingData*>(notify->payload),
                                     &message->isHandled);
    }

    switch (id)
    {
    case kMessageNavigate:
        return UIScene_OnNavigate(this, static_cast<XuiNavigateData*>(message->payload), &message->isHandled);
    case kMessageResize:
    {
        // The old width and height, then the new.
        const float* const size = static_cast<const float*>(message->payload);
        if (renderTarget && (size[2] > size[0] || size[3] > size[1]))
        {
            ReleaseRenderTarget(this);
            UIScene_CreateRenderTarget(this, size[2], size[3]);
        }
        return 0;
    }
    case kMessageIsFocusTarget:
    {
        auto* const focused = static_cast<int32_t*>(message->payload);
        *focused = 0;
        if (usesSceneStacks)
            *focused = SceneStacks_IsFocusTarget(app->sceneStacks, sceneId, userIndex);
        message->isHandled = 1;
        return 0;
    }
    case kMessageSetFocus:
        message->isHandled = OnSetFocus(*static_cast<void* const*>(message->payload));
        return 0;
    case kMessageKillFocus:
        message->isHandled = OnKillFocus(*static_cast<void* const*>(message->payload));
        return 0;
    default:
        break;
    }

    if (id == kMessageNotify && static_cast<const XuiNotifyData*>(message->payload)->kind == kNotifyFocusMoved)
    {
        if (!hadSelectionChange)
            hadSelectionChange = 1;
        return 0;
    }
    if (id == kMessageUpdate)
    {
        // isWorldStopped is set while the active world isn't in state 1, see App_Update.
        if (!isReady || (message->isWorldStopped && description->pausesWithWorld))
        {
            isPaused = 1;
        }
        else
        {
            isPaused = 0;
            Update(g_frameTime);
        }
        message->isHandled = 1;
        return 0;
    }
    if (id != kMessageWorld || !isReady)
        return 0;
    OnWorldMessage(reinterpret_cast<XuiWorldMessage*>(message)->worldMessage);
    message->isHandled = 1;
    return 0;
}

// 0x823B3B08
bool UIScene::IsActive()
{
    return isReady && transitionState == kStateShown;
}

// 0x826B9BD0
int32_t UIScene::OnInit(const void*)
{
    return 1;
}

// 0x824E3AD0
void UIScene::OnDestroy() {}

// 0x824E3AD0
void UIScene::Update(float) {}

// 0x825BA310
void UIScene::OnTransitionIn()
{
    if (usesSceneStacks)
        UIScene_RegisterFocus(this);
}

// 0x823B3168
void UIScene::OnTransitionOut(bool)
{
    if (usesSceneStacks)
        UIScene_UnregisterFocus(this);
}

// 0x824E3AD0
void UIScene::OnTransitionedOut() {}

// 0x826B9BD0
int32_t UIScene::OnHoldStart()
{
    return 1;
}

// 0x826B9BD0
int32_t UIScene::OnHoldEnd()
{
    return 1;
}

// 0x826B9BD0
int32_t UIScene::OnPress(void*, int32_t, uint8_t)
{
    return 1;
}

// 0x826B9BD0
int32_t UIScene::OnPressing(void*, int32_t, uint8_t)
{
    return 1;
}

// 0x826B9BC8
int32_t UIScene::OnSetFocus(void*)
{
    return 0;
}

// 0x826B9BC8
int32_t UIScene::OnKillFocus(void*)
{
    return 0;
}

// Havok's shared hkObjectCopier slot, which returns its first argument.
void* UIScene::OnNavigate(void* target, void*)
{
    return target;
}

// 0x824E3AD0
void UIScene::OnWorldMessage(void*) {}

// 0x823B33B8
void UIScene::OnWorldReturned(uintptr_t world)
{
    if (world == ownerWorld)
        isReady = 1;
}

// 0x823B33D0
void UIScene::OnWorldLeft(uintptr_t world)
{
    if (world == ownerWorld)
        isReady = 0;
}

// 0x826B9BC8
int32_t UIScene::vf20()
{
    return 0;
}

// 0x826B9BC8
void* UIScene::SaveState()
{
    return nullptr;
}

// 0x824E3AD0
void UIScene::RestoreState(const void*) {}

// 0x823B2D60. Adds the scene to the app's scene table, takes its open params and its tabs, then sets it up.
int32_t UIScene_OnInitMessage(UIScene* scene, SceneOpenParams* const* data, int32_t* handled)
{
    SceneTableBucket* const bucket = scene->app->sceneTable->buckets[scene->sceneIndex];
    SceneTableFreeNumber* const node = bucket->firstFreeNumber;
    if (node == bucket->lastFreeNumber)
        bucket->lastFreeNumber = nullptr;
    uint32_t number;
    if (node)
    {
        bucket->firstFreeNumber = node->next;
        node->next = nullptr;
        number = node->number;
        Mem_Free(node);
    }
    else
    {
        number = Array_Count(bucket->entries);
    }
    const uint32_t sceneId = (number & 0xFFFF) | (static_cast<uint32_t>(scene->sceneIndex) << 16);
    const SceneTableEntry entry{sceneId, scene->object, 0};
    std::memcpy(Array_Push(&bucket->entries), &entry, bucket->entries->elementSize);
    if (bucket->sorted)
        Array_Sort(bucket->entries, GameApp_CompareHandles);
    scene->sceneId = sceneId;

    const void* initData = nullptr;
    if (const SceneOpenParams* const params = *data)
    {
        scene->childSceneId = static_cast<uint32_t>(params->childSceneId);
        scene->userIndex = params->slot;
        scene->drawsOncePerFrame = static_cast<int32_t>(params->drawsOncePerFrame);
        scene->atBottom = params->atBottom;
        scene->hasOwnRenderPass = params->hasOwnRenderPass;
        scene->ownerWorld = params->ownerWorld;
        initData = params->initData;
    }
    scene->isReady = 1;
    if (scene->hasOwnRenderPass)
    {
        float width = 0.0f;
        float height = 0.0f;
        XuiElementGetBounds(scene->object, &width, &height);
        UIScene_CreateRenderTarget(scene, width, height);
    }

    const uint32_t tabs = UIScene_XuiGetInstance(scene->object);
    if (tabs)
    {
        scene->tabSceneIds = static_cast<uint32_t*>(Mem_Alloc(sizeof(uint32_t) * tabs));
        for (uint32_t i = 0; i < tabs; ++i)
        {
            char16_t name[296];
            WString_Printf(name, 256, u"Tab%u", i + 1);
            void* child = nullptr;
            XuiElementGetChildById(scene->object, name, &child);
            UIScene* const tab = UIScene_FromObject(child);
            scene->tabSceneIds[i] = tab->sceneId;
            tab->childSceneId = scene->sceneId;
        }
    }

    scene->initResult = scene->OnInit(initData);
    scene->isInitialised = 1;
    *handled = 1;
    return scene->initResult ? 0 : kEFail;
}

// 0x823B2FA0. Frees the scene's resources, takes it off the stacks and out of the scene table.
int32_t UIScene_OnDestroy(UIScene* scene)
{
    scene->isDestroyed = 1;
    XuiFreeResources(scene->object, kReleaseResources);
    scene->OnDestroy();
    scene->isInitialised = 0;
    UIScene_UnregisterFocus(scene);
    if (scene->sceneId != kNoScene)
        SceneTable_Remove(scene->app->sceneTable->buckets[scene->sceneId >> 16], &scene->sceneId);
    scene->ownerWorld = 0;
    scene->sceneId = kNoScene;
    scene->isReady = 0;
    if (scene->tabSceneIds)
    {
        Mem_Free(scene->tabSceneIds);
        scene->tabSceneIds = nullptr;
    }
    return 0;
}

// 0x823B3048. Sets the state of the scene and of its tabs.
void UIScene_SetState(UIScene* scene, int32_t state)
{
    scene->transitionState = state;
    const uint32_t tabs = UIScene_XuiGetInstance(scene->object);
    for (uint32_t i = 0; i < tabs; ++i)
        UIScene_SetState(App_FindSceneInstance(scene->app->sceneTable, scene->tabSceneIds[i]), state);
}

// 0x823B30A8. Kinds 1 and 3 bring the scene in, 2 and 4 take it out.
int32_t UIScene_OnTransitionStart(UIScene* scene, const XuiTransitionData* data)
{
    switch (data->kind)
    {
    case 1:
        UIScene_SetState(scene, 1);
        scene->OnTransitionIn();
        break;
    case 3:
        UIScene_SetState(scene, 2);
        scene->OnTransitionIn();
        break;
    case 2:
        UIScene_SetState(scene, 3);
        scene->OnTransitionOut(data->mode == 2);
        break;
    case 4:
        UIScene_SetState(scene, 4);
        scene->OnTransitionOut(data->mode == 2);
        break;
    default:
        break;
    }
    return 0;
}

// 0x823B3240. An inactive or transitioning scene, or a press from a XuiClass_Button_c, takes it without OnPress.
int32_t UIScene_OnPressNotify(UIScene* scene, void* source, const uint8_t* user, int32_t* handled)
{
    if (!scene->isReady || scene->transitionState || ButtonClass() == XuiGetObjectClass(source))
        *handled = 1;
    else
        *handled = scene->OnPress(source, kKeyMenuA, *user);
    return 0;
}

// 0x823B32F8. Like UIScene_OnPressNotify, with OnPressing; a notify it takes without that has blocksPress set.
int32_t UIScene_OnPressingNotify(UIScene* scene, void* source, XuiPressingData* data, int32_t* handled)
{
    if (!scene->isReady || scene->transitionState || ButtonClass() == XuiGetObjectClass(source))
    {
        data->blocksPress = 1;
        *handled = 1;
    }
    else
    {
        *handled = scene->OnPressing(source, kKeyMenuA, data->userIndex);
    }
    return 0;
}

// 0x823B33E8. Finds where the navigation goes, lets the scene change it and notes it when it's the scene's own child.
// A transitioning or held scene stops it.
int32_t UIScene_OnNavigate(UIScene* scene, XuiNavigateData* data, int32_t* handled)
{
    if (!((scene->isReady && !scene->isPaused) || !scene->description->pausesWithWorld))
        return 0;
    if (scene->transitionState || scene->hideCount)
    {
        data->isStopped = 1;
        *handled = 1;
        return 0;
    }
    data->target = XuiControl_FindNavigation(data->source, data->direction, scene->skipsDisabledControls, scene->skipsHiddenControls);
    data->target = scene->OnNavigate(data->target, data->source);
    if (!data->target)
        return 0;
    void* parent = nullptr;
    XuiElementGetParent(data->target, &parent);
    if (parent == scene->object)
        scene->lastNavigatedControl = data->target;
    *handled = 1;
    return 0;
}

// 0x8223D098
void XuiElement_GetAbsolutePosition(void* element, float* position)
{
    position[0] = 0.0f;
    position[1] = 0.0f;
    while (element)
    {
        Vec4 local;
        XuiElementGetPosition(element, &local);
        position[0] += local.x;
        position[1] += local.y;
        XuiElementGetParent(element, &element);
    }
}

// 0x823B34C8. A texture covering the scene's rect from its position, rounded out to 32 units.
void UIScene_CreateRenderTarget(UIScene* scene, float width, float height)
{
    Vec4 position;
    XuiElementGetPosition(scene->object, &position);
    const int32_t top = static_cast<int32_t>(position.y) & ~(kAlign - 1);
    const int32_t left = static_cast<int32_t>(position.x) & ~(kAlign - 1);
    const float roundedHeight = static_cast<float>(static_cast<int64_t>(height + 0.5f));
    const float roundedWidth = static_cast<float>(static_cast<int64_t>(width + 0.5f));
    int32_t right = static_cast<int32_t>(roundedWidth + position.x);
    int32_t bottom = static_cast<int32_t>(roundedHeight + position.y);
    if (right & (kAlign - 1))
        right += -right & (kAlign - 1);
    if (bottom & (kAlign - 1))
        bottom += -bottom & (kAlign - 1);
    scene->renderHeight = bottom - top;
    scene->renderWidth = right - left;
    auto* const target = static_cast<UISceneRenderTarget*>(Mem_Alloc(sizeof(UISceneRenderTarget)));
    std::memset(target, 0, sizeof(UISceneRenderTarget));
    scene->renderTarget = target;
    UIScene_FitRenderTexture(scene);
}

void UIScene_FitRenderTexture(UIScene* scene)
{
    const float scale = Layout_PixelsPerUnit();
    const auto width = static_cast<uint32_t>(static_cast<float>(scene->renderWidth) * scale);
    const auto height = static_cast<uint32_t>(static_cast<float>(scene->renderHeight) * scale);
    if (scene->renderTexture)
    {
        D3DSurfaceDesc desc;
        D3DTexture_GetLevelDesc(scene->renderTexture, 0, &desc);
        if (desc.width == width && desc.height == height)
            return;
        Resource_UnbindAndRelease(&scene->renderTexture);
    }
    scene->renderTexture = D3DDevice_CreateTexture(width, height, 1, 1, 0, kRenderTargetFormat, 0, kTextureType);
    UISceneRenderTarget_SetTexture(scene->renderTarget, scene->renderTexture);
}

// 0x82BC4D70
void UISceneRenderTarget_SetTexture(UISceneRenderTarget* target, D3DTexture* texture)
{
    target->texture = texture;
    target->unk1C = 0;
}

// 0x82255298. Skips a held or gone scene, a scene that drew this frame already when drawsOncePerFrame is set,
// and, unless its entry says otherwise, any scene while the frontend world isn't at state 1.
int32_t UIScene_SkipRender(UIScene* scene, int32_t* handled)
{
    if (scene->hideCount)
    {
        *handled = 1;
        return 0;
    }
    if (scene->transitionState == kStateGone)
        *handled = 1;
    GameWorld* const world = g_uiWorld;
    if (scene->drawsOncePerFrame && scene->lastDrawFrame >= g_frameCount)
    {
        if (world && scene->lastDrawWorld == world)
        {
            *handled = scene->lastDrawFrame != 0;
            return 0;
        }
        if (!world)
        {
            scene->lastDrawFrame = g_frameCount;
            scene->lastDrawWorld = world;
            return 0;
        }
    }
    if (world && world->state != 1 && !scene->description->drawsWithStoppedWorld)
    {
        *handled = 1;
        return 0;
    }
    scene->lastDrawFrame = g_frameCount;
    scene->lastDrawWorld = world;
    return 0;
}

// 0x821EE1B0. How many tabs the scene has when it's a tab scene.
uint32_t UIScene_XuiGetInstance(void* object)
{
    void* const instance = XuiObject_XuiGetInstance(object, g_xuiTabSceneClass);
    return instance ? XuiTabScene_TabCount(instance) : 0;
}

// 0x823BABF0. Drops the entry and clears the id, keeping the entry's number for reuse; during a walk the entry
// only goes once the walk ends. False when the id isn't in the table.
bool SceneTable_Remove(SceneTableBucket* bucket, uint32_t* sceneId)
{
    SceneTableEntry* const entry = SceneTable_Find(bucket, *sceneId);
    if (!entry)
    {
        *sceneId = kNoScene;
        return false;
    }
    if (bucket->walking)
    {
        *static_cast<SceneTableEntry**>(Array_Push(&bucket->removed)) = entry;
        *sceneId = kNoScene;
        entry->isRemoved = 1;
        return true;
    }

    auto* const node = static_cast<SceneTableFreeNumber*>(Mem_Alloc(sizeof(SceneTableFreeNumber)));
    node->number = *sceneId & 0xFFFF;
    if (!bucket->firstFreeNumber)
        bucket->firstFreeNumber = node;
    if (bucket->lastFreeNumber)
        bucket->lastFreeNumber->next = node;
    bucket->lastFreeNumber = node;
    node->next = nullptr;
    *sceneId = kNoScene;
    entry->object = nullptr;
    Array_RemoveElement(bucket->entries, entry);
    if (bucket->sorted)
        Array_Sort(bucket->entries, GameApp_CompareHandles);
    return true;
}

// 0x823BA680. Whether the scene tops the slot's stack, or holds the object of the scene that does.
bool SceneStacks_IsFocusTarget(SceneStacks* stacks, uint32_t sceneId, uint8_t slot)
{
    int32_t index = 2;
    if (slot != kSharedSceneSlot)
    {
        if (!Profile_FindLocal(slot))
            return false;
        index = SceneStacks_StackFor(slot);
    }
    const Array* const stack = stacks->stacks[index];
    if (stack->end == stack->begin)
        return false;
    uint32_t top;
    std::memcpy(&top, stack->end - stack->elementSize, sizeof(top));
    if (top == sceneId)
        return true;
    void* const topObject = SceneObject(stacks, top);
    void* const object = SceneObject(stacks, sceneId);
    return XuiHandleIsValid(topObject) && XuiHandleIsValid(object) &&
           XuiElement_HasDescendant(topObject, object) != 0;
}

// 0x823B4DD0
void Common_Shared_Loading_RegisterClasses()
{
    XuiClassInfo info{};
    info.name = u"Common_Shared_Loading";
    info.baseName = u"XuiScene";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = Common_Shared_Loading_CreateInstance;
    info.destroy = XuiCppScene_DestroyInstance;
    void* handle = nullptr;
    XuiRegisterClass(&info, &handle);
    g_sharedLoadingClass = XuiFindClass(u"Common_Shared_Loading");
    g_sharedLoadingBaseClass = XuiFindClass(u"XuiScene");

    info = XuiClassInfo{};
    info.name = u"CommonSharedVideo";
    info.baseName = u"XuiScene";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = CommonSharedVideo_CreateInstance;
    info.destroy = XuiCppScene_DestroyInstance;
    XuiRegisterClass(&info, &handle);
    g_sharedVideoClass = XuiFindClass(u"CommonSharedVideo");
    g_sharedVideoBaseClass = XuiFindClass(u"XuiScene");
}

// 0x823B4EF8
int32_t Common_Shared_Loading_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new CommonSharedLoading();
    if (!scene)
        return kEOutOfMemory;
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825B2628. The loading scene stays off the scene stacks.
int32_t CommonSharedLoading::OnInit(const void*)
{
    usesSceneStacks = 0;
    return 1;
}

// 0x823B4F88
int32_t CommonSharedVideo_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new CommonSharedVideo();
    if (!scene)
        return kEOutOfMemory;
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x823B5008
CommonSharedVideo::~CommonSharedVideo() {}

// 0x823B5060. Plays the params' movie in the Video element; the scene stays off the scene stacks.
int32_t CommonSharedVideo::OnInit(const void* data)
{
    const auto* const params = static_cast<const CommonSharedVideoParams*>(data);
    XuiElementGetChildById(object, u"Video", &videoElement);
    Movie* const movie = Movie_Create(1); // inlined on the Xbox
    playingMovie = movie;
    movieContext.onEnd = params->onEnd;
    movieContext.endContext = params->endContext;
    movieContext.movie = movie;
    movieContext.videoElement = &videoElement;
    movie->callback1 = CommonSharedVideo_StopTimerOnceStopped;
    movie->callback1Context = &movieContext;
    if (movie->player)
        XMedia2Player_SetCallback(movie->player, 1, CommonSharedVideo_StopTimerOnceStopped, &movieContext);
    movie->callback2 = CommonSharedVideo_OnMovieStateChange;
    movie->callback2Context = &movieContext;
    if (movie->player)
        XMedia2Player_SetCallback(movie->player, 2, CommonSharedVideo_OnMovieStateChange, &movieContext);
    void* const player = Movie_OpenAndStart(movie, params->movieId);
    XuiVideo_AttachPlayer(videoElement, player);
    usesSceneStacks = 0;
    return 1;
}

// 0x823B5158
void CommonSharedVideo::OnDestroy()
{
    Movie_Destroy(playingMovie);
}

// 0x823BAF70. The movie's second callback: starts the scene's timer once it plays, and calls the params' callback
// once it stops or ends.
void CommonSharedVideo_OnMovieStateChange(void* context)
{
    const auto* const video = static_cast<const CommonSharedVideoContext*>(context);
    Movie* const movie = video->movie;
    if (!movie || !video->videoElement)
        return;
    XMediaPlayerStatus status;
    if (movie->player)
        XMedia2Player_GetStatus(movie->player, &status);
    else
        status.state = kPlayerStopped;
    switch (status.state)
    {
    case kPlayerStopped:
    case kPlayerEnded:
        MovieEnded(video);
        break;
    case kPlayerPlaying:
        if (movie->isStarting)
        {
            movie->isStarting = 0;
            movie->isPlaying = 1;
            XuiSetTimer(*video->videoElement, kVideoTimer, 0);
        }
        break;
    case 4:
    case 5:
        movie->isPlaying = 0;
        break;
    default:
        break;
    }
}

// 0x823BB080. The movie's first callback: kills the scene's timer once the movie stops playing.
void CommonSharedVideo_StopTimerOnceStopped(void* context)
{
    const auto* const video = static_cast<const CommonSharedVideoContext*>(context);
    Movie* const movie = video->movie;
    if (movie && video->videoElement && !movie->isPlaying)
        XuiKillTimer(*video->videoElement, kVideoTimer);
}
