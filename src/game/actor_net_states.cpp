#include "game/actor_net_states.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <sstream>

#include "core/bit_stream.h"
#include "core/memory.h"
#include "game/entity.h"
#include "game/entity_states.h"
#include "game/mp_objectives.h"
#include "game/net_vectors.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_net_object.h"
#include "game/worlds.h"

// 0x82CED3D8, the static initialiser that sets it: the bits a state id takes, enough for the last, 161.
const int32_t kActorStateIdBits = std::bit_width(161u); // 0x82E1AAFC

namespace
{
constexpr int32_t kStateKnockDown = 89;  // actorBodyStateId_KnockDown
constexpr int32_t kStateStand = 118;     // actorBodyStateId_Stand
constexpr int32_t kStateStandIdle = 120; // actorBodyStateId_StandIdle
constexpr float kStillSpeed = 0.001f;    // flt_820FEFEC, the speed each axis must be under to stand
constexpr int32_t kObjMsgBoardBuggy = 168; // what the DriveBuggy state sends the actor, with the buggy

struct EntityMessage : WorldMessage
{
    Entity* entity;
};

// The entity a net object key names, or null.
Entity* FindLinked(const NetObjKey* key)
{
    MultiplayerObject* const object = PartyNetObjects_Find(g_slaveParty->netObjects, key);
    return object ? reinterpret_cast<Entity*>(object->linkedObject) : nullptr;
}

bool IsLocal(const Entity* entity)
{
    return entity->netObject ? NetObj_IsLocal(entity->netObject) : entity->isLocal != 0;
}

// Takes the avatar the key names as the one that last hit the entity; false when it names one that isn't there.
bool TakeLastHitBy(const NetObjKey* key, Entity* entity)
{
    if (!key->isValid)
        return true;
    Entity* const hitter = FindLinked(key);
    if (!hitter)
        return false;
    entity->body->attacker = hitter;
    return true;
}
} // namespace

void* ActorNetObjVDTStateDefault::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void ActorNetObjVDTStateDefault::operator delete(void* block)
{
    if (block)
        Mem_Free(block);
}

ActorNetObjVDTStateDefault::ActorNetObjVDTStateDefault()
{
    referenceCount = 1;
}

// 0x8227F958
void ActorNetObjVDTStateDefault::Write(void*, BitStream* stream)
{
    BitStream_WriteBits(stream, static_cast<uint32_t>(stateId), kActorStateIdBits);
}

// 0x8227F970
void ActorNetObjVDTStateDefault::Read(void*, BitStream* stream)
{
    stateId = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, kActorStateIdBits));
}

// 0x826B9BD0
int32_t ActorNetObjVDTStateDefault::GetType()
{
    return 1;
}

// 0x8227F9D8. The Xbox reads the names from off_82D9D5A8, a copy of kActorBodyStateNames.
std::string ActorNetObjVDTStateDefault::FormatText(int32_t)
{
    std::ostringstream text;
    text << "actorNetObjVDTStateDefault_c - stateId {" << kActorBodyStateNames[stateId] << "}";
    return text.str();
}

// 0x8227F910
void ActorNetObjVDTStateDefault::Destroy(int32_t flags)
{
    if (flags & 1)
        delete this;
    else
        this->~ActorNetObjVDTStateDefault();
}

// 0x8227FA70
bool ActorNetObjVDTStateDefault::TakeStateFrom(Entity* entity)
{
    stateId = entity->body->state;
    return true;
}

// 0x8227FA88. A standing state waits until the actor is still.
bool ActorNetObjVDTStateDefault::ApplyStateTo(Entity* entity)
{
    if (!entity)
        return false;
    ActorBody* const ac8 = entity->body;
    if (stateId == kStateStand || stateId == kStateStandIdle)
    {
        const Vec4& velocity = entity->velocity;
        if (!(std::fabs(velocity.x) <= kStillSpeed && std::fabs(velocity.y) <= kStillSpeed &&
              std::fabs(velocity.z) <= kStillSpeed))
            return false;
    }
    if (ac8->state != stateId && stateId)
        actorBody_ChangeState(ac8, stateId);
    return true;
}

// 0x823D3230
void BanjoactorNetObjVDTStateDriveBuggy::Write(void* party, BitStream* stream)
{
    BitStream_WriteBits(stream, static_cast<uint32_t>(stateId), kActorStateIdBits);
    NetObjID_WriteBits(&buggyKey, static_cast<MultiplayerSession*>(party), stream);
}

// 0x823D3278
void BanjoactorNetObjVDTStateDriveBuggy::Read(void* party, BitStream* stream)
{
    ActorNetObjVDTStateDefault::Read(party, stream);
    NetObjID_ReadBits(&buggyKey, static_cast<MultiplayerSession*>(party), stream);
}

// 0x826B6860
int32_t BanjoactorNetObjVDTStateDriveBuggy::GetType()
{
    return 4;
}

// 0x823D32B0
std::string BanjoactorNetObjVDTStateDriveBuggy::FormatText(int32_t html)
{
    std::ostringstream text;
    text << "banjoactorNetObjVDTStateDriveBuggy_c - buggy {" << NetObjID_ToString(&buggyKey, (html & 0xFF) != 0) << "}";
    return text.str();
}

// 0x823D3B90
void BanjoactorNetObjVDTStateDriveBuggy::Destroy(int32_t flags)
{
    buggyKey.lifeMarker = 0x21;
    if (flags & 1)
        delete this;
    else
        this->~BanjoactorNetObjVDTStateDriveBuggy();
}

// 0x823D3340
bool BanjoactorNetObjVDTStateDriveBuggy::TakeStateFrom(Entity* entity)
{
    stateId = entity->body->state;
    const Entity* const buggy = entity->buggy;
    if (!buggy || !buggy->netObject)
        return false;
    buggyKey = buggy->netObject->key;
    return true;
}

// 0x823D33B8
bool BanjoactorNetObjVDTStateDriveBuggy::ApplyStateTo(Entity* entity)
{
    Entity* const buggy = FindLinked(&buggyKey);
    if (!entity || !buggy || buggy->driver)
        return false;
    EntityMessage message;
    WorldMessage_Init(&message, kObjMsgBoardBuggy);
    message.entity = buggy;
    reinterpret_cast<WorldEntityObject*>(entity)->HandleMessage(&message);
    return true;
}

// 0x823D3488
void BanjoactorNetObjVDTStateDriveVehicle::Write(void* party, BitStream* stream)
{
    BitStream_WriteBits(stream, static_cast<uint32_t>(stateId), kActorStateIdBits);
    NetObjID_WriteBits(&vehicleKey, static_cast<MultiplayerSession*>(party), stream);
    BitStream_WriteBits(stream, seatIndex, 8);
    BitStream_WriteBits(stream, boardedAtOnce != 0, 1);
}

// 0x823D34F8
void BanjoactorNetObjVDTStateDriveVehicle::Read(void* party, BitStream* stream)
{
    ActorNetObjVDTStateDefault::Read(party, stream);
    NetObjID_ReadBits(&vehicleKey, static_cast<MultiplayerSession*>(party), stream);
    seatIndex = BitStream_ReadBitsOrZero(stream, 8);
    boardedAtOnce = BitStream_ReadBool(stream);
}

// 0x826B6478
int32_t BanjoactorNetObjVDTStateDriveVehicle::GetType()
{
    return 3;
}

// 0x823D3578
std::string BanjoactorNetObjVDTStateDriveVehicle::FormatText(int32_t html)
{
    std::ostringstream text;
    text << "banjoactorNetObjVDTStateDriveVehicle_c - vehicle {" << NetObjID_ToString(&vehicleKey, (html & 0xFF) != 0)
         << "}, seat-index {" << static_cast<unsigned long>(seatIndex) << "}";
    return text.str();
}

// 0x823D3B90
void BanjoactorNetObjVDTStateDriveVehicle::Destroy(int32_t flags)
{
    vehicleKey.lifeMarker = 0x21;
    if (flags & 1)
        delete this;
    else
        this->~BanjoactorNetObjVDTStateDriveVehicle();
}

// 0x823D3620. The key is taken before the vehicle's blocks are checked.
bool BanjoactorNetObjVDTStateDriveVehicle::TakeStateFrom(Entity* entity)
{
    stateId = entity->body->state;
    const Entity* const ride = entity->ride;
    const VehicleSeat* const seat = entity->seat;
    if (!ride || !seat || !ride->netObject)
        return false;
    vehicleKey = ride->netObject->key;
    if (!ride->netObject->hasBlocks)
        return false;
    const int32_t index = VehicleNetObj_FindBlockIndex(ride->netObject, seat);
    if (index == -1)
        return false;
    seatIndex = static_cast<uint32_t>(index);
    boardedAtOnce = entity->boardedAtOnce != 0;
    return true;
}

// 0x823D3700. As on the Xbox, a vehicle without a net object isn't checked for.
bool BanjoactorNetObjVDTStateDriveVehicle::ApplyStateTo(Entity* entity)
{
    Entity* const vehicle = FindLinked(&vehicleKey);
    VehicleSeat* seat = nullptr;
    if (vehicle)
    {
        const MultiplayerObject* const net = vehicle->netObject;
        if (net->hasBlocks)
            seat = seatIndex < net->blocks.size() ? net->blocks[seatIndex] : nullptr;
    }
    if (!entity || !vehicle || vehicle->removalLink.prev || !seat || seat->firstRider)
        return false;
    bool local;
    if (seat->isDriverSeat)
        local = IsLocal(vehicle);
    else
        local = seat->netObject ? static_cast<VehicleBlockNetObject*>(seat->netObject)->IsAimLocal() : true;
    if (local)
        return false;
    Vehicle_SetRider(vehicle, entity, Seat_GetRole(seat), seat, boardedAtOnce);
    return true;
}

// 0x823D3BE0
void BanjoactorNetObjVDTStateLastHitBy::Write(void* party, BitStream* stream)
{
    BitStream_WriteBits(stream, static_cast<uint32_t>(stateId), kActorStateIdBits);
    const bool hit = lastHitByKey.isValid != 0;
    BitStream_WriteBits(stream, hit, 1);
    if (hit)
        NetObjID_WriteBits(&lastHitByKey, static_cast<MultiplayerSession*>(party), stream);
}

// 0x823D3C48
void BanjoactorNetObjVDTStateLastHitBy::Read(void* party, BitStream* stream)
{
    ActorNetObjVDTStateDefault::Read(party, stream);
    if (BitStream_ReadBool(stream))
        NetObjID_ReadBits(&lastHitByKey, static_cast<MultiplayerSession*>(party), stream);
}

// 0x826BBF00
int32_t BanjoactorNetObjVDTStateLastHitBy::GetType()
{
    return 6;
}

// 0x823D3C90
std::string BanjoactorNetObjVDTStateLastHitBy::FormatText(int32_t html)
{
    std::ostringstream text;
    text << "banjoactorNetObjVDTStateLastHitBy_c - LastHitAvatarID {"
         << NetObjID_ToString(&lastHitByKey, (html & 0xFF) != 0) << "}";
    return text.str();
}

// 0x823D3B90
void BanjoactorNetObjVDTStateLastHitBy::Destroy(int32_t flags)
{
    lastHitByKey.lifeMarker = 0x21;
    if (flags & 1)
        delete this;
    else
        this->~BanjoactorNetObjVDTStateLastHitBy();
}

// 0x823D3D20
bool BanjoactorNetObjVDTStateLastHitBy::TakeStateFrom(Entity* entity)
{
    stateId = entity->body->state;
    const Entity* const hitter = entity->body->attacker;
    if (!hitter || !hitter->netObject)
        return false;
    lastHitByKey = hitter->netObject->key;
    return true;
}

// 0x823D3D98
bool BanjoactorNetObjVDTStateLastHitBy::ApplyStateTo(Entity* entity)
{
    if (!entity || !TakeLastHitBy(&lastHitByKey, entity))
        return false;
    if (stateId)
        actorBody_ChangeState(entity->body, stateId);
    return true;
}

// 0x823D38A0. The velocity goes only when its 22 bits fit.
void BanjoactorNetObjVDTStateKnockDown::Write(void* party, BitStream* stream)
{
    BanjoactorNetObjVDTStateLastHitBy::Write(party, stream);
    const uint32_t packed = NetVec3Mag7_Pack(&hitVelocity.x);
    if (((stream->bitOffset + 29) >> 3) + stream->byteOffset <= stream->size)
        BitStream_WriteBits(stream, packed, 22);
}

// 0x823D3910
void BanjoactorNetObjVDTStateKnockDown::Read(void* party, BitStream* stream)
{
    BanjoactorNetObjVDTStateLastHitBy::Read(party, stream);
    NetVec3Mag7_Unpack(static_cast<uint32_t>(BitStream_ReadBitsChecked(stream, 22)), &hitVelocity.x);
}

// 0x826BC6E0
int32_t BanjoactorNetObjVDTStateKnockDown::GetType()
{
    return 5;
}

// 0x823D3968
std::string BanjoactorNetObjVDTStateKnockDown::FormatText(int32_t html)
{
    std::ostringstream text;
    text << "banjoactorNetObjVDTStateKnockDown_c - {" << BanjoactorNetObjVDTStateLastHitBy::FormatText(html) << "}, Hit Velocity {"
         << static_cast<double>(hitVelocity.x) << ", " << static_cast<double>(hitVelocity.y) << ", "
         << static_cast<double>(hitVelocity.z) << "}";
    return text.str();
}

// 0x823D3B90
void BanjoactorNetObjVDTStateKnockDown::Destroy(int32_t flags)
{
    lastHitByKey.lifeMarker = 0x21;
    if (flags & 1)
        delete this;
    else
        this->~BanjoactorNetObjVDTStateKnockDown();
}

// 0x823D3A58
bool BanjoactorNetObjVDTStateKnockDown::TakeStateFrom(Entity* entity)
{
    if (!BanjoactorNetObjVDTStateLastHitBy::TakeStateFrom(entity))
        return false;
    hitVelocity = entity->body->knockDownVelocity;
    return true;
}

// 0x823D3AB0. Always knocks the actor down, whatever state came with it.
bool BanjoactorNetObjVDTStateKnockDown::ApplyStateTo(Entity* entity)
{
    if (!entity || !TakeLastHitBy(&lastHitByKey, entity))
        return false;
    ActorBody* const ac8 = entity->body;
    ++ac8->knockDownCount;
    ++ac8->knockDownsInARow;
    ac8->lieTime = 1.0f;
    ac8->knockDownVelocity = hitVelocity;
    actorBody_ChangeState(ac8, kStateKnockDown);
    return true;
}

// 0x824B6EA0
ActorNetObjVDTStateDefault* ActorNetObjVDTStateDefault_Create()
{
    return new ActorNetObjVDTStateDefault;
}

// 0x824B6EF8
BanjoactorNetObjVDTStateDriveVehicle* BanjoactorNetObjVDTStateDriveVehicle_Create()
{
    return new BanjoactorNetObjVDTStateDriveVehicle;
}

// 0x824B6F78
BanjoactorNetObjVDTStateDriveBuggy* BanjoactorNetObjVDTStateDriveBuggy_Create()
{
    return new BanjoactorNetObjVDTStateDriveBuggy;
}

// 0x824B6FF0
BanjoactorNetObjVDTStateKnockDown* BanjoactorNetObjVDTStateKnockDown_Create()
{
    return new BanjoactorNetObjVDTStateKnockDown;
}

// 0x824B7070
BanjoactorNetObjVDTStateLastHitBy* BanjoactorNetObjVDTStateLastHitBy_Create()
{
    return new BanjoactorNetObjVDTStateLastHitBy;
}

// 0x825F2600
int32_t VehicleNetObj_FindBlockIndex(const MultiplayerObject* vehicle, const VehicleSeat* block)
{
    const std::vector<VehicleSeat*>& blocks = vehicle->blocks;
    const auto found = std::find(blocks.begin(), blocks.end(), block);
    return found == blocks.end() ? -1 : static_cast<int32_t>(found - blocks.begin());
}
