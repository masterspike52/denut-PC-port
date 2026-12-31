#include <new>

#include "core/asset_id.h"
#include "core/caff.h"
#include "game/achievements.h"
#include "game/actuator.h"
#include "game/avatar_callouts.h"
#include "game/avatars_showdown_town.h"
#include "game/avatars_showdown_town_util.h"
#include "game/entity_states.h"
#include "game/entity_strategy.h"

using namespace showdown_town;

namespace
{
constexpr int32_t kCalloutLeave = 1;
constexpr int32_t kCalloutGone = 76;
constexpr float kPushRadius = 5.0f;
constexpr float kHornRadius = 10.0f;

constexpr int32_t kPhantomMemoryClass = 49;
constexpr int32_t kPhantomSize = sizeof(HavokAabbPhantom); // 208 on the Xbox

EntityAvatarGhostCharacterState& Ghost(Entity* entity)
{
    return entity->ghostCharacter;
}

const Animation* SlotAnimation(const Entity* entity)
{
    return entity->animSlots ? FirstSlot(entity->animSlots)->animation : nullptr;
}

// Pushes the body away on the level, the harder the nearer it is.
void PushAway(const Entity* entity, void* body)
{
    const uint8_t motionType = HavokEntity_MotionType(body);
    if (motionType == 6 || motionType == 7)
        return;
    const Vec4 offset = Vec4_Sub(HavokEntity_Position(body), entity->position);
    const float distance = Vec4_Length3(offset);
    if (distance >= kPushRadius)
        return;
    const float falloff = Math_Remap(distance, 0.0f, kPushRadius, 0.01f, 1.0f);
    const float strength = hkpRigidBody_getMass(HavokEntity_Motion(body)) * 10.0f / (falloff * falloff);
    Vec4 force = distance == 0.0f ? Vec4{} : Vec4_Scaled(offset, strength / distance);
    force.y = 0.0f;
    HavokRigidBody_ApplyForce(body, entity->frameTime, &force);
}
} // namespace

// 0x823F8408
void EntityAvatarShowDownTownGhostCharacter_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarShowDownTownGhostCharacterParams);
}

// 0x82235280
const ObjectClass* EntityAvatarShowDownTownGhostCharacter_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarShowDownTownGhostCharacter_GetSize;
        table.init = EntityAvatarShowDownTownGhostCharacter_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarShowDownTownGhostCharacter_HandleMessage;
        table.step = EntityAvatarShowDownTownGhostCharacter_Step;
        table.stepAfterPhysics = EntityAvatarShowDownTownGhostCharacter_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x8241C238
int32_t EntityAvatarShowDownTownGhostCharacter_Init(Object* object, const ObjCreateParams* createParams)
{
    Entity* const entity = AsEntity(object);
    const auto* const params = static_cast<const EntityAvatarShowDownTownGhostCharacterParams*>(createParams);
    if (!params->seat || (params->leftFlag && PlayerHasFlag(params->leftFlag)))
        return 0;
    EntityAvatarGhostCharacterState& own = Ghost(entity);
    own.seatOffset = Vec4{params->seatOffset[0], params->seatOffset[1], params->seatOffset[2], 0.0f};
    own.leaveScript = params->leaveScript;
    own.leftFlag = params->leftFlag;
    own.seat = reinterpret_cast<Entity*>(Caff_Pointer(params->seat));
    Entity_PlayAnimByName(entity, "sit", nullptr);
    entity->colour.w = 1.0f;
    entity->colourWeight = 1.0f;
    entity->drawFlags &= ~0x20u;
    entity->gridEntry.typeBits |= 0x20;
    return 1;
}

// 0x8241C340. Once its leaving animation is over it lets go of what it sat on and goes.
void EntityAvatarShowDownTownGhostCharacter_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarGhostCharacterState& own = Ghost(entity);
    if (own.isLeaving)
    {
        const Animation* const animation = SlotAnimation(entity);
        if (!animation || Animation_IsFinished(animation))
        {
            if (own.seat)
            {
                --own.seat->keyframedCount;
                --own.seat->noCarryCount;
            }
            Entity_RunCallouts(entity, kCalloutGone, nullptr);
            Entity_RemoveWithChildren(entity, 0);
        }
    }
    avatar_Step(entity, world);
}

// 0x8241C400
void EntityAvatarShowDownTownGhostCharacter_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    const EntityAvatarGhostCharacterState& own = Ghost(entity);
    if (own.pushPhantom && !own.isLeaving)
    {
        const int32_t count = HavokPhantom_OverlapCount(own.pushPhantom);
        for (int32_t i = 0; i < count; ++i)
        {
            if (void* const body = HavokCollidable_Entity(HavokPhantom_OverlapCollidable(own.pushPhantom, i)))
                PushAway(entity, body);
        }
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x8241C628
void EntityAvatarShowDownTownGhostCharacter_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarGhostCharacterState& own = Ghost(entity);
    avatar_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsert:
    {
        const Vec4 reach{kPushRadius, kPushRadius, kPushRadius, kPushRadius};
        const Vec4 aabb[2] = {Vec4_Sub(entity->position, reach), Vec4_Add(entity->position, reach)};
        void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kPhantomSize, kPhantomMemoryClass);
        own.pushPhantom = new (memory) HavokAabbPhantom(aabb, 1);
        own.pushPhantom->memSizeAndFlags = kPhantomSize;
        hkpWorld_AddPhantom(static_cast<const WorldMessageWorld*>(message)->world->physics.havokWorld, own.pushPhantom);
        break;
    }
    case kMsgActorPlayerTalkToQuery:
        if (!own.isLeaving)
            Entity_AnswerTalkQuery(entity, static_cast<WorldMessagePlayerTalkToQuery*>(message), 0, 0, -1.0f);
        break;
    case kObjMsgSceneAvatarRemoved:
    {
        const auto* const removed = static_cast<const WorldMessageAvatarInserted*>(message);
        if (removed->object == entity)
        {
            if (own.pushPhantom)
            {
                hkpWorld_RemovePhantom(removed->world->physics.havokWorld, own.pushPhantom);
                hkReferencedObject_removeReference(own.pushPhantom);
            }
        }
        else if (removed->object == own.seat)
        {
            own.seat = nullptr;
            Entity_RemoveWithChildren(entity, 0);
        }
        break;
    }
    case kObjMsgSceneBegin:
        EntityAvatarShowDownTownGhostCharacter_SitOnSeat(entity);
        break;
    case kObjMsgBanjoSceneVehicleHornActivated:
        if (Vec4_Distance3(entity->position, static_cast<const WorldMessageHornActivated*>(message)->position) >= kHornRadius)
            break;
        Entity_PlayAnimByName(entity, "getoffcrate", nullptr);
        Entity_RunCallouts(entity, kCalloutLeave, nullptr);
        if (own.leaveScript)
            WorldScriptRequests_RequestDialog(&entity->world->scriptRequests, &own.leaveScript, 1);
        if (own.leftFlag)
            Player_SetFlag(g_session.players[0], 0, own.leftFlag, true);
        own.isLeaving = 1;
        break;
    default:
        break;
    }
}

// 0x8241C880
void EntityAvatarShowDownTownGhostCharacter_SitOnSeat(Entity* entity)
{
    const EntityAvatarGhostCharacterState& own = Ghost(entity);
    Entity* const seat = own.seat;
    ++seat->noCarryCount;
    ++seat->keyframedCount;
    const Vec4 size = Vec4_Sub(seat->localBoxMax, seat->localBoxMin);
    float angles[3];
    Entity_GetWorldAngles(seat, angles);
    const float halfHeight = seat->modelScale * seat->scaleZ * size.y * 0.5f;
    Vec4 position = Vec4_Through(Vec4_AddScaled(seat->localBoxMin, size, 0.5f), seat->transform);
    position = Vec4_AddScaled(position, kUnitY, halfHeight);
    if (own.seatOffset.x != 0.0f || own.seatOffset.y != 0.0f || own.seatOffset.z != 0.0f)
        position = Vec4_Add(position, own.seatOffset);
    MoveTo(entity, position, angles);
}
