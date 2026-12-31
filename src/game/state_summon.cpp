#include "game/state_summon.h"

#include <cstddef>

#include "core/inline_array.h"
#include "core/io/io_command.h"
#include "core/memory.h"
#include "game/achievements.h"
#include "game/actor_drone.h"
#include "game/app.h"
#include "game/blueprint_save.h"
#include "game/challenges.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/named_assets.h"
#include "game/object_grid.h"
#include "game/profiles.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/state_common.h"
#include "game/state_util.h"
#include "game/system_ui.h"
#include "game/ui.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_placement.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"
#include "game/worlds.h"

using namespace actor_state;

namespace
{
constexpr AssetId kNone = 0; // dword_82108278
constexpr int32_t kNameLength = 64;
constexpr int32_t kTextLength = 128;
constexpr int32_t kLongTextLength = 2048;
constexpr int32_t kSharedPad = 255; // a guest's sponsor who is the session's first player
constexpr uint32_t kFloorCounters = 63;
constexpr int32_t kObjMsgAvatarSetEnclosedArea = 59; // objMsgId_Avatar_SetEnclosedArea

struct EntityStateReorient : ActorState
{
    int32_t phase; // 0x60, the phase
    uint8_t unk64[4];
    int32_t stepsSinceJump; // 0x68, the steps since it jumped
    uint8_t unk6C[8];
    float jumpImpulse; // 0x74, the impulse it jumps with
    uint8_t unk78[0x18];
    Vec4 targetRotation; // 0x90, the rotation it turns to
    uint8_t unkA0[0x14];
    float minUpDot;         // 0xB4, how near up it must be to the ground's, as a cosine
    int32_t turnsAsItJumps; // 0xB8, set, it turns as it jumps
    int32_t afterState;     // 0xBC, the state after
};
struct EntityStateReorientParams : ActorStateParams
{
    float jumpImpulse;      // 0xA8
    int32_t turnsAsItJumps; // 0xAC
    float minUpDot;         // 0xB0
    char afterState[0x40];  // 0xB4
};
static_assert(sizeof(EntityStateReorientParams) == 0xF4);

struct EntityStateSaveBlueprint : ActorState
{
    Vec4 facedPosition;                   // 0x60, where it looks while hasFacedPosition is set
    int32_t hasFacedPosition;             // 0x70
    int32_t animationStarted;             // 0x74, set once its animation plays
    int32_t afterState;                   // 0x78, the state after
    const EntityAnimEntry* saveAnimation; // 0x7C, its animation
    float displayTime;                    // 0x80, the time in it that shows the display
    int32_t displayShown;                 // 0x84, set once that's shown
    StateCallout waterState;              // 0x88
    StateOnFloor onFloorState;          // 0x94
};
struct EntityStateSaveBlueprintParams : ActorStateParams
{
    char afterState[0x40];          // 0xA8
    char saveAnimation[0x40];       // 0xE8
    float displayTime;              // 0x128
    StateCalloutParams waterState;  // 0x12C
    char onFloorState[0x40];       // 0x1B0
    int32_t onFloorIgnoresMovable; // 0x1F0
    int32_t onFloorIgnoresTarget;  // 0x1F4
};
static_assert(sizeof(EntityStateSaveBlueprintParams) == 0x1F8);

struct EntityStateSummonVehicle : ActorState
{
    int32_t phase;                         // 0x60, the phase
    float holdTime;                        // 0x64, how long the buttons must be held
    int32_t activeFlag;                    // 0x68, a flag it sets
    const EntityAnimEntry* outOfAnimation; // 0x6C, the animation out of its state's
    ScreenBlurEffect* fade;                // 0x70, the fade to white
    float fadeTimeLeft;                    // 0x74, how long that has left
    int32_t isCommitted;                   // 0x78, set once nothing stops it any more
    int32_t soundPlaying;                  // 0x7C, set while its sound plays
    AssetId blueprint;                     // 0x80, the vehicle's blueprint
    StateFlagButtons flagPressState;       // 0x84
    StateButtons boltHeadState;            // 0x90
    StateCallout waterState;               // 0x98
    StateOnFloor onFloorState;           // 0xA4
    StateButtons pressState;               // 0xB0
    int32_t slideState;                    // 0xB8, the state to walk off in
    int32_t fallState;                     // 0xBC, the state over a drop
    StateInteractions interactions;        // 0xC0
    uint8_t unkEC[4];
    GravityGunBeam* lightning; // 0xF0, the bolts of light over it
    float lightningDelay;      // 0xF4, how long until they start
};
struct EntityStateSummonVehicleParams : ActorStateParams
{
    float holdTime;                        // 0xA8
    char activeFlag[0x40];                 // 0xAC
    AssetId sound;                         // 0xEC
    StateFlagButtonsParams flagPressState; // 0xF0
    char boltHeadState[0x40];              // 0x174
    uint32_t boltHeadButtons;              // 0x1B4
    char pressState[0x40];                 // 0x1B8
    uint32_t pressButtons;                 // 0x1F8
    char slideState[0x40];                 // 0x1FC
    char fallState[0x40];                  // 0x23C
    StateCalloutParams waterState;         // 0x27C
    char onFloorState[0x40];              // 0x300
    int32_t onFloorIgnoresMovable;        // 0x340
    int32_t onFloorIgnoresTarget;         // 0x344
    StateInteractionsParams interactions;  // 0x348
    uint8_t unk454[4];
};
static_assert(sizeof(EntityStateSummonVehicleParams) == 0x458);

// The phases of summoning.
enum SummonPhase : int32_t
{
    kSummonHeld,
    kSummonFading,
    kSummonPlacing,
    kSummonOver,
};

struct SetEnclosedAreaMessage : WorldMessage // 8 bytes on the Xbox
{
    int32_t area; // 0x04
};

char16_t* NameOf(BlueprintSaveState* state, uint32_t slot)
{
    return reinterpret_cast<char16_t*>(state->names) + slot * kNameLength;
}

const AssetId* IdOf(const BlueprintSaveState* state, uint32_t slot)
{
    return reinterpret_cast<const AssetId*>(&state->blueprintIds[slot]);
}

void* CurrentWorld()
{
    return g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
}

// Closes the scene that has the guest wait, unless the id is -1 for none.
void CloseWaiting(void* sceneId)
{
    const auto id = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(sceneId));
    if (id != static_cast<uint32_t>(-1))
        App_CloseScene(g_app, &id, 1);
}

// Has the fade clear from white, once the vehicle is to be placed or it's cut off.
void EndFade(EntityStateSummonVehicle* self, ActorBody* body, GameWorld* world)
{
    if (!self->fade)
        return;
    self->fade->isStopped = 1;
    self->fade = nullptr;
    auto* const clearing = new ScreenBlurEffect(world, 1.0f, 1.0f, false);
    clearing->secondFollowsFade = 1;
    actorBody_RemoveInvulnerability(body, kFloorCounters);
}

void SetFade(ScreenBlurEffect* fade, float amount)
{
    fade->fade = amount;
    fade->holdsValues = 1;
    fade->scale = 1.0f;
    fade->secondFade = amount;
}
} // namespace

// 0x8246C550. The Xbox gives its own 288 bytes.
void entityStateReorient_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateReorient);
    sizes->paramsSize = sizeof(EntityStateReorientParams);
}

// 0x8246C5D8
int32_t entityStateReorient_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateReorient*>(object);
    const auto* const own = static_cast<const EntityStateReorientParams*>(params);
    ActorBody* const body = self->body;
    self->jumpImpulse = body->entity->mass * own->jumpImpulse;
    self->turnsAsItJumps = own->turnsAsItJumps;
    self->minUpDot = own->minUpDot;
    self->afterState = StateByName(own->afterState);
    SetFlag(body, kActorBodyFlagIsReorienting);
    body->leftStickByCamera = 1;
    body->rightStickByCamera = 0;
    self->phase = 0;
    return 1;
}

// 0x8246C690
void entityStateReorient_Destroy(Object* object)
{
    ActorBody* const body = static_cast<EntityStateReorient*>(object)->body;
    LetGo(body);
    body->mover->usesSphere = 0;
    body->mover->sphereUseChanged = 1;
    ClearFlag(body, kActorBodyFlagIsReorienting);
}

// 0x8246C9B8. The rotation that faces the middle of its target, or stands it up without one.
Vec4 entityStateReorient_GetTargetRotation(const ActorBody* body)
{
    const TargetBox* const target = body->entity->mind->target;
    if (!target)
        return actorBody_GetRotationOnGround(body, nullptr);
    Vec4 point = target->shape.base;
    point.y += target->shape.axis.y * 0.5f;
    return actorBody_GetRotationOnGround(body, &point);
}

// 0x8246C8B8
void entityStateReorient_SetPhase(EntityStateReorient* self, ActorBody* body, int32_t phase)
{
    self->phase = phase;
    if (phase == 1)
    {
        const Vec4 impulse = {0.0f, self->jumpImpulse, 0.0f, 0.0f};
        hkpRigidBody_applyLinearImpulse(body->entity->rigidBody, &impulse);
        self->stepsSinceJump = 0;
        self->targetRotation = entityStateReorient_GetTargetRotation(body);
        if (self->turnsAsItJumps)
        {
            body->mover->goalRotation = self->targetRotation;
            body->mover->hasGoalRotation = 1;
        }
    }
    else if (phase == 2)
    {
        self->targetRotation = entityStateReorient_GetTargetRotation(body);
        HoldRotation(body, self->targetRotation);
    }
}

// 0x8246C6E0. Jumps, turns itself upright and changes state once it stands or swims that way.
void entityStateReorient_LateStep(Object* object, ActorBody* body, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityStateReorient*>(object);
    constexpr int32_t kStepsInAir = 2;
    if (self->phase == 0)
    {
        entityStateReorient_SetPhase(self, body, 1);
    }
    else if (self->phase == 1)
    {
        if (self->stepsSinceJump++ == kStepsInAir)
            entityStateReorient_SetPhase(self, body, 2);
    }
    else if (self->phase == 2)
    {
        self->targetRotation = entityStateReorient_GetTargetRotation(body);
        body->mover->goalRotation = self->targetRotation;
        const Vec4 up = Quat_Rotate(self->targetRotation, Vec4{0.0f, 1.0f, 0.0f, 0.0f});
        Vec4 ground;
        Entity_GetUpAxis(body->entity, &ground);
        if (Dot(up, ground) < self->minUpDot)
            return;
        const int32_t mode = body->bodyMode;
        if (Flag(body, kActorBodyFlagIsOnTheFloor) || mode == 1 || mode == 3 || mode == 4 || entity->isProbeInWater)
            self->nextState = self->afterState;
    }
}

// 0x8246C568
const ObjectClass* EntityStateReorient_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateReorient_GetSize, entityStateReorient_Init,
                                                entityStateReorient_Destroy, actorState_HandleMessage, nullptr},
                                               actorState_Step,
                                               entityStateReorient_LateStep};
    return &objectClass;
}

// 0x825EF808. Saves the player's blueprint under the id picked, with a box up while that lasts.
void entityStateSaveBlueprint_StartSave(BlueprintSaveState* state, Profile* player)
{
    const uint32_t slot = Player_SlotFromController(player);
    if (!state->blueprints[slot])
        return;
    state->callbackState = static_cast<BlueprintSaveState**>(Mem_Alloc(sizeof(BlueprintSaveState*)));
    if (VehicleBlueprint_SaveToStorage(static_cast<VehicleBlueprint*>(state->blueprints[slot]), IdOf(state, slot),
                                NameOf(state, slot), player, 0, entityStateSaveBlueprint_OnSaveComplete,
                                state->callbackState))
    {
        state->isIdle = 0;
        char16_t text[kLongTextLength] = {};
        GameText_GetIngame("savegameinprogress", text, kLongTextLength, 1);
        *state->callbackState = state;
        state->savingPlayer = player;
        state->progressSceneId = MessageBox_ShowWithoutButtons(player, nullptr, text);
    }
    else
    {
        Mem_Free(state->callbackState);
        state->callbackState = nullptr;
    }
}

// 0x825EF900
void entityStateSaveBlueprint_ShowNameKeyboard(BlueprintSaveState* state, Profile* player)
{
    const uint32_t slot = Player_SlotFromController(player);
    LocTextReader* const texts = &g_currentWorldSlot->world->level->garage->locText;
    char16_t name[kNameLength];
    char16_t title[kTextLength];
    char16_t description[kTextLength];
    VehicleBlueprint_GetNameOrCreateNew(IdOf(state, slot), name, kNameLength, player);
    LocTextReader_Get(texts, "blueprintsdisplay_savetitle", title, kTextLength, 0);
    LocTextReader_Get(texts, "blueprintsdisplay_savename", description, kTextLength, 0);
    SystemUI_ShowKeyboard(player, name, title, description, NameOf(state, slot), kNameLength,
                          entityStateSaveBlueprint_OnKeyboardDone, player);
}

// 0x825EF9D8. Asks before it saves over a blueprint; a guest's sponsor is the one to answer.
void entityStateSaveBlueprint_ConfirmOverwriteOrSave(BlueprintSaveState* state, Profile* player)
{
    const uint32_t slot = Player_SlotFromController(player);
    if (!Storage_ContainsAsset(IdOf(state, slot), player, false, false))
    {
        entityStateSaveBlueprint_StartSave(entityStateSaveBlueprint_GetState(), player);
        return;
    }
    char16_t text[kTextLength] = {};
    char16_t guestText[kTextLength] = {};
    const char* confirm = nullptr;
    const char* cancel = nullptr;
    Garage_GetConfirmTexts(1, text, &confirm, &cancel, guestText, kTextLength, player);
    if (!player->isGuest)
    {
        void* const none = reinterpret_cast<void*>(static_cast<intptr_t>(-1));
        state->overwriteSceneIds[slot] =
            MessageBox_ShowYesNo(player, CurrentWorld(), text, confirm, entityStateSaveBlueprint_OnOverwriteYes, none,
                                 cancel, entityStateSaveBlueprint_OnOverwriteNo, none,
                                 entityStateSaveBlueprint_OnOverwriteNo, none, 0);
        return;
    }
    char16_t wait[kLongTextLength] = {};
    GameText_GetFrontEnd("storage_waitforsponsor", wait, kLongTextLength, 1);
    const uint32_t sceneId = MessageBox_ShowWithoutButtons(player, CurrentWorld(), wait);
    ++UIScene_FromObject(App_FindScene(g_app, sceneId))->hideCount;
    Profile* const sponsor = player->sponsorPad == kSharedPad ? g_session.players[0] : Profile_FindLocal(player->sponsorPad);
    void* const data = reinterpret_cast<void*>(static_cast<uintptr_t>(sceneId));
    MessageBox_ShowYesNo(sponsor, CurrentWorld(), guestText, confirm, entityStateSaveBlueprint_OnOverwriteYes, data,
                         cancel, entityStateSaveBlueprint_OnOverwriteNo, data, nullptr, nullptr, 0);
}

// 0x825EFCB0. The display's answer: which slot to save in.
int32_t entityStateSaveBlueprint_OnSlotPicked(void* data, const uint32_t* blueprint, uint32_t, int32_t)
{
    auto* const player = static_cast<Profile*>(data);
    if (!Movie_SameAsset(blueprint, &kNone))
    {
        BlueprintSaveState* const state = entityStateSaveBlueprint_GetState();
        state->blueprintIds[Player_SlotFromController(player)] = static_cast<int32_t>(*blueprint);
        entityStateSaveBlueprint_ShowNameKeyboard(state, player);
    }
    return 0;
}

// 0x825EFD30
void entityStateSaveBlueprint_OnKeyboardDone(bool success, void* data)
{
    auto* const player = static_cast<Profile*>(data);
    if (success && IngameView_GetLoadVehicleScene(g_app->layoutStack, player))
        entityStateSaveBlueprint_ConfirmOverwriteOrSave(entityStateSaveBlueprint_GetState(), player);
}

// 0x825EFD88
bool entityStateSaveBlueprint_OnOverwriteYes(void* sceneId, Profile* player)
{
    CloseWaiting(sceneId);
    BlueprintSaveState* const state = entityStateSaveBlueprint_GetState();
    entityStateSaveBlueprint_StartSave(state, player);
    state->overwriteSceneIds[Player_SlotFromController(player)] = -1;
    return true;
}

// 0x825EFE08
bool entityStateSaveBlueprint_OnOverwriteNo(void* sceneId, Profile* player)
{
    CloseWaiting(sceneId);
    if (player)
        entityStateSaveBlueprint_GetState()->overwriteSceneIds[Player_SlotFromController(player)] = -1;
    return true;
}

// 0x825EFF88. The block holds the save's state, or null once that's gone.
void entityStateSaveBlueprint_OnSaveComplete(IoResult* result, void* block)
{
    if (BlueprintSaveState* const state = *static_cast<BlueprintSaveState**>(block))
    {
        state->saveSucceeded = result->status == 0;
        state->callbackState = nullptr;
        state->saveFinished = 1;
    }
    Mem_Free(block);
}

// 0x8246DF40. The Xbox gives its own 160 bytes.
void entityStateSaveBlueprint_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateSaveBlueprint);
    sizes->paramsSize = sizeof(EntityStateSaveBlueprintParams);
}

// 0x8246DFC8
int32_t entityStateSaveBlueprint_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateSaveBlueprint*>(object);
    const auto* const own = static_cast<const EntityStateSaveBlueprintParams*>(params);
    ActorBody* const body = self->body;
    const Entity* const entity = body->entity;
    self->afterState = StateByName(own->afterState);
    self->saveAnimation = FindAnimation(body, own->saveAnimation);
    self->displayTime = own->displayTime;
    StateCallout_ReadParams(&self->waterState, &own->waterState);
    self->onFloorState = {StateByName(own->onFloorState), own->onFloorIgnoresMovable, own->onFloorIgnoresTarget};
    SetFlag(body, kActorBodyFlagSavingBlueprint);
    body->leftStickByCamera = 0;
    body->rightStickByCamera = 0;
    self->animationStarted = 0;
    actorBody_AddInvulnerability(body, kFloorCounters);
    actorBody_LetGoOfCarried(body, 0);
    if (entity->targetVehicle)
    {
        self->hasFacedPosition = 1;
        self->facedPosition = entity->targetVehicle->position;
    }
    return 1;
}

// 0x8246E0F0. Cut off before the display was shown, it drops the blueprint.
void entityStateSaveBlueprint_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateSaveBlueprint*>(object);
    ActorBody* const body = self->body;
    const Entity* const entity = body->entity;
    ClearFlag(body, kActorBodyFlagSavingBlueprint);
    actorBody_RemoveInvulnerability(body, kFloorCounters);
    if (!self->displayShown && IsLocal(entity))
        BlueprintSaveState_FreePlayerBlueprint(entityStateSaveBlueprint_GetState(), entity->player);
}

// 0x8246E188. Plays its animation once its hands are free, and shows the display partway through.
void entityStateSaveBlueprint_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad*)
{
    auto* const self = static_cast<EntityStateSaveBlueprint*>(object);
    self->runTime += entity->frameTime;
    if (self->hasFacedPosition)
        actorBody_TurnToPoint(body, &self->facedPosition);
    else
        actorBody_StandUpright(body);
    if (!self->noGravity)
    {
        if (actorState_ChangeOnEnteringWater(self, &self->waterState))
            return;
    }
    else if (self->onFloorState.state && actorState_ChangeOnDryFloor(self, &self->onFloorState))
    {
        return;
    }

    if (self->animationStarted == 0)
    {
        if (!body->buddy || body->buddy->phase <= 1)
        {
            Entity_PlayAnimEntry(body->entity, self->saveAnimation);
            self->animationStarted = 1;
        }
        return;
    }
    if (self->animationStarted != 1)
        return;
    const int32_t layer = static_cast<int8_t>(self->saveAnimation->slot);
    if (IsLocal(entity) && entity->animSlots && EntityAnimSlots_LayerCrossedTime(entity->animSlots, layer, self->displayTime))
    {
        Profile* const player = entity->player;
        const auto* const blueprint = static_cast<const VehicleBlueprint*>(
            entityStateSaveBlueprint_GetState()->blueprints[Player_SlotFromController(player)]);
        const size_t size = blueprint->blockCount * sizeof(VehicleBlueprintBlock) + offsetof(VehicleBlueprint, blocks);
        IngameView_ShowLoadVehicle(player, entityStateSaveBlueprint_OnSlotPicked, player, 1, nullptr,
                                   static_cast<int32_t>(size));
        self->displayShown = 1;
    }
    const Animation* const animation = entity->animSlots ? entity->animSlots->slots[layer]->animation : nullptr;
    if (!animation || Animation_IsFinished(animation))
        self->nextState = self->afterState;
}

// 0x8246DF58
const ObjectClass* EntityStateSaveBlueprint_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateSaveBlueprint_GetSize, entityStateSaveBlueprint_Init,
                                                entityStateSaveBlueprint_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateSaveBlueprint_Step,
                                               ObjectClass_DoNothing};
    return &objectClass;
}

// 0x824734C0. The Xbox gives its own 248 bytes.
void entityStateSummonVehicle_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateSummonVehicle);
    sizes->paramsSize = sizeof(EntityStateSummonVehicleParams);
}

// 0x82473548
int32_t entityStateSummonVehicle_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateSummonVehicle*>(object);
    const auto* const own = static_cast<const EntityStateSummonVehicleParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    self->holdTime = own->holdTime;
    if (body->stateEntry->animationName[0])
        self->outOfAnimation = Entity_PickAnim(entity, body->stateEntry->animationName, "outof");
    self->activeFlag = FlagByName(own->activeFlag);
    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    SetFlag(body, kActorBodyFlagIsSummoningVehicle);
    StateFlagButtons_ReadParams(&self->flagPressState, &own->flagPressState);
    self->boltHeadState = {StateByName(own->boltHeadState), own->boltHeadButtons};
    StateCallout_ReadParams(&self->waterState, &own->waterState);
    self->onFloorState = {StateByName(own->onFloorState), own->onFloorIgnoresMovable, own->onFloorIgnoresTarget};
    self->pressState = {StateByName(own->pressState), own->pressButtons};
    self->slideState = StateByName(own->slideState);
    self->fallState = StateByName(own->fallState);
    StateInteractions_ReadParams(&self->interactions, &own->interactions);
    if (own->sound)
    {
        self->soundPlaying = 1;
        avatar_PlaySlotSound(entity, 4, &own->sound, nullptr, nullptr, 0);
    }
    body->leftStickByCamera = 1;
    body->rightStickByCamera = 0;
    PutStepAssist(body);
    if (Movie_SameAsset(&entity->blueprintId, &kNone))
        Unlockables_GetBestGolfCart(&entity->blueprintId);
    self->phase = kSummonHeld;
    self->blueprint = entity->blueprintId;
    self->lightningDelay = 0.30000001f;
    return 1;
}

// 0x82473810
void entityStateSummonVehicle_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateSummonVehicle*>(object);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    EndFade(self, body, entity->world);
    actorBody_RestartBuddy(body);
    if (self->activeFlag)
        ClearFlag(body, self->activeFlag);
    ClearFlag(body, kActorBodyFlagIsWaterBased);
    ClearFlag(body, kActorBodyFlagIsSummoningVehicle);
    if (self->soundPlaying)
        AudioEmitter_Release(&entity->soundSlots[4].handle, true, 0);
    ClearStepAssist(body);
    if (self->lightning)
        GravityGunBeam_Stop(self->lightning);
}

// 0x82473928. Fades to white while its buttons are held, waits for the vehicle and plays its way out.
void entityStateSummonVehicle_Step(Object* object, ActorBody* body, Entity* entity, GameWorld* world,
                                    WorldPad* pad)
{
    auto* const self = static_cast<EntityStateSummonVehicle*>(object);
    constexpr float kLightHeight = 20.0f;
    self->runTime += entity->frameTime;
    actorBody_StandUpright(body);
    if (!self->isCommitted)
    {
        if (!self->noGravity)
        {
            if (actorState_ChangeOnEnteringWater(self, &self->waterState))
                return;
        }
        else if (self->onFloorState.state && actorState_ChangeOnDryFloor(self, &self->onFloorState))
        {
            return;
        }
        if (actorState_ChangeOnSliding(self, &self->slideState, StickIdle(pad, entity)))
            return;
        if (actorState_UpdateInteractions(entity, self, pad, &self->interactions))
            return;
        if (actorState_ChangeOnRecentPress(self, pad, &self->pressState, 0, 1))
            return;
        int32_t found = 0;
        if (actorState_ChangeOnBoltHeadPress(self, pad, &self->boltHeadState, &found))
            return;
        if (!found && actorState_ChangeOnPressUnlessFlagged(self, pad, &self->flagPressState))
            return;
        if (self->fallState && actorBody_IsOverDrop(self->body, 1.0f))
        {
            self->nextState = self->fallState;
            return;
        }
    }

    bool over = false;
    switch (self->phase)
    {
    case kSummonHeld:
        if (!(Sample(pad).buttons & self->interactions.seatButtons))
        {
            over = true;
        }
        else if (self->runTime >= self->holdTime)
        {
            actorBody_AddInvulnerability(body, kFloorCounters);
            self->fade = new ScreenBlurEffect(world, -1.0f, 1.0f, false);
            SetFade(self->fade, 0.0f);
            self->phase = kSummonFading;
            self->fadeTimeLeft = 1.0f;
            self->isCommitted = 1;
        }
        break;
    case kSummonFading:
        if (self->fadeTimeLeft != 0.0f)
        {
            self->fadeTimeLeft = CountDown(self->fadeTimeLeft, entity->frameTime);
            if (self->fadeTimeLeft == 0.0f)
                self->phase = kSummonPlacing;
        }
        SetFade(self->fade, 1.0f - self->fadeTimeLeft);
        break;
    case kSummonPlacing:
        EndFade(self, body, world);
        over = true;
        break;
    case kSummonOver:
        if (!(body->buddy && Entity_GetModelValue(body->entity, body->buddy->hideValue)) && !StickIdle(pad, entity) &&
            (body->bodyMode < 3 || body->bodyMode > 4))
            self->nextState = actorState_GetWalkState(body);
        else if (AnimationDone(entity))
            self->nextState = actorState_GetStandState(body);
        break;
    default:
        break;
    }
    if (over)
    {
        self->phase = kSummonOver;
        if (self->outOfAnimation)
            Entity_PlayAnimEntry(body->entity, self->outOfAnimation);
    }

    Vec4 light = entity->position;
    light.y += kLightHeight;
    if (self->lightningDelay != 0.0f)
    {
        self->lightningDelay = CountDown(self->lightningDelay, entity->frameTime);
        if (self->lightningDelay == 0.0f)
        {
            self->lightning = new GravityGunBeam(world, entity, nullptr, 0, 1, 0, true, &light, false);
            return;
        }
    }
    if (self->lightning)
    {
        self->lightning->hasFixedEnd = 1;
        self->lightning->fixedEnd = light;
    }
}

// 0x82473DE8. Places the vehicle near the entity once the fade is white, and tells the level's others.
void entityStateSummonVehicle_LateStep(Object* object, ActorBody*, Entity* entity, GameWorld* world)
{
    auto* const self = static_cast<EntityStateSummonVehicle*>(object);
    constexpr int32_t kFoundInShape = 2;
    constexpr int32_t kFoundInMarkedShape = 3;
    constexpr uint32_t kFlagSummoned = 0x5AC;
    if ((!self->isCommitted && StepFlip(self, &self->interactions)) || self->phase != kSummonPlacing)
        return;
    const Vec4 around = entity->position;
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    Vec4 position;
    Vec4 rotation;
    const int32_t place = World_FindRoomForVehicle(world, &self->blueprint, nullptr, nullptr, angles[1],
                                               !Level_IsShowdownTown(&world->assetId), entity, &position, around,
                                               &rotation);
    if (!place)
        return;
    WorldLevel* const level = world->level;
    if (place == kFoundInShape)
    {
        SetEnclosedAreaMessage message;
        WorldMessage_Init(&message, kObjMsgAvatarSetEnclosedArea);
        message.area = 0;
        Send(entity, &message);
        EnclosedAreas_RemoveEntity(&entity->world->enclosedAreas, entity);
    }
    if (place == kFoundInShape || place == kFoundInMarkedShape)
    {
        const GameWorld* const filled = level->fillers.world;
        if (filled && filled->navigation.queriesDone)
        {
            LevelFillers_FillRegionsAround(&level->fillers, &position);
        }
        else
        {
            level->fillRequested = 1;
            level->fillPosition = position;
        }
    }
    WorldMessage message;
    WorldMessage_Init(&message, kVehicleMsgActivateContainerContents);
    Entity* const* const last = InlineArray_End<Entity*>(level->vehicles);
    for (Entity* const* vehicle = InlineArray_Begin<Entity*>(level->vehicles); vehicle < last; ++vehicle)
        Send(*vehicle, &message);
    World_RemoveLocalVehicles(world, nullptr, nullptr);
    PlayerBlueprintSpawner spawn(world, &position, &rotation);
    spawn.isRaised = 1;
    spawn.player = entity->player;
    spawn.driver = static_cast<int32_t>(Caff_Address(entity));
    spawn.blueprintId = self->blueprint;
    PlayerBlueprintSpawner_Spawn(&spawn);
    Player_SetFlag(entity->player, 0, kFlagSummoned, true);
}

// 0x824734D8
const ObjectClass* EntityStateSummonVehicle_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateSummonVehicle_GetSize, entityStateSummonVehicle_Init,
                                                entityStateSummonVehicle_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateSummonVehicle_Step,
                                               entityStateSummonVehicle_LateStep};
    return &objectClass;
}
