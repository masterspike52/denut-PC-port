#include <algorithm>

#include "game/avatar_callouts.h"
#include "game/avatars_showdown_town.h"
#include "game/avatars_showdown_town_util.h"
#include "game/avatars_world_of_sport.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/state_common.h"

using namespace showdown_town;

namespace
{
constexpr int32_t kMsgCheckLockupStatus = 279; // objMsgId_Banjo_ShowdownTown_CheckLockupStatus
constexpr int32_t kMsgFreeJinjo = 281;         // objMsgId_Banjo_ShowdownTown_FreeJinjo
constexpr int32_t kMsgLockupJinjo = 287;       // objMsgId_Banjo_ShowdownTown_LockupJinjo
constexpr int32_t kMsgLockupMinjo = 288;       // objMsgId_Banjo_ShowdownTown_LockupMinjo
constexpr int32_t kMsgSetJinjoStatus = 292;    // objMsgId_Banjo_ShowdownTown_SetJinjoStatus

struct MessageLockupMinjo : WorldMessage // 12 bytes on the Xbox
{
    int32_t isLockedUp; // 0x04, the answer: set once it's locked up
    int32_t isForced;   // 0x08, set to have it whatever the state, without the dialog
};
struct MessageSetJinjoStatus : WorldMessage // 12 bytes on the Xbox
{
    int32_t unk04;  // 0x04
    int32_t status; // 0x08, the status
};

constexpr int32_t kCalloutGateHit = 77;
constexpr float kGateGoesIn = 2.0f;

constexpr int32_t kLockupMinjo = 0;
constexpr int32_t kLockupJinjo = 1;
constexpr int32_t kLockupOpened = 2;
constexpr int32_t kLockupEmpty = 3;
constexpr int32_t kJinjoFreed = 3;
constexpr int32_t kLockupIdBase = 202;
constexpr uint32_t kFlagLockupsOpen = 1758;
constexpr int32_t kCalloutOpen = 248;
constexpr int32_t kSoundOpen = 8;

EntityAvatarLaserGateState& Gate(Entity* entity)
{
    return entity->laserGate;
}

EntityAvatarLockupState& Lockup(Entity* entity)
{
    return entity->lockup;
}

// Shuts the lockup on whoever the state says.
void Shut(Entity* entity, int32_t state)
{
    Lockup(entity).state = state;
    Entity_SetModelValue(entity, 0, 0, false);
    StopSound(entity, kSoundOpen);
}
} // namespace

// 0x823F8A00
void EntityAvatarShowDownTownLaserGate_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarShowDownTownFlagParams);
}

// 0x8223C300
const ObjectClass* EntityAvatarShowDownTownLaserGate_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarShowDownTownLaserGate_GetSize;
        table.init = EntityAvatarShowDownTownLaserGate_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarShowDownTownLaserGate_HandleMessage;
        table.step = EntityAvatarShowDownTownLaserGate_Step;
        table.stepAfterPhysics = avatar_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x82422D48. The jiggy tamperer's too, which keeps its flag in the same place.
int32_t EntityAvatarShowDownTownLaserGate_Init(Object* object, const ObjCreateParams* params)
{
    Gate(AsEntity(object)).goneFlag =
        GameFlagByName(static_cast<const EntityAvatarShowDownTownFlagParams*>(params)->gameFlagName);
    return 1;
}

// 0x82422DB0. Going out, it blinks ever faster, then leaves the world.
void EntityAvatarShowDownTownLaserGate_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarLaserGateState& own = Gate(entity);
    if (own.isGoingOut)
    {
        if (own.goneTimeLeft != 0.0f)
        {
            own.goneTimeLeft = std::max(own.goneTimeLeft - entity->frameTime, 0.0f);
            if (own.goneTimeLeft == 0.0f)
            {
                Entity_RemoveWithChildren(entity, 0);
                return;
            }
        }
        const float x = kGateGoesIn - own.goneTimeLeft * 0.5f;
        const float wave = Math_PolynomialCos(x * x * 40.0f);
        if (wave < 0.5f)
        {
            if (!own.isBlinkedOut)
            {
                Hide(entity);
                own.isBlinkedOut = 1;
            }
        }
        else if (own.isBlinkedOut)
        {
            Unhide(entity);
            own.isBlinkedOut = 0;
        }
    }
    avatar_Step(entity, world);
}

// 0x82422ED0
void EntityAvatarShowDownTownLaserGate_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarLaserGateState& own = Gate(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneBegin:
        Entity_RegisterBoltHead(entity, 1, 1, 0, 0.0f, 0.0f, 0);
        break;
    case kObjMsgScenePrepare:
        if (PlayerHasFlag(own.goneFlag))
            Entity_RemoveWithChildren(entity, 0);
        break;
    case kObjMsgBanjoBoltHeadActivated:
        static_cast<WorldMessageBoltHeadActivated*>(message)->canTurnAgain = 0;
        [[fallthrough]];
    case kMsgBanjoAvatarHitByFire:
        Player_SetFlag(g_session.players[0], 0, own.goneFlag, true);
        Entity_RunCallouts(entity, kCalloutGateHit, nullptr);
        own.isGoingOut = 1;
        own.goneTimeLeft = kGateGoesIn;
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x82422FF8
void EntityAvatarShowDownTownLockup_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarShowDownTownLockupParams);
}

// 0x821F0158
const ObjectClass* EntityAvatarShowDownTownLockup_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarShowDownTownLockup_GetSize;
        table.init = EntityAvatarShowDownTownLockup_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarShowDownTownLockup_HandleMessage;
        table.step = EntityAvatarShowDownTownLockup_Step;
        return table;
    }();
    return &objectClass;
}

// 0x82423010
int32_t EntityAvatarShowDownTownLockup_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarLockupState& own = Lockup(entity);
    own.state = kLockupEmpty;
    own.isBoltHeadActive = 0;
    own.jinjoId = entity->tag - kLockupIdBase;
    own.minjoDialog = static_cast<const EntityAvatarShowDownTownLockupParams*>(params)->minjoDialog;
    if (PlayerHasFlag(kFlagLockupsOpen))
        Entity_SetModelValue(entity, 0, 1, false);
    return 1;
}

// 0x82423088. Its bolt head only works while it has a jinjo.
void EntityAvatarShowDownTownLockup_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarLockupState& own = Lockup(entity);
    if (!own.isBoltHeadActive)
    {
        if (own.state == kLockupJinjo)
        {
            Entity_SetBoltHeadActive(entity, 1);
            own.isBoltHeadActive = 1;
        }
    }
    else if (own.state != kLockupJinjo)
    {
        Entity_SetBoltHeadActive(entity, 0);
        own.isBoltHeadActive = 0;
    }
    if ((own.state == kLockupEmpty || own.state == kLockupOpened) && PlayerHasFlag(kFlagLockupsOpen) &&
        !AudioEmitter_IsPlaying(&entity->soundSlots[kSoundOpen].handle))
        Entity_RunCallouts(entity, kCalloutOpen, nullptr);
    avatar_Step(entity, world);
}

// 0x82423170
void EntityAvatarShowDownTownLockup_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarLockupState& own = Lockup(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneBegin:
        Entity_RegisterBoltHead(entity, own.state == kLockupJinjo, 1, 0, 0.0f, 0.0f, 0);
        own.isBoltHeadActive = own.state == kLockupJinjo;
        break;
    case kObjMsgBanjoBoltHeadActivated:
        if (own.state == kLockupJinjo)
            own.wasBoltHeadTurned = 1;
        break;
    case kObjMsgBanjoBoltHeadRelease:
        if (own.wasBoltHeadTurned)
            EntityAvatarShowDownTownLockup_FreeJinjo(entity);
        break;
    case kMsgCheckLockupStatus:
        static_cast<WorldMessageValue*>(message)->answer = own.state == kLockupEmpty;
        break;
    case kMsgFreeJinjo:
        if (own.state != kLockupMinjo)
            own.state = kLockupEmpty;
        break;
    case kMsgLockupJinjo:
        if (own.state == (static_cast<const WorldMessageValue*>(message)->answer ? kLockupEmpty : kLockupOpened))
            Shut(entity, kLockupJinjo);
        break;
    case kMsgLockupMinjo:
    {
        auto* const minjo = static_cast<MessageLockupMinjo*>(message);
        if (own.state != kLockupEmpty && !minjo->isForced)
            break;
        minjo->isLockedUp = 1;
        Shut(entity, kLockupMinjo);
        if (!minjo->isForced && own.minjoDialog)
            WorldScriptRequests_RequestScript(&entity->world->scriptRequests, &own.minjoDialog, 1);
        break;
    }
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x82423368
void EntityAvatarShowDownTownLockup_FreeJinjo(Entity* entity)
{
    EntityAvatarLockupState& own = Lockup(entity);
    if (own.state != kLockupJinjo)
        return;
    MessageSetJinjoStatus message{};
    WorldMessage_Init(&message, kMsgSetJinjoStatus);
    message.status = kJinjoFreed;
    const InlineArray& listeners = entity->world->actorArray;
    auto* const end = InlineArray_End<WorldActorEntry>(listeners);
    for (auto* entry = InlineArray_Begin<WorldActorEntry>(listeners); entry < end; ++entry)
    {
        if (entry->type == own.jinjoId)
            entry->actor->HandleMessage(&message);
    }
    own.state = kLockupOpened;
    Entity_SetModelValue(entity, 0, 1, false);
    Entity_RunCallouts(entity, kCalloutOpen, nullptr);
}
