#include "game/avatars_nutty_acres.h"

#include <algorithm>

#include "core/caff.h"
#include "game/actor_mind.h"
#include "game/audio_main.h"
#include "game/avatar_callouts.h"
#include "game/avatar_projectile.h"
#include "game/avatars_nutty_acres_util.h"
#include "game/collision_info.h"
#include "game/entity_strategy.h"
#include "game/hud_indicators.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/multiplayer.h"
#include "game/r1_audio.h"
#include "game/rope_ends.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"
#include "game/world_query.h"

using namespace nutty_acres;

namespace
{
constexpr int32_t kSoundEffects = 4; // the soundSlots entry callout 196's sound goes in

// The bomb.
constexpr int32_t kCalloutBombExplodes = 77;
constexpr uint32_t kBombExplosionFlags = 0x200010;
constexpr float kFastestTick = 100.0f;

// The coconut cocoon.
constexpr int32_t kCalloutSucking = 196;
constexpr int32_t kCalloutSuckedUp = 76;
constexpr int32_t kCalloutSwallowed = 238;
constexpr int32_t kCalloutTargetFound = 239;
constexpr uint16_t kNodeIndicator = 4;
constexpr uint16_t kNodeMouth = 19;
constexpr uint32_t kMostTargets = 8;
constexpr int32_t kTargetLetGo = 0;
constexpr int32_t kTargetSucked = 1;
constexpr int32_t kMotionDynamic = 1;
constexpr int32_t kMotionKeyframed = 6;
constexpr int32_t kMotionFixed = 7;
constexpr uint32_t kReachFilterInfo = 2;
constexpr uint32_t kSightLayers = 26;
constexpr uint32_t kSightMask = 4;
constexpr uint32_t kContactFlag1 = 1;
constexpr uint32_t kContactFlag4 = 4;
constexpr uint32_t kContactKnocksLoose = 0x10000 | 0x40000 | 0x10;
constexpr float kFunnelsStay = 1.0f;
constexpr float kSpinPerSecond = 6.0f;

struct WorldMessageBeginCollecting : WorldMessage // objMsgId_Banjo_Challenge_BeginCollecting, 12 bytes on the Xbox
{
    int32_t indicatorType;       // 0x04, the indicators' type
    HudIndicatorSet* indicators; // 0x08, and the set they go in
};

EntityAvatarNuttyAcresBomb* AsBomb(Entity* entity)
{
    return static_cast<EntityAvatarNuttyAcresBomb*>(entity);
}

EntityAvatarNuttyAcresCoconutCocoon* AsCocoon(Entity* entity)
{
    return static_cast<EntityAvatarNuttyAcresCoconutCocoon*>(entity);
}

void Clear(InlineArray* array)
{
    array->end = array->data;
    array->count = 0;
}

void StopTicking(EntityAvatarNuttyAcresBomb* self)
{
    if (!self->isTicking)
        return;
    StopHandle(&self->tickSound);
    self->isTicking = 0;
}

bool BombInChallenge(const Entity* entity)
{
    return static_cast<uint32_t>(entity->world->level->gameRef) == entity->gameRef;
}

// Where the cocoon's mouth is in the world.
Vec4 Mouth(const EntityAvatarNuttyAcresCoconutCocoon* self)
{
    return Vec4_Through(self->mouth, self->transform);
}

// Moves the funnels to the mouth, along the cocoon's down.
void MoveFunnels(EntityAvatarNuttyAcresCoconutCocoon* self, const Vec4& mouth)
{
    float angles[3];
    Common_util_82217FD0(self, angles);
    const Vec4 direction = Vector3_RotateByEuler(angles, kDown);
    if (self->funnels)
    {
        self->funnels->center = mouth;
        self->funnels->axis = direction;
    }
}

void EndFunnels(EntityAvatarNuttyAcresCoconutCocoon* self)
{
    self->funnels->stopMode = 1;
    self->funnels = nullptr;
}

// Takes the cocoon's reach's axis, which its angles turn from +y.
Vec4 ReachAxis(const EntityAvatarNuttyAcresCoconutCocoon* self)
{
    float angles[3];
    EntityAvatarNuttyAcresCoconutCocoon_util(angles, &self->reach);
    return Vector3_RotateByEuler(angles, kUnitY);
}

bool TakesType(const EntityAvatarNuttyAcresCoconutCocoon* self, int32_t type)
{
    return std::find(std::begin(self->suckedTypes), std::end(self->suckedTypes), type) != std::end(self->suckedTypes);
}

// Pulls the target along the axis and in to it, faster and faster, shrinking it as it gets to the mouth.
void PullTarget(const EntityAvatarNuttyAcresCoconutCocoon* self, CoconutCocoonTarget* item, const Vec4& mouth,
                const Vec4& axis)
{
    Entity* const target = item->entity;
    const float left = item->timeLeft / self->suckTime;
    const float t = 1.0f - left;
    const Vec4 start = Vec4_Sub(item->startPosition, mouth);
    const Vec4 out = Vec4_Scaled(axis, -1.0f);
    const float along = Vec4_Dot3(out, start);
    const Vec4 side = Vec3_Normalize(Vec4_AddScaled(start, out, -along));
    const float across = Vec4_Dot3(side, start);
    Vec4 rotation = target->rotation;
    const Vec4 position =
        Vec4_AddScaled(Vec4_AddScaled(mouth, out, along - t * t * t * along), side, across * (1.0f - t));

    void* const body = target->rigidBody;
    projectile::SetPosition(target, position);
    Common_util_8296B078(body, &position);

    const float size = std::max(Size(target), 0.01f);
    const float smallest = std::min(0.5f / size, 1.0f);
    Common_util_822BA900(target, Math_Remap(left, 0.0f, 1.0f, smallest, target->scaleZ), 0);
    if (self->spinsTargets)
    {
        const float turn = target->frameTime * kSpinPerSecond;
        const float angles[3] = {turn, turn, turn};
        rotation = Quat_Multiply(rotation, Quat_Normalize(Quat_FromEuler(angles)));
    }
    Common_util_8296B0C0(body, &rotation);
    item->timeLeft -= target->frameTime;
}

// The target has got to the mouth: its world hears of it, and it goes unless the game is a multiplayer one.
void SwallowTarget(Entity* entity, CoconutCocoonTarget* item)
{
    WorldMessageCollectedObject message;
    WorldMessage_Init(&message, kObjMsgBanjoChallengeCollectedObject);
    message.object = reinterpret_cast<WorldEntityObject*>(item->entity);
    message.collector = nullptr;
    message.region = nullptr;
    message.unk10 = 0;
    message.wasCounted = 0;
    WorldMessages_Post(item->entity->world, &message);
    Common_util_82223698(item->entity, kCalloutSuckedUp, nullptr);
    Common_util_82223698(entity, kCalloutSwallowed, nullptr);
    Common_util_821B6020(item->entity, &item->effects);
    if (!g_isOnline)
        Common_util_82384340(item->entity, 0);
}
} // namespace

// 0x824079D0
void EntityAvatarNuttyAcresBomb_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityAvatarNuttyAcresBomb);
    sizes->paramsSize = sizeof(EntityAvatarNuttyAcresBombParams);
}

// 0x824079E8
const ObjectClass* EntityAvatarNuttyAcresBomb_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarNuttyAcresBomb_GetSize;
        table.init = EntityAvatarNuttyAcresBomb_Init;
        table.destroy = EntityAvatarNuttyAcresBomb_Destroy;
        table.handleMessage = EntityAvatarNuttyAcresBomb_HandleMessage;
        table.step = EntityAvatarNuttyAcresBomb_Slot5;
        table.stepAfterPhysics = EntityAvatarNuttyAcresBomb_Slot6;
        return table;
    }();
    return &objectClass;
}

// 0x82407A78
int32_t EntityAvatarNuttyAcresBomb_Init(Object* object, const ObjCreateParams* createParams)
{
    const auto* const params = static_cast<const EntityAvatarNuttyAcresBombParams*>(createParams);
    auto* const self = AsBomb(AsEntity(object));
    const auto* const world = reinterpret_cast<const GameWorld*>(Caff_Pointer(params->worldAddress));
    self->tickCue = params->tickCue;
    self->tickSound = {nullptr, 0xFFFFFFFFu, -1};
    const int32_t kind = Common_util_82384E78(&world->collisionEffects, params->damageRowName);
    Common_util_825425F0(&self->explosion, self, params->explosionTime, params->explosionStartRadius, params->explosionEndRadius, params->explosionEndStrength,
                         params->explosionStartStrength, kind, kBombExplosionFlags);
    self->tickSpeedUpTime = params->tickSpeedUpTime;
    return 1;
}

// 0x82407B18
void EntityAvatarNuttyAcresBomb_Destroy(Object* object)
{
    Explosion& explosion = AsBomb(AsEntity(object))->explosion;
    InlineArray_Free(&explosion.reachedEntities);
    InlineArray_Free(&explosion.unk64);
    InlineArray_Free(&explosion.reachedBlocks);
}

// 0x82407B58
void EntityAvatarNuttyAcresBomb_HandleMessage(Object* object, void* message)
{
    auto* const self = AsBomb(AsEntity(object));
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneAvatarRemoved:
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object == object)
            StopTicking(self);
        break;
    case kObjMsgSceneCutsceneAlloc:
    case kMsgBanjoChallengeNotifyFinish:
        if (BombInChallenge(self))
            StopTicking(self);
        break;
    case kMsgBanjoChallengeStart:
        if (BombInChallenge(self) && !self->isTicking)
        {
            Common_util_82261608(&self->world->audioWorkspace, &self->tickSound, &self->tickCue, nullptr, 4, &self->position, nullptr,
                                 1.0f);
            self->isTicking = 1;
        }
        break;
    case kObjMsgBanjoChallengeTimerExpired:
        self->tickTime = 0.0f;
        if (BombInChallenge(self) && !static_cast<const WorldMessageTimerExpired*>(message)->isSuccess)
        {
            StopTicking(self);
            Common_util_82223698(self, kCalloutBombExplodes, nullptr);
            Common_util_82384340(self, 0);
            self->explosion.owner = self;
            Clear(&self->explosion.reachedEntities);
            Clear(&self->explosion.unk64);
            self->isExploding = 1;
        }
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x82407CF8
void EntityAvatarNuttyAcresBomb_Slot5(Entity* entity, GameWorld* world)
{
    auto* const self = AsBomb(entity);
    avatar_Slot5(entity, world);
    self->tickTime += Common_util_822BAB60(entity);
    if (!self->isTicking)
        return;
    const float speed = std::min(self->tickTime * kFastestTick / self->tickSpeedUpTime, kFastestTick);
    AudioEmitter_SetSliderValue(self->tickSound.emitter, "bomb_tick_speed", speed);
    VehicleEngine_util(self->tickSound.emitter, "bomb_tick_speed");
    Common_util_82204B98(&self->tickSound, &self->position);
}

// 0x82407D80. The explosion steps twice as it begins.
void EntityAvatarNuttyAcresBomb_Slot6(Entity* entity, GameWorld* world)
{
    auto* const self = AsBomb(entity);
    avatar_Slot6(entity, world);
    if (!self->isExploding)
        return;
    Explosion& explosion = self->explosion;
    if (!explosion.isRunning)
    {
        if (self->rigidBody)
            Common_util_8225FD98(self->rigidBody, Vec4{}, Vec4{});
        Common_util_823A5D18(entity);
        Common_util_823A5D68(entity, true);
        explosion.timeLeft = explosion.duration;
        explosion.isRunning = 1;
        explosion.position = self->position;
        Clear(&explosion.reachedBlocks);
        Common_util_82542750(&explosion);
    }
    if (!explosion.isRunning || Common_util_82542750(&explosion))
        self->isExploding = 0;
}

// 0x82407E68
void EntityAvatarNuttyAcresCoconutCocoon_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityAvatarNuttyAcresCoconutCocoon);
    sizes->paramsSize = sizeof(EntityAvatarNuttyAcresCoconutCocoonParams);
}

// 0x82407E80
const ObjectClass* EntityAvatarNuttyAcresCoconutCocoon_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarNuttyAcresCoconutCocoon_GetSize;
        table.init = EntityAvatarNuttyAcresCoconutCocoon_Init;
        table.destroy = EntityAvatarNuttyAcresCoconutCocoon_Destroy;
        table.handleMessage = EntityAvatarNuttyAcresCoconutCocoon_HandleMessage;
        table.step = EntityAvatarNuttyAcresCoconutCocoon_Slot5;
        table.stepAfterPhysics = EntityAvatarNuttyAcresCoconutCocoon_Slot6;
        return table;
    }();
    return &objectClass;
}

// 0x82407F10
int32_t EntityAvatarNuttyAcresCoconutCocoon_Init(Object* object, const ObjCreateParams* createParams)
{
    const auto* const params = static_cast<const EntityAvatarNuttyAcresCoconutCocoonParams*>(createParams);
    auto* const self = AsCocoon(AsEntity(object));
    self->unkAC0 = params->unk1C0;
    self->unkBE4 = params->unk1D4;
    self->unkBA4 = params->unk1C4;
    self->reachRadius = params->reachRadius;
    self->reachLength = params->reachLength;
    self->suckTime = params->suckTime;
    self->spinsTargets = params->spinsTargets;
    self->knockLooseImpact = params->knockLooseImpact;
    self->coneCosine = params->coneCosine;
    self->isFixed = params->isFixed;
    self->needsClearPath = params->needsClearPath;
    self->isKnockedLoose = 0;
    for (int32_t i = 0; i < 5; ++i)
        self->suckedTypes[i] = ObjType_FindByName(params->suckedTypeNames[i]);
    UsesStr_airlock_laser(self, !self->gameRef || params->startsOn ? 1 : 0);
    self->knockLooseCue = params->knockLooseCue;
    InlineArray_Init(&self->targets, sizeof(CoconutCocoonTarget), kMostTargets, 0);
    return 1;
}

// 0x82407FF8
void EntityAvatarNuttyAcresCoconutCocoon_Destroy(Object* object)
{
    auto* const self = AsCocoon(AsEntity(object));
    InlineArray_Free(&self->targets);
    if (self->funnels)
        EndFunnels(self);
}

// 0x82408048
void EntityAvatarNuttyAcresCoconutCocoon_Slot5(Entity* entity, GameWorld* world)
{
    auto* const self = AsCocoon(entity);
    EntityAvatarNuttyAcresCoconutCocoon_GetClass_callback_helper_824093C8(entity);
    if (!self->funnels || self->hasTargetInReach)
    {
        self->funnelTimeLeft = kFunnelsStay;
    }
    else
    {
        if (self->funnelTimeLeft != 0.0f)
            self->funnelTimeLeft = std::max(self->funnelTimeLeft - self->frameTime, 0.0f);
        if (self->funnelTimeLeft > 0.0f)
        {
            const Vec4 mouth = Mouth(self);
            MoveFunnels(self, mouth);
            Common_util_8223C9B0(entity, &self->effects, &mouth);
        }
        else
        {
            EndFunnels(self);
        }
    }

    if (!self->isFixed && !self->isKnockedLoose && self->knockLooseImpact != 0.0f)
    {
        const auto* const end = InlineArray_End<CollisionContactRecord>(self->collisionInfo.records);
        for (const auto* record = InlineArray_Begin<CollisionContactRecord>(self->collisionInfo.records); record < end; ++record)
        {
            if (record->flags & (kContactFlag4 | kContactFlag1))
                continue;
            if (record->approachSpeed < self->knockLooseImpact && !(record->flags & kContactKnocksLoose))
                continue;
            self->isKnockedLoose = 1;
            if (self->knockLooseCue)
                World_PlayCue(self->world, &self->knockLooseCue, &self->position, nullptr, 1.0f);
            break;
        }
    }
    avatar_Slot5(entity, world);
}

// 0x82408228
void EntityAvatarNuttyAcresCoconutCocoon_Slot6(Entity* entity, GameWorld* world)
{
    auto* const self = AsCocoon(entity);
    if (self->isKnockedLoose)
    {
        const uint8_t motion = HavokEntity_MotionType(self->rigidBody);
        if (motion == kMotionFixed || motion == kMotionKeyframed)
            hkpRigidBody_SetMotionType(static_cast<Entity_758_D4*>(self->rigidBody), kMotionDynamic, 1, 0);
    }
    const Vec4 mouth = Mouth(self);
    self->hasTargetInReach = 0;
    if (self->isOn)
    {
        Common_util_821F4F80(&self->reach, nullptr, nullptr);
        for (Entity** it = InlineArray_Begin<Entity*>(self->reach.entities);
             it < InlineArray_End<Entity*>(self->reach.entities); ++it)
        {
            Entity* const target = *it;
            if (!EntityAvatarNuttyAcresCoconutCocoon_IsTargetInCone(entity, target))
                continue;
            if (self->suckedTypes[0])
            {
                if (!TakesType(self, target->tag))
                    continue;
                EntityAvatarNuttyAcresCoconutCocoon_AddSuckTarget(entity, target);
                self->hasTargetInReach = 1;
            }
            else if (EntityAvatarNuttyAcresCoconutCocoon_GetClass_callback_helper_824096D8(entity, target))
            {
                EntityAvatarNuttyAcresCoconutCocoon_AddSuckTarget(entity, target);
                self->hasTargetInReach = 1;
                if (!self->funnels)
                    self->funnels = new WindFunnelEffect(self->world, &mouth, &kDown, 4.0f, 2.5f, 5.0f);
            }
        }
        EntityAvatarNuttyAcresCoconutCocoon_UpdateSuckTargets(entity);
    }
    avatar_Slot6(entity, world);
}

// 0x82408488
void EntityAvatarNuttyAcresCoconutCocoon_HandleMessage(Object* object, void* message)
{
    auto* const self = AsCocoon(AsEntity(object));
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarGetDrawIndicator:
        if (const EntityAudioPoint10* const node = avatar_FindModelNodeById(self, kNodeIndicator))
        {
            auto* const indicator = static_cast<BlockMessageDrawIndicator*>(message);
            Common_util_821EE470(node, &self->transform, nullptr, &indicator->position);
            indicator->drawsArrow = 1;
            return;
        }
        break;
    case kObjMsgAvatarSceneInsert:
    {
        const EntityAudioPoint10* const node =
            EntityAvatarNuttyAcresCoconutCocoon_GetClass_callback_helper(self);
        Common_util_823A73C0(&self->reach, self, -self->reachLength, self->reachRadius, node, nullptr, 1, kReachFilterInfo);
        Common_util_823A7500(&self->reach);
        break;
    }
    case kObjMsgAvatarSceneInsertHavok:
        if (!self->isFixed && hkpRigidBody_getMass(HavokEntity_Motion(self->rigidBody)) > 0.0f && self->knockLooseImpact > 0.0f)
            hkpRigidBody_SetMotionType(static_cast<Entity_758_D4*>(self->rigidBody), kMotionKeyframed, 1, 0);
        break;
    case kObjMsgSceneAvatarRemoved:
    {
        void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        for (auto* item = InlineArray_Begin<CoconutCocoonTarget>(self->targets);
             item < InlineArray_End<CoconutCocoonTarget>(self->targets); ++item)
        {
            if (item->entity != removed)
                continue;
            Common_util_821B6020(item->entity, &item->effects);
            InlineArray_Remove(&self->targets, item);
            break;
        }
        Common_util_823A7620(&self->reach, removed);
        if (removed == object)
            Common_util_823A75A0(&self->reach);
        break;
    }
    case kObjMsgSceneEnd:
        Common_util_821B6020(self, &self->effects);
        break;
    case kObjMsgBanjoAvatarStickyBallCheckAttach:
        if (!self->isFixed)
            static_cast<WorldMessageStickyBallCheckAttach*>(message)->mayStick = 1;
        break;
    case kMsgBanjoChallengeStart:
        if (InChallenge(self))
            UsesStr_airlock_laser(self, 1);
        break;
    case kMsgBanjoChallengeNotifyFinish:
        if (InChallenge(self))
            UsesStr_airlock_laser(self, 0);
        break;
    case kObjMsgBanjoChallengeBeginCollecting:
    {
        const auto* const begin = static_cast<const WorldMessageBeginCollecting*>(message);
        if (InChallenge(self) && begin->indicatorType)
            HudIndicators_AddForLocalPlayers(self, begin->indicators, begin->indicatorType, nullptr);
        return;
    }
    }
    avatar_HandleMessage(object, message);
}

// 0x82408738. The waste disposal attached to the world's own model follows it.
void UsesStr_airlock_laser(Entity* entity, int32_t on)
{
    AsCocoon(entity)->isOn = on;
    const uint8_t value = on != 0;
    Common_util_822B0CC0(entity, 0, value, false);
    Common_util_822740A0("airlock_laser", on ? 1.0f : 0.0f);
    const auto* const scenery = entity->world ? static_cast<const Entity*>(entity->world->background) : nullptr;
    ModelInstance* const model = scenery ? Model(scenery) : nullptr;
    if (!model)
        return;
    const ModelInstanceAttachment* const attachment = ModelAttachments_FindByName(model, "|REFERENCE_wastedisposal|");
    if (attachment && attachment->instance)
        Common_util_822E8258(&attachment->instance->objectValues, 0, value);
}

// 0x824087F8. Without a model the mouth goes to its origin.
const EntityAudioPoint10* EntityAvatarNuttyAcresCoconutCocoon_GetClass_callback_helper(Entity* entity)
{
    auto* const self = AsCocoon(entity);
    if (!Model(entity) || !Model(entity)->asset)
    {
        self->mouth = Vec4{};
        return nullptr;
    }
    const EntityAudioPoint10* const node = avatar_FindModelNodeById(entity, kNodeMouth);
    if (node)
        Common_util_821EE470(node, &g_identityMatrix, Bones(entity), &self->mouth);
    return node;
}

// 0x82408920. Nothing happens when it's being sucked up already.
void EntityAvatarNuttyAcresCoconutCocoon_AddSuckTarget(Entity* entity, Entity* target)
{
    auto* const self = AsCocoon(entity);
    const auto* const end = InlineArray_End<CoconutCocoonTarget>(self->targets);
    for (const auto* item = InlineArray_Begin<CoconutCocoonTarget>(self->targets); item < end; ++item)
    {
        if (item->entity == target)
            return;
    }
    auto* const item = static_cast<CoconutCocoonTarget*>(InlineArray_Push(&self->targets));
    *item = CoconutCocoonTarget{};
    item->entity = target;
    HoldBody(target);
    item->timeLeft = self->suckTime;
    item->startPosition = target->position;
    item->state = kTargetSucked;
    ++target->noCarryCount;
    StartEffects(target, kCalloutSucking, &item->effects);
    Common_util_82223698(entity, kCalloutTargetFound, nullptr);
}

// 0x82408A08. The time left goes down twice a step while a target is on its way.
void EntityAvatarNuttyAcresCoconutCocoon_UpdateSuckTargets(Entity* entity)
{
    auto* const self = AsCocoon(entity);
    const Vec4 axis = ReachAxis(self);
    const Vec4 mouth = Mouth(self);
    const ModelInstance* const model = Model(entity);
    if (model && entity->world && entity->world->effectManager)
    {
        const bool sucking = self->targets.count != 0;
        for (Effect* effect = LocatorList_FindByName(&model->effects, "suckEffect"); effect;
             effect = LocatorList_FindNextByName(&model->effects, "suckEffect", effect))
        {
            if (sucking)
                Common_util_821DDB40(effect);
            else
                Common_util_821DA768(effect);
        }
    }

    for (auto* item = InlineArray_Begin<CoconutCocoonTarget>(self->targets);
         item < InlineArray_End<CoconutCocoonTarget>(self->targets);)
    {
        item->timeLeft -= item->entity->frameTime;
        if (item->state == kTargetSucked)
        {
            if (item->timeLeft >= 0.0f)
            {
                PullTarget(self, item, mouth, axis);
                ++item;
                continue;
            }
            SwallowTarget(entity, item);
        }
        else if (item->state == kTargetLetGo)
        {
            Common_util_821B6020(item->entity, &item->effects);
            Common_util_82223698(item->entity, kCalloutSuckedUp, nullptr);
        }
        else
        {
            ++item;
            continue;
        }
        InlineArray_Remove(&self->targets, item);
    }
}

// 0x824093C8
void EntityAvatarNuttyAcresCoconutCocoon_GetClass_callback_helper_824093C8(Entity* entity)
{
    auto* const self = AsCocoon(entity);
    if (Common_util_82271610(entity, &self->effects))
    {
        const Vec4 mouth = Mouth(self);
        MoveFunnels(self, mouth);
        Common_util_8223C9B0(entity, &self->effects, &mouth);
    }
    if (self->hasTargetInReach)
    {
        StartEffectsOnce(entity, kCalloutSucking, &self->effects);
    }
    else
    {
        Common_util_821B6020(entity, &self->effects);
        StopHandle(&self->soundSlots[kSoundEffects].handle);
    }
    auto* const end = InlineArray_End<CoconutCocoonTarget>(self->targets);
    for (auto* item = InlineArray_Begin<CoconutCocoonTarget>(self->targets); item < end; ++item)
    {
        if (!item->state)
            continue;
        const Vec4 position = item->entity->position;
        StartEffectsOnce(item->entity, kCalloutSucking, &item->effects);
        Common_util_8223C9B0(item->entity, &item->effects, &position);
    }
}

// 0x82409598
bool EntityAvatarNuttyAcresCoconutCocoon_IsTargetInCone(Entity* entity, const Entity* target)
{
    const auto* const self = AsCocoon(entity);
    Vec4 axis = ReachAxis(self);
    if (self->reachLength > 0.0f)
        axis = Vec4_Scaled(axis, -1.0f);
    const Vec4 direction = Vec3_Normalize(Vec4_Sub(target->position, Mouth(self)));
    return Vec4_Dot3(direction, axis) > self->coneCosine;
}

// 0x824096D8. Whether the target lets itself be sucked up, isn't held and has nothing in the way.
int32_t EntityAvatarNuttyAcresCoconutCocoon_GetClass_callback_helper_824096D8(Entity* entity, Entity* target)
{
    const Vec4 mouth = Mouth(AsCocoon(entity));
    WorldMessageSuckUpQuery message;
    WorldMessage_Init(&message, kObjMsgAvatarSuckUpQuery);
    message.suckPosition = mouth;
    message.takesIt = 0;
    message.unk30 = Vec4{};
    message.ignoresDistance = 1;
    message.unk40 = kUnitY;
    message.strength = 0.0001f;
    projectile::Send(target, &message);
    return message.isAccepted && target->collidesCount &&
           EntityAvatarNuttyAcresCoconutCocoon_GetClass_callback_helper_824097F0(entity, target, mouth);
}

// 0x824097F0
int32_t EntityAvatarNuttyAcresCoconutCocoon_GetClass_callback_helper_824097F0(Entity* entity, Entity* target,
                                                                              const Vec4& from)
{
    if (!AsCocoon(entity)->needsClearPath)
        return 1;
    Vec4 to = target->position;
    projectile::Query query(entity->world);
    query.Ignore(entity);
    query.Ignore(target);
    query.entry->collisionLayers = kSightLayers;
    return Common_util_82241C30(query.entry, &from, &to, kSightMask, 0, 0) != 1;
}
