#include "game/avatars_nutty_acres_mr_patch.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <new>

#include "core/frame_timer.h"
#include "core/thread_context.h"
#include "game/actor_drone.h"
#include "game/actor_mind.h"
#include "game/actuator.h"
#include "game/anim_layers.h"
#include "game/animation.h"
#include "game/asset_handlers.h"
#include "game/audio_main.h"
#include "game/avatar_callouts.h"
#include "game/avatar_messages.h"
#include "game/avatars_nutty_acres_util.h"
#include "game/collision_attach.h"
#include "game/collision_info.h"
#include "game/entity_states.h"
#include "game/game_callback3.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/physics_audio.h"
#include "game/player_camera.h"
#include "game/rope_ends.h"
#include "game/scene_control_common.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_core.h"

using namespace nutty_acres;

namespace
{
constexpr int32_t kActionMemoryClass = 41;

constexpr int32_t kStateStand = 1;
constexpr int32_t kStateLookAround = 2;
constexpr int32_t kStateSending = 3;
constexpr int32_t kStateSent = 4;
constexpr int32_t kStateHit = 5;
constexpr int32_t kStateScared = 6;

// The entries of animations the code plays by name.
constexpr const char* kAnimNames[14] = {"none",      "shootoutbaddy", "stand",      "standandlookaround",
                                        "standescape", "scared",      "hitleft",    "hitright",
                                        "hitfront",  "hitback",       "hitheadleft", "hitheadright",
                                        "hitheadfront", "hitheadback"};
constexpr int32_t kAnimShootOutBaddy = 1;
constexpr int32_t kAnimStand = 2;
constexpr int32_t kAnimStandAndLookAround = 3;
constexpr int32_t kAnimScared = 5;

constexpr int32_t kCalloutSends = 96;
constexpr int32_t kCalloutTakesHit = 152;
constexpr int32_t kCalloutHurt = 156;
constexpr int32_t kCalloutIdle = 190;
constexpr int32_t kCalloutPatchGone = 196;

constexpr int32_t kTypeHitsHim = 202;
constexpr int32_t kNoCollisionRow = -2;
constexpr uint16_t kNodeTie = 4;
constexpr int32_t kBoxKind = 4;
constexpr uint32_t kDefaultSpawned = 3;
constexpr int32_t kPatches = 12;
constexpr float kPatchReach = 7.0f;
constexpr float kPatchHeight = 14.0f;
constexpr float kPatchDamage = 10000.0f;
constexpr float kPatchSettles = 2.0f;
constexpr float kSpawnGap = 4.0f;
constexpr float kSpawnHeldTime = 2.0f;
constexpr float kMouthDistance = 30.0f;
constexpr float kSpawnImpulse = 250.0f;
constexpr float kLift = 500.0f;
constexpr float kTieDrop = 50.0f;
constexpr float kTiePoint = 0.8f;
constexpr float kQuarterPi = 0.78539819f;
constexpr float kHalfPi = 1.5707964f;
constexpr float kTwoPi = 6.2831855f;

// unk_82102C80: the animation each patch going plays, by its number.
constexpr int32_t kPatchAnims[kPatches] = {9, 9, 9, 13, 12, 11, 7, 6, 7, 9, 6, 6};

// Set, only the first body is lifted; nothing writes it.
const int32_t kLiftsFirstBodyOnly = 0; // 0x82E295BC

EntityAvatarNuttyAcresMrPatch* AsMrPatch(Entity* entity)
{
    return static_cast<EntityAvatarNuttyAcresMrPatch*>(entity);
}

uint32_t BodyCount(const Entity* entity)
{
    return entity->ragdoll ? entity->ragdoll->ragdoll->entryCount : 0;
}

void* Body(const Entity* entity, uint32_t index)
{
    return entity->ragdoll->bodies[index].rigidBody;
}

void* RootBody(const Entity* entity)
{
    return entity->ragdoll ? Body(entity, entity->ragdoll->ragdoll->rootEntry->bodyIndex) : nullptr;
}

void Play(Entity* entity, const EntityAnimEntry* animation)
{
    if (animation)
        Entity_PlayAnimEntry(entity, animation);
}

bool AnimDone(const Entity* entity)
{
    const Animation* const animation = entity->animSlots ? entity->animSlots->slots[1]->animation : nullptr;
    return !animation || Animation_IsFinished(animation);
}

void Enter(EntityAvatarNuttyAcresMrPatch* self, int32_t state)
{
    self->state = state;
    self->stateTime = 0.0f;
}

void Stand(EntityAvatarNuttyAcresMrPatch* self)
{
    Play(self, self->animations[kAnimStand]);
    Enter(self, kStateStand);
}

void LookAround(EntityAvatarNuttyAcresMrPatch* self)
{
    Play(self, self->animations[kAnimStandAndLookAround]);
    Enter(self, kStateLookAround);
}

// The first thing of type 202 that touches him, or null.
const Entity* FindHitter(const EntityAvatarNuttyAcresMrPatch* self)
{
    if (!self->collisionInfo.contacts.count)
        return nullptr;
    const auto* const end = InlineArray_End<CollisionContactRecord>(self->collisionInfo.records);
    for (const auto* record = InlineArray_Begin<CollisionContactRecord>(self->collisionInfo.records); record < end; ++record)
    {
        const auto* const other = static_cast<const Entity*>(record->otherEntity);
        if (other && other != self && other->tag == kTypeHitsHim)
            return other;
    }
    return nullptr;
}

// Whether it's time to send someone out. Banjoland's counts one off its limit before the last check.
bool MaySend(EntityAvatarNuttyAcresMrPatch* self)
{
    if (self->patchCount - self->patchesLeft < self->minPatchesGone && !self->hitCount)
        return false;
    if (self->timeSincePatchGone <= kSpawnGap || self->spawned.count >= self->maxSpawned)
        return false;
    if (self->isBanjolands)
        self->maxSpawned = static_cast<uint32_t>(std::max(static_cast<int32_t>(self->maxSpawned - 1), 0));
    return self->timeSinceSpawn > self->spawnInterval;
}

// What the two idle states share; false when the state goes on.
bool StepIdle(EntityAvatarNuttyAcresMrPatch* self)
{
    if (const Entity* const hitter = FindHitter(self))
    {
        self->hitterPosition = hitter->position;
        EntityAvatarNuttyAcresMrPatch_TakeHit(self);
        return true;
    }
    if (!MaySend(self))
        return false;
    EntityAvatarNuttyAcresMrPatch_SetState(self, kStateSending);
    return true;
}

void StepState(EntityAvatarNuttyAcresMrPatch* self)
{
    switch (self->state)
    {
    case 0:
        LookAround(self);
        break;
    case kStateStand:
        if (!StepIdle(self) && !EntityAvatarNuttyAcresMrPatch_IsPlayerInFront(self) &&
            self->stateTime > 2.0f)
            LookAround(self);
        break;
    case kStateLookAround:
        if (!StepIdle(self) && EntityAvatarNuttyAcresMrPatch_IsPlayerInFront(self) &&
            self->stateTime > 2.0f)
            Stand(self);
        break;
    case kStateSending:
        if (self->stateTime > 1.0f)
        {
            EntityAvatarNuttyAcresMrPatch_SpawnFromMouth(self);
            Enter(self, kStateSent);
        }
        break;
    case kStateSent:
        if (AnimDone(self))
            Stand(self);
        break;
    case kStateHit:
        if (AnimDone(self))
        {
            Play(self, self->animations[kAnimScared]);
            Entity_RunCallouts(self, kCalloutHurt, nullptr);
            Enter(self, kStateScared);
        }
        break;
    case kStateScared:
        if (AnimDone(self))
            LookAround(self);
        break;
    }
}

void StepIdleCallout(EntityAvatarNuttyAcresMrPatch* self, float dt)
{
    if (!self->isInChallenge || (self->state != kStateStand && self->state != kStateLookAround))
    {
        self->idleCalloutDelay = 10.0f;
        return;
    }
    self->idleCalloutDelay = std::max(self->idleCalloutDelay - dt, 0.0f);
    if (self->idleCalloutDelay > 0.0f)
        return;
    Entity_RunCallouts(self, kCalloutIdle, nullptr);
    self->idleCalloutDelay = scene_control::Random() * 10.0f + 10.0f;
}

bool SentOut(const EntityAvatarNuttyAcresMrPatch* self, const Entity* entity)
{
    const auto* const end = InlineArray_End<MrPatchSpawned>(self->spawned);
    for (const auto* spawned = InlineArray_Begin<MrPatchSpawned>(self->spawned); spawned < end; ++spawned)
    {
        if (spawned->entity == entity)
            return true;
    }
    return false;
}

// Adds the damage of the first contact near the patch. What ties him down and whoever he sent out do none.
float PatchDamage(const EntityAvatarNuttyAcresMrPatch* self, MrPatchPatch* patch)
{
    if (!self->collisionInfo.contacts.count)
        return 0.0f;
    const auto* const end = InlineArray_End<CollisionContact>(self->collisionInfo.contacts);
    for (const auto* contact = InlineArray_Begin<CollisionContact>(self->collisionInfo.contacts); contact < end; ++contact)
    {
        const auto* const other = static_cast<const Entity*>(contact->otherEntity);
        if (other == self || Vec4_Length3(Vec4_Sub(patch->locator->placedPosition, contact->point)) >= kPatchReach)
            continue;
        if (other == self->tie || SentOut(self, other))
            return 0.0f;
        patch->damage += kPatchDamage;
        return patch->damage;
    }
    return 0.0f;
}

void StepPatch(EntityAvatarNuttyAcresMrPatch* self, MrPatchPatch* patch)
{
    const float damage = PatchDamage(self, patch);
    if (!self->cannotBeHurt && damage > 0.0f && patch->health >= 0.0f)
    {
        patch->health -= damage / self->patchStrength;
        Entity_RunCallouts(self, kCalloutHurt, nullptr);
        if (patch->health <= 0.0f)
            EntityAvatarNuttyAcresMrPatch_LosePatch(self, patch);
        self->unhurtTimeLeft = 0.5f;
    }
    if (patch->health <= 0.0f && CalloutEffects_HasRunning(self, &patch->effects))
    {
        const Vec4 position = patch->locator->placedPosition;
        const Vec4 direction = patch->locator->placedAxis;
        float angles[3] = {};
        Vector3_ToPitchYaw(&angles[0], &angles[1], direction);
        CalloutEffects_PlaceByAngles(self, &patch->effects, &position, angles);
        AudioEmitter_SetPosition(&patch->goneSound, &position);
        Audio_SetSoundDirection(patch->goneSound.emitter, &direction.x);
    }
}

void StepSpawned(EntityAvatarNuttyAcresMrPatch* self, float dt)
{
    auto* const end = InlineArray_End<MrPatchSpawned>(self->spawned);
    for (auto* spawned = InlineArray_Begin<MrPatchSpawned>(self->spawned); spawned < end; ++spawned)
    {
        Entity* const entity = spawned->entity;
        spawned->time += dt;
        if (!spawned->wasPushed && entity->rigidBody && HavokEntity_World(entity->rigidBody))
        {
            const Vec4 impulse = spawned->impulse;
            hkpRigidBody_applyLinearImpulse(entity->rigidBody, &impulse);
            spawned->wasPushed = 1;
        }
        if (spawned->isHeld && spawned->time > kSpawnHeldTime)
        {
            Entity_ReturnToPhysicalList(entity, entity->savedQueryMask);
            if (Entity* const rider = entity->driver)
                Entity_ReturnToPhysicalList(rider, rider->savedQueryMask);
            spawned->isHeld = 0;
        }
    }
}

// Banjoland's ragdoll: what pushes it, and how stiff that makes it.
void StepBanjolandRagdoll(EntityAvatarNuttyAcresMrPatch* self)
{
    self->action->pushForce = Vec4{};
    self->action->hitForce = Vec4{};
    if (!RootBody(self))
        return;
    float first = self->restLinearDamping;
    float second = self->restAngularDamping;
    if (!self->hasListeners)
    {
        self->hasListeners = 1;
        EntityAvatarNuttyAcresMrPatch_ListenToBodies(self);
    }
    else if (self->pushTimeLeft > 0.0f || self->timeSinceHit < 2.0f)
    {
        if (self->pushTimeLeft > 0.0f)
        {
            self->action->pushForce = Vec4_Scaled(Vec3_Normalize(Vec4_Sub(self->position, self->hitterPosition)), 2000.0f);
        }
        else
        {
            const float left = Clamp01(Math_EaseInOutSine(1.0f - self->timeSinceHit * 0.5f));
            self->action->hitForce = Vec4_Scaled(Vec3_Normalize(self->hitDirection), left * (self->hitDamage * 500.0f));
        }
        first = 4.0f;
        second = 24.0f;
    }
    const float closed = Frame_ShareOver(0.2f, self->frameTime);
    self->linearDamping += (first - self->linearDamping) * closed;
    self->angularDamping += (second - self->angularDamping) * closed;
    self->ragdoll->linearDamping = self->linearDamping;
    self->ragdoll->angularDamping = self->angularDamping;
}

void StepBanjoland(EntityAvatarNuttyAcresMrPatch* self, float dt)
{
    self->timeSinceHit += dt;
    if (self->ragdoll)
        StepBanjolandRagdoll(self);
    if (self->pushTimeLeft != 0.0f)
        self->pushTimeLeft = std::max(self->pushTimeLeft - self->frameTime, 0.0f);
    if (self->uprightActuator)
    {
        self->uprightActuator->angularDamping = 0.01f;
        self->uprightActuator->torqueSmoothing = 0.0f;
        self->uprightActuator->angularPeriod = 0.8f;
        Actuator_SetTurnTarget(self->uprightActuator, Vec4{0.0f, 0.0f, 0.0f, 1.0f});
    }
}

void LiftRagdoll(EntityAvatarNuttyAcresMrPatch* self, float dt)
{
    if (!self->ragdoll)
        return;
    self->ragdoll->linearDamping = self->restLinearDamping;
    self->ragdoll->angularDamping = self->restAngularDamping;
    if (!RootBody(self))
        return;
    const Vec4 lift = Vec4_Scaled(kUnitY, kLift);
    for (uint32_t i = 0; i < BodyCount(self); ++i)
    {
        HavokRigidBody_ApplyForce(Body(self, i), dt, &lift);
        if (i == 0 && kLiftsFirstBodyOnly)
            break;
    }
}

// Has the patches' grid boxes follow their locators.
void MovePatchBoxes(EntityAvatarNuttyAcresMrPatch* self, float dt)
{
    auto* const end = InlineArray_End<MrPatchPatch>(self->patches);
    for (auto* patch = InlineArray_Begin<MrPatchPatch>(self->patches); patch < end; ++patch)
    {
        if (!patch->box)
            continue;
        const Vec4 position = patch->locator->placedPosition;
        const Vec4 moved = Vec4_Scaled(Vec4_Sub(position, patch->lastPosition), dt);
        patch->lastPosition = position;
        patch->boxShape.base = Vec4_AddScaled(position, kDown, kPatchReach);
        TargetBox_SetShape(patch->box, &patch->boxShape, &moved);
    }
}

// The path of his group that a challenge he's in has, or null.
WorldPath* FindPath(const EntityAvatarNuttyAcresMrPatch* self)
{
    const uint32_t mask = self->gameRef;
    for (WorldPath* path = self->world->paths; path; path = path->next)
    {
        if (((!mask && !path->groupMask) || (path->groupMask & mask)) && path->group == self->pathGroup)
            return path;
    }
    return nullptr;
}

// Someone he sent out is in the world: they're freed, and the rider goes on his path.
void OnSpawnedInserted(EntityAvatarNuttyAcresMrPatch* self, const void* inserted)
{
    auto* const end = InlineArray_End<MrPatchSpawned>(self->spawned);
    for (auto* spawned = InlineArray_Begin<MrPatchSpawned>(self->spawned); spawned < end; ++spawned)
    {
        Entity* const entity = spawned->entity;
        if (entity != inserted)
            continue;
        Entity* const rider = entity->driver;
        Entity_RemoveFromPhysicalList(entity, false);
        if (rider)
            Entity_RemoveFromPhysicalList(rider, false);
        WorldPath* const path = FindPath(self);
        if (path && rider)
            actorMind_SetPath(rider->mind, path);
    }
}

void OnSelfRemoved(EntityAvatarNuttyAcresMrPatch* self)
{
    GameWorld* const world = self->world;
    for (uint32_t i = 0; i < BodyCount(self); ++i)
        avatar_RemoveBodyContactListener(self, Body(self, i));
    auto* const end = InlineArray_End<MrPatchPatch>(self->patches);
    for (auto* patch = InlineArray_Begin<MrPatchPatch>(self->patches); patch < end; ++patch)
    {
        CalloutEffects_Stop(self, &patch->effects);
        StopHandle(&patch->goneSound);
        if (patch->box)
        {
            TargetBox_Destroy(&world->targets, patch->box);
            patch->box = nullptr;
        }
    }
    if (self->tie)
    {
        Entity_RemoveWithChildren(self->tie, 0);
        self->tie = nullptr;
    }
    EntityAvatarNuttyAcresMrPatch_ReleasePhysicsAction(self, world);
}

void OnRemoved(EntityAvatarNuttyAcresMrPatch* self, const void* removed)
{
    if (removed == self)
    {
        OnSelfRemoved(self);
        return;
    }
    if (removed == self->companion)
    {
        self->companion = nullptr;
        return;
    }
    for (auto* spawned = InlineArray_Begin<MrPatchSpawned>(self->spawned);
         spawned < InlineArray_End<MrPatchSpawned>(self->spawned); ++spawned)
    {
        if (spawned->entity == removed)
        {
            InlineArray_Remove(&self->spawned, spawned);
            return;
        }
    }
}

void OnSceneBegin(EntityAvatarNuttyAcresMrPatch* self)
{
    GameWorld* const world = self->world;
    self->damageTableColumn = CollisionDamageTable_FindColumn(&world->collisionEffects, self->isBanjolands ? "mrpatchbanjoland" : "mrpatch");
    Vec4 node;
    EntityAvatarNuttyAcresMrPatch_GetTiePoint(self, &node);
    const float scale = EntityAvatarNuttyAcresMrPatch_UpdateLocatorScale(self);
    self->mouthLocator = LocatorList_FindByName(&Model(self)->effects, "mouthLocator");
    if (self->mouthLocator)
        self->mouthLocator->position = Vec4_Scaled(self->mouthLocator->position, scale);
    self->sphereRadius = Size(self) * 2.0f;
    *static_cast<Entity**>(InlineArray_PushZeroed(&world->actorGroups.avoidedEntities)) = self;
    EntityAvatarNuttyAcresMrPatch_AddPhysicsAction(self, world);
}

void OnSceneEnd(EntityAvatarNuttyAcresMrPatch* self)
{
    InlineArray* const entities = &self->world->actorGroups.avoidedEntities;
    for (Entity** it = InlineArray_Begin<Entity*>(*entities); it < InlineArray_End<Entity*>(*entities); ++it)
    {
        if (*it == self)
        {
            InlineArray_RemoveUnordered(entities, it);
            return;
        }
    }
}

// The angle in 0 to a full turn, a quarter turn round 0 starting it, is in that quarter.
bool WithinQuarter(float angle)
{
    const float turns = (angle + kQuarterPi) * 0.15915494f;
    return (turns - std::floor(turns)) * kTwoPi < kHalfPi;
}
} // namespace

MrPatchAction::MrPatchAction(const std::vector<void*>& bodies, int32_t takesWeight) : HavokArrayAction(0)
{
    name = nullptr;
    for (void* const body : bodies)
        hkpArrayAction_AddEntity(this, body);
    time = 0.0f;
    carriesWeight = takesWeight;
    pushForce = Vec4{};
    hitForce = Vec4{};
}

// 0x8240A6C0 frees the chunk by its memSizeAndFlags.
void MrPatchAction::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kActionMemoryClass);
}

// 0x8240CB20. The Xbox copies the entities out first through its slot 4.
void MrPatchAction::ApplyAction(const HavokStepInfo* step)
{
    const float dt = step->deltaTime;
    time += dt;
    if (carriesWeight)
    {
        const Vec4 gravity = HavokWorld_Gravity(t_threadContext.world);
        for (int32_t i = 0; i < entityCount; ++i)
        {
            const float mass = hkpRigidBody_getMass(HavokEntity_Motion(entities[i]));
            const Vec4 force = Vec4_Add(Vec4_AddScaled(pushForce, gravity, -mass), hitForce);
            HavokRigidBody_ApplyForce(entities[i], dt, &force);
        }
        return;
    }
    const float angle = time * 0.25f;
    const Vec4 lift = {0.0f, kLift, 0.0f, 0.0f};
    const Vec4 bob = {0.0f, std::sin(angle) * 300.0f, 0.0f, 0.0f};
    const Vec4 sway = {std::cos(angle) * 200.0f, 0.0f, 0.0f, 0.0f};
    for (int32_t i = 0; i < entityCount; ++i)
    {
        HavokRigidBody_ApplyForce(entities[i], dt, &lift);
        HavokRigidBody_ApplyForce(entities[i], dt, &bob);
        HavokRigidBody_ApplyForce(entities[i], dt, &sway);
    }
}

// 0x8240A730
void EntityAvatarNuttyAcresMrPatch_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityAvatarNuttyAcresMrPatch);
    sizes->paramsSize = sizeof(EntityAvatarNuttyAcresMrPatchParams);
}

// 0x8240A748
const ObjectClass* EntityAvatarNuttyAcresMrPatch_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarNuttyAcresMrPatch_GetSize;
        table.init = EntityAvatarNuttyAcresMrPatch_Init;
        table.destroy = EntityAvatarNuttyAcresMrPatch_Destroy;
        table.handleMessage = EntityAvatarNuttyAcresMrPatch_HandleMessage;
        table.step = EntityAvatarNuttyAcresMrPatch_Step;
        table.stepAfterPhysics = EntityAvatarNuttyAcresMrPatch_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x8240A7D8
int32_t EntityAvatarNuttyAcresMrPatch_Init(Object* object, const ObjCreateParams* createParams)
{
    const auto* const params = static_cast<const EntityAvatarNuttyAcresMrPatchParams*>(createParams);
    auto* const self = AsMrPatch(AsEntity(object));
    self->keepsTiePoint = 0;
    self->mouthLocator = nullptr;
    self->stateTime = 0.0f;
    self->timeSinceSpawn = 0.0f;
    self->patchStrength = params->patchStrength;
    self->unkAD8 = params->unk1CC;
    self->minPatchesGone = params->minPatchesGone;
    self->maxSpawned = params->maxSpawned;
    self->spawnInterval = params->spawnInterval;
    self->fullLocatorScale = params->fullLocatorScale;
    self->state = 0;
    self->emptyLocatorScale = params->emptyLocatorScale;
    self->isTieMade = 0;
    self->hasListeners = 0;
    self->locatorScale = params->fullLocatorScale;
    self->isBanjolands = params->isBanjolands;
    self->maxHits = params->maxHits;
    self->hitCount = 0;
    self->restLinearDamping = params->restLinearDamping;
    self->restAngularDamping = params->restAngularDamping;
    self->isUntied = 0;
    self->idleCalloutDelay = 10.0f;
    self->timeSinceHit = 2.0f;
    self->hasFreeRagdollRoot = 1;
    self->tieAsset = params->tieAsset;
    self->spawnedAsset = params->spawnedAsset;
    self->companionAsset = params->companionAsset;
    self->pathGroup = params->pathGroup;
    self->unkB90 = 0;
    InlineArray_Init(&self->patches, sizeof(MrPatchPatch), kPatches, 0);
    InlineArray_Init(&self->spawned, sizeof(MrPatchSpawned), self->maxSpawned ? self->maxSpawned : kDefaultSpawned, 0);
    self->patchGoneCue = params->patchGoneCue;
    for (int32_t i = 0; i < 14; ++i)
        self->animations[i] = Entity_PickAnim(self, kAnimNames[i], nullptr);
    return 1;
}

// 0x8240A948
void EntityAvatarNuttyAcresMrPatch_Destroy(Object* object)
{
    auto* const self = AsMrPatch(AsEntity(object));
    InlineArray_Free(&self->patches);
    InlineArray_Free(&self->spawned);
}

// 0x8240A980
void EntityAvatarNuttyAcresMrPatch_Step(Entity* entity, GameWorld* world)
{
    auto* const self = AsMrPatch(entity);
    const float dt = Entity_GetUnpausedFrameTime(entity);
    auto* const patches = InlineArray_Begin<MrPatchPatch>(self->patches);
    auto* const patchesEnd = InlineArray_End<MrPatchPatch>(self->patches);
    Entity_SetScale(entity, 1.0f, 0);
    if (self->isBanjolands)
        EntityAvatarNuttyAcresMrPatch_CheckHurtingContacts(entity);
    StepState(self);
    self->hurtCalloutDelay = std::max(self->hurtCalloutDelay - dt, 0.0f);
    StepIdleCallout(self, dt);
    self->unkB90 = 0;
    for (auto* patch = patches; patch < patchesEnd; ++patch)
        StepPatch(self, patch);
    if (self->unhurtTimeLeft != 0.0f)
        self->unhurtTimeLeft = std::max(self->unhurtTimeLeft - self->frameTime, 0.0f);
    self->timeSinceSpawn += dt;
    self->timeSincePatchGone += dt;
    self->stateTime += dt;
    self->cannotBeHurt = !self->patchesLeft || self->unhurtTimeLeft > 0.0f;
    avatar_Step(entity, world);
}

// 0x8240B060
void EntityAvatarNuttyAcresMrPatch_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    auto* const self = AsMrPatch(entity);
    const float dt = self->frameTime;
    StepSpawned(self, dt);
    if (!self->isTieMade && !self->isBanjolands && !self->isUntied)
        EntityAvatarNuttyAcresMrPatch_CreateTie(entity, world);
    if (!self->patchCount && !self->isBanjolands)
    {
        EntityAvatarNuttyAcresMrPatch_BuildPatchesFromLocators(entity, world);
        EntityAvatarNuttyAcresMrPatch_ListenToBodies(entity);
    }
    if (self->isBanjolands)
        StepBanjoland(self, dt);
    else
        LiftRagdoll(self, dt);
    MovePatchBoxes(self, dt);
    avatar_StepAfterPhysics(entity, world);
}

// 0x8240B530
void EntityAvatarNuttyAcresMrPatch_HandleMessage(Object* object, void* message)
{
    auto* const self = AsMrPatch(AsEntity(object));
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsert:
        avatar_HandleMessage(object, message);
        if (self->companionAsset)
        {
            const Vec4 position{};
            const float angles[3] = {};
            self->companion =
                AsEntity(World_CreateObjectAt(self->world, &self->companionAsset, &position, angles, 1.0f, 0, 0, 0));
        }
        return;
    case kObjMsgSceneAvatarInserted:
        OnSpawnedInserted(self, static_cast<const WorldMessageAvatarInserted*>(message)->object);
        break;
    case kObjMsgSceneAvatarRemoved:
        OnRemoved(self, static_cast<const WorldMessageAvatarInserted*>(message)->object);
        break;
    case kObjMsgSceneBegin:
        OnSceneBegin(self);
        break;
    case kObjMsgSceneEnd:
        OnSceneEnd(self);
        break;
    case kObjMsgObjectGetInteractState:
    {
        auto* const state = static_cast<WorldMessageInteractState*>(message);
        if (self->isBanjolands)
        {
            state->state = self->hitCount >= self->maxHits;
            state->points = static_cast<int32_t>(self->hitCount);
        }
        else
        {
            state->state = !self->patchesLeft;
            state->points = static_cast<int32_t>(self->patchCount - self->patchesLeft);
        }
        return;
    }
    case kObjMsgObjectGetHealth:
    {
        // Whole numbers divided, as on the Xbox.
        const uint32_t part = self->isBanjolands ? self->hitCount : self->patchesLeft;
        const uint32_t whole = self->isBanjolands ? self->maxHits : self->patchCount;
        static_cast<WorldMessageHealth*>(message)->health = whole ? static_cast<float>(part / whole) : 0.0f;
        return;
    }
    case kObjMsgBanjoAvatarStickyBallCheckAttach:
        static_cast<WorldMessageStickyBallCheckAttach*>(message)->mayStick = self->isBanjolands;
        break;
    case kObjMsgBanjoChallengeObjectsInitialised:
        self->isInChallenge = 1;
        break;
    case scene_control::kObjMsgBanjoChallengeNotifyFinish:
        self->isInChallenge = 0;
        if (self->companion)
            Entity_RemoveWithChildren(self->companion, 0);
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x8240B9F8
void EntityAvatarNuttyAcresMrPatch_CreateTie(Entity* entity, GameWorld* world)
{
    auto* const self = AsMrPatch(entity);
    GameWorld* const place = world ? world : self->world;
    Vec4 start{};
    Vec4 own;
    EntityAvatarNuttyAcresMrPatch_GetTiePoint(entity, &own);
    if (self->linkedElementId)
    {
        LevelElements_GetPosition(place->elementLists, self->linkedElementId, &start);
    }
    else
    {
        start = self->position;
        start.y -= kTieDrop;
    }
    RopeAttachPoint startPoint{};
    RopeAttachPoint endPoint{};
    auto* const scenery = static_cast<Entity*>(place->background);
    if (scenery)
        RopeAttachPoint_Init(&startPoint, scenery, &start, &kUnitY, &kUnitY, kTiePoint);
    startPoint.copiesLayer = 0;
    RopeAttachPoint_Init(&endPoint, entity, &own, &kDown, &kUnitY, kTiePoint);
    endPoint.body = RootBody(entity);
    self->tie = AsEntity(World_CreateRope(place, &self->tieAsset, &start, &start, 0.0f, false,
                                                 scenery ? &startPoint : nullptr, false, &endPoint, 1, 0));
    self->isTieMade = 1;
}

// 0x8240BBD0
void EntityAvatarNuttyAcresMrPatch_AddPhysicsAction(Entity* entity, GameWorld* world)
{
    auto* const self = AsMrPatch(entity);
    std::vector<void*> bodies;
    for (uint32_t i = 0; i < BodyCount(entity); ++i)
    {
        bodies.push_back(Body(entity, i));
        if (self->isBanjolands)
            HavokEntity_SetQuality(Body(entity, i), 4);
    }
    void* const memory =
        hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(MrPatchAction), kActionMemoryClass);
    self->action = new (memory) MrPatchAction(bodies, self->isBanjolands);
    self->action->memSizeAndFlags = sizeof(MrPatchAction);
    hkpWorld_AddAction(world->physics.havokWorld, self->action);
    if (self->isBanjolands && !self->uprightActuator)
    {
        void* const chunk = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(Actuator), kActionMemoryClass);
        self->uprightActuator = new (chunk) Actuator(RootBody(entity));
        self->uprightActuator->memSizeAndFlags = sizeof(Actuator);
        AddAction(&world->physics, self->uprightActuator);
    }
}

// 0x8240BDC8
void EntityAvatarNuttyAcresMrPatch_ReleasePhysicsAction(Entity* entity, GameWorld* world)
{
    auto* const self = AsMrPatch(entity);
    if (self->action)
    {
        if (HavokAction_World(self->action))
            hkpWorld_RemoveAction(world->physics.havokWorld, self->action);
        HavokReferencedObject_RemoveReference(self->action);
        self->action = nullptr;
    }
    if (self->uprightActuator)
    {
        WorldPhysics_RemoveAction(&world->physics, self->uprightActuator);
        HavokReferencedObject_RemoveReference(self->uprightActuator);
        self->uprightActuator = nullptr;
    }
}

// 0x8240BE98
void EntityAvatarNuttyAcresMrPatch_GetTiePoint(Entity* entity, Vec4* out)
{
    auto* const self = AsMrPatch(entity);
    if (!self->keepsTiePoint)
    {
        self->tiePoint = Vec4{};
        self->tieNode = Model(entity) && Model(entity)->asset ? avatar_FindModelNodeById(entity, kNodeTie) : nullptr;
        if (self->tieNode)
            self->tiePoint = Vec4{self->tieNode->x, self->tieNode->y, self->tieNode->z, 0.0f};
    }
    *out = self->tiePoint;
}

// 0x8240BFE0. Banjoland's bodies are listened to as if they were held by the wrench.
int32_t EntityAvatarNuttyAcresMrPatch_ListenToBodies(Entity* entity)
{
    const auto listen = [](CollisionInfoListener* listener) {
        listener->scalesMass = 1;
        listener->inverseMassScale = 100.0f;
        listener->otherInverseMassScale = 1.0f;
    };
    for (uint32_t i = 0; i < BodyCount(entity); ++i)
    {
        void* const body = Body(entity, i);
        avatar_AddBodyContactListener(entity, body, nullptr);
        hkpRigidBody_SetDeactivatorType(body, 1);
        hkpEntity_Activate(body);
    }
    if (AsMrPatch(entity)->isBanjolands)
    {
        if (entity->collisionInfo.listener)
            listen(entity->collisionInfo.listener);
        const auto* const end = InlineArray_End<EntityBodyListener>(entity->bodyListeners);
        for (const auto* pair = InlineArray_Begin<EntityBodyListener>(entity->bodyListeners); pair < end; ++pair)
            listen(pair->listener);
    }
    CollisionSounds_StartConstantSound(&entity->collisionInfo.sounds, entity->world, 3, entity->position);
    return 0;
}

// 0x8240C0F0
int32_t EntityAvatarNuttyAcresMrPatch_BuildPatchesFromLocators(Entity* entity, GameWorld* world)
{
    auto* const self = AsMrPatch(entity);
    if (!world)
        world = entity->world;
    if (entity->targetBox)
        entity->targetBox->allegiance = kBoxKind;
    entity->targetKind = kBoxKind;
    self->patchCount = 0;
    if (!entity->ragdoll)
        return 1;
    const float scale = EntityAvatarNuttyAcresMrPatch_UpdateLocatorScale(entity);
    for (int32_t number = 1; number <= kPatches; ++number)
    {
        char name[16];
        std::snprintf(name, sizeof(name), "patchLocator%i%i", number / 10, number % 10);
        Effect* const locator = LocatorList_FindByName(&Model(entity)->effects, name);
        if (!locator)
            continue;
        auto* const patch = static_cast<MrPatchPatch*>(InlineArray_PushZeroed(&self->patches));
        locator->position = Vec4_Scaled(locator->position, scale);
        patch->locator = locator;
        patch->health = 1.0f;
        patch->number = number;
        patch->goneAnimation = kPatchAnims[number - 1];
        ++self->patchCount;
        patch->lastPosition = locator->placedPosition;
        patch->boxShape.kind = 4;
        patch->boxShape.unk04 = 64;
        patch->boxShape.unk08 = 1;
        patch->boxShape.base = Vec4_AddScaled(patch->lastPosition, kDown, kPatchReach);
        patch->boxShape.axis = Vec4_Scaled(kUnitY, kPatchHeight);
        patch->boxShape.radius = kPatchReach;
        patch->box =
            TargetBox_Create(&world->targets, entity, kBoxKind, 0, 0, &patch->boxShape, 0, entity->targetKind);
    }
    self->patchesLeft = self->patchCount;
    return 1;
}

// 0x8240C2E8. It takes two seconds to get to the next scale after a patch goes.
float EntityAvatarNuttyAcresMrPatch_UpdateLocatorScale(Entity* entity)
{
    auto* const self = AsMrPatch(entity);
    if (!self->patchCount)
        return self->locatorScale;
    const float all = static_cast<float>(self->patchCount);
    const uint32_t gone = self->patchCount - self->patchesLeft;
    const float scale = Math_Remap(static_cast<float>(gone) / all, 0.0f, 1.0f, self->fullLocatorScale, self->emptyLocatorScale);
    if (self->timeSincePatchGone >= kPatchSettles || self->patchesLeft >= self->patchCount)
    {
        self->locatorScale = scale;
    }
    else
    {
        const float before =
            Math_Remap(static_cast<float>(gone - 1) / all, 0.0f, 1.0f, self->fullLocatorScale, self->emptyLocatorScale);
        const float t = Math_Remap(self->timeSincePatchGone, 0.0f, kPatchSettles, 0.0f, 1.0f);
        self->locatorScale = Math_Remap(t, 0.0f, 1.0f, before, scale);
    }
    return self->locatorScale;
}

// 0x8240C3E0
void EntityAvatarNuttyAcresMrPatch_LosePatch(Entity* entity, MrPatchPatch* patch)
{
    if (patch->isGone)
        return;
    auto* const self = AsMrPatch(entity);
    GameWorld* const world = entity->world;
    --self->patchesLeft;
    patch->isGone = 1;
    patch->health = 0.0f;
    self->timeSincePatchGone = 0.0f;
    StartEffects(entity, kCalloutPatchGone, &patch->effects);
    const Vec4 position = patch->locator->placedPosition;
    const Vec4 direction = patch->locator->placedAxis;
    AudioEmitter_PlayCue(&world->audioWorkspace, &patch->goneSound, &self->patchGoneCue, nullptr, 4, &position, &direction, 1.0f);
    TargetBox_Destroy(&world->targets, patch->box);
    patch->box = nullptr;
    Entity_SetModelValue(entity, static_cast<uint8_t>(patch->number), 1, false);
    Play(entity, self->animations[patch->goneAnimation]);
    Enter(self, kStateHit);
}

// 0x8240C510
int32_t EntityAvatarNuttyAcresMrPatch_IsPlayerInFront(Entity* entity)
{
    const Entity* const player = World_GetLocalPlayerActor(entity->world);
    if (!player)
        return 1;
    float pitch = 0.0f;
    float yaw = 0.0f;
    Vector3_ToPitchYaw(&pitch, &yaw, Vec4_Sub(player->position, entity->position));
    return WithinQuarter(yaw) && WithinQuarter(pitch);
}

// 0x8240C688
void EntityAvatarNuttyAcresMrPatch_SpawnFromMouth(Entity* entity)
{
    auto* const self = AsMrPatch(entity);
    const Vec4 direction = self->mouthLocator->placedAxis;
    const Vec4 position = Vec4_AddScaled(self->mouthLocator->placedPosition, direction, kMouthDistance);
    float angles[3] = {};
    Vector3_ToPitchYaw(&angles[0], &angles[1], direction);
    Entity* const sent = AsEntity(
        World_CreateObjectAt(entity->world, &self->spawnedAsset, &position, angles, 1.0f, entity->gameRef, 0, 0));
    auto* const spawned = static_cast<MrPatchSpawned*>(InlineArray_Push(&self->spawned));
    spawned->entity = sent;
    spawned->isHeld = 1;
    spawned->wasPushed = 0;
    spawned->time = 0.0f;
    spawned->impulse = Vec4_Scaled(Vec3_Normalize(direction), kSpawnImpulse);
    sent->velocity = spawned->impulse;
}

// 0x8240C800
int32_t EntityAvatarNuttyAcresMrPatch_SetState(Entity* entity, int32_t state)
{
    auto* const self = AsMrPatch(entity);
    switch (state)
    {
    case kStateStand:
        Play(entity, self->animations[kAnimStand]);
        break;
    case kStateLookAround:
        Play(entity, self->animations[kAnimStandAndLookAround]);
        break;
    case kStateSending:
        Play(entity, self->animations[kAnimShootOutBaddy]);
        self->timeSinceSpawn = 0.0f;
        Entity_RunCallouts(entity, kCalloutSends, nullptr);
        break;
    case kStateSent:
        EntityAvatarNuttyAcresMrPatch_SpawnFromMouth(entity);
        break;
    case kStateScared:
        Play(entity, self->animations[kAnimScared]);
        Entity_RunCallouts(entity, kCalloutHurt, nullptr);
        break;
    }
    Enter(self, state);
    return 1;
}

// 0x8240C8E8. Nothing happens until his animation is over.
void EntityAvatarNuttyAcresMrPatch_TakeHit(Entity* entity)
{
    if (!AnimDone(entity))
        return;
    auto* const self = AsMrPatch(entity);
    Play(entity, self->animations[kAnimScared]);
    Enter(self, kStateHit);
    self->pushTimeLeft = 3.0f;
    if (self->isBanjolands && self->hitCount <= 1)
        self->maxSpawned = self->hitCount ? 6 : 3;
    ++self->hitCount;
    Entity_RunCallouts(entity, kCalloutTakesHit, nullptr);
}

// 0x8240C9C0
void EntityAvatarNuttyAcresMrPatch_CheckHurtingContacts(Entity* entity)
{
    auto* const self = AsMrPatch(entity);
    const CollisionInfo& info = entity->collisionInfo;
    if (!info.contacts.count)
        return;
    const auto* contact = InlineArray_Begin<CollisionContact>(info.contacts);
    const auto* const end = InlineArray_End<CollisionContactRecord>(info.records);
    for (const auto* record = InlineArray_Begin<CollisionContactRecord>(info.records); record < end; ++record, ++contact)
    {
        if (record->otherEntity == entity || contact->damageRow == kNoCollisionRow)
            continue;
        const float damage = CollisionDamageTable_GetDamage(&entity->world->collisionEffects, contact->damageRow, self->damageTableColumn,
                                                   contact->impulse, contact->damageScale);
        if (damage <= 1.0f)
            continue;
        if (self->hurtCalloutDelay == 0.0f)
        {
            self->hurtCalloutDelay = 2.0f;
            Entity_RunCallouts(entity, kCalloutHurt, nullptr);
            Play(entity, self->animations[kAnimScared]);
        }
        self->hitPoint = contact->point;
        self->hitDamage = damage;
        self->timeSinceHit = 0.0f;
        self->hitDirection = Vec3_Normalize(contact->otherVelocity);
    }
}

// 0x823A7EC8
void CalloutEffects_PlaceByAngles(Entity* entity, CalloutEffects* effects, const Vec4* position,
                                        const float* angles)
{
    if (effects->effectCount)
    {
        const Vec4 direction = Vector3_MoveAlongAngles(Vec4{}, angles[0], angles[1], 1.0f);
        for (int32_t i = 0; i < effects->effectCount; ++i)
        {
            effects->effects[i].effect->placedPosition = *position;
            effects->effects[i].effect->placedAxis = direction;
        }
    }
    for (int32_t i = 0; i < effects->attachedFxCount; ++i)
    {
        ParticleEmitter* const emitter = avatar_FindAttachedFx(entity, effects->attachedFxIds[i]);
        if (!emitter)
            continue;
        emitter->position = *position;
        std::copy_n(angles, 3, emitter->angles);
    }
}
