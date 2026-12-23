#include "game/avatar_projectile.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

#include "core/caff.h"
#include "core/system_clock.h"
#include "game/actuator.h"
#include "game/avatar_callouts.h"
#include "game/avatar_effects.h"
#include "game/collision_info.h"
#include "game/entity_math.h"
#include "game/game_callback3.h"
#include "game/level_script.h"
#include "game/multiplayer.h"
#include "game/net_actor_fields.h"
#include "game/object_grid.h"
#include "game/physics_audio.h"
#include "game/replay_saving.h"
#include "game/rope_ends.h"
#include "game/script_conditions.h"
#include "game/target_search.h"
#include "game/vehicle_block_grid.h"
#include "game/world_query.h"
#include "game/worlds.h"
#include "libraries/havok.h"

namespace
{
constexpr int32_t kMsgAvatarCheckCollisionFxOverrides = 38; // objMsgId_Avatar_CheckCollisionFxOverrides
constexpr int32_t kMsgActorMoodReaction = 88;               // objMsgId_Actor_MoodReaction
constexpr int32_t kRemovedState = -1;                      // the state leaveState leaves for as it's removed
constexpr int32_t kCalloutHit = 77;
constexpr int32_t kCalloutTimeOut = 76;
constexpr uint32_t kContactFlags = 16;
constexpr uint32_t kExplosionFlags = 0x90;
constexpr int32_t kBodyFilter = 12;
constexpr int32_t kTag320 = 320; // the object tag of a projectile that passes through its shooter
constexpr float kNearZero = 0.15f; // unk_821003C8 + 0x10
constexpr uint32_t kResendTime = 4000;
constexpr float kPullBackSq = 0.0099999998f;
constexpr float kPullBack = 0.5f;

struct CollisionFxOverridesMessage : WorldMessage // objMsgId_Avatar_CheckCollisionFxOverrides, 32 bytes on the Xbox
{
    int32_t unk04;
    int32_t unk08;
    const void* contact; // 0x0C, the contact
    int32_t answersOwn;   // 0x10
    int32_t showsOwn;     // 0x14
    int32_t answersOther; // 0x18
    int32_t showsOther;   // 0x1C
};
struct MoodReactionMessage : WorldMessage // objMsgId_Actor_MoodReaction, 16 bytes on the Xbox
{
    int32_t reaction; // 0x04
    int32_t unk08;
    int32_t unk0C;
};

AvatarProjectile* Projectile(Object* object)
{
    return reinterpret_cast<AvatarProjectile*>(object);
}

const AvatarProjectileClass* Class(const AvatarProjectile* projectile)
{
    return static_cast<const AvatarProjectileClass*>(Entity_Class(projectile));
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 Subtract(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

Vec4 Scale(const Vec4& v, float scale)
{
    return Vec4{v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}

// a + b * scale
Vec4 AddScaled(const Vec4& a, const Vec4& b, float scale)
{
    return Add(a, Scale(b, scale));
}

bool NearZero(const Vec4& v)
{
    return std::fabs(v.x) <= kNearZero && std::fabs(v.y) <= kNearZero && std::fabs(v.z) <= kNearZero;
}

void Clear(InlineArray* array)
{
    array->count = 0;
    array->end = array->data;
}

ProjectileNetFields* FieldsOf(const MultiplayerObject* net)
{
    return static_cast<ProjectileNetFields*>(net->fields);
}

Vec4 ReadPosition(NetField* field)
{
    Vec4 out{};
    NetField_ReadPosition(field, &out.x);
    return out;
}

// Notes when it was over; the object goes once every machine has seen it, or 4 seconds later.
void MarkOver(EntityAvatarProjectileNetObj* net)
{
    net->overTime = static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds());
    net->isOver = 1;
}

// Puts the node at the end of the world's own children, unless it has a parent.
void LinkToWorld(GameWorld* world, EntityNode* node)
{
    if (!world || node->parent)
        return;
    EntityNode* const root = &world->entityRootNode;
    EntityNode* last = root->firstChild;
    if (!last)
    {
        root->firstChild = node;
        node->parent = root;
        return;
    }
    while (last->nextSibling)
        last = last->nextSibling;
    last->nextSibling = node;
    node->parent = last->parent;
}

// Takes it off the entity tree, unless it's a net object's or was orphaned.
void UnlinkIdle(AvatarProjectile* projectile)
{
    if (!projectile->isOrphaned && (!g_isOnline || !projectile->netObject) && projectile->leavesTreeWhenIdle)
        TreeNode_RemovePromoteChildren(&projectile->node);
}
} // namespace

namespace projectile
{
EntityAvatarProjectileNetObj* Net(const AvatarProjectile* projectile)
{
    return static_cast<EntityAvatarProjectileNetObj*>(projectile->netObject);
}

bool IsLocal(const Entity* entity)
{
    return entity->netObject ? NetObj_IsLocal(entity->netObject) : entity->isLocal != 0;
}

bool IsRemote(const Entity* entity)
{
    return g_isOnline && !IsLocal(entity);
}

void SetPosition(Entity* entity, const Vec4& position)
{
    if (Common_util_82217A50(entity))
    {
        const Matrix44& frame = entity->attachment->inverseParentFrame;
        entity->translation = Add(Vec3_TransformNormal(position, frame), frame.r[3]);
    }
    else
    {
        entity->translation = position;
    }
    entity->wantedPosition = entity->translation;
    entity->hasTransform = 0;
    Common_util_82217AC8(entity);
}

bool WorldRuns(const GameWorld* world)
{
    return g_isOnline || (!world->holds.holdCounts[0] && world->holds.releaseTimers[0] <= 0.0f) || world->holds.holdCounts[1] ||
           world->holds.releaseTimers[1] > 0.0f;
}

Entity* HitEntity(const WorldQueryResult& result)
{
    return static_cast<Entity*>(HavokEntity_UserData(result.body));
}

Vec4 Direction(const Vec4& v)
{
    return Vec3_Normalize(Vec4{v.x, v.y, v.z, 0.0f});
}

void Send(Entity* entity, void* message)
{
    entity->objectClass->handleMessage(reinterpret_cast<Object*>(entity), message);
}

bool HitsOwnBlock(const AvatarProjectile* projectile, const CastHit& hit)
{
    return hit.part && projectile->firingBlock &&
           reinterpret_cast<const VehicleBlock*>(Caff_Pointer(hit.part)) == projectile->firingBlock;
}

bool Takes(const AvatarProjectile* projectile, const CastHit& hit)
{
    if (HitsOwnBlock(projectile, hit))
        return false;
    const auto* const entity = static_cast<const Entity*>(hit.entity);
    return !entity || Common_util_823AC618(projectile, entity, hit.position);
}

void PullBack(AvatarProjectile* projectile, const Vec4& end)
{
    const Vec4 way = Subtract(end, projectile->previousPosition);
    if (!(Dot3(way, way) > kPullBackSq))
        return;
    projectile->keepsPreviousPosition = 1;
    projectile->previousPosition = AddScaled(projectile->previousPosition, Direction(way), kPullBack);
}

Query::Query(GameWorld* world) : entry(Common_util_8223A330(world->queries))
{
}

Query::~Query()
{
    Clear(&entry->ignored);
    entry->world->objectGrid.slotsInUse[entry->slot] = 0;
}

void Query::Ignore(Entity* entity)
{
    *static_cast<void**>(InlineArray_Push(&entry->ignored)) = entity;
}

void Query::IgnoreList(const AvatarProjectile* projectile)
{
    for (const auto* it = InlineArray_Begin<IgnoredEntity>(projectile->ignoredEntities);
         it < InlineArray_End<IgnoredEntity>(projectile->ignoredEntities); ++it)
        Ignore(it->entity);
}

int32_t Query::Cast(const Vec4& from, Vec4 to, float radius)
{
    constexpr uint32_t kMaterialMask = 4;
    if (!Common_util_82394E98(entry, &from, &to, radius, kMaterialMask, 0, 0, 0))
        return 0;
    return entry->resultCount;
}

const CastHit& Query::First(int32_t result) const
{
    return *reinterpret_cast<const CastHit*>(entry->results[result].hits->begin);
}
} // namespace projectile

using namespace projectile;

// 0x82412110
const AvatarProjectileClass* EntityAvatarProjectile_GetClass()
{
    static const AvatarProjectileClass objectClass = [] {
        AvatarProjectileClass table{};
        entityAvatarProjectile_InitClass(&table);
        return table;
    }();
    return &objectClass;
}

// 0x82412168
void entityAvatarProjectile_InitClass(AvatarProjectileClass* objectClass)
{
    avatar_InitClass(objectClass);
    objectClass->getSize = entityAvatarProjectile_GetSize;
    objectClass->init = entityAvatarProjectile_Init;
    objectClass->destroy = entityAvatarProjectile_Destroy;
    objectClass->handleMessage = entityAvatarProjectile_HandleMessage;
    objectClass->createNetObject = entityAvatarProjectile_Slot4;
    objectClass->step = entityAvatarProjectile_Slot5;
    objectClass->stepAfterPhysics = entityAvatarProjectile_Slot6;
    objectClass->enterState = entityAvatarProjectile_Slot13;
    objectClass->leaveState = entityAvatarProjectile_Slot14;
    objectClass->stepFlightBeforePhysics = ObjectClass_DoNothing;
    objectClass->stepIdle = ObjectClass_DoNothing;
    objectClass->stepLaunched = entityAvatarProjectile_Slot17;
    objectClass->stepExploding = entityAvatarProjectile_Slot19;
    objectClass->stepTimedOut = entityAvatarProjectile_Slot20;
    objectClass->stepOver = entityAvatarProjectile_Slot21;
    objectClass->stepStateSix = ObjectClass_DoNothing;
    objectClass->hitEntity = ObjectClass_DoNothing;
}

// 0x824120F8. The Xbox gives its own 3392 bytes.
void entityAvatarProjectile_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(AvatarProjectile);
    sizes->paramsSize = sizeof(AvatarProjectileParams);
}

// 0x8240FC00
int32_t entityAvatarProjectile_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = Projectile(object);
    const auto* const own = static_cast<const AvatarProjectileParams*>(params);
    auto* const block = reinterpret_cast<VehicleBlock*>(Caff_Pointer(own->firingBlock));
    auto* const shooter = reinterpret_cast<Entity*>(Caff_Pointer(own->firedFrom));
    if (own->firingBlock)
    {
        self->firingBlock = block;
        self->firedFrom = own->firedFrom ? shooter : block->vehicle;
    }
    else if (own->firedFrom)
    {
        self->firingBlock = nullptr;
        self->firedFrom = shooter;
    }

    self->isOrphaned = 0;
    self->unkC88 = 0;
    self->leavesTreeWhenIdle = 1;
    self->flightSpeed = own->flightSpeed;
    self->waterSpeed = own->waterSpeed;
    self->flightTime = own->flightTime;
    self->explosionStartRadius = own->explosionStartRadius;
    self->explosionEndRadius = own->explosionEndRadius;
    self->explosionTime = own->explosionTime;
    self->contactFlags = kContactFlags;
    self->damageScale = g_isOnline ? own->multiplayerDamageScale : own->damageScale;
    self->splashSize = own->splashSize;
    self->unkD38 = own->unk224;
    self->damageTableRow = -1;
    if (own->damageRowName[0])
    {
        const auto* const world = reinterpret_cast<const GameWorld*>(Caff_Pointer(own->worldAddress));
        self->damageTableRow = Common_util_82384E78(&world->collisionEffects, own->damageRowName);
    }
    self->hasExplosion = 1;
    InlineArray_Init(&self->ignoredEntities, sizeof(IgnoredEntity), 0, 0);

    if (self->firingBlock && !IsLocal(self))
    {
        for (Entity*& slot : self->firingBlock->remoteProjectiles)
        {
            if (slot)
                continue;
            slot = self;
            self->firingBlock->hasRemoteProjectiles = 1;
            break;
        }
    }

    self->ownerTimedOut = 0;
    self->ownerHit = 0;
    self->hitVehicle = nullptr;
    self->takesBodyFromAsset = own->takesBodyFromAsset;
    self->ownerHitPosition = Vec4{};
    self->unkD04 = own->unk24C;
    Common_util_823A5D18(self);
    Common_util_823A5D68(self, true);
    self->aimsAtLaunch = own->aimsAtLaunch;
    self->aimRange = own->aimRange;
    self->fullAimAngleScale = own->fullAimAngleScale;
    self->aimAngle = own->aimAngle;
    self->collisionInfo.flags |= 3;
    self->collisionFlags |= 0x400;
    self->bodyFlags |= 0x400;
    self->drawFlags |= 0x400000;
    self->stateFlags |= 8;
    return 1;
}

// 0x8240FE70
void entityAvatarProjectile_Destroy(Object* object)
{
    auto* const self = Projectile(object);
    InlineArray_Free(&self->ignoredEntities);
    if (self->hasExplosion)
    {
        InlineArray_Free(&self->explosion.reachedEntities);
        InlineArray_Free(&self->explosion.unk64);
        InlineArray_Free(&self->explosion.reachedBlocks);
    }
}

// 0x82411CD8
MultiplayerObject* entityAvatarProjectile_Slot4(MultiplayerSession* party)
{
    EntityAvatarProjectileNetObj* const net = EntityAvatarProjectileNetObj_New(party);
    if (net && NetObj_IsLocal(net))
        g_localProjectileNetObjs.push_back(net);
    return net;
}

// 0x8240FEC8
void entityAvatarProjectile_Slot5(Entity* entity, GameWorld* world)
{
    auto* const self = static_cast<AvatarProjectile*>(entity);
    if (!WorldRuns(world))
        return;
    if (self->state == kProjectileState2)
    {
        if (Class(self)->stepFlightBeforePhysics)
            Class(self)->stepFlightBeforePhysics(self);
    }
    else if (self->state == kProjectileState0)
    {
        UnlinkIdle(self);
    }
    avatar_Slot5(self, world);
    if (EntityAvatarProjectileNetObj* const net = Net(self))
    {
        entityAvatarProjectile_Slot5_helper(net);
        if (NetObj_IsLocal(net) && entityAvatarProjectile_Slot5_helper_82416EE8(net))
        {
            net->vf0(1);
            self->netObject = nullptr;
        }
    }
}

// 0x82410020. After the physics, runs its state's slot, and again for each state that enters.
void entityAvatarProjectile_Slot6(Entity* entity, GameWorld* world)
{
    auto* const self = static_cast<AvatarProjectile*>(entity);
    avatar_Slot6(self, world);
    if (!WorldRuns(world))
        return;
    if (self->actuator)
        static_cast<Actuator*>(self->actuator)->neverHolds = 1;

    const AvatarProjectileClass* const table = Class(self);
    int32_t state;
    do
    {
        state = self->state;
        switch (state)
        {
        case kProjectileState0:
            if (self->isOrphaned)
                Common_util_82384340(self, 0);
            else if (table->stepIdle)
                table->stepIdle(self);
            break;
        case kProjectileState1:
        {
            if (table->stepLaunched)
                table->stepLaunched(self);
            else
                entityAvatarProjectile_SetState(self, kProjectileState2);
            int32_t ignoreShooter = 0;
            const int32_t result = entityAvatarProjectile_Slot6_helper(self, &ignoreShooter);
            if (IsLocal(self))
            {
                if (result == 0)
                {
                    self->hitPosition = self->position;
                    entityAvatarProjectile_SetState(self, kProjectileState3);
                }
                else if (result == 2)
                {
                    entityAvatarProjectile_SetState(self, kProjectileState0);
                }
            }
            if (ignoreShooter && self->firingBlock)
                Common_util_823AA040(&self->ignoredEntities, self->world, self->firedFrom, 0);
            Common_util_82211560(&self->collisionInfo.sounds);
            break;
        }
        case kProjectileState2:
            if ((!self->netObject || NetObj_IsLocal(self->netObject)) && !self->holdsFlightTime && self->flightTimeLeft != 0.0f)
            {
                self->flightTimeLeft = std::max(self->flightTimeLeft - self->frameTime, 0.0f);
                if (self->flightTimeLeft == 0.0f)
                {
                    entityAvatarProjectile_SetState(self, kProjectileState4);
                    break;
                }
            }
            if (table->stepFlight)
                table->stepFlight(self);
            else if (self->ownerHit)
                entityAvatarProjectile_SetState(self, kProjectileState3);
            else if (self->ownerTimedOut)
                entityAvatarProjectile_SetState(self, kProjectileState4);
            break;
        case kProjectileState3:
            if (self->hasExplosion && !self->explosion.isRunning)
            {
                self->explosion.isRunning = 1;
                self->explosion.timeLeft = self->explosion.duration;
                self->explosion.position = self->hitPosition;
                Clear(&self->explosion.reachedBlocks);
                Common_util_82542750(&self->explosion);
            }
            if (table->stepExploding)
                table->stepExploding(self);
            else
                entityAvatarProjectile_Slot19(self);
            break;
        case kProjectileState4:
            if (table->stepTimedOut)
                table->stepTimedOut(self);
            else
                entityAvatarProjectile_Slot20(self);
            break;
        case kProjectileState5:
            if (table->stepOver)
                table->stepOver(self);
            else
                entityAvatarProjectile_Slot21(self);
            break;
        case kProjectileState6:
            if (table->stepStateSix)
                table->stepStateSix(self);
            break;
        default:
            break;
        }
    } while (self->state != state);
}

// 0x82410390
void entityAvatarProjectile_HandleMessage(Object* object, void* message)
{
    auto* const self = Projectile(object);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarEscapedBackground:
        entityAvatarProjectile_SetState(self, kProjectileState0);
        break;
    case kMsgAvatarCheckCollisionFxOverrides:
    {
        auto* const check = static_cast<CollisionFxOverridesMessage*>(message);
        check->answersOwn = 1;
        check->showsOwn = 0;
        check->answersOther = 1;
        check->showsOther = 1;
        break;
    }
    case kObjMsgAvatarSceneInsertHavok:
        if (self->rigidBody)
            HavokEntity_SetFilterInfo(self->rigidBody, kBodyFilter);
        break;
    case kObjMsgAvatarSceneInsert:
        avatar_HandleMessage(object, message);
        Common_util_823A5D18(self);
        if (self->firedFrom)
            self->state = kProjectileState0;
        if (self->hasExplosion)
        {
            const void* const* const table = &self->world->collisionEffects;
            const int32_t row =
                self->damageTableRow == -1 ? Common_util_822A0A30(self, nullptr, nullptr, nullptr) : self->damageTableRow;
            self->damage = self->damageScale * Vehicle_util_82385140(table, row, 0, 0.0f, 1.0f);
            Common_util_825425F0(&self->explosion, self, self->explosionTime, self->explosionStartRadius, self->explosionEndRadius, 0.0f, self->damage,
                                 self->damageTableRow, kExplosionFlags);
        }
        UnlinkIdle(self);
        return;
    case kObjMsgAvatarMultiPlayerGetControllingPlayerID:
        if (self->firedFrom)
        {
            Send(self->firedFrom, message);
            if (static_cast<const WorldMessageControllingPlayer*>(message)->wasAnswered)
                return;
        }
        break;
    case kObjMsgSceneAvatarRemoved:
    {
        auto* const removed = static_cast<Entity*>(static_cast<const WorldMessageAvatarInserted*>(message)->object);
        if (removed == self)
        {
            if (Class(self)->leaveState)
                Class(self)->leaveState(self, self->state, kRemovedState);
            else
                entityAvatarProjectile_Slot14(self, self->state, kRemovedState);
        }
        for (auto* it = InlineArray_Begin<IgnoredEntity>(self->ignoredEntities);
             it < InlineArray_End<IgnoredEntity>(self->ignoredEntities); ++it)
        {
            if (it->entity == removed)
            {
                InlineArray_Remove_822ED9F0(&self->ignoredEntities, it);
                break;
            }
        }
        if (removed == self->firedFrom)
            Common_util_82411220(self);
        if (removed == self->shooter)
            self->shooter = nullptr;
        if (removed == self->hitVehicle)
            self->hitVehicle = nullptr;
        break;
    }
    case kObjMsgSceneTargetRemoved:
        if (static_cast<const WorldMessageTargetRemoved*>(message)->target == self->target)
            self->target = nullptr;
        break;
    case kObjMsgBanjoAvatarStickyBallCheckAttach:
        static_cast<WorldMessageStickyBallCheckAttach*>(message)->mayStick = 0;
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x82410690. Tells its net object of the state.
void entityAvatarProjectile_SetState_helper(AvatarProjectile* self, int32_t state)
{
    EntityAvatarProjectileNetObj* const net = Net(self);
    if (!net)
        return;
    if (state == kProjectileState0)
    {
        NetField_SetBool(&FieldsOf(net)->finishedUsing, true);
    }
    else if (state == kProjectileState3)
    {
        if (NetObj_IsLocal(net))
            entityAvatarProjectile_SetState_helper_82417000(net, self->hitVehicle);
    }
    else if (state == kProjectileState4)
    {
        if (NetObj_IsLocal(net))
        {
            NetField_SetBool(&FieldsOf(net)->isExpired, true);
            MarkOver(net);
        }
    }
}

// 0x82410790
void entityAvatarProjectile_SetState(AvatarProjectile* self, int32_t state)
{
    const int32_t old = self->state;
    if (state == old)
        return;
    if (Class(self)->leaveState)
        Class(self)->leaveState(self, old, state);
    else
        entityAvatarProjectile_Slot14(self, old, state);
    entityAvatarProjectile_SetState_helper(self, state);
    if (Class(self)->enterState)
        Class(self)->enterState(self, state, old);
    else
        entityAvatarProjectile_Slot13(self, state, old);
    self->state = state;
}

// 0x82410820
void entityAvatarProjectile_Slot13(AvatarProjectile* self, int32_t state, int32_t)
{
    if (state == kProjectileState0)
    {
        UnlinkIdle(self);
        Clear(&self->ignoredEntities);
    }
    else if (state == kProjectileState1)
    {
        if (self->firingBlock)
            self->savedFilterInfo = (self->firingBlock->vehicle->collisionGroup << 18) | kBodyFilter;
        if (self->firedFrom)
        {
            Clear(&self->ignoredEntities);
            if (!self->firingBlock || self->tag == kTag320)
                Common_util_823AA040(&self->ignoredEntities, self->world, self->firedFrom, 0);
            for (EntityNode* child = self->firedFrom->node.firstChild; child; child = child->nextSibling)
                Common_util_823AA040(&self->ignoredEntities, self->world, Entity_FromNode(child), 0);
        }
        Common_util_823A5E00(self);
        Common_util_823A5E70(self, self->savedQueryMask);
        EntityAvatarProjectileNetObj* const net = Net(self);
        if (net && NetObj_IsLocal(net))
            entityAvatarProjectile_WriteNetTransform(net);
    }
    else if (state == kProjectileState2)
    {
        self->flightTimeLeft = self->flightTime;
        self->holdsFlightTime = 0;
        self->unkB40 = Vec4{};
        Vec4 velocity{};
        if (const Entity* const shooter = self->firedFrom)
        {
            if (const void* const body = shooter->rigidBody)
                velocity = Add(Vec3_Cross(HavokRigidBody_AngularVelocity(body),
                                          Subtract(self->position, HavokEntity_CenterOfMass(body))),
                               HavokRigidBody_LinearVelocity(body));
            else
                velocity = shooter->velocity;
        }
        self->previousPosition = AddScaled(self->position, velocity, self->frameTime);
    }
}

// 0x82410AA8
void entityAvatarProjectile_Slot14(AvatarProjectile* self, int32_t, int32_t state)
{
    const int32_t current = self->state;
    if (current == kProjectileState2)
    {
        if (state != kProjectileState2)
        {
            Common_util_823A5D18(self);
            Common_util_823A5D68(self, true);
        }
        return;
    }
    if (current != kProjectileState0 && current != kProjectileState3)
        return;
    if (current == kProjectileState0 && state != kRemovedState)
        LinkToWorld(self->world, &self->node);
    if (self->hasExplosion)
    {
        self->explosion.owner = self;
        Clear(&self->explosion.reachedEntities);
        Clear(&self->explosion.unk64);
    }
}

// 0x82410BC0
void entityAvatarProjectile_Slot17(AvatarProjectile* self)
{
    entityAvatarProjectile_SetState(self, kProjectileState2);
}

// 0x82410BD0
void entityAvatarProjectile_Slot19(AvatarProjectile* self)
{
    if (!self->hasExplosion || !self->explosion.isRunning || Common_util_82542750(&self->explosion))
        entityAvatarProjectile_SetState(self, kProjectileState5);
}

// 0x82410C38
void entityAvatarProjectile_Slot20(AvatarProjectile* self)
{
    Common_util_82223698(self, kCalloutTimeOut, nullptr);
    Common_util_821B6020(self, &self->flightEffects);
    entityAvatarProjectile_SetState(self, kProjectileState5);
}

// 0x82410C90
void entityAvatarProjectile_Slot21(AvatarProjectile* self)
{
    for (EntitySound& sound : self->soundSlots)
        if (AudioEmitter_IsPlaying(&sound.handle))
            return;
    entityAvatarProjectile_SetState(self, kProjectileState0);
}

// 0x82410CE0
void entityAvatarProjectile_UpdateWaterEntry(AvatarProjectile* self)
{
    const Vec4 position = self->position;
    float height = 0.0f;
    LevelWater* const water = self->world->water;
    const int32_t inside =
        water && Common_util_8221D328(water, &position.x, &height, nullptr, 0) && !(position.y > height);
    if (self->isInWater != inside)
    {
        const float fall = position.y - self->previousPosition.y;
        if (std::fabs(fall) > 0.0099999998f)
        {
            const float t = std::clamp((position.y - height) / fall, 0.0f, 1.0f);
            PhysicsObject_PlayWaterSplashAudio(self, self->splashSize,
                                               AddScaled(self->previousPosition, Subtract(position, self->previousPosition), t));
        }
        self->flightVelocity = Scale(self->flightVelocity, inside ? self->waterSpeed / self->flightSpeed : self->flightSpeed / self->waterSpeed);
        self->velocity = self->flightVelocity;
    }
    self->isInWater = inside;
}

// 0x82410E60
void Common_util_82410E60(AvatarProjectile* self, const Vec4* position, const Vec4* rotation, const Vec4* direction,
                          const Vec4* velocity, uint32_t kinds, uint32_t flags, Entity* actor,
                          TargetBox* target, bool exact)
{
    float height = 0.0f;
    LevelWater* const water = self->firedFrom->world->water;
    self->isInWater = water && Common_util_8221D328(water, &position->x, &height, nullptr, 0) && !(position->y > height);
    const float speed = self->isInWater ? self->waterSpeed : self->flightSpeed;

    Vec4 way = Direction(*direction);
    Vec4 start = *position;
    if (Dot3(way, Direction(*velocity)) > 0.5f)
        start = AddScaled(*position, *velocity, self->firedFrom->frameTime);
    Vehicle_util_825295C0(self);
    Common_util_82217510(self, start, *rotation);
    Vehicle_util_825295C0(self);

    self->targetSearchFlags = flags;
    self->targetKinds = kinds;
    self->shooter = actor;
    self->shooterKind = actor ? actor->targetKind : 1;
    self->target = target;
    if (exact)
    {
        self->flightVelocity = *velocity;
    }
    else
    {
        Common_util_helper_82411A98(self, position, &way);
        self->flightVelocity = AddScaled(*velocity, way, speed);
        const float along = Dot3(self->flightVelocity, way);
        if (along < speed)
            self->flightVelocity = AddScaled(self->flightVelocity, way, speed - along);
    }
    self->velocity = self->flightVelocity;

    Common_util_823AA040(&self->ignoredEntities, self->firedFrom->world, self->firedFrom, 0);
    self->ownerHit = 0;
    self->ownerTimedOut = 0;
    self->hitVehicle = nullptr;
    self->launchOffset = self->firedFrom ? Subtract(*position, self->firedFrom->position) : Vec4{};
    self->launchPosition = *position;
    self->bodyFlags |= 4;
    entityAvatarProjectile_SetState(self, kProjectileState1);
}

// 0x82411220
void Common_util_82411220(AvatarProjectile* self)
{
    self->firingBlock = nullptr;
    self->isOrphaned = 1;
    self->firedFrom = nullptr;
    if (self->state || self->netObject)
    {
        LinkToWorld(self->world, &self->node);
    }
    else
    {
        self->stateFlags |= 4;
        Common_util_82384340(self, 0);
    }
}

// 0x824112C8. The Xbox doesn't check for a hit on nothing.
void Common_util_824112C8(AvatarProjectile* self, const Entity* entity)
{
    Entity* const actor = self->shooter;
    if (!actor || !entity)
        return;
    const int32_t kind = entity->targetKind;
    int32_t reaction = 2;
    if ((self->shooterKind | kind) != 6)
    {
        if (self->shooterKind != kind)
            return;
        const uint32_t flags = actor->strategy ? actor->strategy->searchFlags : 0;
        if (!(flags & 0x80000))
        {
            if (!(self->shooterKind & 6))
                return;
            reaction = 3;
        }
    }
    MoodReactionMessage message{};
    WorldMessage_Init(&message, kMsgActorMoodReaction);
    message.reaction = reaction;
    Send(actor, &message);
}

// 0x82411378
int32_t entityAvatarProjectile_Slot6_helper(AvatarProjectile* self, int32_t* ignoreShooter)
{
    constexpr uint32_t kLayers = 0x2010E8BE;
    constexpr float kReach = 15.0f;   // unk_82103870 + 8
    constexpr float kBackOff = -0.5f; // kVehicleCameraFixedSettings + 92
    constexpr float kLeastLengthSq = 0x1.AD7F2Ap-23f;
    Query query(self->world);
    WorldQuery* const entry = query.entry;
    query.Ignore(self);
    entry->collisionLayers = kLayers;

    VehicleBlock* const block = self->firingBlock;
    Entity* const shooter = self->firedFrom;
    Vec4 muzzle = self->position;
    Vec4 from = self->position;
    Vec4 way{};
    if (block)
    {
        if (void* const body = block->vehicle->rigidBody)
        {
            Matrix44 transform;
            Common_util_82967110(HavokEntity_Motion(body), Common_util_8295F158(HavokEntity_World(body)), &transform);
            hkVector4_setTransformedPos(&muzzle, &transform, &self->muzzleInBody);
            Vec4 rotation;
            hkQuaternion_setFromRotation(&rotation, &transform);
            way = Quat_Rotate(rotation, self->directionInBody);
            from = AddScaled(muzzle, way, kBackOff);
        }
        else
        {
            from = block->transform.r[3];
        }
    }
    else if (shooter)
    {
        from = shooter->position;
        query.Ignore(shooter);
    }
    if (shooter)
        muzzle = AddScaled(muzzle, shooter->velocity, shooter->frameTime * 0.0f);

    const float length = std::sqrt(Dot3(way, way));
    way = Scale(way, 1.0f / length);
    Vec4 to = AddScaled(muzzle, way, kReach);
    entry->resultCount = 0;
    const Vec4 span = Subtract(from, to);
    if (Dot3(span, span) > kLeastLengthSq && vehicleBlockJetEngine_util(entry->world, &from, &to, 0.1f, 0))
    {
        const WorldQueryIgnored ignore = WorldQuery_Ignore(entry);
        entry->resultCount = entityAvatarProjectile_Slot6_helper_82345F80(entry->world, &from, &to, entry->results, &ignore,
                                                                    entry->collisionLayers);
    }
    if (!entry->resultCount)
    {
        *ignoreShooter = 1;
        return 1;
    }

    float nearest = FLT_MAX;
    const WorldQueryResult* found = nullptr;
    const CastHit* foundHit = nullptr;
    Vec4 point{};
    for (int32_t i = 0; i < entry->resultCount; ++i)
    {
        const Array* const hits = entry->results[i].hits;
        const auto* const end = reinterpret_cast<const CastHit*>(hits->end);
        for (const auto* hit = reinterpret_cast<const CastHit*>(hits->begin); hit < end; ++hit)
        {
            if (block && hit->entity == shooter && hit->part)
            {
                if (HitsOwnBlock(self, *hit))
                    continue;
                const Entity* const actor = self->shooter;
                if (actor && IsLocal(actor) && !Common_util_82206CB0(actor) &&
                    (actor->body->flags->flags40 & 0x80))
                    return 2;
                // Its own vehicle only counts in front of the block, by the grid.
                const Vec4& turn = shooter->rotation;
                const float inverse = 1.0f / (turn.x * turn.x + turn.y * turn.y + turn.z * turn.z + turn.w * turn.w);
                const Vec4 back{-turn.x * inverse, -turn.y * inverse, -turn.z * inverse, turn.w * inverse};
                const auto* const other = reinterpret_cast<const VehicleBlock*>(Caff_Pointer(hit->part));
                const Vec4 cells =
                    Subtract(Common_util_82366DC0(&other->cell), Common_util_82366DC0(&block->cell));
                if (!(Dot3(Direction(cells), Quat_Rotate(back, way)) >= 0.5f))
                    continue;
            }
            const Vec4 away = Subtract(from, hit->position);
            const float distanceSq = Dot3(away, away);
            if (distanceSq < nearest)
            {
                nearest = distanceSq;
                found = &entry->results[i];
                foundHit = hit;
                point = hit->position;
            }
        }
    }
    if (found && IsLocal(self) && nearest < length * length)
    {
        Common_util_821D23E0(self, &point, nullptr, 0, 0);
        Class(self)->hitEntity(self, HitEntity(*found), foundHit, found->hits, 1);
        return 0;
    }
    *ignoreShooter = !(found && HitEntity(*found) == shooter);
    return 1;
}

// 0x82411A98
void Common_util_helper_82411A98(AvatarProjectile* self, const Vec4* position, Vec4* direction)
{
    if (!self->aimsAtLaunch || g_isOnline)
        return;
    if (!self->target && self->world)
    {
        float angle = 0.0f;
        self->target =
            entityAvatarProjectileTorpedile_util(self, position, direction, self->aimRange, self->aimAngle, &angle,
                                                 self->targetKinds, self->targetSearchFlags, self->shooterKind | 1);
    }
    const TargetBox* const box = self->target;
    if (!box)
        return;
    Vec4 middle = box->shape.base;
    middle.y += box->shape.axis.y * 0.5f;
    const Vec4 away = Subtract(middle, *position);
    const float time = std::sqrt(Dot3(away, away)) / self->flightSpeed;
    const Vec4 wanted = Direction(Subtract(AddScaled(middle, box->velocity, time), *position));
    const float turn = Math_Remap(Math_Acos(Dot3(*direction, wanted)), self->aimAngle, self->fullAimAngleScale * self->aimAngle,
                                  0.0f, 1.0f);
    *direction = Direction(AddScaled(*direction, Subtract(wanted, *direction), turn));
}

// 0x823AC578
CollisionContact* Common_util_823AC578(AvatarProjectile* self, Entity* entity, const Vec4* velocity, float scale,
                                       const CastHit* hit, uint32_t flags, void** part)
{
    const Vec4 impulse = Scale(*velocity, scale);
    const int32_t contactId = Common_util_822A0A30(self, nullptr, nullptr, nullptr);
    return actor_util_823A8A30(entity, hit->body, hit->part, self, nullptr, &hit->position, &hit->normal, hit->shapeKey,
                               &impulse, contactId, flags, part, 1.0f);
}

// 0x823AC618
bool Common_util_823AC618(const AvatarProjectile* self, const Entity* entity, const Vec4& point)
{
    const bool own =
        (self->firedFrom && entity == self->firedFrom) || (self->firingBlock && self->firingBlock->vehicle == entity);
    if (!own)
        return true;
    const Vec4 away = Subtract(Add(entity->position, self->launchOffset), point);
    if (Dot3(away, away) < 1.0f)
        return false;
    return Dot3(Direction(Subtract(point, self->launchPosition)), Direction(self->velocity)) >= 0.0f;
}

// 0x823AA040
bool Common_util_823AA040(InlineArray* array, const GameWorld* world, Entity* entity, int32_t always)
{
    if (!always && world->background == entity)
        return true;
    for (const auto* it = InlineArray_Begin<IgnoredEntity>(*array); it < InlineArray_End<IgnoredEntity>(*array); ++it)
        if (it->entity == entity)
            return false;
    auto* const added = static_cast<IgnoredEntity*>(InlineArray_Push(array));
    added->entity = entity;
    added->unk04 = 0.0f;
    return true;
}

// 0x823A5608. Goes through the same function-static params block as Common_util_823A5580 on the Xbox.
bool Common_util_823A5608(Entity* entity, const Vec4* point, const Vec4* normal)
{
    static ParticleSpawnParams params{}; // g_attachedFxSpawnParams
    Vector3_Store(params.position, *point);
    Vector3_Store(params.direction, *normal);
    params.flags = 33;
    return Common_util_82223698(entity, kCalloutHit, &params);
}

// 0x82416B00. The owner names its block; the other machines pick up where it hit, or that it ran out of time.
void entityAvatarProjectile_Slot5_helper(EntityAvatarProjectileNetObj* net)
{
    auto* const self = Projectile(net->linkedObject);
    if (!self)
        return;
    ProjectileNetFields* const fields = FieldsOf(net);
    if (NetObj_IsLocal(net) && self->firingBlock && self->firingBlock->netObject)
    {
        const NetObjKey key = self->firingBlock->netObject->key;
        Common_util_82356EC0(&fields->firingBlockKey, &key);
    }

    const auto hit = [self](const Vec4& position) {
        if (self->state != kProjectileState2)
            return;
        self->ownerHit = 1;
        self->ownerHitPosition = position;
    };
    if (!net->isOver)
    {
        const Vec4 position = ReadPosition(&fields->explosionPosition);
        if (!NearZero(position))
        {
            hit(position);
            net->isOver = 1;
        }
    }
    if (!net->isOver && EntityAvatarProjectileNetObj_util_82417278(net))
    {
        NetObjKey key;
        Common_util_82356E58(&key, &fields->hitVehicleKey);
        if (MultiplayerObject* const other = Class821638AC_FindNetObj(net->party->netObjects, &key))
        {
            const Vec4 position = ReadPosition(&static_cast<AvatarNetFields*>(other->fields)->position);
            hit(Add(position, ReadPosition(&fields->relativeExplosionPosition)));
            net->isOver = 1;
        }
        else
        {
            hit(ReadPosition(&fields->position));
        }
    }
    if (!net->isOver && fields->isExpired.vf14())
    {
        SetPosition(self, ReadPosition(&fields->position));
        if (self->state == kProjectileState2)
            self->ownerTimedOut = 1;
        net->isOver = 1;
    }
    if (net->isOver && self->state == kProjectileState0)
        NetField_SetBool(&fields->finishedUsing, true);
}

// 0x82416EE8. True too once 4 seconds went by.
bool entityAvatarProjectile_Slot5_helper_82416EE8(EntityAvatarProjectileNetObj* net)
{
    bool done = true;
    for (const auto& [key, machine] : net->party->activeMachines)
        if (!static_cast<uint8_t>(FieldsOf(net)->finishedUsing.vf13(machine)))
            done = false;
    if (net->overTime &&
        static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds()) - net->overTime > kResendTime)
        return true;
    return done;
}

// 0x82417000. A position too close to the origin to tell from none is moved off it.
void entityAvatarProjectile_SetState_helper_82417000(EntityAvatarProjectileNetObj* net, const Entity* hit)
{
    Vec4 position = reinterpret_cast<const Entity*>(net->linkedObject)->position;
    if (NearZero(position))
        position = Vec4{kNearZero, 0.0f, 0.0f, 0.0f};
    if (MultiplayerObject* const other = hit ? hit->netObject : nullptr)
    {
        const Vec4 offset = Subtract(position, hit->position);
        NetField_WritePosition(&FieldsOf(net)->relativeExplosionPosition, &offset.x);
        const NetObjKey key = other->key;
        Common_util_82356EC0(&FieldsOf(net)->hitVehicleKey, &key);
    }
    else
    {
        NetField_WritePosition(&FieldsOf(net)->explosionPosition, &position.x);
    }
    MarkOver(net);
}

// 0x82417170
void entityAvatarProjectile_WriteNetTransform(EntityAvatarProjectileNetObj* net)
{
    const auto* const entity = reinterpret_cast<const Entity*>(net->linkedObject);
    ProjectileNetFields* const fields = FieldsOf(net);
    NetField_WritePosition(&fields->position, &entity->position.x);
    NetField_WriteVec3Mag7(&fields->linearVelocity, &entity->velocity.x);
    NetField_WriteRotation(&fields->rotation, &entity->rotation);
}

// 0x82417278
bool EntityAvatarProjectileNetObj_util_82417278(EntityAvatarProjectileNetObj* net)
{
    const Vec4 offset = ReadPosition(&FieldsOf(net)->relativeExplosionPosition);
    NetObjKey key;
    Common_util_82356E58(&key, &FieldsOf(net)->hitVehicleKey);
    return !NearZero(offset) && key.isValid != 0;
}
