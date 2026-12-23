#include "game/avatar_net_object.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/bit_stream.h"
#include "core/caff.h"
#include "core/memory.h"
#include "core/system_clock.h"
#include "game/actor_mind.h"
#include "game/actuator.h"
#include "game/avatar_net_fields.h"
#include "game/collision_info.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/game_callback3.h"
#include "game/ingame_scenes.h"
#include "game/level_shapes.h"
#include "game/net_vectors.h"
#include "game/network_enum.h"
#include "game/objects.h"
#include "game/profiles.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/state_attack.h"
#include "game/vehicle_net_object.h"
#include "game/world_effects.h"
#include "game/worlds.h"

namespace
{
constexpr uint16_t kAvatarObjectClass = 3;
constexpr uint8_t kNoWorldSlot = 2; // what an entity in no world sends
constexpr int32_t kUnloading = 2;   // a world's state
constexpr int32_t kLinkUp = 1;      // a link's linkState
constexpr int32_t kNoPlayer = -1;
constexpr Vec4 kIdentityRotation{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation
constexpr Vec4 kOnes{1.0f, 1.0f, 1.0f, 1.0f};
constexpr float kSecondsPerMillisecond = 0.001f; // flt_820FEFEC

// How another machine's entity is moving, as its fields have it.
struct Motion
{
    Vec4 position{};
    Vec4 rotation = kIdentityRotation;
    Vec4 velocity{};
    Vec4 turnRate{};
};

uint64_t Now()
{
    return SystemClock_GetInstance()->GetMilliseconds();
}

AvatarNetFields* FieldsOf(const MultiplayerObject* net)
{
    return static_cast<AvatarNetFields*>(net->fields);
}

void ReadMotion(const MultiplayerObject* net, Motion* motion)
{
    AvatarNetFields* const fields = FieldsOf(net);
    NetField_ReadPosition(&fields->position, &motion->position.x);
    NetField_ReadRotation(&fields->rotation, &motion->rotation);
    NetField_ReadVec3Mag7(&fields->linearVelocity, &motion->velocity.x);
    NetField_ReadVec3Mag6(&fields->angularVelocity, &motion->turnRate.x);
}

void Follow(Entity* entity, const Motion& motion, uint32_t delay)
{
    AvatarNetObj_util(entity, &motion.position, &motion.rotation, &motion.velocity, &motion.turnRate, delay);
    entity->netForceScale = kOnes;
}

bool IsLocal(const Object* object)
{
    return object->netObject ? NetObj_IsLocal(object->netObject) : object->isLocal != 0;
}

void Send(Object* object, void* message)
{
    object->objectClass->handleMessage(object, message);
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec4 Subtract(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

// a + b * scale
Vec4 AddScaled(const Vec4& a, const Vec4& b, float scale)
{
    return Vec4{a.x + b.x * scale, a.y + b.y * scale, a.z + b.z * scale, a.w + b.w * scale};
}

Vec4 ThroughMatrix(const Vec4& point, const Matrix44& matrix)
{
    Vec4 out = AddScaled(matrix.r[3], matrix.r[2], point.z);
    out = AddScaled(out, matrix.r[1], point.y);
    return AddScaled(out, matrix.r[0], point.x);
}

// Inlined in vf9 and vf19: whether another machine's object moves its entity through the actuator, which is put to
// rest when it doesn't.
bool UpdateActuator(AvatarNetObj* net, Entity* entity)
{
    const bool follows = !NetObj_IsLocal(net) && net->vf29();
    entity->followsNet = follows ? 1 : 0;
    if (!follows)
    {
        if (auto* const actuator = static_cast<Actuator*>(entity->actuator))
        {
            actuator->isActive = 0;
            actuator->cancelsGravityWhenOff = 0;
            actuator->name = "Actuator (disabled)";
        }
        entity->netAcceleration = Vec4{};
    }
    return follows;
}
} // namespace

// 0x822B1070
AvatarNetObj::AvatarNetObj(MultiplayerSession* party, uint16_t classId) : ObjNetObj(party, classId)
{
    AvatarNetObj_ResetSyncState(this);
    g_netObjects.insert({key, this});
}

// 0x822B1160
AvatarNetObj::AvatarNetObj(const RemoteObjectParams* params) : ObjNetObj(params)
{
    AvatarNetObj_ResetSyncState(this);
    g_netObjects.insert({key, this});
}

// 0x822B1250
AvatarNetObj::~AvatarNetObj()
{
    g_netObjects.erase(key);
}

// 0x822B1018
// 0x822B7D78, from the 0x68 sub-object
void AvatarNetObj::vf0(int32_t flags)
{
    this->~AvatarNetObj();
    if (flags & 1)
        Mem_Free(this);
}

// 0x826B9BC8
bool AvatarNetObj::vf5()
{
    return false;
}

// 0x822B3FD8
bool AvatarNetObj::vf7()
{
    bool keepsOwner = false;
    bool hidden = false;
    bool vanished = false;
    bool scored = false;
    NetObj_ReadStateBits(this, &keepsOwner, &hidden, &vanished, &scored);
    return !keepsOwner;
}

// 0x822B4028
MultiplayerObject_vf8 AvatarNetObj::vf8()
{
    if (isResetting)
        return {0, 6};
    bool keepsOwner = false;
    bool hidden = false;
    bool vanished = false;
    bool scored = false;
    NetObj_ReadStateBits(this, &keepsOwner, &hidden, &vanished, &scored);
    if (keepsOwner)
        return {0, 7};
    if (const Entity* const entity = GetEntity())
    {
        if (entity->isHeld)
            return {0, 8};
        if (entity->ropeCount)
            return {0, 9};
    }
    return {1, 0};
}

// 0x822B2EB0
void AvatarNetObj::vf9(NetMachine*)
{
    Entity* const entity = GetEntity();
    if (entity)
        entity->isLocal = NetObj_IsLocal(this) ? 1 : 0;
    if (!NetObj_IsLocal(this))
        lostOwnershipTime = Now();
    if (!entity)
        return;
    if (UpdateActuator(this, entity))
    {
        Motion motion;
        ReadMotion(this, &motion);
        Follow(entity, motion, 0);
    }
    isResetting = 0;
    hasSignalledWarp = 0;
    if (!NetObj_IsLocal(this))
        return;
    bool keepsOwner = false;
    bool hidden = false;
    bool vanished = false;
    bool scored = false;
    NetObj_ReadStateBits(this, &keepsOwner, &hidden, &vanished, &scored);
    if (!keepsOwner)
        NetObj_WriteStateBits(this, false, false, false, false);
}

// 0x822B30C0
void AvatarNetObj::vf10(NetPriorityOrigin* origin)
{
    std::fill(std::begin(origin->position), std::end(origin->position), 0.0f);
    NetField_ReadPosition(&Fields()->position, origin->position);
}

// 0x822B3480
MultiplayerObject_vf11 AvatarNetObj::vf11()
{
    constexpr float kFurthest = 22500.0f; // 150 squared
    constexpr float kInverse = 0.000044444445f;
    if (!linkedObject)
        return {0.0f};
    Vec4 position{};
    NetField_ReadPosition(&Fields()->position, &position.x);
    float nearest = kFurthest;
    MultiplayerObjectCursor cursor;
    for (Common_util_822B5100(&cursor); !Common_util_822B5180(&cursor); ++cursor.current)
    {
        MultiplayerObject* const player = cursor.current->second;
        if (!player->vf17())
            continue;
        const auto* const ride = reinterpret_cast<const Entity*>(player->vf18());
        const Vec4 offset = Subtract(ride->position, position);
        nearest = std::min(nearest, Dot3(offset, offset));
    }
    if (nearest >= kFurthest)
        return {100.0f};
    return {nearest * kInverse * 100.0f};
}

// 0x826B9BC8
bool AvatarNetObj::vf12()
{
    return false;
}

// 0x826B6478
uint16_t AvatarNetObj::vf14()
{
    return kAvatarObjectClass;
}

// 0x822B3108. The Xbox doesn't check that it has its entity.
bool AvatarNetObj::vf16()
{
    const Entity* const entity = GetEntity();
    return entity && entity->world;
}

// 0x822B1388
bool AvatarNetObj::vf17()
{
    if (!g_canMakeNetEntities)
        return false;
    AvatarNetFields* const fields = Fields();
    const auto slotValue = static_cast<uint8_t>(fields->sceneId.vf14());
    GameWorld* world = nullptr;
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (slot.sceneId == slotValue)
        {
            world = slot.world;
            break;
        }
    }
    if (!world || world->state == kUnloading)
        return false;

    const AssetId id = g_networkEnumAssets.at(static_cast<uint32_t>(fields->assetHash.vf14()));
    Vec4 position{};
    Vec4 rotation = kIdentityRotation;
    NetField_ReadPosition(&fields->position, &position.x);
    NetField_ReadRotation(&fields->rotation, &rotation);
    Object* const made = AvatarNetObj_vf17_helper(world, &id, this, &position, &rotation, fields->gameRef.vf14(),
                                                   static_cast<uint8_t>(fields->isGlobal.vf14()));
    if (!made)
        return false;
    const int32_t player = fields->creatorPlayerId.vf14();
    if (player != kNoPlayer)
        reinterpret_cast<Entity*>(made)->onlineOwner = Session_FindPlayerByValue(player);
    return true;
}

// 0x822B15B8
intptr_t AvatarNetObj::vf18()
{
    if (Entity* const entity = GetEntity())
        Common_util_82384340(entity, 0);
    return 0;
}

// 0x822B15D0. It needs its entity. The Xbox reads the rotation over whatever was on the stack.
bool AvatarNetObj::vf19()
{
    ObjNetObj::vf19();
    Entity* const entity = GetEntity();
    AvatarNetFields* const fields = Fields();
    if (NetObj_IsLocal(this) && entity->onlineOwner)
    {
        AvatarNetObj_util_8268F8C8(&fields->creatorPlayerId,
                                    static_cast<int32_t>(Session_LookupPlayerValue(entity->onlineOwner)));
    }
    MultiplayerObject* const watcher = this;
    fields->position.watcher = watcher;
    fields->rotation.watcher = watcher;
    fields->linearVelocity.watcher = watcher;
    fields->angularVelocity.watcher = watcher;
    fields->hide.watcher = watcher;
    fields->warpSignal.watcher = watcher;
    fields->rotation.transformWatcher = watcher;
    fields->position.transformWatcher = watcher;
    UpdateActuator(this, entity);

    if (NetObj_IsLocal(this))
    {
        uint8_t slotValue = kNoWorldSlot;
        if (entity->world)
        {
            for (const WorldSlot& slot : g_worldSlots)
            {
                if (slot.world == entity->world)
                {
                    slotValue = static_cast<uint8_t>(slot.sceneId);
                    break;
                }
            }
        }
        NetField_SetByteInRange(&fields->sceneId, slotValue);
        const Vec4 position = entity->position;
        const Vec4 rotation = entity->rotation;
        NetField_WritePosition(&fields->position, &position.x);
        NetField_WriteRotation(&fields->rotation, &rotation);
        NetField_SetUIntInRange(&fields->gameRef, entity->gameRef);
        NetField_SetBool(&fields->isGlobal, !entity->leavingGameRef && entity->gameRef);
    }
    else
    {
        Motion motion;
        ReadMotion(this, &motion);
        Follow(entity, motion, 0);
        NetObj_CacheTransformField(this, &fields->position, true);
        NetObj_CacheTransformField(this, &fields->rotation, true);
        velocity = motion.velocity;
        easedRotation = previousRotation;
        easedPosition = previousPosition;
    }
    NetField_ReadPosition(&fields->position, &netPosition.x);
    NetField_ReadRotation(&fields->rotation, &netRotation);
    return true;
}

void AvatarNetObj::vf20()
{
    AvatarNetObj_vf20(this);
}

// 0x824E3AD0. It gives back whatever was there on the Xbox.
int32_t AvatarNetObj::vf24()
{
    return 0;
}

// 0x826B9BD0
uint32_t AvatarNetObj::vf25()
{
    return 1;
}

// 0x824E3AD0
bool AvatarNetObj::vf26()
{
    return false;
}

// 0x824E3AD0
void AvatarNetObj::vf24(Profile*) {}

// 0x826B9BD0
bool AvatarNetObj::vf27()
{
    return true;
}

// 0x826B9BD0
bool AvatarNetObj::vf28()
{
    return true;
}

// 0x826B9BD0
bool AvatarNetObj::vf29()
{
    return true;
}

// 0x826B9BC8
bool AvatarNetObj::vf30()
{
    return false;
}

// 0x826B9BC8
bool AvatarNetObj::vf31()
{
    return false;
}

// 0x826B9BC8
bool AvatarNetObj::vf32()
{
    return false;
}

// 0x822B4100
void AvatarNetObj::vf33(const Vec4& position)
{
    Entity* const entity = GetEntity();
    entity->translation = Common_util_82217A50(entity) ? ThroughMatrix(position, entity->attachment->inverseParentFrame) : position;
    entity->hasTransform = 0;
    entity->wantedPosition = entity->translation;
    Common_util_82217AC8(entity);
}

AvatarNetFields* AvatarNetObj::Fields() const
{
    return FieldsOf(this);
}

// 0x822B3120
bool AvatarNetObj_vf20(AvatarNetObj* net)
{
    bool all = true;
    for (const auto& [key, machine] : net->party->links)
        all = all && machine->linkState == kLinkUp && static_cast<uint8_t>(net->Fields()->createdCorrectly.vf13(machine));
    return all;
}

bool AvatarNetObj_vf21(AvatarNetObj* net)
{
    const auto* const vehicle = dynamic_cast<const VehicleNetObj*>(net);
    return !vehicle || VehicleNetObj_vf21(vehicle);
}

// 0x822B0F28
AvatarNetObj* AvatarNetObj_NewType3(MultiplayerSession* party)
{
    void* const block = Mem_Alloc(sizeof(AvatarNetObj));
    return block ? new (block) AvatarNetObj(party, kAvatarObjectClass) : nullptr;
}

// 0x822B2108. The positions waiting in samples stay.
void AvatarNetObj_ResetSyncState(AvatarNetObj* net)
{
    net->netPosition = Vec4{};
    net->netRotation = kIdentityRotation;
    net->easedPosition = Vec4{};
    net->easedRotation = kIdentityRotation;
    net->previousPosition = Vec4{};
    net->previousRotation = kIdentityRotation;
    net->velocity = Vec4{};
    net->lostOwnershipTime = 0;
    net->isResetting = 0;
    net->hasSignalledWarp = 0;
    net->warpHoldEndTime = 0;
    net->lastTouchTime = 0;
    net->lastLocalTouchTime = 0;
    net->wakesBody = 0;
    net->transformChanged = 0;
    net->positionChanged = 0;
    net->positionChangedBefore = 0;
    const uint64_t now = Now();
    net->lastEaseTime = now;
    net->lastSampleTime = now;
    net->averageUpdateInterval = 0;
    net->updateIntervals.clear();
    net->isEasing = 0;
    net->easingStarted = 1;
}

void NetObj_Vf24(MultiplayerObject* object, Profile* player)
{
    if (auto* const net = dynamic_cast<AvatarNetObj*>(object))
        net->vf24(player);
    else
        object->vf24();
}

// 0x822B1A20
void actor_util_helper_822B1A20(MultiplayerObject* object)
{
    constexpr int32_t kTurnRateBits = 22;
    constexpr uint32_t kTurnRateBytes = 3;
    auto* const net = static_cast<AvatarNetObj*>(object);
    AvatarNetFields* const fields = net->Fields();
    if (net->linkedObject)
    {
        if (NetObj_IsLocal(net))
            NetField_SetUIntInRange(&fields->flags, net->linkedObject->typeBits);
        else
            net->linkedObject->typeBits = static_cast<uint32_t>(fields->flags.vf14());
    }
    actor_util_822B1EB8(net);
    Entity* const entity = net->GetEntity();
    if (!entity)
        return;

    if (NetObj_IsLocal(net))
    {
        const Vec4 position = entity->position;
        const Vec4 rotation = entity->rotation;
        if (!net->isResetting && net->vf27())
        {
            NetField_WritePosition(&fields->position, &position.x);
            NetField_WriteRotation(&fields->rotation, &rotation);
            const Vec4 velocity = entity->velocity;
            const Vec4 turnRate = entity->angularVelocity;
            NetField_WriteVec3Mag7(&fields->linearVelocity, &velocity.x);
            const uint32_t packed = NetVec3Mag6_Pack(&turnRate.x);
            uint8_t bytes[kTurnRateBytes];
            fields->angularVelocity.vf15(bytes);
            BitStream stream{0, 0, bytes, kTurnRateBytes, bytes, kTurnRateBytes};
            BitStream_WriteBits(&stream, packed, kTurnRateBits);
            NetField_SetBytes3(&fields->angularVelocity, bytes);
        }
        if (!net->isResetting || !Common_util_82679718(&fields->hide))
            return;
        if (!net->hasSignalledWarp)
        {
            // The next warp signal, back to the first past the greatest.
            const uint32_t count = fields->warpSignal.desc->maxWord + 1;
            uint32_t signal = static_cast<uint32_t>(fields->warpSignal.vf14()) + 1;
            if (signal >= count)
                signal -= count;
            NetField_SetUIntInRange(&fields->warpSignal, signal);
            net->hasSignalledWarp = 1;
        }
        if (!Common_util_82679718(&fields->warpSignal))
            return;
        NetObj_WriteStateBits(net, false, false, false, false);
        net->isResetting = 0;
        return;
    }

    const uint64_t now = Now();
    NetField_SetBool(&fields->createdCorrectly, entity->world && AvatarNetObj_vf21(net));
    Motion motion;
    if (now < net->warpHoldEndTime)
    {
        motion.position = net->netPosition;
        motion.rotation = net->netRotation;
    }
    else
    {
        ReadMotion(net, &motion);
    }
    if (!net->vf28())
    {
        net->easingStarted = 0;
    }
    else if (!entity->followsNet)
    {
        actor_util_helper_822B2420(net);
    }
    else if (net->transformChanged)
    {
        const uint64_t elapsed = now - net->lostOwnershipTime;
        Follow(entity, motion, elapsed <= 1 ? static_cast<uint32_t>(1 - elapsed) : 0);
        net->positionChanged = 0;
    }
    net->transformChanged = 0;
}

// 0x822B1EB8
void actor_util_822B1EB8(AvatarNetObj* net)
{
    const CollisionInfo& info = net->GetEntity()->collisionInfo;
    const uint64_t now = Now();
    const auto* contact = InlineArray_Begin<CollisionContact>(info.contacts);
    for (const auto* record = InlineArray_Begin<CollisionContactRecord>(info.records);
         record < InlineArray_End<CollisionContactRecord>(info.records); ++record, ++contact)
    {
        if (!(record->flags & 1) && contact->body)
        {
            net->lastTouchTime = now;
            break;
        }
    }
    actor_util_helper_822B3608(net);
    if (net->vf31())
        actor_util_helper_822B1F88(net);
}

// 0x822B1F88
void actor_util_helper_822B1F88(AvatarNetObj* net)
{
    Entity* const entity = net->GetEntity();
    const auto* contact = InlineArray_Begin<CollisionContact>(entity->collisionInfo.contacts);
    const auto* const end = InlineArray_End<CollisionContact>(entity->collisionInfo.contacts);
    for (; contact < end; ++contact)
    {
        auto* const other = static_cast<Object*>(contact->otherEntity);
        if (other->netObject && NetObj_IsLocal(other->netObject))
            net->lastLocalTouchTime = Now();
        if (NetObj_IsLocal(net))
        {
            WorldMessageControllingPlayer message{};
            WorldMessage_Init(&message, kObjMsgAvatarMultiPlayerGetControllingPlayerID);
            message.wasAnswered = 0;
            message.player = nullptr;
            Send(other, &message);
            if (message.wasAnswered)
                net->vf24(message.player);
        }
        if (other->netObject && !NetObj_IsLocal(net) && IsLocal(other) && other->netObject->vf12() && entity->netObject)
            Common_util_8267F188(entity->netObject);
    }
}

// 0x822B2420
void actor_util_helper_822B2420(AvatarNetObj* net)
{
    constexpr float kWarpDistance = 10.0f;
    constexpr uint64_t kLeastInterval = 66; // 66.666664 made an integer
    constexpr size_t kMostIntervals = 10;
    constexpr float kIntervalSlack = 1.2f;
    constexpr uint32_t kLongestWait = 120;
    constexpr uint32_t kWindow = 300;
    constexpr uint32_t kTouchedTime = 2000;

    Entity* const entity = net->GetEntity();
    AvatarNetFields* const fields = net->Fields();
    Vec4 position{};
    Vec4 rotation; // the Xbox reads it over whatever was on the stack
    NetField_ReadPosition(&fields->position, &position.x);
    NetField_ReadRotation(&fields->rotation, &rotation);
    const uint64_t now = Now();
    if (!net->easingStarted)
    {
        if (!net->transformChanged || !net->positionChanged)
            return;
        net->easedPosition = position;
        net->samples.clear();
        net->lastSampleTime = now;
        net->isEasing = 0;
    }
    net->easingStarted = 1;
    uint64_t interval = now - net->lastSampleTime;

    const Vec4 offset = Subtract(net->easedPosition, position);
    if (std::sqrt(Dot3(offset, offset)) > kWarpDistance && net->vf25() &&
        EntityAvatarTerroriumMudMonster_util_822B2CC0(net, net->linkedObject, &position, &rotation))
    {
        net->easedPosition = position;
        net->lastEaseTime = now;
        net->vf26();
        net->samples.clear();
        net->lastSampleTime = now;
        net->isEasing = 0;
        return;
    }

    if (net->transformChanged)
    {
        interval = std::max(interval, kLeastInterval);
        if (net->positionChanged && net->positionChangedBefore)
        {
            net->updateIntervals.push_back(interval);
            if (net->updateIntervals.size() > kMostIntervals)
                net->updateIntervals.pop_front();
            uint64_t sum = 0;
            for (const uint64_t each : net->updateIntervals)
                sum += each;
            net->averageUpdateInterval = static_cast<uint32_t>(sum / net->updateIntervals.size());
        }
        else if (net->updateIntervals.empty())
        {
            net->averageUpdateInterval = static_cast<uint32_t>(interval);
        }
        net->positionChangedBefore = net->positionChanged;
        net->positionChanged = 0;
        net->samples.push_back({position, rotation, now, interval});
        if (net->vf32())
        {
            NetField_ReadVec3Mag7(&fields->linearVelocity, &net->velocity.x);
        }
        else
        {
            const float seconds = static_cast<float>(net->averageUpdateInterval) * kSecondsPerMillisecond;
            net->velocity = AddScaled(Vec4{}, Subtract(position, net->previousPosition), 1.0f / seconds);
        }
        net->lastSampleTime = now;
    }
    else
    {
        const auto slack = static_cast<uint32_t>(static_cast<float>(net->averageUpdateInterval) * kIntervalSlack);
        if (now > net->lastSampleTime + std::min(slack, kLongestWait))
        {
            // Nothing new in time: guess where it is by now.
            const float seconds = static_cast<float>(interval) * kSecondsPerMillisecond;
            const Vec4 from = net->vf30() && !net->samples.empty() ? net->samples.back().position : position;
            net->samples.push_back({AddScaled(from, net->velocity, seconds), rotation, now, interval});
            net->lastSampleTime = now;
        }
    }

    if (net->isEasing == 0)
    {
        if (!net->samples.empty())
            net->isEasing = 1;
    }
    else if (net->isEasing == 1 && net->samples.empty())
    {
        net->isEasing = 0;
    }

    if (net->isEasing == 1)
    {
        // The average of the window's positions, each weighted by how long it held.
        while (!net->samples.empty() && net->samples.front().time < now - kWindow)
            net->samples.pop_front();
        if (!net->samples.empty())
            net->easedPosition = Vec4{};
        uint32_t left = kWindow;
        for (size_t i = 0; i < net->samples.size() && left; ++i)
        {
            const AvatarNetSample& sample = net->samples[i];
            uint32_t held = std::min(static_cast<uint32_t>(sample.time - (now - left)), left);
            if (i + 1 == net->samples.size())
                held = left;
            left -= held;
            net->easedPosition = AddScaled(net->easedPosition, sample.position, static_cast<float>(held) / static_cast<float>(kWindow));
            net->easedRotation = sample.rotation;
        }
    }

    if (static_cast<uint32_t>(now - net->lastTouchTime) < kTouchedTime)
    {
        net->easedPosition = entity->position;
        net->easedRotation = entity->rotation;
    }
    else
    {
        net->vf33(net->easedPosition);
        entity->hasTransform = 0;
        entity->rotation = Quat_Normalize(net->easedRotation);
        entity->wantedRotation = entity->rotation;
        Common_util_82217AC8(entity);
    }
    net->lastEaseTime = now;
}

// 0x822B3608
void actor_util_helper_822B3608(AvatarNetObj* net)
{
    constexpr uint32_t kSettled = 5000; // milliseconds since it was made
    constexpr uint32_t kUntouched = 500;
    constexpr float kReach = 10.0f;
    const Entity* const entity = net->GetEntity();
    const PartyNetObjects* const objects = net->party->netObjects;
    const uint64_t now = Now();
    const auto age = static_cast<uint32_t>(now - net->createTime);
    const auto touched = static_cast<uint32_t>(now - net->lastLocalTouchTime);
    const bool free = net->vf8().isAllowed != 0;
    if (!NetObj_IsLocal(net) || !free || net->vf12() || !objects->classes.at(net->vf14()).handsOverObjects)
        return;
    if (age <= kSettled || touched <= kUntouched)
        return;

    const Vec4 position = entity->position;
    const Vec4 velocity = entity->velocity;
    int32_t count = 0;
    NetMachine* owner = nullptr;
    for (const auto& [key, other] : g_netObjects)
    {
        if (!other->vf12() || NetObj_IsLocal(other))
            continue;
        Vec4 otherPosition{};
        Vec4 otherVelocity{};
        NetField_ReadPosition(&FieldsOf(other)->position, &otherPosition.x);
        NetField_ReadVec3Mag7(&FieldsOf(other)->linearVelocity, &otherVelocity.x);
        const Vec4 relative = Subtract(otherVelocity, velocity);
        // When within the next second they're nearest.
        float time = 0.0f;
        if (relative.x != 0.0f || relative.y != 0.0f || relative.z != 0.0f)
            time = Dot3(relative, Subtract(position, otherPosition)) / Dot3(relative, relative);
        time = std::clamp(time, 0.0f, 1.0f);
        const Vec4 apart =
            Subtract(AddScaled(position, velocity, time), AddScaled(otherPosition, otherVelocity, time));
        if (std::sqrt(Dot3(apart, apart)) < kReach)
        {
            ++count;
            owner = other->fields->owner;
        }
    }
    if (count == 1)
        Common_util_8267F340(net, owner, false);
}

// 0x822B22F8. Bit widths from unk_82110BCC, one each.
void NetObj_ReadStateBits(MultiplayerObject* net, bool* keepsOwner, bool* hidden, bool* vanished, bool* scored)
{
    uint8_t bytes[1];
    FieldsOf(net)->hide.vf15(bytes);
    BitStream stream{0, 0, bytes, 1, bytes, 1};
    bool values[4];
    for (bool& value : values)
        value = BitStream_ReadBitsOrZero(&stream, 1) != 0;
    *hidden = values[0];
    *vanished = values[1];
    *keepsOwner = values[2];
    *scored = values[3];
}

// 0x822B2CC0. An actuator starts over from the net object's own netPosition.
bool EntityAvatarTerroriumMudMonster_util_822B2CC0(MultiplayerObject* object, Object* linked, const Vec4* position,
                                                   const Vec4* rotation)
{
    auto* const net = static_cast<AvatarNetObj*>(object);
    auto* const entity = reinterpret_cast<Entity*>(linked);
    if (entity->removalLink.prev)
        return false;
    float angles[3];
    if (rotation)
        QuaternionToAngles(*rotation, angles);
    Common_util_821D23E0(entity, position, rotation ? angles : nullptr, 0, 0);
    if (entity->followsNet)
    {
        Motion motion;
        motion.position = net->netPosition;
        motion.rotation = net->netRotation;
        Follow(entity, motion, 0);
    }
    net->wakesBody = 1;
    return true;
}

// 0x822B3230
void NetObj_OnBaseFieldChanged(MultiplayerObject* object, NetField* field, bool setLocally)
{
    auto* const net = static_cast<AvatarNetObj*>(object);
    if (field == &net->Fields()->position)
    {
        if (!setLocally)
            net->positionChanged = 1;
        return;
    }
    if (field != &net->Fields()->hide)
        return;
    bool unused = false;
    bool hidden = false;
    bool vanished = false;
    bool scored = false;
    NetObj_ReadStateBits(net, &unused, &hidden, &vanished, &scored);
    Entity* const entity = net->GetEntity();
    if (!entity)
        return;
    if (vanished)
        new EntityBreakUpEffect(entity->world, entity, 0, 1, nullptr, nullptr, nullptr, nullptr);
    avatar_ApplyNetHiddenState(entity, hidden);
    if (!scored)
        return;
    WorldMessageScoreContribution message{};
    WorldMessage_Init(&message, kObjMsgObjectGetScoreContribution);
    Send(net->linkedObject, &message);
    SharedVf3_util_helper_82553B78(message.points, entity->position);
}

// 0x822B3408
void NetObj_CacheTransformField(MultiplayerObject* object, NetField* field, bool before)
{
    auto* const net = static_cast<AvatarNetObj*>(object);
    if (before)
    {
        if (field == &net->Fields()->position)
        {
            net->previousPosition = Vec4{};
            NetField_ReadPosition(field, &net->previousPosition.x);
        }
        else if (field == &net->Fields()->rotation)
        {
            NetField_ReadRotation(field, &net->previousRotation);
        }
    }
    net->transformChanged = 1;
}

// 0x822B3370
void avatar_ApplyNetHiddenState(Entity* entity, bool hidden)
{
    if (hidden)
    {
        if (!entity->collidesCount)
            entity->collidesCount = 1;
        if (entity->keyframedCount)
            --entity->keyframedCount;
        Common_util_823A5D18(entity);
        Common_util_823A5D68(entity, true);
        return;
    }
    Common_util_823A5E00(entity);
    Common_util_823A5E70(entity, entity->savedQueryMask);
    Common_util_822BA900(entity, 1.0f, 0);
}

// 0x8229FA68. The Xbox traps when the owner has no link in the figures; the port takes its latency as none then.
void AvatarNetObj_util(Entity* entity, const Vec4* position, const Vec4* rotation, const Vec4* velocity,
                        const Vec4* turnRate, uint32_t delay)
{
    constexpr size_t kMostTimes = 10;
    constexpr uint64_t kLongest = 500; // past it an update was missed, and counts as 100
    constexpr uint64_t kMissed = 100;
    constexpr uint64_t kShortest = 50;
    constexpr uint64_t kShortestPeriod = 200;
    constexpr float kPositionLead = 0.65f; // flt_82D9F970
    constexpr float kRotationLead = 0.65f; // flt_82D9F974
    if (!entity->followsNet || IsLocal(reinterpret_cast<const Object*>(entity)))
        return;

    std::deque<uint64_t>& times = *entity->netTransformTimes;
    times.push_front(Now());
    if (times.size() > kMostTimes)
        times.pop_back();
    uint64_t average = kShortest;
    if (times.size() > 1)
    {
        uint64_t sum = 0;
        for (size_t i = 0; i + 1 < times.size(); ++i)
        {
            const uint64_t between = times[i] - times[i + 1];
            sum += between > kLongest ? kMissed : between;
        }
        average = std::clamp(sum / (times.size() - 1), kShortest, kLongest);
    }

    const float period = static_cast<float>(delay) * kSecondsPerMillisecond +
                         static_cast<float>(std::max(average, kShortestPeriod)) * kSecondsPerMillisecond;
    entity->netLinearPeriod = period;
    entity->netAngularPeriod = period;
    entity->netAcceleration = AddScaled(Vec4{}, Subtract(*velocity, entity->netVelocity), 1.0f / static_cast<float>(average));
    entity->netPosition = *position;
    entity->netRotation = *rotation;
    entity->netVelocity = *velocity;
    entity->netAngularVelocity = *turnRate;

    if (const MultiplayerObject* const net = entity->netObject)
    {
        // Moved on by half the owner's latency and an update.
        const auto& links = WorldHook4_util()->links;
        const auto link = links.find(static_cast<uint32_t>(net->fields->owner->peerId));
        const float latency = link != links.end() ? link->second.latency : 0.0f;
        const uint64_t ahead = static_cast<uint64_t>(static_cast<int64_t>(latency * 0.5f)) + average + 16;
        const float seconds = static_cast<float>(ahead) * kSecondsPerMillisecond;
        const float height = entity->netPosition.y;
        entity->netPosition = AddScaled(entity->netPosition, entity->netVelocity, seconds * kPositionLead);
        entity->netPosition.y = height * 0.7f + entity->netPosition.y * 0.3f;

        const float speed = std::sqrt(Dot3(entity->netAngularVelocity, entity->netAngularVelocity));
        const float angle = seconds * kRotationLead * speed * 0.5f * 0.5f;
        float sine;
        float cosine;
        Math_SinCos(angle, &sine, &cosine);
        const Vec4 axis = Vec3_Normalize(entity->netAngularVelocity);
        const Vec4 turn{axis.x * sine, axis.y * sine, axis.z * sine, cosine};
        entity->netRotation = Quat_Normalize(Quat_Multiply(entity->netRotation, turn));
    }
    entity->netTargetIsNew = 1;
    entity->netHasSpeeds = 1;
    entity->chasesNetTarget = 1;
    entity->netUpdateTime = static_cast<int64_t>(Now());
    entity->hasNetTransform = 1;
}

// 0x82384148
Object* AvatarNetObj_vf17_helper(GameWorld* world, const AssetId* id, MultiplayerObject* net,
                                  const Vec4* position, const Vec4* rotation, int32_t gameRef, int32_t isGlobal)
{
    auto* const params = static_cast<AvatarParams*>(Asset_AllocCopy(id));
    if (!params)
        return nullptr;
    Vector3_Store(params->position, position ? *position : Vec4{});
    Common_util_822B9CE8(params, rotation ? rotation : &kIdentityRotation);
    params->worldAddress = Caff_Address(world);
    params->gameRef = static_cast<uint32_t>(gameRef);
    params->staysAfterGame = static_cast<uint32_t>(isGlobal);
    params->anglesAndScale[3] = 1.0f;
    Object* const made = Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, net);
    Mem_Free(params);
    return made;
}
