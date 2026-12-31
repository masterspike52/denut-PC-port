#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <new>

#include "core/array.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/memory.h"
#include "core/thread_context.h"
#include "core/vector_constants.h"
#include "game/actuator.h"
#include "game/asset_handlers.h"
#include "game/collision_info.h"
#include "game/cutscene.h"
#include "game/effect_manager.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_mind_drive.h"
#include "game/game_callback3.h"
#include "game/game_mode.h"
#include "game/ingame_view.h"
#include "game/input.h"
#include "game/level_script.h"
#include "game/light_probes.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/specospy_action.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_core.h"
#include "game/vehicle_flight.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_physics.h"
#include "game/vehicle_placement.h"
#include "game/vehicle_spawn.h"
#include "game/water_query.h"
#include "game/world_query.h"
#include "game/worlds.h"
#include "libraries/havok.h"

using namespace vehicle_core;

namespace
{
constexpr int32_t kMotionTypeKeyframed = 6;
constexpr int32_t kMotionTypeFixed = 7;
constexpr int32_t kActionMemoryClass = 41;

// A vehicle's vehicleState bits.
constexpr uint32_t kStateInWater = 1;
constexpr uint32_t kStatePartlyInWater = 2;
constexpr uint32_t kStateUnderWater = 4;
constexpr uint32_t kStateWheelsTouch = 8;
constexpr uint32_t kStateTouchesMoving = 0x10;
constexpr uint32_t kStateBodyTouches = 0x20;
constexpr uint32_t kStateTouchesUnmovable = 0x40;
constexpr uint32_t kStateCarReversing = 0x100;
constexpr uint32_t kStateFlying = 0x1000;
constexpr uint32_t kStateHelicopter = 0x2000;
constexpr uint32_t kStateHasFuel = 0x4000;
constexpr uint32_t kStateStill = 0x8000;
constexpr uint32_t kStateTipped = 0x10000;
constexpr uint32_t kStateHoldMask = 0xFFE1FFFF; // all but bits 17 to 20
constexpr uint32_t kStateHoldCutscene = 0xE0000;
constexpr uint32_t kStateSpringJump = 0x2000000;
constexpr uint32_t kStateLeftGround = 0x4000000;

// Flags in a block entry's flags.
constexpr uint32_t kEntryFires = 4;
constexpr uint32_t kEntrySeat = 8;
constexpr uint32_t kEntryConnects = 0x800;

const Vec4 kIdentity{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation

// 0x82D9F418 on: how a cutscene's vehicle follows its actor.
int32_t s_addsActorOffset = 0;
Vec4 s_actorOffset{0.0f, 0.0f, 0.0f, 0.0f}; // 0x82D9F41C
float s_actorLinearSmoothing = 1.0f; // 0x82D9F434
float s_actorLinearDamping = 1.0f; // 0x82D9F43C
float s_actorLinearPeriod = 0.01f; // 0x82D9F440
int32_t s_alwaysKeyframes = 0;     // 0x82D9F464

VehicleBlockClass* BlockClass(VehicleBlock* block)
{
    return reinterpret_cast<VehicleBlockClass*>(block);
}

const float* DefaultSettings(const Entity* vehicle)
{
    return static_cast<const float*>(vehicle->world->level->vehicleParams.defaultSettings);
}

RigidBodyProbe* Probe(const Entity* vehicle)
{
    return vehicle->probeAction ? static_cast<HavokActionRigidBodyPhysics*>(vehicle->probeAction)->probe : nullptr;
}

Actuator* EnsureActuator(Entity* vehicle)
{
    if (!vehicle->actuator)
        Entity_MakeActuator(vehicle);
    return static_cast<Actuator*>(vehicle->actuator);
}

bool ScriptReplays()
{
    const auto* const script = Level_CurrentScript();
    return script && script->isReplay;
}

bool CloseTo(const Vec4& a, const Vec4& b, float tolerance)
{
    return std::fabs(a.x - b.x) <= tolerance && std::fabs(a.y - b.y) <= tolerance &&
           std::fabs(a.z - b.z) <= tolerance && std::fabs(a.w - b.w) <= tolerance;
}

Vec4 Negated(const Vec4& v)
{
    return Vec4{-v.x, -v.y, -v.z, -v.w};
}

// Moves the effect with the vehicle.
void PlaceEffect(Effect* effect, const Matrix44& transform)
{
    effect->placedPosition = BlockMath::TransformPoint(effect->position, transform);
}

// Adds the action to this thread's world, unless the block still has it queued to go: then it just stays.
void AddAction(WorldPhysics* block, void* action)
{
    for (void** queued = InlineArray_Begin<void*>(block->actionsToRemove); queued < InlineArray_End<void*>(block->actionsToRemove);
         ++queued)
    {
        if (*queued == action)
        {
            InlineArray_Remove(&block->actionsToRemove, queued);
            return;
        }
    }
    hkpWorld_AddAction(t_threadContext.world, action);
}

// Fires one vehicle's blocks from the driver of another, or its own, and notes which of them can fire.
void FireBlocks(Entity* vehicle, Entity* target, const Profile* profile)
{
    const VehicleBlockEntry* const end = target->blocksEnd;
    for (VehicleBlockEntry* entry = target->blocks; entry < end; ++entry)
    {
        VehicleBlock* const block = entry->block;
        if (entry->flags & kEntrySeat)
        {
            if (block->firstPoint && (block->flags & 1))
                Vehicle_FireSeatBlockByButtons(vehicle, block);
        }
        else if (entry->flags & kEntryFires)
        {
            Vehicle_FireBlockByButtons(vehicle, target, block);
        }
        if (profile && profile->isLocal && (entry->flags & kEntryFires))
        {
            const int32_t ready = BlockClass(block)->CanFire(target);
            (*vehicle->blockReadiness)[block->asset] = ready;
        }
    }
}

void AddPropertyOnce(void* body, uint32_t key)
{
    if (!HavokEntity_HasProperty(body, key))
        hkpWorldObject_AddProperty(body, key, 1);
}

void DropProperty(void* body, uint32_t key)
{
    uint64_t old;
    if (HavokEntity_HasProperty(body, key))
        hkpWorldObject_RemoveProperty(&old, body, key);
}
} // namespace

// 0x822AAF90. Lets go of the body; act turns the actuator off too when the entity has no say in it.
void Actuator_Disable(ActuatorHold* hold, Entity* entity, void* body, Actuator* actuator)
{
    const float linear = hold->previousLinearDamping;
    hold->isHeld = 0;
    hold->timeLeft = 0.0f;
    HavokRigidBody_SetDamping(body, linear, HavokRigidBody_AngularDamping(body));
    VehicleMessageInt message{};
    WorldMessage_Init(&message, kVehicleMsgFlipStop);
    Send(entity, &message);
    if (!message.value && actuator)
    {
        actuator->isActive = 0;
        actuator->cancelsGravityWhenOff = 0;
        actuator->name = "Actuator (disabled)";
    }
}

// 0x822ACB08
void avatar_UpdateKeyframedMotion(Entity* entity)
{
    void* const body = entity->rigidBody;
    if (!body)
        return;
    const int32_t type = HavokEntity_MotionType(body);
    if (entity->keyframedCount)
    {
        if (type == kMotionTypeFixed || type == kMotionTypeKeyframed)
            return;
        entity->savedMotionType = type;
        hkpRigidBody_SetMotionType(static_cast<HavokRigidBody*>(body), kMotionTypeKeyframed, 1, 0);
        const Vec4 still{0.0f, 0.0f, 0.0f, 0.0f};
        hkpRigidBody_setLinearVelocity(body, &still);
        hkpRigidBody_setAngularVelocity(body, &still);
    }
    else if (type == kMotionTypeKeyframed && entity->savedMotionType != kMotionTypeKeyframed && entity->savedMotionType)
    {
        hkpRigidBody_SetMotionType(static_cast<HavokRigidBody*>(body), entity->savedMotionType, 1, 0);
    }
}

// 0x82334800
void Actuator_SetTurnTarget(Actuator* actuator, const Vec4& rotation)
{
    hkpEntity_Activate(actuator->entity);
    actuator->targetRotation = rotation;
    actuator->angularVelocity = HavokRigidBody_AngularVelocity(actuator->entity);
    actuator->matchesTargetVelocity = 0;
    actuator->movesAngular = 1;
    actuator->movesLinear = 0;
    actuator->Activate();
}

// 0x82369950
void AngleSearch_ConsiderCandidate(AngleSearch* search, float angle)
{
    if (!search->candidateCount)
    {
        search->bestIndex = 0;
        search->bestAngle = WrapAngle(angle);
    }
    else if (std::fabs(WrapAngle(angle - search->wantedAngle)) < std::fabs(WrapAngle(search->bestAngle - search->wantedAngle)))
    {
        search->bestIndex = search->candidateCount;
        search->bestAngle = WrapAngle(angle);
    }
    ++search->candidateCount;
}

// 0x82216C78
int32_t Vehicle_GetHitSide(Entity* vehicle, const Vec4* direction)
{
    constexpr float kSides[4] = {0.0f, -kPi * 0.5f, kPi * 0.5f, kPi}; // 0x821108B8
    float yaw;
    float difference = 0.0f;
    if (Vector3_ToYaw(&yaw, *direction))
    {
        float angles[3];
        Entity_GetWorldAngles(vehicle, angles);
        difference = WrapAngle(yaw - angles[1]) - kPi;
    }
    AngleSearch search{WrapAngle(difference), 0, 0, 0.0f};
    for (const float side : kSides)
        AngleSearch_ConsiderCandidate(&search, side);
    return search.bestIndex;
}

// 0x821D65D8. A rider without a seat of its own takes the last free part it could sit in, or the first of its kind.
void Vehicle_SeatWaitingRiders(Entity* vehicle)
{
    constexpr int32_t kGunnerPart = 4;
    constexpr int32_t kGrenadeGunnerPart = 16;
    if (!vehicle->riders.count)
        return;
    const VehicleRider* const end = InlineArray_End<VehicleRider>(vehicle->riders);
    for (VehicleRider* rider = InlineArray_Begin<VehicleRider>(vehicle->riders); rider < end; ++rider)
    {
        const VehicleSeat* seat = rider->seat;
        if (!seat)
        {
            for (const VehiclePart* part = vehicle->parts; part < vehicle->partsEnd; ++part)
            {
                if (part->block->firstRider)
                    continue;
                if (part->kind == rider->blockKind)
                {
                    seat = part->block;
                    break;
                }
                if (rider->blockKind == kGunnerPart && part->kind == kGrenadeGunnerPart)
                    seat = part->block;
            }
        }
        if (!seat)
            continue;
        VehicleMessageEnterVehicle message{};
        WorldMessage_Init(&message, kVehicleMsgEnterVehicle);
        message.vehicle = vehicle;
        message.seat = seat;
        message.entersAtOnce = rider->entersAtOnce;
        Send(rider->rider, &message);
    }
    vehicle->riders.count = 0;
    vehicle->riders.end = vehicle->riders.data;
}

// 0x821D6068
void Vehicle_UpdateContactAndFlightState(Entity* vehicle)
{
    constexpr uint32_t kGrounded = kStateWheelsTouch | kStateBodyTouches | 0x400;
    uint32_t& state = vehicle->vehicleState;
    const bool touches = vehicle->collisionInfo.contacts.count || vehicle->vehicleParts.touchCounts[1] > 0;
    state = touches ? state | kStateBodyTouches : state & ~kStateBodyTouches;
    state = (vehicle->collisionInfo.flags & 0x40) ? state | kStateTouchesUnmovable : state & ~kStateTouchesUnmovable;
    if (vehicle->pushingSpringCount && !(state & kGrounded))
    {
        state |= kStateSpringJump;
        vehicle->restitutionOverride = 0.0f;
    }
    else if ((state & kStateSpringJump) && (state & kGrounded))
    {
        state &= ~kStateSpringJump;
        vehicle->restitutionOverride = FLT_MAX;
    }
    const auto* const flight = static_cast<const VehicleFlight*>(vehicle->controllers[1]);
    const int32_t mode = flight ? flight->flightKind : 0;
    state = mode ? state | kStateFlying : state & ~kStateFlying;
    state = mode == 2 ? state | kStateHelicopter : state & ~kStateHelicopter;
}

// 0x8223F618. lockedButtons keeps the buttons held since before it had its driver from firing until they're let go.
void Vehicle_FireAllBlocks(Entity* vehicle)
{
    constexpr uint32_t kFireButtons = 0x7000;
    if (vehicle->isRewinding || vehicle->isGhost)
        return;
    const VehicleDriverPad* const pad = Vehicle_GetDriverPad(vehicle, false);
    if (!pad)
        vehicle->lockedButtons = 0;
    else if (!Vehicle_CanUseControls(vehicle))
        vehicle->lockedButtons = kFireButtons;
    else if (vehicle->lockedButtonTime == 0.0f)
        vehicle->lockedButtons &= pad->samples[pad->latestIndex].buttons;
    if (vehicle->lockedButtonTime != 0.0f)
        vehicle->lockedButtonTime = RunDown(vehicle->lockedButtonTime, vehicle->frameTime);

    const Entity* const rider = Vehicle_GetDriverSeatRider(vehicle);
    Profile* const profile = rider ? rider->player : nullptr;
    FireBlocks(vehicle, vehicle, profile);
    Entity* const* const end = vehicle->attachedEnd;
    for (Entity* const* other = vehicle->attached; other < end; ++other)
        FireBlocks(vehicle, *other, profile);
    if (!profile || !profile->isLocal)
        return;
    for (uint32_t i = 0; i < 3; ++i)
    {
        const uint32_t button = 0x1000u << i;
        if (!(vehicle->takenButtons & button))
            continue;
        const uint32_t key = vehicle->buttonAssets[i];
        IngameView_SetFaceButtonOverlay(profile, button, Vehicle_GetBlockReadiness(vehicle, &key));
    }
}

// 0x82246278. Takes it while the vehicle is local; nothing runs out while a game or the level says so.
bool Vehicle_ConsumeResource(Entity* vehicle, int32_t resource, float amount)
{
    const GameWorld* const world = vehicle->world;
    if (vehicle->isRewinding || vehicle->isGhost)
        return true;
    bool endless = true;
    if (world)
    {
        const WorldLevel* const level = world->level;
        endless = level->gameState && vehicle->ownerPlayer
                      ? level->playerControlsLocked[Session_LookupPlayerValue(vehicle->ownerPlayer)] != 0
                      : level->controlsLocked != 0;
        endless = endless || (level->gameId && level->gameEndlessResources);
    }
    if (endless || vehicle->hasUnlimitedResource[resource] || (!resource && g_isOnline && g_demoFlag[0]))
        return true;
    float& left = vehicle->resourcesLeft[resource];
    if (amount <= 0.0f)
        return left > 0.0f;
    const bool enough = left >= amount;
    if (IsLocal(vehicle))
        left -= enough ? amount : left;
    return enough;
}

// 0x821D56A0. Gathers them again when asked to, and takes up to five into the box.
void Vehicle_UpdateAttachedVehicles(Entity* vehicle)
{
    constexpr uint16_t kAttachedCapacity = 10;
    constexpr int32_t kMostInBox = 5;
    if (!vehicle->isAttached || !vehicle->hasVehicleBox)
    {
        vehicle->hasAttachedBox = 0;
        return;
    }
    if (vehicle->isAttachedStale)
    {
        InlineArray attached;
        InlineArray_Init(&attached, sizeof(Entity*), kAttachedCapacity, 0);
        Vehicle_CollectAttachedVehicles(vehicle, &attached, 0);
        Vehicle_SetAttachedVehicles(vehicle, &attached);
        Entity* const* const end = vehicle->attachedEnd;
        for (Entity* const* other = vehicle->attached; other < end; ++other)
            Vehicle_SetAttachedVehicles(*other, &attached);
        InlineArray_Free(&attached);
    }
    if (vehicle->isConnectedStale)
    {
        vehicle->connectedVehicles.count = 0;
        vehicle->connectedVehicles.end = vehicle->connectedVehicles.data;
        const VehicleBlockEntry* const end = vehicle->blocksEnd;
        for (const VehicleBlockEntry* entry = vehicle->blocks; entry < end; ++entry)
        {
            if (!(entry->flags & kEntryConnects))
                continue;
            VehicleMessageEntity message{};
            WorldMessage_Init(&message, kVehicleMsgGetConnectedVehicle);
            Send(entry->block, &message);
            if (message.entity)
                *static_cast<Entity**>(InlineArray_Push(&vehicle->connectedVehicles)) = message.entity;
        }
        vehicle->isConnectedStale = 0;
    }
    vehicle->hasAttachedBox = 1;
    Vec4& low = vehicle->attachedBoxMin;
    Vec4& high = vehicle->attachedBoxMax;
    low = vehicle->vehicleBoxMin;
    high = vehicle->vehicleBoxMax;
    int32_t taken = 0;
    for (Entity* const* other = vehicle->attached; other < vehicle->attachedEnd && taken < kMostInBox; ++other, ++taken)
    {
        const Vec4& otherLow = (*other)->vehicleBoxMin;
        const Vec4& otherHigh = (*other)->vehicleBoxMax;
        low = Vec4{std::min(low.x, otherLow.x), std::min(low.y, otherLow.y), std::min(low.z, otherLow.z),
                   std::min(low.w, otherLow.w)};
        high = Vec4{std::max(high.x, otherHigh.x), std::max(high.y, otherHigh.y), std::max(high.z, otherHigh.z),
                    std::max(high.w, otherHigh.w)};
    }
    vehicle->isAttached = vehicle->attachedList.count || vehicle->ropes.count;
}

// 0x821E2970
void Vehicle_UpdateAmbientLight(Entity* vehicle)
{
    constexpr float kConstantScale[4] = {0x1.C5F304p-1f, 0x1.062184p+0f, 0x1.062184p+0f, 0x1.062184p+0f}; // 0x82115FC0
    constexpr uint32_t kOwnAmbient = 0x40000000;
    float red[16];
    float green[16];
    float blue[16];
    LightProbes_GetLighting(vehicle->world->lightProbes, &vehicle->transform, red, green, blue, 1, 1);
    const VehicleBlockEntry* const end = vehicle->blocksEnd;
    for (const VehicleBlockEntry* entry = vehicle->blocks; entry < end; ++entry)
    {
        if (!entry->block->model)
            continue;
        RenderGraphInstance* const graph = entry->block->model->renderGraph;
        std::memcpy(graph->ambientCoefficients, red, sizeof(red));
        std::memcpy(graph->ambientCoefficients + 0x40, green, sizeof(green));
        std::memcpy(graph->ambientCoefficients + 0x80, blue, sizeof(blue));
        const auto scaled = [&kConstantScale](const float* colour) {
            return Vec4{colour[0] * kConstantScale[0], colour[1] * kConstantScale[1], colour[2] * kConstantScale[2],
                        colour[3] * kConstantScale[3]};
        };
        graph->ambientRed[0] = scaled(red);
        graph->ambientGreen[0] = scaled(green);
        graph->ambientBlue[0] = scaled(blue);
        graph->flags |= kOwnAmbient;
    }
}

// 0x8223ECC8
void Vehicle_UpdateDamageAndImpacts(Entity* vehicle, float dt)
{
    constexpr float kRemoteEffectDamage = 0.75f;
    constexpr float kHardContact = 5.0f;
    vehicle->lastGroupCount = vehicle->blockGroups.count;
    if (vehicle->damageEffect)
        vehicle->damageEffect->placedPosition = vehicle->position;
    if (vehicle->flashTime != 0.0f)
        vehicle->flashTime = RunDown(vehicle->flashTime, dt);
    Vehicle_UpdateInvulnerability(vehicle, dt);
    Vehicle_UpdateHealthBadges(vehicle);
    const Matrix44 transform = vehicle->transform;
    for (Effect*& effect : vehicle->wreckEffects)
    {
        if (!effect)
            continue;
        if (IsLocal(vehicle) || vehicle->healthShare <= kRemoteEffectDamage)
            PlaceEffect(effect, transform);
        else
            EndEffect(effect);
    }
    if (vehicle->repairEffect)
        PlaceEffect(vehicle->repairEffect, transform);

    const InlineArray& contacts = vehicle->collisionInfo.contacts;
    const InlineArray& records = vehicle->collisionInfo.records;
    if (Vehicle_CountRiders(vehicle, 2) > 0)
    {
        const auto* const end = InlineArray_End<CollisionContactRecord>(records);
        for (const auto* record = InlineArray_Begin<CollisionContactRecord>(records); record < end; ++record)
        {
            if (record->flags & 4)
                continue;
            const CollisionContact* const contact =
                InlineArray_Begin<CollisionContact>(contacts) +
                (record - InlineArray_Begin<CollisionContactRecord>(vehicle->collisionInfo.records));
            if (!contact->part)
                continue;
            VehicleMessageContact message{};
            WorldMessage_Init(&message, kVehicleMsgGotContact);
            message.contact = contact;
            Send(Caff_Pointer(contact->part), &message);
        }
    }
    if (vehicle->noSplitCount || !IsLocal(vehicle) || vehicle->noEditBlockCount)
        return;
    if (g_isOnline && !vehicle->neverRecovers)
        Vehicle_UpdateRecovery(vehicle, dt);
    if (!ScriptReplays())
        Vehicle_ApplyContactDamage(vehicle);
    if (vehicle->isPickedUp)
        return;

    const CollisionContactRecord* hardest = nullptr;
    float most = 0.0f;
    const auto* const recordsEnd = InlineArray_End<CollisionContactRecord>(records);
    for (const auto* record = InlineArray_Begin<CollisionContactRecord>(records); record < recordsEnd; ++record)
    {
        if (record->flags & (2 | 4))
            continue;
        const bool always = (record->flags & 0x10) != 0;
        if ((record->approachSpeed >= kHardContact || always) && (record->approachSpeed > most || (always && most == 0.0f)))
        {
            hardest = record;
            most = record->approachSpeed;
        }
    }
    if (hardest && !ScriptReplays())
    {
        const CollisionContact& contact =
            InlineArray_Begin<CollisionContact>(contacts)[hardest -
                                                          InlineArray_Begin<CollisionContactRecord>(records)];
        VehicleMessageImpact impact{};
        WorldMessage_Init(&impact, kVehicleMsgVehicleImpact);
        impact.impact = BlockMath::Scale(contact.normal, contact.impulse);
        impact.side = Vehicle_GetHitSide(vehicle, &impact.impact);
        impact.vehicle = vehicle;
        impact.hitEntity = static_cast<Entity*>(contact.otherEntity);
        for (const VehicleRiderPad* entry = vehicle->riderPads; entry;)
        {
            const VehicleRiderPad* const next = entry->next;
            Send(entry->rider, &impact);
            entry = next;
        }
        VehicleMessageCollision collision{};
        WorldMessage_Init(&collision, kVehicleMsgCollision);
        collision.strength = contact.impulse;
        collision.side = impact.side;
        const VehicleBlockEntry* const end = vehicle->blocksEnd;
        for (const VehicleBlockEntry* entry = vehicle->blocks; entry < end; ++entry)
            Send(entry->block, &collision);
    }
    if (vehicle->groupsAreStale)
    {
        Vehicle_BuildBlockGroups(vehicle);
        vehicle->groupsAreStale = 0;
    }
}

// 0x8223E7F0. Follows the axis it was turning about as it rolls or spins; hasSpun gets the turn once it's all round.
void Vehicle_TrackSpins(Entity* vehicle)
{
    constexpr float kLeastRate = 0.5f;
    constexpr float kNearlyRound = 0.8f;
    std::memset(vehicle->hasSpun, 0, sizeof(vehicle->hasSpun));
    if (!Vehicle_CountRiders(vehicle, 2))
        return;
    const Vec4 rate = BlockMath::InverseRotate(vehicle->rotation, vehicle->angularVelocity);
    const float x = std::fabs(rate.x);
    const float y = std::fabs(rate.y);
    const float z = std::fabs(rate.z);
    int32_t index;
    Vec4 axis;
    float along;
    if (x > y && x > z && x > kLeastRate)
    {
        index = 3;
        axis = Vec4{0.0f, 0.0f, 1.0f, 0.0f};
        along = rate.x;
    }
    else if (z > y && z > x && z > kLeastRate)
    {
        index = 0;
        axis = Vec4{0.0f, 1.0f, 0.0f, 0.0f};
        along = rate.z;
    }
    else
    {
        vehicle->isSpinTracked = 0;
        return;
    }
    const float way = along >= 0.0f ? 1.0f : -1.0f;
    const Vec4 turned = Quat_Rotate(vehicle->rotation, axis);
    if (!vehicle->isSpinTracked || vehicle->spinIndex != index || vehicle->spinWay != way)
    {
        vehicle->spinWay = way;
        vehicle->lastSpinCos = 1.0f;
        vehicle->isSpinTracked = 1;
        vehicle->spinIndex = index;
        vehicle->spinAxis = turned;
        return;
    }
    const float cosine = BlockMath::Dot3(vehicle->spinAxis, turned);
    if (cosine <= kNearlyRound || cosine - vehicle->lastSpinCos <= 0.001f)
    {
        vehicle->lastSpinCos = cosine;
        return;
    }
    vehicle->hasSpun[index] = 1;
    vehicle->isSpinTracked = 0;
}

// 0x821E2A98
void Vehicle_StepControllersAfterPhysics(Entity* vehicle, float dt)
{
    vehicle->vehicleState &= ~0x10000000u;
    if (vehicle->areControllersOff)
        return;
    for (VehicleController* const part : vehicle->controllers)
    {
        if (!part)
            continue;
        if (part->activity != 0.0f)
            part->StepAfterPhysicsWhileActive(dt);
        part->StepAfterPhysics(dt);
    }
    if (auto* const motor = static_cast<VehicleImpulseListener*>(vehicle->probeListener))
    {
        motor->isEnabled = vehicle->hasGyroscopePower || !Vehicle_GetTravelKind(vehicle) || Vehicle_IsDriverInputBlocked(vehicle);
        motor->isOffGround = !(vehicle->vehicleState & (kStateWheelsTouch | kStateTouchesUnmovable));
        const Vec4 none{0.0f, 0.0f, 0.0f, 0.0f};
        motor->angularPush = vehicle->hasAirControl ? vehicle->airTurn : none;
        motor->linearPush = vehicle->hasAirControl ? vehicle->airPush : none;
    }
    vehicle->flightExtraMass = 0.0f;
}

// 0x821D5D98
void Vehicle_UpdateRiderProperties(Entity* vehicle)
{
    constexpr uint32_t kRiderChanged = 0x1000; // in vehicleFlags
    constexpr uint32_t kPropertyPlayerIn = 8204;
    constexpr uint32_t kPropertyOtherIn = 8205;
    constexpr uint32_t kPropertyDrivenFast = 8215;
    if (!(vehicle->vehicleFlags & kRiderChanged))
        return;
    if (void* const body = vehicle->rigidBody)
    {
        const Entity* const rider = Vehicle_GetDriver(vehicle);
        if (!rider)
        {
            DropProperty(body, kPropertyPlayerIn);
            DropProperty(body, kPropertyOtherIn);
            DropProperty(body, kPropertyDrivenFast);
        }
        else if (rider->entityKind == 2 || Entity_IsLocalHumanPlayer(rider))
        {
            AddPropertyOnce(body, kPropertyPlayerIn);
            DropProperty(body, kPropertyOtherIn);
        }
        else
        {
            AddPropertyOnce(body, kPropertyOtherIn);
            DropProperty(body, kPropertyPlayerIn);
        }
    }
    vehicle->vehicleFlags &= ~kRiderChanged;
}

// 0x821D5868. editorCount holds it where its editor wants it, swaying; isPickedUp where something else puts
// heldPosition.
void Vehicle_UpdateEditorAndPickUpHold(Entity* vehicle, float dt)
{
    constexpr float kMostSway = 0.78539819f; // flt_82DA32F4
    void* const body = vehicle->rigidBody;
    bool keep = false;
    vehicle->addingTimeLeft = std::clamp(vehicle->addingTimeLeft - dt, 0.0f, 1.0f);
    if (vehicle->addingCount)
    {
        if (!vehicle->lastAddingCount)
        {
            Vehicle_AddOrRemoveEditor(vehicle, vehicle->addingCount);
            vehicle->addingTimeLeft = 1.0f;
        }
    }
    else if (vehicle->lastAddingCount)
    {
        if (vehicle->keepsAdding || vehicle->addingTimeLeft > 0.0f)
            keep = true;
        else
            Vehicle_AddOrRemoveEditor(vehicle, 0);
    }

    const Vec4 zero{0.0f, 0.0f, 0.0f, 0.0f};
    if (vehicle->editorCount)
    {
        if (!vehicle->lastEditorCount)
        {
            if (vehicle->isHeldByActuator)
                Actuator_Disable(&vehicle->actuatorHold, vehicle, vehicle->rigidBody, static_cast<Actuator*>(vehicle->actuator));
            if (vehicle->world)
                Vehicle_SetBeingEdited(vehicle, true);
            Vec4 base = vehicle->position;
            base.y -= Vehicle_GetReachBelowOrigin(vehicle, &kIdentity);
            vehicle->lastLiftHeight = 0.0f;
            vehicle->liftHeight = 0.0f;
            vehicle->pickedUpRotation = vehicle->rotation;
            vehicle->editorCuePosition = base;
            vehicle->heldRotationOverride = kIdentity;
            vehicle->heldOffset = zero;
        }
    }
    else if (vehicle->lastEditorCount)
    {
        Vehicle_SetBeingEdited(vehicle, false);
        if (body && !vehicle->noEditBlockCount && vehicle->rigidBody)
            hkpEntity_Activate(vehicle->rigidBody);
        vehicle->lastLiftHeight = 0.0f;
        vehicle->liftHeight = 0.0f;
        vehicle->editorCuePosition = zero;
        vehicle->pickedUpRotation = kIdentity;
        vehicle->heldRotationOverride = kIdentity;
        vehicle->heldOffset = zero;
    }

    if (vehicle->editorCount)
    {
        Vec4 position = vehicle->heldPosition;
        Vec4 rotation = vehicle->heldRotation;
        if (IsLocal(vehicle))
            Vehicle_UpdateHeldPose(vehicle, &position, &rotation);
        if (body)
        {
            if (Actuator* const actuator = EnsureActuator(vehicle))
            {
                if (vehicle->liftHeight != vehicle->lastLiftHeight || vehicle->isHeldPlaceNew)
                {
                    Actuator_SetTargets(actuator, position, rotation);
                    vehicle->isHeldPlaceNew = 0;
                }
                actuator->linearDamping = 0.8f;
                actuator->linearSmoothing = 0.8f;
                actuator->linearPeriod = 0.2f;
                actuator->angularDamping = 1.0f;
                actuator->torqueSmoothing = 0.8f;
                actuator->angularPeriod = 0.1f;
            }
            const float sway = vehicle->previewSteer;
            if (sway > kMostSway)
                vehicle->previewSteerWay = -1.0f;
            else if (sway < -kMostSway)
                vehicle->previewSteerWay = 1.0f;
            vehicle->previewSpin += dt * 2.3f;
            vehicle->previewSteer = vehicle->previewSteerWay * dt * 0.8f + sway;
            vehicle->previewPropellerAngle = WrapAngle(dt * 1.3f + vehicle->previewPropellerAngle);
        }
        else
        {
            Entity_SetPositionAndRotation(vehicle, position, rotation);
        }
    }

    if (!vehicle->isPickedUp)
    {
        if (vehicle->wasPickedUp)
        {
            Vehicle_SetBeingEdited(vehicle, false);
            ++vehicle->collidesCount;
        }
    }
    else if (!vehicle->wasPickedUp)
    {
        Vehicle_SetBeingEdited(vehicle, true);
        VehicleMessageEntity message{};
        WorldMessage_Init(&message, kVehicleMsgVehicleDrop);
        message.entity = vehicle;
        const GameWorld* const world = vehicle->world;
        const WorldActorEntry* const end = world->actorsEnd;
        for (const WorldActorEntry* entry = world->actors; entry < end; ++entry)
            Send(entry->actor, &message);
        --vehicle->collidesCount;
    }

    if (vehicle->isPickedUp)
    {
        if (body)
        {
            if (Actuator* const actuator = EnsureActuator(vehicle))
            {
                Actuator_SetTargets(actuator, vehicle->heldPosition, vehicle->heldRotation);
                actuator->linearDamping = 1.0f;
                actuator->angularDamping = 1.0f;
                actuator->linearSmoothing = 0.9f;
                actuator->linearPeriod = 0.05f;
                actuator->torqueSmoothing = 0.9f;
                actuator->angularPeriod = 0.05f;
            }
        }
        else
        {
            Entity_SetPositionAndRotation(vehicle, vehicle->heldPosition, vehicle->heldRotation);
        }
    }
    vehicle->lastLiftHeight = vehicle->liftHeight;
    vehicle->liftHeight = 0.0f;
    vehicle->lastEditorCount = vehicle->editorCount;
    vehicle->wasPickedUp = vehicle->isPickedUp;
    if (!keep)
        vehicle->lastAddingCount = vehicle->addingCount;
    vehicle->keepsAdding = 0;
}

// 0x825E73F8. How far its blocks' weighted centre is from the middle of its grid, turned.
Vec4 Vehicle_GetCentreFromGridMiddle(Entity* vehicle, const Vec4& rotation)
{
    VehicleBlockGrid* const grid = &vehicle->blockGrid;
    uint32_t size;
    VehicleBlockGrid_GetSizePacked(grid, &size);
    const Vec4 half{static_cast<float>(std::max(PackedGridPos_X(size) - 1, 0)) * 0.5f,
                    static_cast<float>(std::max(PackedGridPos_Y(size) - 1, 0)) * 0.5f,
                    static_cast<float>(std::max(PackedGridPos_Z(size) - 1, 0)) * 0.5f, 0.0f};
    if (grid->centreIsStale)
        VehicleBlockGrid_UpdateWeightedCentroid(grid);
    return Quat_Rotate(rotation, BlockMath::Sub(grid->centre, half));
}

// 0x825E7580. Whether there's ground under the point.
int32_t Vehicle_HasGroundUnder(Entity* vehicle, const Vec4* position)
{
    Vec4 from = *position;
    Vec4 to = *position;
    from.y += 0.8f;
    to.y -= 1.5f;
    WorldQuery* const query = WorldQueries_ClaimQuery(vehicle->world->queries);
    *static_cast<Entity**>(InlineArray_Push(&query->ignored)) = vehicle;
    const int32_t hit = WorldQuery_SphereCast(query, &from, &to, 0.25f, 4, 0, 1, 1);
    query->ignored.count = 0;
    query->ignored.end = query->ignored.data;
    query->world->objectGrid.slotsInUse[query->slot] = 0;
    return hit;
}

// 0x825E7658. Steers its stick by how fast the cutscene turned the vehicle.
void Vehicle_SetDriverStickFromTurn(Entity* vehicle)
{
    constexpr float kLeastTurn = 0.3f;
    constexpr float kFullTurn = 2.0f;
    Entity* const rider = Vehicle_GetDriver(vehicle);
    if (!rider)
        return;
    WorldPad* const pad = rider->pad;
    float angles[3];
    Entity_GetWorldAngles(vehicle, angles);
    const float turn = WrapAngle(vehicle->lastActorHeading - angles[1]) * (1.0f / vehicle->frameTime);
    if (std::fabs(turn) <= kLeastTurn)
        return;
    const float amount = Math_Remap(std::fabs(turn), kLeastTurn, kFullTurn, 0.0f, 1.0f);
    PadSample& sample = pad->state.samples[pad->state.latestIndex];
    sample.leftX = amount * (turn >= 0.0f ? 1.0f : -1.0f);
    sample.leftY = 0.0f;
    rider->buggyKind = 1;
}

// 0x8224E7D0
void Vehicle_FollowCutsceneActor(Entity* vehicle)
{
    const Cutscene* const cutscene = vehicle->cutscene;
    if (!cutscene)
        return;
    Entity* const actor = cutscene->actors[vehicle->cutsceneActorIndex].entity;
    vehicle->resourcesLeft[1] = vehicle->ammoCapacity;
    vehicle->resourcesLeft[0] = vehicle->fuelCapacity;
    Matrix44 root;
    EntityBones_GetMatrix(&root, BoneSlot(actor), 0);
    const Vec4 rotation = Quat_Normalize(Quat_FromMatrix(root));
    Vec4 position;
    Entity_GetBonePosition(actor, 0, &position);
    if (BlockMath::Dot3(vehicle->actorOffset, vehicle->actorOffset) > 0.01f || s_addsActorOffset)
    {
        Vec4 offset = vehicle->actorOffset;
        if (s_addsActorOffset)
            offset = BlockMath::Add(offset, s_actorOffset);
        position = BlockMath::Add(position, Quat_Rotate(rotation, offset));
    }

    const bool keyframed = vehicle->isKeyframed || s_alwaysKeyframes;
    if (!vehicle->isPlacedAtActor)
    {
        Entity_ReturnToVisibleList(vehicle);
        Entity_RemoveFromVisibleList(actor);
        Vec4 place = position;
        float angles[3];
        Entity_GetBoneAngles(actor, 0, angles);
        if (keyframed)
        {
            vehicle->vehicleState &= kStateHoldMask;
            Vehicle_ApplyPhysicsRunFlags(vehicle);
            ++vehicle->keyframedCount;
            avatar_UpdateKeyframedMotion(vehicle);
            place = BlockMath::Add(position, Vehicle_GetCentreFromGridMiddle(vehicle, rotation));
        }
        else
        {
            place.y += Vehicle_GetReachBelowOrigin(vehicle, nullptr);
        }
        Entity_MoveToPosition(vehicle, &place, angles, 0, 0);
        vehicle->isPlacedAtActor = 1;
    }
    else if (!keyframed)
    {
        vehicle->vehicleState = (vehicle->vehicleState & kStateHoldMask) | kStateHoldCutscene;
        Vehicle_ApplyPhysicsRunFlags(vehicle);
        if (vehicle->probeAction)
            static_cast<HavokActionRigidBodyPhysics*>(vehicle->probeAction)->probeFlags = 1;
        if (Actuator* const actuator = EnsureActuator(vehicle))
        {
            actuator->linearDamping = s_actorLinearDamping;
            actuator->linearSmoothing = s_actorLinearSmoothing;
            actuator->linearPeriod = s_actorLinearPeriod;
            if (vehicle->vehicleParts.carCount && Vehicle_HasGroundUnder(vehicle, &position))
            {
                constexpr float kSame = 0.01f;
                actuator->Activate();
                actuator->neverHolds = 1;
                actuator->forceScale = Vec4{1.0f, 0.0f, 1.0f, 0.0f}; // unk_82160B90
                Vec4 before = vehicle->lastActorPosition;
                before.w = position.w;
                if (CloseTo(position, before, kSame) &&
                    (CloseTo(rotation, vehicle->lastActorRotation, kSame) ||
                     CloseTo(rotation, Negated(vehicle->lastActorRotation), kSame)))
                    Actuator_SetTurnTarget(actuator, rotation);
                else
                    Actuator_SetTargets(actuator, position, rotation);
            }
            else
            {
                actuator->neverHolds = 1;
                actuator->forceScale = Vec4{1.0f, 1.0f, 1.0f, 0.0f}; // unk_82160BA0
                actuator->Activate();
                Vec4 raised = position;
                raised.y += vehicle->spawnHeight;
                Actuator_SetTargets(actuator, raised, rotation);
            }
        }
        Vehicle_SetDriverStickFromTurn(vehicle);
    }
    float angles[3];
    Entity_GetWorldAngles(vehicle, angles);
    vehicle->lastActorHeading = angles[1];
    vehicle->lastActorPosition = position;
    vehicle->lastActorRotation = rotation;
}

// 0x825E9480. False while rumbleCooldown is set or it has no local player; the first level is b's, the second a's.
bool Vehicle_RaiseDriverRumble(Entity* vehicle, float a, float b)
{
    if (vehicle->rumbleCooldown != 0.0f)
        return false;
    const Entity* const rider = Vehicle_GetDriver(vehicle);
    if (!rider || !Entity_IsLocalHumanPlayer(rider) || !Entity_IsGroupReleased(rider))
        return false;
    RumbleMotors& pad = g_rumbleMotors[rider->player->padIndex];
    pad.requestedLevels[0] = std::max(pad.requestedLevels[0], b);
    pad.requestedLevels[1] = std::max(pad.requestedLevels[1], a);
    vehicle->hasRumbled = 1;
    return true;
}

// 0x825E9530. Online, on a wreck's blocks with flag 0x2000; one at most.
void Vehicle_SpawnDisabledSparks(Entity* vehicle, float chance)
{
    constexpr uint32_t kSparks = 0x2000; // in a block's flags
    if (!g_isOnline || vehicle->health != 0.0f || vehicle->maxHealth == 0.0f)
        return;
    const GameWorld* const world = vehicle->world;
    if (!world->effectManager)
        return;
    AssetId id;
    NamedAssets_Find("fxDisabledVehicleSparks", &id);
    const float limit = chance * 0.12f;
    const VehicleBlockEntry* const end = vehicle->blocksEnd;
    for (const VehicleBlockEntry* entry = vehicle->blocks; entry < end; ++entry)
    {
        if (BlockMath::RandomUnit() > limit || !(entry->block->flags & kSparks))
            continue;
        const Vec4 up{0.0f, 1.0f, 0.0f, 0.0f};
        Vec4 position = entry->block->transform.r[3];
        EffectSpawnBlock params{};
        params.position = position;
        params.axis = up;
        params.placedPosition = position;
        params.placedAxis = up;
        params.placementFlags[0] = 1;
        params.boneIndex = 0xFFFFFFFF;
        params.marker = kEffectSpawnMarker;
        Effect_Spawn(world->effectManager, &id, &params, false, 0, nullptr, world->clock.time, -1.0f, nullptr, nullptr);
        return;
    }
}

// 0x825E9710
void Vehicle_CreateBuoyancyListener(Entity* vehicle)
{
    if (vehicle->buoyancyListener)
        return;
    void* const memory = Mem_Alloc(sizeof(VehicleBuoyancyListener));
    auto* const listener = memory ? new (memory) VehicleBuoyancyListener : nullptr;
    vehicle->buoyancyListener = listener;
    if (!Vehicle_AddProbeListener(vehicle, listener))
    {
        Mem_Free(vehicle->buoyancyListener);
        vehicle->buoyancyListener = nullptr;
    }
}

// 0x825E97B8
void Vehicle_CreateSpecospyAction(Entity* vehicle)
{
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(SpecospyAction), kActionMemoryClass);
    auto* const action = new (memory) SpecospyAction(vehicle->rigidBody, vehicle->world);
    action->memSizeAndFlags = sizeof(SpecospyAction);
    vehicle->specospyAction = action;
    AddAction(&vehicle->world->physics, action);
    action->isFlying = 0;
    action->name = "Specospy (inactive)";
    std::memcpy(&action->holdsWeight, static_cast<const uint8_t*>(vehicle->specospyParams) + 0x9C, sizeof(action->holdsWeight));
    if (vehicle->hasSpecospyParams)
        vehicle->areSpecospyParamsNew = 1;
}

// 0x825E9920
void Vehicle_MoveKeyframedBody(Entity* vehicle)
{
    void* const body = vehicle->rigidBody;
    if (!body)
        return;
    const float dt = vehicle->frameTime;
    float angles[3];
    Entity_GetWorldAngles(vehicle, angles);
    for (int32_t i = 0; i < 3; ++i)
        angles[i] += vehicle->keptTurnRates[i] * dt;
    const Vec4 position = BlockMath::MulAdd(vehicle->keptVelocity, dt, vehicle->position);
    const Vec4 rotation = Quat_Normalize(Quat_FromEuler(angles));
    hkpKeyFrameUtility_applyHardKeyFrame(&position, &rotation, 1.0f / dt, body);
}

// 0x825E9E50
void VehicleBuoyancyListener::AdjustForces(void* body, const Matrix44*, RigidBodyProbe* probe, float)
{
    if (!buoyancyMode)
        return;
    const Vec4 gravity = HavokWorld_Gravity(HavokEntity_World(body));
    const float weight =
        BlockMath::Length3(BlockMath::Scale(gravity, hkpRigidBody_getMass(HavokEntity_Motion(body))));
    Vec4 sum;
    const float strength = RigidBodyProbe_GetBuoyancy(probe, &sum);
    if (buoyancyMode == 1)
    {
        InlineArray* const list = strength >= 1.0f ? probe->GetImpulseList(0) : nullptr;
        if (list)
            ProbeImpulse_ScaleList(list, weight / strength);
    }
    else if (buoyancyMode == 2)
    {
        for (InlineArray* list = probe->GetImpulseList(0); list && list->count; list = probe->GetImpulseList(0))
            InlineArray_Remove(list, list->data);
    }
    else if (buoyancyMode == 3)
    {
        InlineArray* const list = strength >= 1.0f && buoyancyScale != 1.0f ? probe->GetImpulseList(0) : nullptr;
        if (list)
            ProbeImpulse_ScaleList(list, buoyancyScale);
    }
}

// 0x8224E5A8
void Vehicle_ApplyRequestedPhysics(Entity* vehicle)
{
    constexpr size_t kSpecospyParams = 0xB0;
    void* const body = vehicle->rigidBody;
    if (vehicle->keyframedTimeLeft > 0.0f)
        vehicle->keyframedTimeLeft = vehicle->isBodyKeyframed ? 0.0f : vehicle->keyframedTimeLeft - vehicle->frameTime;
    if (vehicle->isBodyKeyframed != vehicle->wasBodyKeyframed && !(vehicle->keyframedTimeLeft > 0.0f))
    {
        hkpRigidBody_SetMotionType(static_cast<HavokRigidBody*>(body), vehicle->isBodyKeyframed ? kMotionTypeKeyframed : 1, 1,
                                   0);
        if (vehicle->isBodyKeyframed)
        {
            HavokEntity_SetQuality(body, 9);
        }
        else
        {
            vehicle->keptVelocity = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
            std::fill(std::begin(vehicle->keptTurnRates), std::end(vehicle->keptTurnRates), 0.0f);
        }
        vehicle->wasBodyKeyframed = vehicle->isBodyKeyframed;
    }
    if (vehicle->specospyAction && !vehicle->wantsSpecospyAction)
    {
        WorldPhysics_RemoveAction(&vehicle->world->physics, vehicle->specospyAction);
        HavokReferencedObject_RemoveReference(vehicle->specospyAction);
        vehicle->specospyAction = nullptr;
    }
    else if (!vehicle->specospyAction && vehicle->wantsSpecospyAction)
    {
        Vehicle_CreateSpecospyAction(vehicle);
    }
    if (vehicle->buoyancyListener && !vehicle->wantsBuoyancyListener)
    {
        Vehicle_RemoveProbeListener(vehicle, vehicle->buoyancyListener);
        Mem_Free(vehicle->buoyancyListener);
        vehicle->buoyancyListener = nullptr;
    }
    else if (!vehicle->buoyancyListener && vehicle->wantsBuoyancyListener)
    {
        Vehicle_CreateBuoyancyListener(vehicle);
    }
    RigidBodyProbe* const probe = Probe(vehicle);
    if (vehicle->probeVolumeShareOverride >= 0.0f)
    {
        Entity_SetProbeVolumeShare(vehicle, vehicle->probeVolumeShareOverride);
        if (probe)
            probe->unk4C = 1;
    }
    if (probe)
        probe->ignoresWaterPush = vehicle->ignoresWaterPush;
    if (vehicle->specospyAction && vehicle->areSpecospyParamsNew)
    {
        auto* const action = static_cast<SpecospyActionBase*>(vehicle->specospyAction);
        std::memcpy(action->specospyParams, vehicle->specospyParams, kSpecospyParams);
        if (action->isFlying != 1)
            action->startsFlying = 1;
        action->isFlying = 1;
        action->name = "Specospy (ACTIVE)";
        vehicle->areSpecospyParamsNew = 0;
    }
    if (vehicle->wasBodyKeyframed)
        Vehicle_MoveKeyframedBody(vehicle);
    if (auto* const listener = static_cast<VehicleBuoyancyListener*>(vehicle->buoyancyListener))
    {
        listener->buoyancyScale = vehicle->buoyancyScale;
        listener->buoyancyMode = vehicle->buoyancyMode;
    }
}

// 0x8224E280
void Vehicle_UpdateWaterAndWheelState(Entity* vehicle)
{
    const RigidBodyProbe* const probe = Probe(vehicle);
    const uint32_t water = probe ? static_cast<uint32_t>(probe->waterFlags) : 0;
    uint32_t& state = vehicle->vehicleState;
    const auto set = [&state](uint32_t bit, bool on) { state = on ? state | bit : state & ~bit; };
    state &= ~kStateLeftGround;
    set(kStateInWater, (water & 3) != 0);
    set(kStatePartlyInWater, (water & 3) == 1);
    set(kStateUnderWater, (water & 2) != 0);
    const bool touched = (state & kStateWheelsTouch) != 0;
    state &= ~(kStateWheelsTouch | kStateTouchesMoving | kStateCarReversing);
    const EntityAvatarVehicleState& cars = vehicle->vehicleParts;
    for (uint32_t i = 0; i < cars.carCount; ++i)
    {
        const VehicleCar* const car = cars.cars[i];
        const HavokArray& wheels = car->wheelCollide->wheels;
        const auto* const first = static_cast<const VehicleWheelCollideWheel*>(wheels.data);
        const auto* const end = first + wheels.size;
        if (std::any_of(first, end, [](const VehicleWheelCollideWheel& wheel) { return wheel.entity != nullptr; }))
            state |= kStateWheelsTouch;
        else if (touched)
            state |= kStateLeftGround;
        if (std::any_of(first, end, [](const VehicleWheelCollideWheel& wheel) {
                return wheel.entity && HavokEntity_MotionType(wheel.entity) != kMotionTypeKeyframed;
            }))
            state |= kStateTouchesMoving;
        if (car->isReversing)
            state |= kStateCarReversing;
    }
    set(kStateHasFuel, vehicle->resourcesLeft[0] > 0.0f);
    set(kStateStill, !(BlockMath::Dot3(vehicle->velocity, vehicle->velocity) > 1.0f));
    set(kStateTipped, !(Quat_Rotate(vehicle->rotation, BlockMath::kAxisY).y > 0.4f));
}

// 0x8224EDF0. All its loose groups but the first go into vehicles of their own.
void Vehicle_SplitOffLooseGroups(Entity* vehicle)
{
    if (vehicle->noSplitCount || !IsLocal(vehicle) || !vehicle->rigidBody || vehicle->isPickedUp || vehicle->cutscene)
        return;
    const int32_t groups = vehicle->blockGroups.count;
    if (groups <= 1)
        return;
    for (int32_t i = 1; i < groups; ++i)
    {
        uint32_t origin = 0;
        uint32_t offset = 0;
        Vehicle_SplitOffBlocks(vehicle, InlineArray_Begin<Array*>(vehicle->blockGroups)[i], &origin, &offset, 0, i == 1,
                              i == groups - 1, false, nullptr);
    }
    vehicle->groupsAreStale = 1;
}

// 0x822BABA8
float Vehicle_GetForwardSpeed(const Entity* vehicle)
{
    return BlockMath::InverseRotate(vehicle->rotation, vehicle->velocity).z;
}

// 0x82241E00. Hands its cars the driver's sticks, brakes them with nobody driving, and runs its grip down in the air.
void Vehicle_UpdateCars(Entity* vehicle, GameWorld* world, float dt)
{
    constexpr float kFlyingGrip = 0.33f;
    constexpr float kSlow = 2.5f;
    constexpr float kWaterGravity = 1.5f; // flt_821080B4
    constexpr float kAirTime = 2.0f;
    Entity* const* const end = vehicle->attachedEnd;
    const bool frozen =
        vehicle->disabledCount > 0 || std::any_of(static_cast<Entity* const*>(vehicle->attached), end,
                                            [](const Entity* other) { return other->disabledCount > 0; });
    const VehicleDriverPad* const pad = frozen ? nullptr : Vehicle_GetDriverPad(vehicle, false);
    EntityAvatarVehicleState& cars = vehicle->vehicleParts;
    bool limited = false;
    if (vehicle->vehicleState & kStateFlying)
    {
        if (cars.flyingGripLoss <= 1.0f || !(vehicle->vehicleState & 0x400))
        {
            cars.gripScale *= (1.0f - cars.flyingGripLoss / std::max(cars.flyingGripLoss, 1.0f)) * 0.67f + kFlyingGrip;
        }
        else
        {
            limited = true;
            cars.gripScale *= kFlyingGrip;
        }
    }
    cars.touchCounts[1] = cars.touchCounts[0];
    cars.touchCounts[0] = 0;
    cars.speedMph = Vehicle_GetSpeedMph(vehicle);
    float stick[2] = {0.0f, 0.0f};
    float accelerate = 0.0f;
    float brake = 0.0f;
    if (pad && !vehicle->isHandbrakeOn)
    {
        hkpEntity_Activate(vehicle->rigidBody);
        Vehicle_GetStickInput(vehicle, pad, stick);
        accelerate = Vehicle_GetTriggerInput(vehicle, pad, 1);
        brake = Vehicle_GetTriggerInput(vehicle, pad, 0);
    }
    const bool held = cars.carCount && LevelPushers_HasBodyInside(world->level, vehicle->rigidBody);
    for (uint32_t i = 0; i < cars.carCount; ++i)
    {
        VehicleCar* const car = cars.cars[i];
        const uint32_t state = vehicle->vehicleState;
        const bool fuel = (state & kStateHasFuel) != 0;
        if (car->engine->hasFuel && !fuel)
            car->gear = 0;
        car->engine->hasFuel = fuel;
        car->transmission->hasFuel = fuel;
        if ((state & kStateInWater) && (!(state & kStatePartlyInWater) || (state & 0x10000000)) && (state & 0x80) &&
            (state & kStateWheelsTouch))
        {
            car->pushesWheels = 1;
            car->pushAcceleration = BlockMath::Scale(world->baseGravity, kWaterGravity);
            car->leastPushShare = 0.25f;
        }
        else
        {
            car->pushAcceleration = world->baseGravity;
            car->pushesWheels = 0;
            car->leastPushShare = 1.0f;
        }
        VehicleInputStatus* const input = car->inputStatus;
        input->acceleratorInput = accelerate;
        input->steering = stick[0];
        input->brakeInput = brake;
        input->stickY = stick[1];
        bool handbrake;
        if (world->holds.holdCounts[1] || world->holds.releaseTimers[1] > 0.0f || (state & 0x1000000) || vehicle->isHandbrakeOn)
            handbrake = true;
        else if ((state & 0x800000) || vehicle->controlsOffTime > 0.0f)
            handbrake = false;
        else if (!pad)
            handbrake = !held && !vehicle->ropeCount &&
                        (!vehicle->magnetsOnCount || Vehicle_CountPlaces(vehicle, 2, 0, 0) > 0);
        else
            handbrake = (brake == 0.0f && accelerate == 0.0f && BlockMath::Length3(vehicle->velocity) < kSlow) || limited;
        input->handbrake = handbrake;
    }

    const uint32_t state = vehicle->vehicleState;
    bool fading = false;
    if ((state & kStateFlying) && (state & 0x80))
    {
        const float grip = cars.suspensionShare;
        if (grip > 0.0f)
            cars.airTimeLeft -= dt;
        if (state & kStateLeftGround)
            cars.airTimeLeft = kAirTime;
        fading = (state & 0x400) && !(state & kStateTouchesMoving) && cars.airTimeLeft <= 0.0f && grip > 0.0f;
        if (fading)
        {
            Vec4 position = vehicle->position;
            cars.suspensionShare = std::min(std::max(-grip, -dt), dt) + grip;
            if (!AudioEmitter_IsPlaying(&vehicle->gripFadeEmitter))
                AudioEmitter_PlayCue(&vehicle->world->audioWorkspace, &vehicle->gripFadeEmitter, &vehicle->gripFadeCue, vehicle, 4,
                                     &position, nullptr, 1.0f);
            if (cars.suspensionShare == 0.0f)
                World_PlayCue(vehicle->world, &vehicle->gripLostCue, &position, nullptr, 1.0f);
        }
    }
    if (!fading)
        StopSound(&vehicle->gripFadeEmitter);
    if (vehicle->vehicleState & kStateTouchesMoving)
        cars.suspensionShare += std::min(std::max(1.0f - cars.suspensionShare, -dt * 10.0f), dt * 10.0f);
}
