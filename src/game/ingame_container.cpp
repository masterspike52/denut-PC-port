#include <algorithm>
#include <iterator>

#include "game/app.h"
#include "game/camera.h"
#include "game/loading_screen.h"
#include "game/profiles.h"
#include "game/session.h"

namespace
{
constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);
constexpr int32_t kContainerScene = 2;
constexpr int32_t kContainerSPScene = 3;
constexpr int32_t kContainerMPHorzScene = 4;
constexpr int32_t kContainerMPVertScene = 5;
constexpr int32_t kViewMPHorzScene = 9;
constexpr int32_t kViewMPVertScene = 10;

template <typename Scene, typename... Args>
int32_t CreateScene(void* object, void** instance, Args... args)
{
    *instance = nullptr;
    auto* const scene = new Scene(args...);
    if (!scene)
        return kEOutOfMemory;
    scene->object = object;
    *instance = scene;
    return 0;
}

// The pad slot of the local player in the top viewport layout's slot, or 255 before the first player is made.
// The Xbox doesn't check for an empty stack or a missing player.
uint8_t ViewportSlot(uint32_t viewport)
{
    if (!g_session.hasFirstPlayer)
        return kSharedSceneSlot;
    const ViewportLayoutStack* const owner = g_app->layoutStack;
    const ViewportLayoutEntry* const top = ViewportLayoutStack_GetTop(owner);
    return static_cast<uint8_t>(Session_GetLocalPlayerInSlot(top->playerSlots[viewport], false)->padIndex);
}

void LoadViewport(UIScene* scene, const char16_t* id, int32_t containerScene, uint32_t* sceneId, uint32_t viewport)
{
    UIScene_LoadChildScene(scene, id, containerScene, sceneId, ViewportSlot(viewport), scene->ownerWorld, 0, 0, nullptr, 1);
}

// Closes a viewport's container if the scene looked up is still there.
void CloseViewport(UIScene* scene, uint32_t* sceneId, uint32_t lookUp)
{
    if (!App_FindScene(scene->app, lookUp))
        return;
    App_CloseScene(scene->app, sceneId, 1);
    *sceneId = kNoScene;
}
} // namespace

// 0x825B23A8 is this with scene index 2.
// 0x825B24E8
IngameView::IngameView(int32_t sceneIndex) : UIScene(sceneIndex)
{
    std::fill(std::begin(sceneIds), std::end(sceneIds), kNoScene);
    previewerSceneId = kNoScene;
}

// The vtable holds 0x825B2628, CommonSharedLoading::OnInit, here: the container stays off the scene stacks.
int32_t IngameView::OnInit(const void*)
{
    usesSceneStacks = 0;
    return 1;
}

// 0x825B2E68 is the SP and MP containers' OnDestroy: a jump to the one below.
// 0x825B2640. Closes every scene the container holds.
void IngameView::OnDestroy()
{
    for (uint32_t& sceneId : sceneIds)
        UIScene_CloseSceneHandle(this, &sceneId, 0);
    UIScene_CloseSceneHandle(this, &previewerSceneId, 0);
}

// 0x825B2328
int32_t Xui_IngameContainer_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<IngameView>(object, instance, kContainerScene);
}

// 0x825B2DD8
int32_t Xui_IngameContainer_SP_CreateInstance(void* object, void** instance)
{
    return CreateScene<IngameView>(object, instance, kContainerSPScene);
}

// 0x825B2CB8
int32_t Xui_IngameContainer_MPHorz_CreateInstance(void* object, void** instance)
{
    return CreateScene<IngameView>(object, instance, kContainerMPHorzScene);
}

// 0x825B2D48
int32_t Xui_IngameContainer_MPVert_CreateInstance(void* object, void** instance)
{
    return CreateScene<IngameView>(object, instance, kContainerMPVertScene);
}

// 0x825D7CE0
int32_t Xui_IngameView_SP_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<IngameViewSP>(object, instance);
}

// 0x825D7D78
int32_t IngameViewSP::OnInit(const void*)
{
    LoadViewport(this, u"Scene_Viewport_0", kContainerSPScene, &containerSceneId, 0);
    return 1;
}

// 0x825D7E30
void IngameViewSP::OnDestroy()
{
    if (containerSceneId != kNoScene)
        CloseViewport(this, &containerSceneId, containerSceneId);
}

// 0x825D78D8
int32_t Xui_IngameView_MPHorz_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<IngameViewMP>(object, instance, kViewMPHorzScene);
}

// 0x825D7A98
int32_t Xui_IngameView_MPVert_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<IngameViewMP>(object, instance, kViewMPVertScene);
}

// 0x825D7978 is the across view's OnInit, with containers of scene 4.
// 0x825D7B38, the down view's, with containers of scene 5.
int32_t IngameViewMP::OnInit(const void*)
{
    const int32_t container = sceneIndex == kViewMPHorzScene ? kContainerMPHorzScene : kContainerMPVertScene;
    LoadViewport(this, u"Scene_Viewport_0", container, &firstContainerSceneId, 0);
    LoadViewport(this, u"Scene_Viewport_1", container, &secondContainerSceneId, 1);
    return 1;
}

// 0x825D7C58. The Xbox looks the first viewport up again before closing the second, so once the first is closed
// the second stays.
void IngameViewMP::OnDestroy()
{
    if (firstContainerSceneId != kNoScene)
        CloseViewport(this, &firstContainerSceneId, firstContainerSceneId);
    if (secondContainerSceneId != kNoScene)
        CloseViewport(this, &secondContainerSceneId, firstContainerSceneId);
}
