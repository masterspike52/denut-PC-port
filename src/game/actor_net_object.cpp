#include "game/actor_net_object.h"

#include <algorithm>
#include <iterator>
#include <new>

#include "core/caff.h"
#include "core/memory.h"
#include "core/system_clock.h"
#include "game/actor.h"
#include "game/actor_parts.h"
#include "game/actor_strategy.h"
#include "game/entity.h"
#include "game/entity_sight.h"
#include "game/entity_states.h"
#include "game/entity_strategy.h"
#include "game/net_actor_fields.h"
#include "game/net_vectors.h"
#include "game/network_enum.h"
#include "game/objects.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/state_common.h"
#include "game/ui.h"
#include "game/worlds.h"

namespace
{
constexpr uint16_t kActorObjectClass = 4;
constexpr uint16_t kBanjoActorObjectClass = 8;
constexpr int32_t kUnloading = 2; // a world's state
// The states an actor is in from getting in a vehicle to getting out of it, and the one before them.
constexpr int32_t kStateBeforeDriving = 34;
constexpr int32_t kFirstDrivingState = 35;
constexpr int32_t kLastDrivingState = 38;

struct CoopUsesBuggyMessage : WorldMessage // objMsgId_Banjo_Actor_Gruntbot_CoopUsesBuggy, 8 bytes on the Xbox
{
    uint8_t usesBuggy; // 0x04, set by a gruntbot that brings its own
};

ActorNetFields* ActorFields(const MultiplayerObject* net)
{
    return static_cast<ActorNetFields*>(net->fields);
}

BanjoactorNetFields* BanjoFields(const MultiplayerObject* net)
{
    return static_cast<BanjoactorNetFields*>(net->fields);
}

// The counted object its state field holds, or null.
ActorNetObjVDTStateDefault* StateValue(const MultiplayerObject* net)
{
    const auto address = static_cast<uint32_t>(ActorFields(net)->state.vf14());
    return reinterpret_cast<ActorNetObjVDTStateDefault*>(Caff_Pointer(address));
}

bool IsSet(NetField& field)
{
    return static_cast<uint8_t>(field.vf14()) != 0;
}

bool IsDriving(int32_t state)
{
    return state >= kFirstDrivingState && state <= kLastDrivingState;
}

void Send(Object* object, void* message)
{
    object->objectClass->handleMessage(object, message);
}

// The world in the slot its "SceneID" field names.
GameWorld* FieldWorld(const MultiplayerObject* net)
{
    const auto value = static_cast<uint8_t>(ActorFields(net)->sceneId.vf14());
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (slot.sceneId == value)
            return slot.world;
    }
    return nullptr;
}

AssetId FieldAsset(const MultiplayerObject* net)
{
    return g_networkEnumAssets.at(static_cast<uint32_t>(ActorFields(net)->assetHash.vf14()));
}

uint8_t AskUsesBuggy(Entity_AC0* strategy)
{
    CoopUsesBuggyMessage message{};
    WorldMessage_Init(&message, kMsgBanjoActorGruntbotCoopUsesBuggy);
    Send(strategy, &message);
    return message.usesBuggy;
}
} // namespace

ActorNetObj::ActorNetObj(MultiplayerSession* party, uint16_t classId) : AvatarNetObj(party, classId)
{
    pendingState = nullptr;
    stateDueTime = SystemClock_GetInstance()->GetMilliseconds();
}

ActorNetObj::ActorNetObj(const RemoteObjectParams* params) : AvatarNetObj(params)
{
    pendingState = nullptr;
    stateDueTime = SystemClock_GetInstance()->GetMilliseconds();
}

ActorNetObj::~ActorNetObj() = default;

// 0x8227EA90
// 0x8227F410, from the 0x68 sub-object
void ActorNetObj::vf0(int32_t flags)
{
    this->~ActorNetObj();
    if (flags & 1)
        Mem_Free(this);
}

// 0x826B9BC8
bool ActorNetObj::vf5()
{
    return false;
}

// 0x823F31A0, shared
MultiplayerObject_vf8 ActorNetObj::vf8()
{
    return AvatarNetObj::vf8();
}

// 0x826B6860
uint16_t ActorNetObj::vf14()
{
    return kActorObjectClass;
}

// 0x8227EAF8
bool ActorNetObj::vf17()
{
    if (!g_canMakeNetEntities)
        return false;
    const AssetId id = FieldAsset(this);
    ObjCreateParams* const params = Asset_AllocCopy(&id);
    Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, this);
    Mem_Free(params);
    return true;
}

// 0x8227EBC8. The Xbox returns whatever its last call left.
bool ActorNetObj::vf19()
{
    constexpr int32_t kTruePlayer = 1;
    AvatarNetObj::vf19();
    ActorNetFields* const fields = ActorFields(this);
    MultiplayerObject* const watcher = this;
    fields->state.watcher = watcher;
    fields->isEnabled.watcher = watcher;
    Entity* const entity = GetEntity();
    if (NetObj_IsLocal(this))
    {
        if (entity->body && entity->body->state)
            ActorNetObj_util(this, entity->body->state);
        NetField_SetBool(&fields->isTruePlayer, Common_util_82206CB0(entity) == kTruePlayer);
        NetField_SetBool(&fields->isEnabled, false);
        return true;
    }
    if (fields->state.vf14())
        FnTable82116960_util(this, &fields->state, false);
    if (!IsSet(fields->isEnabled))
        entity->isEnabled = 0;
    return true;
}

// 0x8227F158
bool ActorNetObj::vf26()
{
    Entity* const entity = GetEntity();
    return entity && actor_util_8227F170(this, entity);
}

// 0x8227F400
void ActorNetObj::vf33(const Vec4& position)
{
    GetEntity()->wantedPosition = position;
}

// 0x826B9BC8
int32_t ActorNetObj::vf34()
{
    return 0;
}

// 0x8227F080
bool ActorNetObj::vf35()
{
    return IsSet(ActorFields(this)->isTruePlayer);
}

// 0x8227F0C0
ActorNetObjVDTStateDefault* ActorNetObj::vf36(int32_t)
{
    WorldMessageStateNetSync message{};
    WorldMessage_Init(&message, kObjMsgActorStateCreateNetSyncData);
    Object* const state = GetEntity()->body->stateObject;
    if (!state)
        return ActorNetObjVDTStateDefault_Create();
    Send(state, &message);
    return message.syncData;
}

// 0x826B9BD0
bool ActorNetObj::vf37(int32_t)
{
    return true;
}

// 0x826B9BD0
bool ActorNetObj::vf38()
{
    return true;
}

MultiplayerObject* ActorNetObj_New(MultiplayerSession* party)
{
    void* const block = Mem_Alloc(sizeof(ActorNetObj));
    return block ? new (block) ActorNetObj(party, kActorObjectClass) : nullptr;
}

// 0x8227ED48. A new state waits out stateDueTime; after it, only one its actor isn't in is taken.
void actor_Slot5_helper_8227ED48(MultiplayerObject* object)
{
    auto* const net = static_cast<ActorNetObj*>(object);
    Entity* const entity = net->GetEntity();
    if (!entity)
        return;
    ActorNetFields* const fields = ActorFields(net);
    if (NetObj_IsLocal(net))
    {
        auto* const waiting = static_cast<ActorNetObjVDTStateDefault*>(net->pendingState);
        if (waiting && waiting->vf5(entity))
        {
            NetField_SetRefPtr(&fields->state, waiting);
            net->pendingState = nullptr;
        }
        return;
    }
    if (net->nextState)
    {
        Common_util_822495A8(entity->body, net->nextState);
        net->nextState = 0;
        return;
    }
    const ActorNetObjVDTStateDefault* const value = StateValue(net);
    if (!value)
        return;
    const bool due = net->hasNewState ? SystemClock_GetInstance()->GetMilliseconds() >= net->stateDueTime
                                 : value->stateId != entity->body->state;
    if (net->vf38() && due && entity->world && !entity->removalLink.prev)
    {
        actor_util_8227F170(net, entity);
        net->hasNewState = 0;
    }
}

// 0x8227F170
bool actor_util_8227F170(ActorNetObj* net, Entity* entity)
{
    if (!net->vf37(net->appliedState))
        return false;
    ActorNetObjVDTStateDefault* const value = StateValue(net);
    if (!value)
        return false; // its first state hasn't come yet
    const int32_t state = value->stateId;
    g_canPumpNetwork = 0;
    const bool taken = value->vf6(entity);
    if (taken)
        net->appliedState = state;
    g_canPumpNetwork = 1;
    return taken;
}

// 0x823D17A8
BanjoactorNetObj::BanjoactorNetObj(MultiplayerSession* party) : ActorNetObj(party, kBanjoActorObjectClass)
{
    player = nullptr;
    std::fill(std::begin(actorFlags), std::end(actorFlags), uint8_t{0});
    isFrozen = 0;
    freeze.playerFreeze = {0.0f, 0.0f};
}

// 0x823D18D0
BanjoactorNetObj::BanjoactorNetObj(const RemoteObjectParams* params) : ActorNetObj(params)
{
    player = nullptr;
    std::fill(std::begin(actorFlags), std::end(actorFlags), uint8_t{0});
    isFrozen = 0;
    freeze.playerFreeze = {0.0f, 0.0f};
}

// 0x823D19A0. The message goes to its fields' world, else the current one.
BanjoactorNetObj::~BanjoactorNetObj()
{
    if (!player)
        return;
    player->entityObject = nullptr;
    WorldMessageObject message{};
    WorldMessage_Init(&message, kObjMsgLivePlayerLeft);
    const UIManager* const manager = UIManager_Get();
    if (!g_isOnline || !manager->isInLobby)
    {
        message.object = Session_FindPlayerByValue(player->playerValue);
        GameWorld* world = FieldWorld(this);
        if (!world && g_currentWorldSlot)
            world = g_currentWorldSlot->world;
        if (world)
            WorldMessages_Post(world, &message);
    }
    player = nullptr;
}

// 0x823D1878
// 0x823D3038, from the 0x68 sub-object
void BanjoactorNetObj::vf0(int32_t flags)
{
    this->~BanjoactorNetObj();
    if (flags & 1)
        Mem_Free(this);
}

// 0x826B9BC8
bool BanjoactorNetObj::vf7()
{
    return false;
}

// 0x823D1E20
MultiplayerObject_vf8 BanjoactorNetObj::vf8()
{
    const MultiplayerObject_vf8 base = ActorNetObj::vf8();
    if (!base.isAllowed)
        return base;
    if (IsSet(BanjoFields(this)->isLiveChallengeParticipant))
        return {0, 20};
    if (actorFlags[3])
        return {0, 21};
    return {1, 0};
}

// 0x823D1EE0. A gruntbot's actor thinks only on the machine that owns it.
void BanjoactorNetObj::vf9(NetMachine* oldOwner)
{
    ActorNetObj::vf9(oldOwner);
    if (IsSet(BanjoFields(this)->isLiveChallengeParticipant))
        return;
    Entity* const entity = GetEntity();
    if (!entity)
        return;
    takenFromRemote = 0;
    GameWorld* const world = entity->world;
    if (!world)
        return;
    if (NetObj_IsLocal(this) && !oldOwner->vf4())
    {
        takenFromRemote = 1;
    }
    else if (!NetObj_IsLocal(this) && oldOwner->vf4())
    {
        if (entity->strategy)
            actorStrategy_SetState(entity->strategy, kActorStrategyNull);
        banjoactor_util_8227D720(entity, nullptr, world);
        banjoactor_util_8227D5F0(entity, nullptr);
    }
}

// 0x82A6AA10
uint16_t BanjoactorNetObj::vf14()
{
    return kBanjoActorObjectClass;
}

// 0x823D1FE8
bool BanjoactorNetObj::vf16()
{
    return GetEntity()->world && (!IsSet(BanjoFields(this)->isLiveChallengeParticipant) || player);
}

// 0x823D1AD8. A Live player's actor gets no mind or strategy; a gruntbot's are kept for whoever owns it next.
bool BanjoactorNetObj::vf17()
{
    if (!g_canMakeNetEntities)
        return false;
    const AssetId id = FieldAsset(this);
    auto* const params = static_cast<ActorParams*>(Asset_AllocCopy(&id));
    if (!params)
        return false;
    GameWorld* const world = FieldWorld(this);
    if (!world || world->state == kUnloading)
    {
        Mem_Free(params);
        return false;
    }

    BanjoactorNetFields* const fields = BanjoFields(this);
    Vec4 position{};
    Vec4 rotation{0.0f, 0.0f, 0.0f, 1.0f};
    NetField_ReadPosition(&fields->position, &position.x);
    NetField_ReadRotation(&fields->rotation, &rotation);
    params->worldAddress = Caff_Address(world);
    params->position[0] = position.x;
    params->position[1] = position.y;
    params->position[2] = position.z;
    Common_util_822B9CE8(params, &rotation);
    params->gameRef = static_cast<uint32_t>(fields->gameRef.vf14());
    params->staysAfterGame = static_cast<uint8_t>(fields->isGlobal.vf14());
    const bool live = IsSet(fields->isLiveChallengeParticipant);
    if (live)
    {
        params->strategyAsset = 0;
        params->mindAsset = 0;
    }
    Object* const made = Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, this);
    if (live)
    {
        banjoactor_util_824DA0F8(reinterpret_cast<Entity*>(made));
    }
    else
    {
        mindAsset = params->mindAsset;
        strategyAsset = params->strategyAsset;
        actorFlags[3] = AskUsesBuggy(reinterpret_cast<Entity*>(made)->strategy);
    }
    Mem_Free(params);
    return true;
}

// 0x823D1D60. The Xbox returns whatever its last call left.
bool BanjoactorNetObj::vf19()
{
    ActorNetObj::vf19();
    if (NetObj_IsLocal(this))
    {
        const Entity* const entity = GetEntity();
        const bool live = entity->hasLivePlayer != 0;
        NetField_SetBool(&BanjoFields(this)->isLiveChallengeParticipant, live);
        if (!live)
        {
            if (entity->mind)
                mindAsset = entity->mind->assetId;
            if (entity->strategy)
                strategyAsset = entity->strategy->assetId;
            actorFlags[3] = AskUsesBuggy(entity->strategy);
        }
    }
    player = nullptr;
    return true;
}

// 0x823D2C78
uint32_t BanjoactorNetObj::vf25()
{
    return GetEntity()->ride == nullptr;
}

// 0x826B9BC8
bool BanjoactorNetObj::vf27()
{
    return false;
}

// 0x823D2C90
bool BanjoactorNetObj::vf28()
{
    if (IsSet(BanjoFields(this)->isInGarage))
        return false;
    const Entity* const entity = GetEntity();
    if (!entity)
        return true;
    const int32_t state = entity->body->state;
    return !IsDriving(state) && state != kStateBeforeDriving;
}

// 0x823D2D68
bool BanjoactorNetObj::vf29()
{
    return !IsSet(BanjoFields(this)->isLiveChallengeParticipant);
}

// 0x823D2D68
bool BanjoactorNetObj::vf31()
{
    return !IsSet(BanjoFields(this)->isLiveChallengeParticipant);
}

// 0x823D2C58
int32_t BanjoactorNetObj::vf34()
{
    return player ? player->playerValue : 0;
}

// 0x823D2B30. An actor still in its vehicle has its state leave it first.
bool BanjoactorNetObj::vf37(int32_t state)
{
    if (!IsDriving(state))
        return true;
    const EntityAC8* const body = GetEntity()->body;
    if (!IsDriving(body->state))
        return true;
    if (body->stateObject)
    {
        WorldMessage message{};
        WorldMessage_Init(&message, kMsgActorRemoteStateExit);
        Send(body->stateObject, &message);
    }
    return false;
}

// 0x823D2C08
bool BanjoactorNetObj::vf38()
{
    return !IsSet(BanjoFields(this)->isInGarage);
}
