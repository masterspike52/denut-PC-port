#include "game/avatar_buggy.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/thread_context.h"
#include "game/actor_parts.h"
#include "game/actuator.h"
#include "game/avatar_buggy_net.h"
#include "game/avatar_callouts.h"
#include "game/avatar_projectile.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_nutty_acres_util.h"
#include "game/body_actions.h"
#include "game/collision_info.h"
#include "game/effect_manager.h"
#include "game/entity_math.h"
#include "game/entity_strategy.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/object_grid.h"
#include "game/props.h"
#include "game/scene_control_common.h"
#include "game/specospy_action.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_weapons.h"
#include "game/vehicle_core.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"
#include "game/world_query.h"

using nutty_acres::Bones;
using nutty_acres::kDown;
using nutty_acres::kUnitY;
using nutty_acres::Model;
using nutty_acres::Size;
using nutty_acres::Vec4_Add;
using nutty_acres::Vec4_AddScaled;
using nutty_acres::Vec4_Dot3;
using nutty_acres::Vec4_Length3;
using nutty_acres::Vec4_Scaled;
using nutty_acres::Vec4_Sub;

namespace
{
constexpr int32_t kBuggyType = 54;
constexpr int32_t kObjMsg139 = 139;
constexpr int32_t kCalloutLeaves = 77;
constexpr int32_t kCalloutFires = 96;
constexpr int32_t kCalloutHit = 156;
constexpr int32_t kCalloutThrownOff = 159;
constexpr uint16_t kNodeDriver = 17;
constexpr uint16_t kNodeMuzzle = 19;
constexpr const char* kActionOff = "Specospy (inactive)";
constexpr const char* kGravityOff = "Gravity Modifier (disabled)\n";
constexpr Vec4 kZero = {0.0f, 0.0f, 0.0f, 0.0f};

AvatarBuggy* AsBuggy(Object* object)
{
    return static_cast<AvatarBuggy*>(reinterpret_cast<Entity*>(object));
}

// How long is left once dt has gone, 0 at the least.
float CountDown(float left, float dt)
{
    return left - dt <= 0.0f ? 0.0f : left - dt;
}

// The box of what the actor is after, or null.
TargetBox* TargetOf(const Entity* actor)
{
    return actor && actor->mind ? actor->mind->target : nullptr;
}

// The entity its node hangs under, or null for one at the top of the tree.
Entity* ParentOf(const Entity* entity)
{
    EntityNode* const node = entity->node.parent;
    return node && node->parent ? Entity_FromNode(node) : nullptr;
}

// The middle of what the box is around, half its height above its base.
Vec4 MiddleOf(const TargetBox* box)
{
    Vec4 middle = box->shape.base;
    middle.y += box->shape.axis.y * 0.5f;
    return middle;
}

// Makes the action and adds it to the world.
template <typename Action, typename... Args>
Action* AddNewAction(GameWorld* world, Args... args)
{
    auto* const action = avatars_misc::NewAction<Action>(args...);
    nutty_acres::AddAction(&world->physics, action);
    return action;
}

template <typename Action>
void RemoveAction(GameWorld* world, Action*& action)
{
    if (!action)
        return;
    Common_util_8238EAB0(&world->physics, action);
    hkReferencedObject_removeReference(action);
    action = nullptr;
}

void EndGroundEffect(AvatarBuggy* self, GameWorld* world)
{
    if (!self->groundEffect)
        return;
    Common_util_821ED860(world->effectManager, self->groundEffect);
    self->groundEffect = nullptr;
}

// Lets go of its driver, who is gone or was thrown off.
void ForgetDriver(AvatarBuggy* self)
{
    self->driver = nullptr;
    self->driverPad = nullptr;
    self->intendedDriver = nullptr;
    if (self->holdsNoCarry)
    {
        self->holdsNoCarry = 0;
        --self->noCarryCount;
    }
    entityAvatarBuggy_SetActiveState(self, 0);
}

bool IsSet(const Vec4& v)
{
    return v.x != 0.0f || v.y != 0.0f || v.z != 0.0f;
}
} // namespace

// 0x823FAA18
const AvatarClass* EntityAvatarBuggy_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        entityAvatarBuggy_InitClass(&table);
        return table;
    }();
    return &objectClass;
}

// 0x823FAA60
void entityAvatarBuggy_InitClass(AvatarClass* objectClass)
{
    props_InitClass(objectClass);
    objectClass->getSize = entityAvatarBuggy_GetSize;
    objectClass->init = entityAvatarBuggy_Init;
    objectClass->destroy = entityAvatarBuggy_Destroy;
    objectClass->handleMessage = entityAvatarBuggy_HandleMessage;
    objectClass->createNetObject = entityAvatarBuggy_Slot4;
    objectClass->step = entityAvatarBuggy_Slot5;
    objectClass->stepAfterPhysics = EntityAvatarBuggyBoat_util_8222BD18;
}

// 0x823FAA00
void entityAvatarBuggy_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(AvatarBuggy);
    sizes->paramsSize = sizeof(AvatarBuggyParams);
}

// 0x823FAAE0
int32_t entityAvatarBuggy_Init(Object* object, const ObjCreateParams* createParams)
{
    constexpr uint32_t kGridFlag100 = 0x100;
    constexpr size_t kActionParams = 0x28; // in the asset flightParams names
    AvatarBuggy* const self = AsBuggy(object);
    const auto* const params = static_cast<const AvatarBuggyParams*>(createParams);

    self->holdsNoCarry = 0;
    self->ramStrength = 0.0f;
    auto* const flight = static_cast<float*>(Asset_Get(&params->flightParams, 0));
    for (int32_t i = 0; i < 4; ++i)
        self->throttleCosines[i] = Math_Cos_8221C298(flight[i]);
    self->minSpeed = flight[4];
    self->topSpeed = flight[5];
    self->maxPitch = flight[6];
    self->unkD8C = flight[7];
    self->unkD94 = flight[9];
    self->unkD90 = flight[8];
    std::memcpy(self->flightActionParams, reinterpret_cast<const uint8_t*>(flight) + kActionParams, sizeof(self->flightActionParams));
    Asset_Release(flight);

    self->breaksUpWhenStuck = params->breaksUpWhenStuck;
    self->stuckTime = params->stuckTime;
    self->stuckTimeLeft = params->stuckTime;
    self->stuckRadius = params->stuckRadius;
    self->stuckPosition = self->position;
    self->canFire = params->canFire;
    self->aimAngle = params->aimAngle;
    self->unkD48 = params->unk2F4;
    self->burstShotCount = params->burstShotCount;
    self->burstInterval = params->burstInterval;
    self->isInBurst = 0;
    self->shotInterval = params->shotInterval;
    self->wantsToFire = 0;
    self->burstTimeLeft = 0.0f;
    self->burstShotsFired = 0;
    self->shotTimeLeft = 0.0f;
    self->fireRangeSquared = params->fireRange * params->fireRange;
    if (self->canFire)
        Common_util_822E8258(&Model(self)->objectValues, 0, 1);
    self->projectileParams = params->projectileParams;
    self->killsThrownGruntbot = params->killsThrownGruntbot;
    self->deathRoutineTime = params->deathRoutineTime;
    self->throwDamageShare = params->throwDamageShare;
    self->throwImpulseScale = params->throwImpulseScale;
    self->flyingUprightStrength = params->flyingUprightStrength;
    self->uprightStrength = params->uprightStrength;
    self->centreOfMassDrop = params->centreOfMassDrop;
    self->thrownDriver = nullptr;
    self->knockTime = params->knockTime;
    self->engineSoundState = kBuggySoundOff;
    self->outOfControlTime = 0.0f;
    entityAvatarBuggy_Init_helper_823FEDA0(self);
    if (params->groundEffectAssets)
        self->groundEffectAssets = static_cast<const AssetId*>(Asset_Get(&params->groundEffectAssets, 0));
    self->groundEffectMaterial = kBuggyNoSurface;
    entityAvatarBuggy_SetActiveState(self, 0);
    if (params->driverParams)
        entityAvatarBuggy_Init_helper(self, params);
    self->gridEntry.typeBits |= kGridFlag100;
    return 1;
}

// 0x823FEDA0. The Xbox goes on without the memory.
void entityAvatarBuggy_Init_helper_823FEDA0(AvatarBuggy* self)
{
    constexpr int32_t kGroups = 4;
    constexpr int32_t kQueued = 8;
    constexpr int32_t kTails = 4;
    if (auto* const sounds = static_cast<Entity_1390*>(Mem_Alloc(sizeof(Entity_1390))))
    {
        sounds->world = nullptr;
        sounds->maxGroups = kGroups;
        sounds->groupCount = 0;
        sounds->groups.previous = nullptr;
        sounds->groups.next = nullptr;
        sounds->queuedCount = 0;
        sounds->maxQueued = kQueued;
        sounds->queued = static_cast<Entity_1390_Queued*>(Mem_Alloc(kQueued * sizeof(Entity_1390_Queued)));
        sounds->maxTails = kTails;
        sounds->tailCount = 0;
        sounds->tails = static_cast<Entity_1390_Tail*>(Mem_Alloc(kTails * sizeof(Entity_1390_Tail)));
        for (int32_t i = 0; i < kTails; ++i)
        {
            sounds->tails[i].handle = nullptr;
            sounds->tails[i].firstSound = nullptr;
            sounds->tails[i].secondSound = nullptr;
        }
        self->sounds = sounds;
    }
    else
    {
        self->sounds = nullptr;
    }
    self->smoothedThrottle = 0.0f;
    self->engineKneeThrottle = 0.11f;
    self->engineLevelAtRest = 0.0f;
    self->engineLevelBelowKnee = 0.85000002f;
    self->engineLevelAboveKnee = 0.25f;
    self->engineLevelAtFull = 1.0f;
    self->throttleFollowRate = 0.1f;
}

// 0x823FB328
void entityAvatarBuggy_Init_helper(AvatarBuggy* self, const AvatarBuggyParams* params)
{
    constexpr uint32_t kFlag10 = 0x10;
    if (!params->driverParams)
        return;
    // Without a model the Xbox adds whatever was on its stack.
    Vec4 position{};
    Common_util_823FB140(self, &position, nullptr);
    position = Vec4_Add(position, self->position);
    float angles[3];
    Common_util_82217FD0(self, angles);
    Object* const driver = World_SpawnObjectFromAssetUnscaled(
        reinterpret_cast<GameWorld*>(Caff_Pointer(params->worldAddress)), &position, angles, &params->driverParams, nullptr,
        params->driverStrategy ? &params->driverStrategy : nullptr, self->gameRef, !self->leavingGameRef && self->gameRef ? 1 : 0, self->typeBits);
    self->driver = reinterpret_cast<Entity*>(driver);
    self->typeBits &= ~kFlag10;
}

// 0x823FAD18
void entityAvatarBuggy_Destroy(Object* object)
{
    AvatarBuggy* const self = AsBuggy(object);
    auto** const end = InlineArray_End<AvatarProjectile*>(self->projectiles);
    for (auto** projectile = InlineArray_Begin<AvatarProjectile*>(self->projectiles); projectile < end; ++projectile)
        Common_util_82411220(*projectile);
    InlineArray_Free(&self->projectiles);
    if (self->sounds)
    {
        entityAvatarBuggy_util_823A1778(self->sounds);
        Mem_Free(self->sounds);
        self->sounds = nullptr;
    }
    if (self->groundEffectAssets)
        Asset_Release(const_cast<AssetId*>(self->groundEffectAssets));
}

// 0x823FAD90
void entityAvatarBuggy_HandleMessage(Object* object, void* message)
{
    constexpr uint32_t kBodyProperty = 0x2018;
    constexpr float kGravity = -1.0f;
    constexpr int32_t kBoxKind = 4;
    AvatarBuggy* const self = AsBuggy(object);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsert:
    {
        GameWorld* const world = static_cast<const WorldMessageWorld*>(message)->world;
        entityAvatarBuggy_CreateObjectsFromTemplate(self, world);
        if (self->sounds)
            entityAvatarBuggy_util_823A1C40(self->sounds, world);
        break;
    }
    case kObjMsgAvatarSceneInsertHavok:
    {
        GameWorld* const world = self->world;
        void* const body = self->rigidBody;
        hkpWorldObject_AddProperty(body, kBodyProperty, 1);
        if (self->buggyKind == kBuggyCar || self->buggyKind == kBuggyPolice)
            entityAvatarBuggy_CreatePhantom(self, world);
        self->flightAction = AddNewAction<SpecospyAction>(world, body, world);
        reinterpret_cast<SpecospyParams*>(self->flightAction->specospyParams)->weightsHeld = 0.0f;
        self->gravityModifier = AddNewAction<GravityModifierAction>(world, body, kGravity);
        self->gravityModifier->isActive = 0;
        self->gravityModifier->name = kGravityOff;
        break;
    }
    case kObjMsgSceneAvatarInserted:
        if (self->driver && static_cast<const WorldMessageAvatarInserted*>(message)->object == self->driver)
        {
            VehicleMessageEntity enter{};
            WorldMessage_Init(&enter, kMsgBanjoActorEnterBuggy);
            enter.entity = self;
            projectile::Send(self->driver, &enter);
        }
        break;
    case kObjMsgSceneAvatarRemoved:
    {
        const auto* const removed = static_cast<const WorldMessageAvatarInserted*>(message);
        if (self->driver && removed->object == self->driver)
            ForgetDriver(self);
        if (self->thrownDriver && removed->object == self->thrownDriver)
            self->thrownDriver = nullptr;
        if (removed->object == static_cast<Entity*>(self))
            entityAvatarBuggy_ReleaseWorldObjects(self, removed->world);
        auto** const end = InlineArray_End<AvatarProjectile*>(self->projectiles);
        for (auto** projectile = InlineArray_Begin<AvatarProjectile*>(self->projectiles); projectile < end; ++projectile)
        {
            if (static_cast<Entity*>(*projectile) == removed->object)
                InlineArray_Remove_822ED9F0(&self->projectiles, projectile);
        }
        break;
    }
    case kObjMsgSceneBegin:
    {
        self->centerOfMassShift = {0.0f, self->centreOfMassDrop * self->modelScale * self->capsuleHeight * self->scaleZ, 0.0f, 0.0f};
        self->shiftsCenterOfMass = 1;
        self->takesCenterOfMass = 1;
        TargetShape shape;
        Common_util_821E37E8(self, &shape);
        Common_util_823A0968(&self->world->targets, self, kBoxKind, 0, 1, &shape, 1, 1);
        break;
    }
    case kObjMsg139:
        if (static_cast<const WorldMessageObject*>(message)->object == static_cast<Entity*>(self) && self->driver)
            entityAvatarBuggy_util_823FB408(self);
        break;
    case kObjMsgEffectGenerateDone:
        if (self->driver)
            projectile::Send(self->driver, message);
        break;
    default:
        break;
    }
    props_HandleMessage(object, message);
}

// 0x823FD100
MultiplayerObject* entityAvatarBuggy_Slot4(MultiplayerSession* party)
{
    void* const block = Mem_Alloc(sizeof(EntityAvatarBuggyNetObj));
    return block ? new (block) EntityAvatarBuggyNetObj(party) : nullptr;
}

// 0x821F4410
void entityAvatarBuggy_Slot5(Entity* entity, GameWorld* world)
{
    AvatarBuggy* const self = AsBuggy(entity);
    if (TargetBox* const box = self->targetBox)
    {
        TargetShape shape = box->shape;
        shape.base = self->position;
        Common_util_8222BC70(box, &shape, &self->velocity);
    }

    self->isDriverDoneTurning = 0;
    if (const TargetBox* const target = TargetOf(self->driver))
    {
        Entity* const wanted = target->entity;
        const Entity* const parent = ParentOf(wanted);
        const auto* const end = InlineArray_End<CollisionContactRecord>(self->collisionInfo.records);
        for (const auto* record = InlineArray_Begin<CollisionContactRecord>(self->collisionInfo.records); record < end; ++record)
        {
            if (record->otherEntity == wanted || (parent && record->otherEntity == parent))
            {
                self->isDriverDoneTurning = 1;
                break;
            }
        }
    }

    entityAvatarBuggy_Slot5_helper(self);
    entityAvatarBuggy_Slot5_helper_823FCB38(self);
    if (self->outOfControlTime != 0.0f)
        self->outOfControlTime = CountDown(self->outOfControlTime, self->frameTime);
    if (self->sounds)
        entityAvatarBuggy_util_82234E38(self->sounds, self->frameTime);
    if (self->groundEffectAssets)
        entityAvatarBuggy_Slot5_helper_823FCC40(self);
    props_Slot5(self, world);

    const Entity_AC0Props& props = self->props;
    self->hitStrength = props.lastDamage;
    if (self->hitStrength != 0.0f && props.strength > 0.0f)
    {
        const float share = self->hitStrength / props.strength;
        Common_util_82223698(self, kCalloutHit, nullptr);
        if (share > self->throwDamageShare)
            self->throwsDriver = 1;
    }
}

// 0x8222BD18
void EntityAvatarBuggyBoat_util_8222BD18(Entity* entity, GameWorld* world)
{
    AvatarBuggy* const self = AsBuggy(entity);
    if (self->driver && !Common_util_822012A8(self->driver))
    {
        if (!self->isHeldInPlace && world->levelNumber != 1)
        {
            self->stopsActuator = 1;
            self->holdsTarget = 0;
            self->hasNewTarget = 1;
            self->movesToTarget = 1;
            self->turnsToTarget = 1;
            self->targetLinearDamping = 1.0f;
            self->unk5E4 = 0.69999999f;
            self->targetLinearPeriod = 0.0f;
            self->targetAngularDamping = 1.0f;
            self->targetTorqueSmoothing = 0.69999999f;
            self->targetAngularPeriod = 0.0f;
            self->targetPosition = self->position;
            self->targetRotation = self->rotation;
            self->isHeldInPlace = 1;
        }
    }
    else
    {
        if (self->isHeldInPlace)
        {
            self->hasNewTarget = 0;
            self->stopsActuator = 1;
            self->holdsTarget = 0;
            self->isHeldInPlace = 0;
        }
        hkpEntity_Activate(self->rigidBody);
        Group8222BD18_823FC410(self);
        Group8222BD18(self);
        const bool flying = self->activeState > 0 && self->activeState <= 2;
        if (SpecospyAction* const action = self->flightAction)
        {
            const int32_t on = flying && self->outOfControlTime <= 0.0f;
            if (on && on != action->isFlying)
                action->startsFlying = 1;
            action->isFlying = on;
            action->name = on ? "Specospy (ACTIVE)" : kActionOff;
        }
        if (GravityModifierAction* const gravity = self->gravityModifier)
        {
            const int32_t on = flying && (self->buggyKind == kBuggyPolice || self->outOfControlTime <= 0.0f) &&
                               self->buggyKind != kBuggyBoat;
            gravity->isActive = on;
            gravity->name = on ? "Gravity Modifier (ACTIVE)\n" : kGravityOff;
        }
        Group8222BD18_823FC090(self);
    }

    if (self->driver && self->throwsDriver)
        entityAvatarBuggy_util_823FB408(self);
    if (self->leavesWithDriver)
    {
        Common_util_82223698(self, kCalloutLeaves, nullptr);
        Common_util_82384340(self, 0);
        if (self->driver)
            Common_util_82384340(self->driver, 0);
        return;
    }
    avatar_Slot6(self, world);
    Common_util_823703C0(self);
    Common_util_821DD6A0(self);
}

// 0x823FB140
void Common_util_823FB140(const Entity* buggy, Vec4* position, float* angles)
{
    const EntityAudioPoint10* const node = avatar_FindModelNodeById(buggy, kNodeDriver);
    if (!node)
        return;
    if (position)
        Common_util_821EE470(node, Matrix4_GetIdentity(), Bones(buggy), position);
    if (angles)
        actorBody_util(node, Matrix4_GetIdentity(), Bones(buggy), angles);
}

// 0x823FB228
void entityAvatarBuggy_SetActiveState(Entity* buggy, int32_t state)
{
    AvatarBuggy* const self = AsBuggy(buggy);
    ModelInstance* const model = Model(self);
    switch (state)
    {
    case 0:
        self->hasNewTarget = 0;
        self->stopsActuator = 1;
        self->holdsTarget = 0;
        if (self->world && model)
            Common_util_823A8E90(self->world, model, "active");
        self->props.takesDamage = 1;
        break;
    case 1:
    case 2:
        if (self->world && model)
            Common_util_823A8DB8(self->world, model, "active", 0.0f);
        self->props.takesDamage = 1;
        if (self->engineSoundState == kBuggySoundStop)
            self->engineSoundState = kBuggySoundRuns;
        else if (self->engineSoundState == kBuggySoundOff)
            self->engineSoundState = kBuggySoundStart;
        break;
    case 3:
        self->props.takesDamage = 0;
        break;
    default:
        break;
    }
    if (state == 0 || state == 3)
    {
        if (self->engineSoundState == kBuggySoundStart)
            self->engineSoundState = kBuggySoundOff;
        else if (self->engineSoundState == kBuggySoundRuns)
            self->engineSoundState = kBuggySoundStop;
    }
    self->activeState = state;
}

// 0x823FB408
void entityAvatarBuggy_util_823FB408(AvatarBuggy* self)
{
    Entity* const driver = self->driver;
    self->thrownDriver = driver;
    Common_util_82223698(driver, kCalloutThrownOff, nullptr);
    WorldMessage detach;
    WorldMessage_Init(&detach, kMsgBanjoActorDetachFromBuggy);
    Object* const state = driver->body->stateObject;
    state->objectClass->handleMessage(state, &detach);
    ForgetDriver(self);
    self->throwsDriver = 0;
}

// 0x823FB4B8
void entityAvatarBuggy_util_823FB4B8(AvatarBuggy* self)
{
    const Entity* const thrown = self->thrownDriver->body->entity;
    void* const body = thrown->rigidBody;
    if (!body)
        return;
    if (self->killsThrownGruntbot)
    {
        VehicleMessageFloat death{};
        WorldMessage_Init(&death, kMsgBanjoActorGruntbotActivateDeathRoutine);
        death.unk04 = self->deathRoutineTime;
        projectile::Send(self->thrownDriver, &death);
    }
    Vec4 away = Vec4_Sub(thrown->position, self->throwOrigin);
    away.y = 0.0f;
    away = Vec3_Normalize(away);
    away.y = scene_control::Random() * 2.5999999f + 0.40000001f;
    const Vec4 impulse = Vec4_Scaled(Vec3_Normalize(away), self->hitStrength * self->throwImpulseScale * thrown->mass);
    hkpRigidBody_applyLinearImpulse(body, &impulse);
}

// 0x823FB660
void entityAvatarBuggy_CreateObjectsFromTemplate(AvatarBuggy* self, GameWorld* world)
{
    constexpr int32_t kMostProjectiles = 30;
    if (!self->projectileParams)
        return;
    auto* const params = static_cast<AvatarProjectileParams*>(Asset_AllocCopy(&self->projectileParams));
    if (!params)
        return;
    params->worldAddress = Caff_Address(world);
    params->firedFrom = Caff_Address(static_cast<Entity*>(self));
    if (self->shotInterval != 0.0f)
        self->projectileCount = static_cast<int32_t>(params->flightTime / self->shotInterval);
    self->projectileCount = std::clamp(self->projectileCount, 1, kMostProjectiles);
    InlineArray_Init(&self->projectiles, sizeof(AvatarProjectile*), self->projectileCount, 0);
    for (int32_t i = 0; i < self->projectileCount; ++i)
    {
        Object* const projectile =
            Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, nullptr);
        *static_cast<AvatarProjectile**>(InlineArray_Push(&self->projectiles)) =
            static_cast<AvatarProjectile*>(reinterpret_cast<Entity*>(projectile));
    }
    Mem_Free(params);
}

// 0x823FB758
int32_t EntityAvatarBuggyNetObj_util(AvatarBuggy* self)
{
    auto** const end = InlineArray_End<AvatarProjectile*>(self->projectiles);
    auto** const ready = std::find_if(InlineArray_Begin<AvatarProjectile*>(self->projectiles), end,
                                      [](const AvatarProjectile* it) { return it->state == kProjectileState0; });
    if (ready == end || !*ready)
        return 0;
    Vec4 position;
    Vec4 rotation;
    Vec4 direction;
    if (!EntityAvatarBuggyNetObj_util_823FB8E8(self, &position, &rotation, &direction))
        return 0;

    Entity* const driver = self->driver;
    const Entity_AC0* const strategy = driver->strategy;
    const uint32_t kinds = strategy ? strategy->targetKinds : 0;
    const uint32_t flags = strategy ? strategy->searchFlags : 0;
    Common_util_82410E60(*ready, &position, &rotation, &direction, &kZero, kinds, flags, driver, TargetOf(driver),
                         false);
    if (projectile::IsLocal(self) && self->netObject)
        Common_util_826171E8(&EntityAvatarBuggyNetObj_Fields(self->netObject)->activation);
    Common_util_82223698(self, kCalloutFires, nullptr);
    return 1;
}

// 0x823FB8E8
bool EntityAvatarBuggyNetObj_util_823FB8E8(const Entity* buggy, Vec4* position, Vec4* rotation, Vec4* direction)
{
    const EntityAudioPoint10* const node = avatar_FindModelNodeById(buggy, kNodeMuzzle);
    if (!node)
        return false;
    const EntityBones* const bones = Bones(buggy);
    Common_util_821EE470(node, &buggy->transform, bones, position);
    vehicleBlockBlower_util_82253BB8(node, &buggy->transform, bones, rotation);
    vehicleBlockBlower_util_822540A8(node, &buggy->transform, bones, direction, nullptr);
    *direction = Vec3_Normalize(*direction);
    return true;
}

// 0x823FBA28. A burst starts once its driver has faced the target for 0.2, and one shot follows another by
// shotInterval.
void Group8222BD18(AvatarBuggy* self)
{
    constexpr float kFarSq = 900.0f;
    constexpr float kAimTime = 0.2f;
    Entity* const driver = self->driver;
    if (!driver || !self->canFire)
        return;
    const TargetBox* const target = TargetOf(driver);
    if (self->burstTimeLeft != 0.0f)
        self->burstTimeLeft = CountDown(self->burstTimeLeft, driver->frameTime);
    if (self->shotTimeLeft != 0.0f)
        self->shotTimeLeft = CountDown(self->shotTimeLeft, driver->frameTime);

    if (self->isInBurst)
    {
        if (self->burstShotsFired >= self->burstShotCount)
        {
            self->burstShotsFired = 0;
            self->burstTimeLeft = self->burstInterval;
            self->isInBurst = 0;
            return;
        }
        if (self->shotTimeLeft > 0.0f)
            return;
    }
    else
    {
        if (!self->wantsToFire || !target)
            return;
        const Vec4& base = target->shape.base;
        const Vec4 apart = Vec4_Sub(self->position, base);
        if (self->fireRangeSquared != 0.0f && !(Vec4_Dot3(apart, apart) < self->fireRangeSquared))
            return;
        if (!(self->burstTimeLeft <= 0.0f))
            return;
        const Vec4 toBase = Vec4_Sub(driver->position, base);
        const float ahead = Math_Remap(Vec4_Dot3(toBase, toBase), 0.0f, kFarSq, 0.25f, 0.5f);
        float angles[3];
        Common_util_82217FD0(driver, angles);
        const Vec4 facing = Vec3_Normalize(Common_util_82208AE8(kZero, angles[1], 1.0f));
        Vec4 wanted = Vec4_Sub(Vec4_AddScaled(MiddleOf(target), target->velocity, ahead), driver->position);
        wanted.y = 0.0f;
        const bool aimed = Vec4_Dot3(facing, Vec3_Normalize(wanted)) > Math_Cos_8221C298(self->aimAngle);
        self->aimedTime = aimed ? self->aimedTime + self->frameTime : 0.0f;
        if (!(self->aimedTime > kAimTime))
            return;
        self->aimedTime = 0.0f;
        self->isInBurst = 1;
    }

    if (Group8222BD18_823FBD28(self))
    {
        ++self->burstShotsFired;
        self->shotTimeLeft = self->shotInterval;
        EntityAvatarBuggyNetObj_util(self);
    }
}

// 0x823FBD28. Only bodies that can move are in the way.
int32_t Group8222BD18_823FBD28(AvatarBuggy* self)
{
    constexpr int32_t kPassedTag = 327; // what a police buggy shoots through
    constexpr uint8_t kMotionKeyframed = 6;
    constexpr uint8_t kMotionFixed = 7;
    constexpr float kRadius = 0.25f; // without a projectile
    Entity* const driver = self->driver;
    const TargetBox* const target = TargetOf(driver);
    if (!target)
        return 1;
    Entity* const wanted = target->entity;
    Entity* const parent = ParentOf(wanted);
    Vec4 from;
    Vec4 rotation;
    Vec4 direction;
    if (!EntityAvatarBuggyNetObj_util_823FB8E8(self, &from, &rotation, &direction))
        return 0;

    projectile::Query query(driver->world);
    auto** const first = InlineArray_Begin<AvatarProjectile*>(self->projectiles);
    const float radius = first < InlineArray_End<AvatarProjectile*>(self->projectiles) ? Size(*first) : kRadius;
    query.Ignore(driver);
    query.Ignore(self);
    query.Ignore(wanted);
    if (parent)
        query.Ignore(parent);
    const int32_t results = query.Cast(from, MiddleOf(target), radius);
    for (int32_t i = 0; i < results; ++i)
    {
        const CastHit& hit = query.First(i);
        if (!hit.body)
            continue;
        const uint8_t motion = HavokEntity_MotionType(hit.body);
        if (motion == kMotionKeyframed || motion == kMotionFixed)
            continue;
        const auto* const entity = static_cast<const Entity*>(hit.entity);
        if (self->buggyKind != kBuggyPolice || !entity || entity->tag != kPassedTag)
            return 0;
    }
    return 1;
}

// 0x823FBF58
void entityAvatarBuggy_Slot5_helper(AvatarBuggy* self)
{
    constexpr uint32_t kContactFlag1 = 1;
    constexpr uint32_t kContactFlag4 = 4;
    constexpr float kLeast = 10.0f;
    Entity* const driver = self->driver;
    const CollisionContact* hardest = nullptr;
    float most = 0.0f;
    const auto* const end = InlineArray_End<CollisionContact>(self->collisionInfo.contacts);
    for (const auto* contact = InlineArray_Begin<CollisionContact>(self->collisionInfo.contacts); contact < end; ++contact)
    {
        if (static_cast<const Entity*>(contact->otherEntity)->type != kBuggyType &&
            (self->countsAnyContact || (self->unkBDC && (contact->flags & kContactFlag1))))
        {
            self->hasHitSomething = 1;
            return;
        }
        if (!(contact->flags & kContactFlag4) && contact->impulse >= kLeast && contact->impulse > most)
        {
            hardest = contact;
            most = contact->impulse;
        }
    }
    if (!hardest)
        return;
    const LevelScript* const script = Level_CurrentScript();
    if ((script && script->isReplay) || !driver)
        return;
    VehicleMessageImpact impact{};
    WorldMessage_Init(&impact, kVehicleMsgVehicleImpact);
    impact.impact = Vec4_Scaled(hardest->normal, hardest->impulse);
    impact.side = Vehicle_util_82216C78(self, &impact.impact);
    projectile::Send(driver, &impact);
}

// 0x823FC090
void Group8222BD18_823FC090(AvatarBuggy* self)
{
    constexpr float kLeastTurn = 0.0099999998f;
    if (!(self->outOfControlTime <= 0.0f) && self->buggyKind != kBuggyPolice)
        return;
    void* const body = self->rigidBody;
    const float strength = self->activeState == 1 || self->activeState == 2 ? self->flyingUprightStrength : self->uprightStrength;
    const Vec4 normal = IsSet(self->groundNormal) ? Vec3_Normalize(self->groundNormal) : kUnitY;
    const Vec4 axis = Vec3_Cross(Quat_Rotate(HavokRigidBody_Rotation(body), kUnitY), normal);
    if (!(Vec4_Length3(axis) > kLeastTurn))
        return;
    Matrix44 inertia;
    HavokMotion_Vf6(HavokEntity_Motion(body), &inertia);
    Vec4 torque;
    hkVector4_setRotatedDir_8291BCF0(&torque, &inertia, &axis);
    torque = Vec4_Scaled(torque, strength);
    Common_util_82257300(body, self->frameTime, &torque);
}

// 0x8229E630
void entityAvatarBuggy_HandleMessage_helper_8229E630(const Entity* entity, float* z, float* x, float* y)
{
    const float scale = entity->modelScale * entity->scaleZ;
    if (z)
        *z = (entity->localBoxMax.z - entity->localBoxMin.z) * scale;
    if (x)
        *x = (entity->localBoxMax.x - entity->localBoxMin.x) * scale;
    if (y)
        *y = (entity->localBoxMax.y - entity->localBoxMin.y) * scale;
}

// 0x823FC270. The rays start at its front corners and the middle of its back.
void entityAvatarBuggy_CreatePhantom(AvatarBuggy* self, GameWorld* world)
{
    float x;
    float y;
    float z;
    entityAvatarBuggy_HandleMessage_helper_8229E630(self, &z, &x, &y);
    self->groundRayStarts[0] = {x * 0.5f, 0.0f, z * 0.5f, 0.0f};
    self->groundRayStarts[1] = {x * -0.5f, 0.0f, z * 0.5f, 0.0f};
    self->groundRayStarts[2] = {0.0f, 0.0f, z * -0.5f, 0.0f};
    self->halfExtents = {x * 0.5f, y * 0.5f, z * 0.5f, 0.0f};
    self->unkC80 = y * -0.40000001f;
    entityAvatarBuggy_util_823FCE48(self->groundBox, self);
    self->groundPhantom = static_cast<HavokAabbPhantom*>(avatars_misc::NewPhantom(self->groundBox[0], self->groundBox[1]));
    hkpWorld_AddPhantom(world->physics.havokWorld, self->groundPhantom);
}

// 0x823FC410
void Group8222BD18_823FC410(AvatarBuggy* self)
{
    constexpr int32_t kRays = 3;
    constexpr float kBelow = 0.5f; // how much further down groundPoint is than what the rays met
    const Vec4 position = self->position;
    self->hasGround = 0;
    self->groundMaterial = kBuggyNoSurface;
    if (self->groundPhantom)
    {
        const void* const driverBody = self->driver ? self->driver->rigidBody : nullptr;
        const Vec4 down = Quat_Rotate(self->rotation, kDown);
        const Vec4 up = Quat_Rotate(self->rotation, kUnitY);
        const Vec4 base = Vec4_AddScaled(position, down, self->capsuleBase.y * (self->modelScale * self->scaleZ));
        const float plane = -Vec4_Dot3(base, down);

        entityAvatarBuggy_util_823FCE48(self->groundBox, self);
        Vec4 from[kRays];
        Vec4 to[kRays];
        for (int32_t i = 0; i < kRays; ++i)
        {
            from[i] = Vec4_Add(position, Quat_Rotate(self->rotation, self->groundRayStarts[i]));
            to[i] = Vec4_AddScaled(from[i], up, -self->halfExtents.y);
            for (const Vec4& point : {from[i], to[i]})
            {
                Vec4& low = self->groundBox[0];
                Vec4& high = self->groundBox[1];
                low = {std::min(low.x, point.x), std::min(low.y, point.y), std::min(low.z, point.z),
                       std::min(low.w, point.w)};
                high = {std::max(high.x, point.x), std::max(high.y, point.y), std::max(high.z, point.z),
                        std::max(high.w, point.w)};
            }
        }
        hkpAabbPhantom_SetAabb(self->groundPhantom, self->groundBox);

        int32_t hits = 0;
        for (int32_t i = 0; i < kRays; ++i)
        {
            CastHit hit{};
            if (!World_PhantomRayHit(self->groundPhantom, from[i], to[i], &hit) || !hit.body || hit.body == self->rigidBody ||
                hit.body == driverBody)
                continue;
            ++hits;
            self->groundMaterial = hit.surface;
            // The normal of the step before counts as one more.
            self->groundNormal = Vec4_Add(self->groundNormal, hit.normal);
            const float distance = std::fabs(Vec4_Dot3(down, hit.position) + plane);
            if (!self->hasGround || distance < self->groundDistance)
            {
                self->groundDistance = distance;
                self->hasGround = 1;
            }
        }
        if (self->hasGround)
        {
            self->groundNormal = Vec4_Scaled(self->groundNormal, 1.0f / static_cast<float>(hits));
            self->groundPoint = Vec4_AddScaled(base, self->groundNormal, -self->groundDistance - kBelow);
        }
        else
        {
            self->groundMaterial = kBuggyNoSurface;
        }
    }

    if (!self->hasGround)
    {
        self->groundDistance = 0.0f;
        self->groundNormal = kUnitY;
        if (self->buggyKind == kBuggyPlane)
        {
            if (const TargetBox* const target = TargetOf(self->driver))
            {
                const Vec4 toTarget = Vec3_Normalize(Vec4_Sub(target->shape.base, position));
                self->groundNormal = Vec3_Cross(toTarget, Vec3_Cross(toTarget, kDown));
            }
        }
    }

    float height;
    LevelWater* const water = self->world->water;
    if (water && Common_util_8221D328(water, &self->position.x, &height, nullptr, 0))
    {
        const float distance = position.y - self->capsuleBase.y * (self->modelScale * self->scaleZ) - height;
        if (distance < self->groundDistance || !self->hasGround)
        {
            self->hasGround = 1;
            self->groundDistance = distance;
            self->groundNormal = kUnitY;
            self->groundMaterial = kBuggyWaterSurface;
            self->groundPoint = {position.x, height, position.z, 0.0f};
        }
    }
    if (self->thrownDriver)
    {
        entityAvatarBuggy_util_823FB4B8(self);
        self->thrownDriver = nullptr;
    }
}

// 0x823FCB38. It breaks into squares each step until it's gone.
void entityAvatarBuggy_Slot5_helper_823FCB38(AvatarBuggy* self)
{
    if (!self->checksStuck || !self->breaksUpWhenStuck)
    {
        self->isBreakingUp = 0;
    }
    else
    {
        const Vec4 moved = Vec4_Sub(self->position, self->stuckPosition);
        if (Vec4_Dot3(moved, moved) > self->stuckRadius * self->stuckRadius)
        {
            self->stuckTimeLeft = self->stuckTime;
            self->stuckPosition = self->position;
            self->isBreakingUp = 0;
        }
        else if (self->stuckTimeLeft != 0.0f)
        {
            self->stuckTimeLeft = CountDown(self->stuckTimeLeft, self->frameTime);
            if (self->stuckTimeLeft == 0.0f)
                self->isBreakingUp = 1;
        }
    }
    if (self->isBreakingUp)
        new EntityBreakUpEffect(self->world, self, 1, 0, nullptr, nullptr, nullptr, nullptr);
}

// 0x823FCC40
void entityAvatarBuggy_Slot5_helper_823FCC40(AvatarBuggy* self)
{
    constexpr float kAbove = 0.5f;
    constexpr float kLeastTime = 0.1f; // between two materials
    GameWorld* const world = self->world;
    if (!self->hasGround || self->groundMaterial == kBuggyNoSurface)
    {
        EndGroundEffect(self, world);
        return;
    }
    const Vec4 position = Vec4_AddScaled(self->groundPoint, self->groundNormal, kAbove);
    if (self->groundMaterial != self->groundEffectMaterial)
    {
        if (self->groundEffectDelay != 0.0f)
            self->groundEffectDelay = CountDown(self->groundEffectDelay, self->frameTime);
        if (self->groundEffectDelay == 0.0f)
        {
            EndGroundEffect(self, world);
            const AssetId* const effect = &self->groundEffectAssets[self->groundMaterial];
            if (self->groundMaterial != kBuggyWaterSurface && *effect)
                self->groundEffect = World_SpawnEffect(world, effect, &position, -1.0f, &self->groundNormal, nullptr, nullptr,
                                                 nullptr);
            self->groundEffectMaterial = self->groundMaterial;
            self->groundEffectDelay = kLeastTime;
        }
    }
    if (self->groundEffectMaterial == kBuggyWaterSurface)
    {
        if (self->collisionInfo.effects.mayPlay && !entityAvatarBuggy_util_822A2A98(self))
            entityAvatarBuggy_util(self, self->modelScale * self->capsuleRadius * self->scaleZ, self->groundPoint, self->velocity);
    }
    else if (self->groundEffect)
    {
        Effect* const effect = self->groundEffect->instance->ownerEffect;
        effect->position = position;
        effect->placedPosition = position;
        effect->axis = self->groundNormal;
        effect->placedAxis = self->groundNormal;
    }
}

// 0x823FCE48
void entityAvatarBuggy_util_823FCE48(Vec4* out, const Entity* buggy)
{
    Vec4 min;
    Vec4 max;
    avatar_GetWorldAabb(buggy, &min, &max);
    const float height = max.y - min.y;
    const Vec4 down = Quat_Rotate(buggy->rotation, kDown);
    out[0] = Vec4_AddScaled(min, down, height * 0.5f);
    out[1] = Vec4_AddScaled(max, down, height * 0.60000002f);
}

// 0x823FCFB8
void entityAvatarBuggy_ReleaseWorldObjects(AvatarBuggy* self, GameWorld* world)
{
    GameWorld* const own = self->world;
    RemoveAction(own, self->flightAction);
    RemoveAction(own, self->gravityModifier);
    if (self->groundPhantom)
    {
        hkpWorld_RemovePhantom(own->physics.havokWorld, self->groundPhantom);
        hkReferencedObject_removeReference(self->groundPhantom);
        self->groundPhantom = nullptr;
    }
    if (self->driver)
        entityAvatarBuggy_util_823FB408(self);
    if (self->thrownDriver)
    {
        entityAvatarBuggy_util_823FB4B8(self);
        self->thrownDriver = nullptr;
    }
    if (self->sounds)
        entityAvatarBuggy_util_823A1C40(self->sounds, nullptr);
    EndGroundEffect(self, world);
}

// 0x822392D0
void Common_util_822392D0(AvatarBuggy* self)
{
    constexpr float kMostLift = 0.2f;
    SpecospyAction* const action = self->flightAction;
    const int32_t level =
        self->buggyKind == kBuggyCar || self->buggyKind == kBuggyPolice || self->buggyKind == kBuggyBoat;
    const EntityAC8_704* const body = self->driver->body->mover;
    const Vec4 direction = body->avoidsObstacles ? body->avoidPush : kZero;
    float throttle = 0.0f;
    float roll = 0.0f;
    float lift = 0.0f;
    float yaw = 0.0f;
    float pitch = 0.0f;
    entityMoveSpecOSpy_util(self, self->driverPad, &direction, self->throttleCosines[1], self->throttleCosines[0], self->throttleCosines[3],
                            self->throttleCosines[2], self->minSpeed, self->topSpeed, self->maxPitch, kMostLift,
                            self->buggyParts.isReversing, level, &throttle, &roll, &lift, &yaw, &pitch);
    action->hasInput = 1;
    action->stepsWithoutInput = 0;
    action->strafe = roll;
    action->lift = lift;
    action->yaw = yaw;
    action->pitch = pitch;
    action->throttle = std::clamp(throttle, -1.0f, 1.0f);
}

// 0x82209AD8
int32_t EntityAvatarBuggyCar_util(AvatarBuggy* self, float a, float b, float c, float d)
{
    self->gravityModifier->gravityFactor = self->hasGround ? Math_Remap(self->groundDistance, a, b, c, d) : d;
    return !(self->groundDistance < a && self->hasGround);
}

// 0x8229B938. Places the bone turned about its own position.
int32_t EntityAvatarBuggyBoat_util(Entity* entity, uint16_t bone, const Vec4& axis, float angle)
{
    if (!entity)
        return 0;
    ModelInstance* const model = Model(entity);
    if (!model || !entity->world)
        return 0;
    auto* const bones = static_cast<EntityBones*>(model->boneSlots[entity->world->frameIndex]);
    if (!bones)
        return 0;
    Group82211B58(model, bones, bone, axis, angle);
    return 1;
}

// 0x823FEEB8
void Common_util_823FEEB8(AvatarBuggy* self, Entity_1390_Handle* handle)
{
    if (!self->sounds)
        return;
    Common_util_823A21F8(self->sounds, handle, reinterpret_cast<VehicleBlock*>(self));
    if (handle && handle->blockCount > 0)
        --handle->blockCount;
}

// 0x823FEF10. The sounds' blocks are buggies here.
void MultiRef_callback_823FEF10(Entity_1390_Handle*, int32_t, VehicleBlock* block, Vec4* position)
{
    if (block)
        *position = reinterpret_cast<const AvatarBuggy*>(block)->position;
}

// 0x823FEF28
void entityAvatarBuggy_UpdateEngineThrottleVar(Entity_1390_Handle* handle, int32_t, VehicleBlock* block,
                                               Vec4* position)
{
    constexpr float kLeastChange = 0.0099999998f;
    if (!block)
        return;
    auto* const self = reinterpret_cast<AvatarBuggy*>(block);
    const float throttle = std::fabs(self->smoothedThrottle);
    const float share = throttle < self->engineKneeThrottle
                            ? Math_Remap(throttle, 0.0f, self->engineKneeThrottle, self->engineLevelAtRest, self->engineLevelBelowKnee)
                            : Math_Remap(throttle, self->engineKneeThrottle, 1.0f, self->engineLevelAboveKnee, self->engineLevelAtFull);
    const float value = Math_Remap(share, 0.0f, 1.0f, 0.0f, 100.0f);
    if (self->sentThrottle < value - kLeastChange || self->sentThrottle > value + kLeastChange)
    {
        if (handle && self->sounds)
            Common_util_82204868(handle, block, "engine_throttle", value);
        self->sentThrottle = value;
    }
    *position = self->position;
}
