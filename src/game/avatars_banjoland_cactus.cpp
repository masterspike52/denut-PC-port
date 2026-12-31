#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/inline_array.h"
#include "game/achievements.h"
#include "game/anim_player.h"
#include "game/avatar_callouts.h"
#include "game/avatars_banjoland.h"
#include "game/avatars_banjoland_util.h"
#include "game/collision_info.h"
#include "game/entity_math.h"
#include "game/level_shapes.h"
#include "game/r1_audio.h"
#include "game/replay_recorder.h"
#include "game/script_conditions.h"

using namespace banjoland;

namespace
{
constexpr int32_t kMsgBanjoCactusHit = 339; // objMsgId_Banjo_Cactus_Hit

constexpr int32_t kStateDown = 0;
constexpr int32_t kStateUp = 1;    // on its way up, falling back when it doesn't get there
constexpr int32_t kStateTop = 2;
constexpr int32_t kStateFall = 3;
constexpr float kTopReached = 0.47f;
constexpr float kTop = 0.5f;
constexpr uint32_t kAchievementBell = 27;

constexpr int32_t kTagCactus = 202;       // objTag_BanjoX_Banjoland_Cactus
constexpr int32_t kCalloutBurstOut = 67;  // avatarCalloutId_BurstOut
constexpr float kImpactTime = 0.25f;

EntityAvatarBanjolandCactusState& Cactus(Entity* entity)
{
    return entity->banjolandCactus;
}

EntityAvatarBanjolandCactusPlatformState& Platform(Entity* entity)
{
    return entity->banjolandCactusPlatform;
}

void PlayCue(Entity* entity, GameWorld* world, const uint32_t* cue, const Vec4& position)
{
    AudioEmitter_PlayCue(&world->audioWorkspace, &Cactus(entity).cueEmitter, cue, nullptr, 0, &position, nullptr, 1.0f);
}

void ChangeCue(Entity* entity, GameWorld* world, const uint32_t* cue, const Vec4& position)
{
    AudioEmitter_Release(&Cactus(entity).cueEmitter, true, 0);
    PlayCue(entity, world, cue, position);
}

// Its bells ring, and whoever hit it, or rode what did, gets the achievement.
void ReachTop(Entity* entity, GameWorld* world, const Vec4& position)
{
    EntityAvatarBanjolandCactusState& own = Cactus(entity);
    own.upTimeLeft = own.upTime;
    own.state = kStateTop;
    own.height = kTop;
    ChangeCue(entity, world, &own.topCue, position);
    if (entity->model && entity->world && entity->world->effectManager)
    {
        const ModelInstanceEffects* const effects = &Model(entity)->effects;
        for (Effect* bell = LocatorList_FindByName(effects, "bellLocator"); bell;
             bell = LocatorList_FindNextByName(effects, "bellLocator", bell))
            Effect_Activate(bell);
    }
    WorldPlayerActor* const end = world->playerActorsEnd;
    for (WorldPlayerActor* entry = world->playerActors; entry < end; ++entry)
    {
        Entity* const player = entry->actor;
        if (Entity_IsLocalHumanPlayer(player) && (own.lastHitter == player || own.lastHitter == player->ride))
            Player_AwardAchievement(player->player, kAchievementBell);
    }
}
} // namespace

// 0x823F3330
void EntityAvatarBanjolandCactus_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarBanjolandCactusParams);
}

// 0x823F3348
const ObjectClass* EntityAvatarBanjolandCactus_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarBanjolandCactus_GetSize;
        table.init = EntityAvatarBanjolandCactus_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarBanjolandCactus_HandleMessage;
        table.step = EntityAvatarBanjolandCactus_Step;
        table.stepAfterPhysics = avatar_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x823F33D8. minImpact stays as the object was made.
int32_t EntityAvatarBanjolandCactus_Init(Object* object, const ObjCreateParams* createParams)
{
    Entity* const entity = AsEntity(object);
    const auto* const params = static_cast<const EntityAvatarBanjolandCactusParams*>(createParams);
    EntityAvatarBanjolandCactusState& own = Cactus(entity);
    own.upTime = params->upTime;
    own.upTimeLeft = params->upTime;
    own.maxImpact = params->maxImpact;
    own.speed = 0.0f;
    own.height = 0.0f;
    own.maxSpeed = 1.0f / params->fastestRiseTime;
    own.acceleration = -(own.maxSpeed / params->fastestRiseTime);
    own.modelEffects = Model(entity)->renderGraph->effects;
    RenderGraphEmitter_SetUpdate(own.modelEffects->emitters, EntityAvatarBanjolandCactus_ShiftPicture, &own.height);
    own.riseCue = params->riseCue;
    own.fallCue = params->fallCue;
    own.topCue = params->topCue;
    own.cueEmitter = AudioEmitterHandle{nullptr, UINT32_MAX, -1};
    Audio_SetSoundVolume(own.cueEmitter.emitter, 1.0f);
    return 1;
}

// 0x823F34B0
void EntityAvatarBanjolandCactus_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarBanjolandCactusState& own = Cactus(entity);
    const Vec4 position = entity->position;
    const float step = entity->frameTime;
    switch (own.state)
    {
    case kStateUp:
    {
        const float before = own.speed;
        own.speed += own.acceleration * step;
        own.height += own.speed * step;
        if (before > 0.0f && own.speed <= 0.0f)
            ChangeCue(entity, world, &own.fallCue, position);
        if (own.height >= kTopReached)
            ReachTop(entity, world, position);
        if (own.height < 0.0f)
        {
            own.height = 0.0f;
            own.state = kStateDown;
        }
        break;
    }
    case kStateTop:
        own.upTimeLeft -= step;
        if (own.upTimeLeft < 0.0f)
        {
            ChangeCue(entity, world, &own.fallCue, position);
            own.speed = 0.0f;
            own.state = kStateFall;
        }
        break;
    case kStateFall:
        own.speed += own.acceleration * step;
        own.height += own.speed * step;
        if (own.height < 0.0f)
        {
            own.height = 0.0f;
            own.state = kStateDown;
        }
        break;
    default:
        break;
    }
    avatar_Step(entity, world);
}

// 0x823F3750
void EntityAvatarBanjolandCactus_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsertHavok:
        HavokEntity_SetFilterInfoWord(entity->rigidBody, 4);
        hkpWorld_UpdateCollisionFilterOnEntity(HavokEntity_World(entity->rigidBody), entity->rigidBody, 0, 1);
        break;
    case kObjMsgSceneEnd:
        AudioEmitter_Release(&Cactus(entity).cueEmitter, true, 0);
        break;
    case kMsgBanjoCactusHit:
    {
        const auto* const hit = static_cast<const WorldMessageCactusHit*>(message);
        EntityAvatarBanjolandCactus_ApplyImpact(entity, hit->impact, hit->hitter);
        break;
    }
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x823F37F0
void EntityAvatarBanjolandCactus_ApplyImpact(Entity* entity, float impact, Entity* who)
{
    EntityAvatarBanjolandCactusState& own = Cactus(entity);
    if (!(impact > own.minImpact) || own.state != kStateDown)
        return;
    own.upTimeLeft = own.upTime;
    own.lastHitter = who;
    own.state = kStateUp;
    own.speed = std::clamp((impact - own.minImpact) / (own.maxImpact - own.minImpact), 0.0f, 1.0f) * own.maxSpeed;
    PlayCue(entity, entity->world, &own.riseCue, entity->position);
}

// 0x823F38A8
void EntityAvatarBanjolandCactus_ShiftPicture(const RenderGraphEmitterDesc*, RenderGraphEffects*, RenderGraphEmitter* emitter,
                                     float, void* context)
{
    const float height = *static_cast<const float*>(context);
    emitter->offsetV = height;
    Matrix_Translation(&emitter->uvTransform, 0.0f, height, 0.0f);
}

// 0x82443B20
void avatarSubclass_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(AvatarParams);
}

// 0x823F38C8
const ObjectClass* EntityAvatarBanjolandCactusPlatform_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = avatarSubclass_GetSize;
        table.init = EntityAvatarBanjolandCactusPlatform_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = avatar_HandleMessage;
        table.step = EntityAvatarBanjolandCactusPlatform_Step;
        table.stepAfterPhysics = avatar_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x823F3958
int32_t EntityAvatarBanjolandCactusPlatform_Init(Object* object, const ObjCreateParams*)
{
    EntityAvatarBanjolandCactusPlatformState& own = Platform(AsEntity(object));
    own.hasToldCactus = 0;
    own.hardestImpact = 0.0f;
    own.impactTimeLeft = kImpactTime;
    own.isMeasuring = 0;
    return 1;
}

// 0x823F3990
void EntityAvatarBanjolandCactusPlatform_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarBanjolandCactusPlatform_UpdateImpact(entity);
    avatar_Step(entity, world);
}

// 0x823F39D8. Keeps the hardest impact of a quarter of a second along its up axis, then sends it to the cactus.
int32_t EntityAvatarBanjolandCactusPlatform_UpdateImpact(Entity* entity)
{
    EntityAvatarBanjolandCactusPlatformState& own = Platform(entity);
    const InlineArray& contacts = entity->collisionInfo.contacts;
    if (own.hasToldCactus)
    {
        if (own.hasToldCactus == 1 && contacts.count == 0)
        {
            own.hardestImpact = 0.0f;
            own.hasToldCactus = 0;
        }
        return 0;
    }

    if (own.isMeasuring)
        own.impactTimeLeft -= entity->frameTime;
    if (contacts.count > 0)
    {
        own.isMeasuring = 1;
        const auto* const end = InlineArray_End<CollisionContact>(contacts);
        for (const auto* contact = InlineArray_Begin<CollisionContact>(contacts); contact < end; ++contact)
        {
            if (!(contact->approachSpeed > 0.0f))
                continue;
            float angles[3];
            Entity_GetWorldAngles(entity, angles);
            const Vec4 up = Vector3_RotateByEuler(angles, Vec4{0.0f, 1.0f, 0.0f, 0.0f});
            Entity* const other = static_cast<Entity*>(contact->otherEntity);
            const float impact =
                std::fabs(std::fabs(Dot3(up, contact->normal)) * other->mass * contact->approachSpeed);
            if (impact > own.hardestImpact)
            {
                own.hardestImpact = impact;
                own.hardestHitter = other;
            }
        }
    }
    if (own.impactTimeLeft <= 0.0f)
    {
        own.hasToldCactus = 1;
        WorldMessageCactusHit hit{};
        WorldMessage_Init(&hit, kMsgBanjoCactusHit);
        hit.impact = own.hardestImpact;
        hit.hitter = own.hardestHitter;
        if (own.hardestImpact < 100.0f)
            own.hardestImpact = 100.0f;
        Entity_RunCallouts(entity, kCalloutBurstOut, nullptr);
        World_SendToObjectsOfType(entity->world, &hit, kTagCactus);
        own.hardestImpact = 0.0f;
        own.isMeasuring = 0;
        own.impactTimeLeft = kImpactTime;
    }
    return 0;
}
