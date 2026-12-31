#include "game/scene_control_frontend.h"

#include <algorithm>
#include <cstring>
#include <iterator>

#include "core/array.h"
#include "core/asset_id_list.h"
#include "core/memory.h"
#include "game/app.h"
#include "game/camera.h"
#include "game/cutscene.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/game_callback3.h"
#include "game/ingame_view.h"
#include "game/level_load.h"
#include "game/level_script.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/player_camera.h"
#include "game/profiles.h"
#include "game/replay_controls.h"
#include "game/session.h"
#include "game/start_menu.h"
#include "game/system_ui.h"
#include "game/ui.h"
#include "game/vehicle_editor_modes.h"
#include "game/world_clock.h"

using namespace scene_control;

int32_t g_startScreenPad = -1;   // 0x82D8F554
int32_t g_allowsStartScreen = 1; // 0x82D8F558
uint8_t g_isNoProfileBoxUp;      // 0x82E19AEC

namespace
{
constexpr int32_t kStartScreenScene = 79;
constexpr uint32_t kAnyPlayer = 0xFF;
constexpr uint32_t kStartButtons = 0x1010; // of a sample's pressed bits
constexpr int32_t kTextCapacity = 2048;

// The start screen's scene control's states.
constexpr int32_t kStateOnScreen = 2;
constexpr int32_t kStateLeaving = 3;

// What the "starting_noprofile" box's callbacks get, 12 bytes on the Xbox, which leaves the last 4 unset.
struct NoProfileContext
{
    EntitySceneControlBanjoXStartScreenButtonHandler* buttonHandler; // 0x00
    int32_t padIndex;                                                // 0x04, the pad
};

void OpenStartScreen()
{
    App_OpenScene(g_app, kStartScreenScene, nullptr, kAnyPlayer, 0, 0, 0, 0, 0);
}

// Plays the start screen's timeline between two of its named frames and sets its state.
void PlayStartScreen(StartScreen* screen, int32_t start, int32_t end, int32_t frame, int32_t state)
{
    EntitySceneControlBanjoXStartScreen_PlayTimeline(screen, start, end, frame);
    screen->screenState = state;
}

bool SystemUIClosed()
{
    return g_systemUIState != 1 && !g_systemUIBlockers;
}

// Whether a player of the session is no longer the local profile at their pad.
bool SessionPlayerLeft()
{
    if (g_session.lostLocalProfile)
        return true;
    for (int32_t i = 0; i < 4; ++i)
    {
        const Profile* const player = g_session.promptedPlayers[i];
        if (!player)
            continue;
        const Profile* const local = Profile_FindLocal(i);
        if (local != player)
            return !local || local->userName != player->userName;
    }
    return false;
}
} // namespace

// The start screen.

// 0x8244FB38. The Xbox gives its own 172 bytes.
void EntitySceneControlBanjoXStartScreen_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlBanjoXStartScreen);
    sizes->paramsSize = sizeof(EntitySceneControlBanjoXStartScreenParams);
}

// 0x8244FB50. Empties the session.
int32_t EntitySceneControlBanjoXStartScreen_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntitySceneControlBanjoXStartScreen*>(object);
    const auto* const own = static_cast<const EntitySceneControlBanjoXStartScreenParams*>(params);
    self->unk8C = own->unkA8;
    std::copy(std::begin(own->levels), std::end(own->levels), self->levels);
    self->cutscene = own->cutscene;
    self->leaveTime = own->leaveTime;
    self->lastPartTime = own->lastPartTime;
    self->firstPartTime = own->firstPartTime;
    self->screenState = 0;
    self->hasLeftFirstPart = 0;
    self->hasPlayedCutscene = 0;
    Session_Reset();
    std::fill(std::begin(g_session.releasedPlayers), std::end(g_session.releasedPlayers), nullptr);
    g_session.retiredPlayerIndices.clear();
    return 1;
}

// 0x8244FBF0
void EntitySceneControlBanjoXStartScreen_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntitySceneControlBanjoXStartScreen*>(object);
    switch (MessageType(message))
    {
    case kObjMsgSceneBegin:
        self->world->releasesBundles = 0;
        CutscenePlayer_Play(self->world->cutscenePlayer, &self->cutscene, 1, 0, 0);
        self->hasPlayedCutscene = 1;
        if (!g_startScreen)
            OpenStartScreen();
        EntitySceneControlBanjoXStartScreen_SetState(self, kStateOnScreen);
        break;
    case kObjMsgSceneEnd:
        self->world->releasesBundles = 1;
        if (g_startScreen)
            UIScene_Destroy(g_startScreen, 1);
        break;
    case kObjMsgSceneStackDemotion:
        if (self->screenState == 1)
            PlayStartScreen(g_startScreen, 0, 1, 1, 3);
        else if (self->screenState == kStateLeaving)
            PlayStartScreen(g_startScreen, 7, 8, 9, 5);
        break;
    case kObjMsgSceneStackPromotion:
        EntitySceneControlBanjoXStartScreen_SetState(self, kStateOnScreen);
        break;
    }
    sceneControlObj_HandleMessage(object, message);
}

// 0x8244FDB8
void EntitySceneControlBanjoXStartScreen_Step(Object* object, GameWorld* world, float frameTime)
{
    auto* const self = static_cast<EntitySceneControlBanjoXStartScreen*>(object);
    const bool shown = g_startScreen != nullptr;

    if (self->hasPlayedCutscene)
    {
        const Cutscene* const cutscene = world->cutscenePlayer->current;
        if (cutscene && !cutscene->isHeldByDialog && (cutscene->isSkipped || !(cutscene->time < cutscene->length)))
            CutscenePlayer_Play(world->cutscenePlayer, &self->cutscene, 1, 0, 0);
    }

    if (self->screenState == kStateOnScreen)
    {
        if (!self->hasLeftFirstPart)
        {
            if (self->isInFirstPart)
            {
                if (self->firstPartTimeLeft <= frameTime)
                {
                    self->hasLeftFirstPart = 1;
                    self->isInFirstPart = 0;
                    if (shown)
                        PlayStartScreen(g_startScreen, 1, 2, 3, 0);
                }
                else
                {
                    self->firstPartTimeLeft -= frameTime;
                    if (shown)
                        PlayStartScreen(g_startScreen, 0, 1, 1, 3);
                }
            }
        }
        else if (self->lastPartDelay > frameTime)
        {
            self->lastPartDelay -= frameTime;
        }
        else if (SystemUIClosed())
        {
            self->hasLeftFirstPart = 0;
            if (shown)
                PlayStartScreen(g_startScreen, 4, 5, 6, 1);
        }

        if (!(self->leaveDelay <= frameTime))
            self->leaveDelay -= frameTime;
        else if (g_allowsStartScreen && SystemUIClosed())
            EntitySceneControlBanjoXStartScreen_SetState(self, kStateLeaving);
    }

    if (!g_allowsStartScreen)
    {
        if (shown && g_startScreen)
            UIScene_Destroy(g_startScreen, 1);
    }
    else if (!shown)
    {
        if (!g_startScreen)
            OpenStartScreen();
        EntitySceneControlBanjoXStartScreen_SetState(self, kStateOnScreen);
    }
    self->age += frameTime;
}

// 0x82450080. State 3 asks for one of the levels.
void EntitySceneControlBanjoXStartScreen_SetState(EntitySceneControlBanjoXStartScreen* self, int32_t state)
{
    if (state == kStateOnScreen)
    {
        self->hasLeftFirstPart = 0;
        self->isInFirstPart = 1;
        self->leaveDelay = self->leaveTime;
        self->lastPartDelay = self->lastPartTime;
        self->firstPartTimeLeft = self->firstPartTime;
    }
    else if (state == kStateLeaving)
    {
        const AssetId* const level = &self->levels[static_cast<int32_t>(Random() * 3.0f)];
        Level_Request(reinterpret_cast<intptr_t>(self->world), level, 0, 1, 0, 0);
    }
    self->screenState = state;
}

// 0x82275020
const ObjectClass* EntitySceneControlBanjoXStartScreen_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlBanjoXStartScreen_GetSize;
        table.init = EntitySceneControlBanjoXStartScreen_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntitySceneControlBanjoXStartScreen_HandleMessage;
        table.step = EntitySceneControlBanjoXStartScreen_Step;
        return table;
    }();
    return &objectClass;
}

// The start screen's button.

// 0x82450170. The Xbox gives its own 120 bytes.
void EntitySceneControlBanjoXStartScreenButtonHandler_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlBanjoXStartScreenButtonHandler);
    sizes->paramsSize = sizeof(EntitySceneControlBanjoXStartScreenButtonHandlerParams);
}

// 0x82450188
int32_t EntitySceneControlBanjoXStartScreenButtonHandler_Init(Object* object, const ObjCreateParams* params)
{
    static_cast<EntitySceneControlBanjoXStartScreenButtonHandler*>(object)->nextScene =
        static_cast<const EntitySceneControlBanjoXStartScreenButtonHandlerParams*>(params)->nextScene;
    return 1;
}

// 0x824501A0
void EntitySceneControlBanjoXStartScreenButtonHandler_Destroy(Object*)
{
    g_startScreenPad = -1;
    g_isNoProfileBoxUp = 0;
}

// 0x824501C0
void sceneControlObj_ForwardMessage(Object* object, void* message)
{
    sceneControlObj_HandleMessage(object, message);
}

// 0x824501C8. Says why the players were sent back here, else loads the scene for the first pad that presses a button.
void EntitySceneControlBanjoXStartScreenButtonHandler_Step(Object* object, GameWorld* world, float frameTime)
{
    auto* const self = static_cast<EntitySceneControlBanjoXStartScreenButtonHandler*>(object);
    char16_t text[kTextCapacity];

    const bool left = SessionPlayerLeft();
    if (left || UIManager_Get()->wasBooted)
    {
        std::memset(text, 0, sizeof(text));
        const char* const key = left || !UIManager_Get()->wasLive ? "startscreen_bootedsignedout"
                                                                : "startscreen_bootedlostconnection";
        GameText_GetFrontEnd(key, text, kTextCapacity, 1);
        MessageBox_ShowOneButton(nullptr, g_currentWorldSlot ? g_currentWorldSlot->world : nullptr, text, "confirm",
                                 EntitySceneControlBanjoXStartScreenButtonHandler_OnBootedBoxClosed, self);
        UIManager* const manager = UIManager_Get();
        manager->wasBooted = 0;
        manager->wasLive = 0;
        g_session.lostLocalProfile = 0;
        std::fill(std::begin(g_session.promptedPlayers), std::end(g_session.promptedPlayers), nullptr);
        g_allowsStartScreen = 0;
        self->isBootedBoxUp = 1;
    }

    if (!self->isBootedBoxUp && !g_isNoProfileBoxUp)
    {
        int32_t pad = -1;
        for (int32_t i = 0; i < kPadCount && pad == -1; ++i)
        {
            const PadState& state = g_controllerPads[i]->padState;
            if (state.samples[state.latestIndex].pressed & kStartButtons)
                pad = i;
        }
        if (g_startScreenPad != -1 && g_session.hasFirstPlayer && g_session.players[0]->padIndex == g_startScreenPad)
            pad = g_startScreenPad;

        if (pad != -1 && !Session_SetFirstPlayerFromPad(pad))
        {
            g_startScreenPad = pad;
        }
        else if (pad != -1)
        {
            g_startScreenPad = -1;
            std::memset(text, 0, sizeof(text));
            Profile* const player =
                pad == static_cast<int32_t>(kAnyPlayer) ? g_session.players[0] : Profile_FindLocal(pad);
            if (player->isSignedOut)
            {
                GameText_GetFrontEnd("starting_noprofile", text, kTextCapacity, 1);
                auto* const context = static_cast<NoProfileContext*>(Mem_Alloc(sizeof(NoProfileContext)));
                context->buttonHandler = self;
                context->padIndex = pad;
                MessageBox_ShowYesNo(player, world, text, "confirm",
                                     EntitySceneControlBanjoXStartScreenButtonHandler_OnNoProfileConfirm, context,
                                     "cancel", EntitySceneControlBanjoXStartScreenButtonHandler_OnNoProfileCancel,
                                     context, nullptr, nullptr, 0);
                g_isNoProfileBoxUp = 1;
            }
            else
            {
                Level_LoadScene(&self->nextScene, 0);
            }
        }
    }
    self->age += frameTime;
}

// 0x82450528
bool EntitySceneControlBanjoXStartScreenButtonHandler_OnNoProfileConfirm(void* data, Profile*)
{
    EntitySceneControlBanjoXStartScreenButtonHandler* const self = static_cast<NoProfileContext*>(data)->buttonHandler;
    Mem_Free(data);
    Level_LoadScene(&self->nextScene, 0);
    g_isNoProfileBoxUp = 0;
    return true;
}

// 0x82450570
bool EntitySceneControlBanjoXStartScreenButtonHandler_OnNoProfileCancel(void* data, Profile*)
{
    Session_Reset();
    Mem_Free(data);
    g_isNoProfileBoxUp = 0;
    return true;
}

// 0x824505B8
bool EntitySceneControlBanjoXStartScreenButtonHandler_OnBootedBoxClosed(void* data, Profile*)
{
    static_cast<EntitySceneControlBanjoXStartScreenButtonHandler*>(data)->isBootedBoxUp = 0;
    g_allowsStartScreen = 1;
    return true;
}

// 0x821B1360
const ObjectClass* EntitySceneControlBanjoXStartScreenButtonHandler_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlBanjoXStartScreenButtonHandler_GetSize;
        table.init = EntitySceneControlBanjoXStartScreenButtonHandler_Init;
        table.destroy = EntitySceneControlBanjoXStartScreenButtonHandler_Destroy;
        table.handleMessage = sceneControlObj_ForwardMessage;
        table.step = EntitySceneControlBanjoXStartScreenButtonHandler_Step;
        return table;
    }();
    return &objectClass;
}

// The vehicle editor.

// 0x824507D8. The Xbox gives its own 192 bytes.
void EntitySceneControlEditVehicle_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlEditVehicle);
    sizes->paramsSize = sizeof(EntitySceneControlEditVehicleParams);
}

// 0x82450890
int32_t EntitySceneControlEditVehicle_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntitySceneControlEditVehicle*>(object);
    const auto* const own = static_cast<const EntitySceneControlEditVehicleParams*>(params);
    self->editor = VehicleEditor_Create(nullptr, nullptr, &own->editorParams, -1.0f);
    self->unk94 = own->unkA4;
    self->assetIds = AssetIdList_Create(32);
    self->unkB0 = 0;
    self->unk98 = 0;
    self->unkAC = 0;
    self->unkA0 = 0;
    self->unkA4 = 0;
    self->unk70 = {0.0f, 3.0f, 0.0f, 0.0f};
    return 1;
}

// 0x82450930
void EntitySceneControlEditVehicle_Destroy(Object* object)
{
    auto* const self = static_cast<EntitySceneControlEditVehicle*>(object);
    if (self->editor)
    {
        VehicleEditor_Free(self->editor);
        self->editor = nullptr;
    }
    if (self->ownedEntity)
    {
        Entity_RemoveWithChildren(self->ownedEntity, 0);
        self->ownedEntity = nullptr;
    }
    if (self->assetIds)
    {
        Mem_Free(self->assetIds->array);
        Mem_Free(self->assetIds);
        self->assetIds = nullptr;
    }
}

// 0x82450998
void EntitySceneControlEditVehicle_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntitySceneControlEditVehicle*>(object);
    if (MessageType(message) == kObjMsgSceneBegin)
        VehicleEditor_SetWorldAndPlayer(self->editor, self->world, Session_GetLocalPlayerInSlot(0, false), 1);
    sceneControlObj_HandleMessage(object, message);
}

// 0x824507F0
const ObjectClass* EntitySceneControlEditVehicle_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlEditVehicle_GetSize;
        table.init = EntitySceneControlEditVehicle_Init;
        table.destroy = EntitySceneControlEditVehicle_Destroy;
        table.handleMessage = EntitySceneControlEditVehicle_HandleMessage;
        table.step = sceneControlObj_Step;
        table.lateStep = ObjectClass_DoNothing;
        table.renderScenePass = ObjectClass_DoNothing;
        return table;
    }();
    return &objectClass;
}

// The frontend.

// 0x82450A08. The Xbox gives its own 116 bytes.
void EntitySceneControlFrontend_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlFrontend);
    sizes->paramsSize = sizeof(EntitySceneControlFrontendParams);
}

// 0x82450AA8
int32_t EntitySceneControlFrontend_Init(Object* object, const ObjCreateParams* params)
{
    static_cast<EntitySceneControlFrontend*>(object)->unk70 =
        static_cast<const EntitySceneControlFrontendParams*>(params)->unkA4;
    if (g_frontendOnWorldInit)
        g_frontendOnWorldInit(g_frontendContext);
    return 1;
}

// 0x82450AF8
void EntitySceneControlFrontend_Destroy(Object*)
{
    if (g_frontendOnWorldDestroy)
        g_frontendOnWorldDestroy(g_frontendContext);
}

// 0x82450A20
const ObjectClass* EntitySceneControlFrontend_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlFrontend_GetSize;
        table.init = EntitySceneControlFrontend_Init;
        table.destroy = EntitySceneControlFrontend_Destroy;
        table.handleMessage = sceneControlObj_ForwardMessage;
        table.step = sceneControlObj_Step;
        return table;
    }();
    return &objectClass;
}

// Spiral Mountain.

void EntitySceneControlSpiralMountFatBanjo_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlSpiralMountFatBanjo);
    sizes->paramsSize = sizeof(EntitySceneControlSpiralMountFatBanjoParams);
}

// 0x82450BA8
int32_t EntitySceneControlSpiralMountFatBanjo_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntitySceneControlSpiralMountFatBanjo*>(object);
    const auto* const own = static_cast<const EntitySceneControlSpiralMountFatBanjoParams*>(params);
    self->firstScript = own->firstScript;
    self->secondScript = own->secondScript;
    self->startScriptDelay = RandomBetween(own->minScriptDelay, own->maxScriptDelay);
    self->scriptDelay = self->startScriptDelay;
    self->minScriptDelay = own->minScriptDelay;
    self->maxScriptDelay = own->maxScriptDelay;
    return 1;
}

// 0x82450C28. The time runs down or back up by the entity's body flags, and starts over while a script or line plays.
void EntitySceneControlSpiralMountFatBanjo_Update(Object* object, GameWorld* world, float frameTime)
{
    auto* const self = static_cast<EntitySceneControlSpiralMountFatBanjo*>(object);
    self->age += frameTime;
    if (world->cutscenePlayer->current || world->level->gameId)
    {
        SceneListObject_QueueDestroy(reinterpret_cast<SceneListObject*>(object));
        return;
    }
    if (!self->playerEntity)
        self->playerEntity = World_GetLocalPlayerActor(world);
    if (!self->playerEntity)
        return;

    const ActorBodyFlags* const flags = self->playerEntity->body->flags;
    if (!World_CanTakeScriptRequest(world) || Dialog_IsLinePlaying(world->level->dialogQueue))
    {
        self->scriptDelay = self->startScriptDelay;
        return;
    }
    if ((flags->flags72 & 0x40) || (flags->flags8 & 0x10))
    {
        self->scriptDelay = std::min(self->scriptDelay + frameTime, self->startScriptDelay);
        return;
    }
    const bool counts = (flags->flags56 & 0x10) || (flags->flags32 & 0x02) || (flags->flags88 & 0x04);
    if (!counts || !WorldClock_CountDown(&self->world->clock, &self->scriptDelay))
        return;
    self->scriptDelay = RandomBetween(self->minScriptDelay, self->maxScriptDelay);
    Random();
    const AssetId* const script = static_cast<int32_t>(g_randomSeed) > 0 ? &self->firstScript : &self->secondScript;
    WorldScriptRequests_RequestDialog(&world->scriptRequests, script, 1);
}

// 0x82450E18
void EntitySceneControlSpiralMountFatBanjo_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntitySceneControlSpiralMountFatBanjo*>(object);
    if (MessageType(message) == kObjMsgSceneAvatarRemoved && MessageEntity(message) == self->playerEntity)
        self->playerEntity = nullptr;
    sceneControlObj_HandleMessage(object, message);
}

// 0x82450B20
const ObjectClass* EntitySceneControlSpiralMountFatBanjo_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlSpiralMountFatBanjo_GetSize;
        table.init = EntitySceneControlSpiralMountFatBanjo_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntitySceneControlSpiralMountFatBanjo_HandleMessage;
        table.step = EntitySceneControlSpiralMountFatBanjo_Update;
        return table;
    }();
    return &objectClass;
}

// The replay viewer.

// 0x82450EE0. Ends the replay when its records didn't parse.
void EntitySceneControlViewReplay_HandleMessage(Object* object, void* message)
{
    if (MessageType(message) == kObjMsgSceneBegin)
    {
        LevelScript* const script = Level_CurrentScript();
        if (script && script->isReplay)
        {
            if (script->recordsWereParsed)
            {
                PlayerCamera* const camera = script->replayCamera;
                script->isPlayingBack = 1;
                CameraSystem_AddCamera(0, &camera->camera, 0);
                camera->isAdded = 1;
                CameraList_SelectByName(0, "Replay_Play_View_Replay_Camera");
                script->showsButtonBar = 1;
                IngameView_ShowButtonMenu(g_session.players[0], 2);
                Replay_ShowControlsButtonBar(script);
            }
            else
            {
                Replay_EndPlayback(script);
            }
        }
    }
    sceneControlObj_HandleMessage(object, message);
}

// 0x82450E58
const ObjectClass* EntitySceneControlViewReplay_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = sceneControlObj_GetSize;
        table.init = ObjectClass_ReturnOne;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntitySceneControlViewReplay_HandleMessage;
        table.step = sceneControlObj_Step;
        return table;
    }();
    return &objectClass;
}
