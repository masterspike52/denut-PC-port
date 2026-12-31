#include "game/mp_menu_stack.h"

#include "core/array.h"
#include "game/app.h"
#include "game/blueprint_save.h"
#include "game/challenges.h"
#include "game/ingame_view.h"
#include "game/loading_screen.h"
#include "game/multiplayer.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kMenuShowSound = 6;
constexpr uint32_t kMenuSceneBucket = 95; // the app's scene table bucket 0x17C holds

// The first scene id in the bucket, or -1.
uint32_t FirstSceneInBucket(const App* app, uint32_t bucket)
{
    const Array* const entries = app->sceneTable->buckets[bucket]->entries;
    if ((entries->end - entries->begin) / entries->elementSize == 0)
        return static_cast<uint32_t>(-1);
    return reinterpret_cast<const SceneTableEntry*>(entries->begin)->id;
}

// Closes each local player's return UI that's up.
void CloseReturnUIs()
{
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (player && IngameView_GetReturnUIScene(g_app->layoutStack, player))
            IngameView_HideReturnUI(g_app->layoutStack, player, 1);
    }
}
} // namespace

// 0x824FC460. After the top menu has been hidden more than a frame, closes the first menu scene and the players'
// return UIs and shows the top again.
void MultiplayerSceneStack_ShowTop(MultiplayerSceneStack* stack)
{
    if (stack->hiddenFrames <= 1)
        return;
    Audio_PlayCueFromTable(g_frontendSounds, kMenuShowSound);
    const uint32_t scene = FirstSceneInBucket(g_app, kMenuSceneBucket);
    if (scene != static_cast<uint32_t>(-1))
        App_CloseScene(g_app, &scene, 1);
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        if (Profile* const player = Session_GetLocalPlayerInSlot(slot, false))
            IngameView_HideReturnUI(g_app->layoutStack, player, 1);
    }
    UIScene* const top = stack->scenes[stack->sceneCount - 1];
    XuiElementSetShow(top->object, 1);
    UIScene_RegisterFocus(top);
}

// 0x824FC1F8. Settles a blueprint save's result, then online keeps the players' return UIs in step with the
// menu stack: while its top is hidden they get the "mpfrontend_showmenu" prompt, unless a save or challenge is on.
void MultiplayerSceneStack_Update(MultiplayerSceneStack* stack)
{
    constexpr const char* kShowMenu = "mpfrontend_showmenu";
    entityStateSaveBlueprint_UpdateSaveResult(entityStateSaveBlueprint_GetState());
    if (!g_isOnline)
        return;
    ViewportLayoutStack* const owner = g_app->layoutStack;
    const bool hidden = stack->sceneCount && !XuiElementIsShown(stack->scenes[stack->sceneCount - 1]->object);
    if (!hidden)
    {
        stack->hiddenFrames = 0;
        CloseReturnUIs();
        return;
    }

    ++stack->hiddenFrames;
    int32_t pads = 0;
    for (const WorldPlayer& pad : stack->world->players)
    {
        if (pad.entity)
            ++pads;
    }
    if (!pads)
    {
        stack->hiddenFrames = static_cast<uint32_t>(-1);
        MultiplayerSceneStack_ShowTop(stack);
    }

    const BlueprintSaveState* const save = entityStateSaveBlueprint_GetState();
    const bool saving = save->blueprints[0] || save->blueprints[1];
    bool isInGarage = false;
    const WorldLevel* const level = stack->world ? stack->world->level : nullptr;
    if (PitStopGarage* const garage = level ? level->garage : nullptr)
    {
        for (uint32_t slot = 0; slot < 2 && !isInGarage; ++slot)
        {
            Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
            isInGarage = player && Garage_IncludesPlayer(garage, player);
        }
    }

    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (!player)
            continue;
        const bool shown = IngameView_GetReturnUIScene(owner, player) != nullptr;
        if (isInGarage || saving)
        {
            if (shown)
                IngameView_HideReturnUI(owner, player, 1);
        }
        else if (!shown)
        {
            IngameView_ShowBackPrompt(player, kShowMenu);
        }
    }
}
