#include "game/actor_drone.h"
#include "game/avatar_projectiles.h"
#include "game/entity_math.h"
#include "game/entity_strategy_townsfolk.h"
#include "game/game_callback3.h"
#include "game/hud_indicators.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/objects.h"
#include "game/profiles.h"
#include "game/ui.h"
#include "game/world_effects.h"

using namespace entity_strategy;

// entityStrategyJinjo: a jinjo of Showdown Town, to be brought to its hiding place and locked up or freed.
namespace
{
constexpr int32_t kMsgShowdownTownFreeJinjo = 281;      // objMsgId_Banjo_ShowdownTown_FreeJinjo
constexpr int32_t kMsgShowdownTownGetJinjoStatus = 282; // objMsgId_Banjo_ShowdownTown_GetJinjoStatus
constexpr int32_t kMsgShowdownTownLockupJinjo = 287;    // objMsgId_Banjo_ShowdownTown_LockupJinjo
constexpr int32_t kMsgShowdownTownSetJinjoStatus = 292; // objMsgId_Banjo_ShowdownTown_SetJinjoStatus

constexpr int32_t kStatusLockedUp = 1;
constexpr int32_t kStatusFreed = 2;
constexpr int32_t kStatusLoose = 3;

struct JinjoStrategy : BanjoActorStrategy // 256 bytes on the Xbox
{
    int32_t freeingType;    // 0xA0, freeingObject's object type
    int32_t lockupType;     // 0xA4, lockup's
    int32_t status;         // 0xA8, its status
    AssetId looseDialog;    // 0xAC, the dialog as it's let loose
    AssetId lockedUpDialog; // 0xB0, as it's locked up
    AssetId freedDialog;    // 0xB4, as it's freed
    AssetId waitingDialog;  // 0xB8, and one now and then while it's locked up
    alignas(16) Vec4 indicatorPosition; // 0xC0, where the indicator is
    float freeRange;             // 0xD0, how near to freeingObject frees it
    float unkD4;                 // 0xD4
    float waitingDialogDelay;    // 0xD8, the time left until waitingDialog
    float waitingDialogRange;    // 0xDC, how near the player has to be for it
    float waitingDialogInterval; // 0xE0, the time between two
    int32_t hasFainted;          // 0xE4, set once it fainted
    Entity* freeingObject;       // 0xE8, the object it's freed at
    Entity* lockup;              // 0xEC, the lockup
    int32_t jinjoIndicator;      // 0xF0, the type of the indicator on it
    int32_t goalIndicator;       // 0xF4, and of the one at indicatorPosition
    int32_t showsGoalIndicator;  // 0xF8, set while that is there
};

struct JinjoParams : BanjoActorStrategyParams
{
    char freeingTypeName[0x40];  // 0x278
    char lockupTypeName[0x40];   // 0x2B8
    float freeRange;             // 0x2F8
    float unk2FC;                // 0x2FC, unkD4
    AssetId looseDialog;         // 0x300
    AssetId lockedUpDialog;      // 0x304
    AssetId freedDialog;         // 0x308
    AssetId waitingDialog;       // 0x30C
    float waitingDialogInterval; // 0x310
    float waitingDialogRange;    // 0x314
    uint8_t unk318[4];
    char jinjoIndicatorName[0x40]; // 0x31C
    char goalIndicatorName[0x40];  // 0x35C
};
static_assert(sizeof(JinjoParams) == 0x39C);

struct SetJinjoStatusMessage : WorldMessage // objMsgId_Banjo_ShowdownTown_SetJinjoStatus
{
    int32_t isQuiet; // 0x04, set to only put it there, without the dialogs
    int32_t status;  // 0x08, the status
};
struct GetJinjoStatusMessage : WorldMessage // objMsgId_Banjo_ShowdownTown_GetJinjoStatus
{
    int32_t status;      // 0x04, the answer
    int32_t hasAnswered; // 0x08, set once answered
};
struct LockupJinjoMessage : WorldMessage // objMsgId_Banjo_ShowdownTown_LockupJinjo
{
    int32_t isQuiet; // 0x04
};

JinjoStrategy* Self(Object* object)
{
    return static_cast<JinjoStrategy*>(object);
}

HudIndicatorSet* Indicators(const Entity* entity)
{
    return entity->world->level->indicators.levelSet;
}

// Moves it into the lockup.
void MoveToLockup(JinjoStrategy* self)
{
    const Vec4 position = self->lockup->position;
    Entity_MoveToPosition(self->entity, &position, nullptr, 0, 0);
}

void RemoveIndicator(JinjoStrategy* self)
{
    banjoactorStrategy_RemoveIndicator(self);
    HudIndicators_Remove(Indicators(self->entity), g_session.players[0], nullptr, &self->indicatorPosition);
    self->indicatorPosition = Vec4{};
    self->showsGoalIndicator = 0;
}

// Shows the indicator at indicatorPosition only while the jinjo is held.
void UpdateIndicator(const JinjoStrategy* self, const Entity* entity)
{
    Profile* const player = g_session.players[0];
    HudIndicatorEntry* const entry = HudIndicators_FindEntry(Indicators(entity), player, nullptr, &self->indicatorPosition);
    if (!entry)
        return;
    const int32_t shown = IsHeld(entity) ? 1 : 0;
    entry->isHidden = !shown;
    if (entry->hologram && entry->hologram->wantsShown != shown)
    {
        entry->hologram->wantsShown = shown;
        LevelScript_RecordHologramShown(entry->hologram);
    }
    if (entry->icon)
        HudIndicators_SetIconState(player, entry->icon, shown);
}
} // namespace

// 0x82488750. Gives it the status, and unless quiet the dialogs and indicators that go with it.
static void entityStrategyJinjo_SetStatus(JinjoStrategy* self, int32_t status, int32_t quiet)
{
    Entity* const entity = self->entity;
    if (!self->freeingObject || !self->lockup)
        return;
    GameWorld* const world = entity->world;
    LockupJinjoMessage lockup{}; // the Xbox leaves isQuiet unset when it isn't quiet
    if (quiet)
    {
        if (status == kStatusLockedUp)
        {
            MoveToLockup(self);
            WorldMessage_Init(&lockup, kMsgShowdownTownLockupJinjo);
            lockup.isQuiet = 1;
            Send(self->lockup, &lockup);
        }
        else if (status == kStatusFreed)
        {
            Entity_RemoveWithChildren(entity, 0);
        }
    }
    else if (status == kStatusLockedUp)
    {
        MoveToLockup(self);
        self->status = kStatusLockedUp;
        WorldMessage_Init(&lockup, kMsgShowdownTownLockupJinjo);
        Send(self->lockup, &lockup);
        actorStrategy_SetState(self, kActorStrategyFar);
        if (self->lockedUpDialog)
            WorldScriptRequests_RequestScript(&world->scriptRequests, &self->lockedUpDialog, 1);
        RemoveIndicator(self);
    }
    else if (status == kStatusFreed)
    {
        RemoveIndicator(self);
        actorStrategy_SetState(self, kActorStrategyExplode);
    }
    else if (status == kStatusLoose)
    {
        constexpr Vec4 kIndicatorOffset{-4.5f, 4.0f, -1.5f, 0.0f};
        if (self->looseDialog)
            WorldScriptRequests_RequestScript(&world->scriptRequests, &self->looseDialog, 1);
        banjoactorStrategy_SetIndicator(self, self->jinjoIndicator);
        float angles[3];
        Entity_GetWorldAngles(self->freeingObject, angles);
        const Vec4 position =
            AddScaled(self->freeingObject->position, Vector3_RotateByEuler(angles, kIndicatorOffset), 1.0f);
        self->indicatorPosition = position;
        for (uint32_t slot = 0; slot < 2; ++slot)
        {
            Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
            if (!player)
                continue;
            HudIndicators_Add(entity->world, Indicators(entity), player, nullptr, &position, self->goalIndicator, 1, 0, nullptr,
                              false);
            self->showsGoalIndicator = 1;
        }
    }
    self->status = status;
}

// 0x82487D38
static void entityStrategyJinjo_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(JinjoStrategy);
    sizes->paramsSize = sizeof(JinjoParams);
}

// 0x82487DE0
static int32_t entityStrategyJinjo_Init(Object* object, const ObjCreateParams* objParams)
{
    constexpr float kFirstDialogTime = 30.0f;
    JinjoStrategy* const self = Self(object);
    const auto* const params = static_cast<const JinjoParams*>(objParams);
    self->freeingType = ObjType_FindByName(params->freeingTypeName);
    self->lockupType = ObjType_FindByName(params->lockupTypeName);
    self->freeRange = params->freeRange;
    self->status = kStatusLoose;
    self->jinjoIndicator = HudIndicators_FindTypeByName(params->jinjoIndicatorName);
    self->goalIndicator = HudIndicators_FindTypeByName(params->goalIndicatorName);
    self->looseDialog = params->looseDialog;
    self->lockedUpDialog = params->lockedUpDialog;
    self->freedDialog = params->freedDialog;
    self->waitingDialog = params->waitingDialog;
    self->waitingDialogRange = params->waitingDialogRange;
    self->waitingDialogInterval = params->waitingDialogInterval;
    self->canDie = 0;
    self->unkD4 = params->unk2FC;
    self->hasFainted = 0;
    self->waitingDialogDelay = kFirstDialogTime;
    return 1;
}

// 0x82487EB8
static void entityStrategyJinjo_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                      GameWorld* world)
{
    JinjoStrategy* const self = Self(object);
    banjoactorStrategy_Step(object, mind, body, entity, world);
    if (self->status == kStatusLoose)
    {
        if (entity->noCarryCount)
            --entity->noCarryCount;
        if (self->freeingObject)
        {
            if (Distance(self->freeingObject->position, entity->position) < self->freeRange)
                entityStrategyJinjo_SetStatus(self, kStatusFreed, 0);
            if (self->showsGoalIndicator)
                UpdateIndicator(self, entity);
        }
    }
    else if (!entity->noCarryCount)
    {
        entity->noCarryCount = 1;
    }
    if (self->status == kStatusLockedUp && self->waitingDialog)
    {
        CountDown(&self->waitingDialogDelay, entity->frameTime);
        float distance = 0.0f;
        if (self->waitingDialogDelay == 0.0f && World_GetNearestPlayerActor(world, entity, &distance) && distance < self->waitingDialogRange)
        {
            scene_control::QueueDialog(world, &self->waitingDialog, reinterpret_cast<Object*>(entity));
            self->waitingDialogDelay = self->waitingDialogInterval;
        }
    }
    switch (self->currentStrategy)
    {
    case kActorStrategyEvade:
        if (!HasGoals(mind))
            actorStrategy_SetState(self, kActorStrategyFar);
        break;
    case kActorStrategyFar:
        if (!HasGoals(mind))
            actorStrategy_SetState(self, kActorStrategyScared);
        break;
    case kActorStrategyRetreat:
        if (!HasGoals(mind))
            entityStrategyJinjo_SetStatus(self, kStatusLockedUp, 0);
        break;
    case kActorStrategyScared:
        if (!HasGoals(mind))
            PlayAction(mind, "worried");
        break;
    case kActorStrategySleep:
        if (!self->hasFainted && self->status == kStatusLoose)
        {
            actorMind_ClearGoals(mind, nullptr);
            PlayAction(mind, "faint");
            self->hasFainted = 1;
            body->health = body->maxHealth;
        }
        else if (!HasGoals(mind) && self->hasFainted)
        {
            actorStrategy_SetState(self, kActorStrategyRetreat);
            self->hasFainted = 0;
        }
        break;
    case kActorStrategyExplode:
        if (HasGoals(mind))
            break;
        if (self->freedDialog)
            WorldScriptRequests_RequestScript(&world->scriptRequests, &self->freedDialog, 1);
        if (self->lockup)
        {
            WorldMessage message;
            WorldMessage_Init(&message, kMsgShowdownTownFreeJinjo);
            WorldMessages_Post(entity->world, &message);
            Send(self->lockup, &message);
        }
        Entity_RemoveWithChildren(entity, 0);
        break;
    default:
        break;
    }
}

// 0x82488398
static void entityStrategyJinjo_HandleMessage(Object* object, void* message)
{
    constexpr Vec4 kForward{0.0f, 0.0f, 1.0f, 0.0f};
    constexpr float kInFront = 2.0f;
    JinjoStrategy* const self = Self(object);
    Entity* const entity = self->entity;
    banjoactorStrategy_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgGeneralActivate:
    {
        const Vec4 position =
            AddScaled(SetupPosition(entity), Vector3_RotateByEuler(entity->placedAngles, kForward), kInFront);
        Entity_MoveToPosition(entity, &position, nullptr, 0, 0);
        break;
    }
    case kObjMsgAvatarSceneInsert:
        self->freeingObject = FindByTag(entity->world, self->freeingType);
        self->lockup = FindByTag(entity->world, self->lockupType);
        break;
    case kMsgActorFindAttackReaction:
        if (IsHeld(entity))
        {
            auto* const reaction = static_cast<AttackReactionMessage*>(message);
            reaction->isAnswered = 1;
            reaction->reaction = 0;
        }
        break;
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        if (removed == static_cast<const void*>(self->freeingObject))
            self->freeingObject = nullptr;
        else if (removed == static_cast<const void*>(self->lockup))
            self->lockup = nullptr;
        break;
    }
    case kObjMsgSceneBegin:
        Entity_MarkForWarpPads(entity);
        break;
    case kObjMsgObjectGetHealth:
        static_cast<WorldMessageHealth*>(message)->health = entity->body->health / entity->body->maxHealth;
        break;
    case kMsgShowdownTownGetJinjoStatus:
    {
        auto* const status = static_cast<GetJinjoStatusMessage*>(message);
        status->hasAnswered = 1;
        status->status = self->status;
        break;
    }
    case kMsgShowdownTownSetJinjoStatus:
    {
        const auto* const status = static_cast<const SetJinjoStatusMessage*>(message);
        entityStrategyJinjo_SetStatus(self, status->status, status->isQuiet);
        break;
    }
    default:
        break;
    }
}

// 0x82488630
static void entityStrategyJinjo_OnEnter(Object* object, int32_t state, int32_t old)
{
    JinjoStrategy* const self = Self(object);
    Entity* const entity = self->entity;
    switch (state)
    {
    case kActorStrategyAttackKnockDown:
    case kActorStrategyEvade:
    case kActorStrategyFar:
        PlayAction(entity->mind, "worried");
        break;
    case kActorStrategyExplode:
        ++self->ignoresActionEnd;
        ++self->busyCount;
        ++entity->noCarryCount;
        entity->sphereRadius = 10.0f;
        actorBody_AddInvulnerability(entity->body, 63);
        PlayAction(entity->mind, "home");
        break;
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    default:
        actorStrategy_OnEnter(object, state, old);
        break;
    }
}

// 0x82488710
static void entityStrategyJinjo_OnLeave(Object* object, int32_t old, int32_t)
{
    JinjoStrategy* const self = Self(object);
    switch (old)
    {
    case kActorStrategyExplode:
        --self->ignoresActionEnd;
        --self->busyCount;
        break;
    case kActorStrategyDying:
    case kActorStrategyExitExclusionRegion:
    case kActorStrategyStall:
        --self->busyCount;
        break;
    default:
        break;
    }
}

// 0x82487D50
const ObjectClass* EntityStrategyJinjo_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyJinjo_GetSize, entityStrategyJinjo_Init, ObjectClass_DoNothing, entityStrategyJinjo_HandleMessage,
         nullptr},
        entityStrategyJinjo_Step,
        ObjectClass_DoNothing,
        entityStrategyJinjo_OnEnter,
        entityStrategyJinjo_OnLeave};
    return &objectClass;
}
