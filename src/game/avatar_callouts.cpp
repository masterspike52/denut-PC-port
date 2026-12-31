#include "game/avatar_callouts.h"

#include <cstring>

#include "core/inline_array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "game/audio.h"
#include "game/camera.h"
#include "game/cutscene.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/input.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/world_effects.h"
#include "game/worlds.h"

// 0x82D9CFA4
const char* const kCalloutNames[268] = {
    "avatarCalloutId_Accept",
    "avatarCalloutId_ActorBaddieHitPlayer",
    "avatarCalloutId_ActorBaddieHitPlayerFinish",
    "avatarCalloutId_ActorHitNoDamage",
    "avatarCalloutId_ActorHitNoDamageFinish",
    "avatarCalloutId_ActorPlayerHitBaddie",
    "avatarCalloutId_ActorPlayerHitBaddieFinish",
    "avatarCalloutId_ActorReaperHit",
    "avatarCalloutId_Appear",
    "avatarCalloutId_AttackImpact_Cobbles",
    "avatarCalloutId_AttackImpact_Default",
    "avatarCalloutId_AttackImpact_Fabric",
    "avatarCalloutId_AttackImpact_FabricGrass",
    "avatarCalloutId_AttackImpact_Glass",
    "avatarCalloutId_AttackImpact_Grass",
    "avatarCalloutId_AttackImpact_Ice",
    "avatarCalloutId_AttackImpact_Inflatable",
    "avatarCalloutId_AttackImpact_Lava",
    "avatarCalloutId_AttackImpact_Leather",
    "avatarCalloutId_AttackImpact_LeatherGrass",
    "avatarCalloutId_AttackImpact_LeatherSand",
    "avatarCalloutId_AttackImpact_LongGrass",
    "avatarCalloutId_AttackImpact_Metal",
    "avatarCalloutId_AttackImpact_Mud",
    "avatarCalloutId_AttackImpact_Nuts",
    "avatarCalloutId_AttackImpact_Plastic",
    "avatarCalloutId_AttackImpact_Puddles",
    "avatarCalloutId_AttackImpact_RicketyWood",
    "avatarCalloutId_AttackImpact_Sand",
    "avatarCalloutId_AttackImpact_Snow",
    "avatarCalloutId_AttackImpact_Stone",
    "avatarCalloutId_AttackImpact_Swamp",
    "avatarCalloutId_AttackImpact_Water",
    "avatarCalloutId_AttackImpact_Wood",
    "avatarCalloutId_Blast",
    "avatarCalloutId_BodyImpact_Cobbles",
    "avatarCalloutId_BodyImpact_Default",
    "avatarCalloutId_BodyImpact_Fabric",
    "avatarCalloutId_BodyImpact_FabricGrass",
    "avatarCalloutId_BodyImpact_Glass",
    "avatarCalloutId_BodyImpact_Grass",
    "avatarCalloutId_BodyImpact_Ice",
    "avatarCalloutId_BodyImpact_Inflatable",
    "avatarCalloutId_BodyImpact_Lava",
    "avatarCalloutId_BodyImpact_Leather",
    "avatarCalloutId_BodyImpact_LeatherGrass",
    "avatarCalloutId_BodyImpact_LeatherSand",
    "avatarCalloutId_BodyImpact_LongGrass",
    "avatarCalloutId_BodyImpact_Metal",
    "avatarCalloutId_BodyImpact_Mud",
    "avatarCalloutId_BodyImpact_Nuts",
    "avatarCalloutId_BodyImpact_Plastic",
    "avatarCalloutId_BodyImpact_Puddles",
    "avatarCalloutId_BodyImpact_RicketyWood",
    "avatarCalloutId_BodyImpact_Sand",
    "avatarCalloutId_BodyImpact_Snow",
    "avatarCalloutId_BodyImpact_Stone",
    "avatarCalloutId_BodyImpact_Swamp",
    "avatarCalloutId_BodyImpact_Water",
    "avatarCalloutId_BodyImpact_Wood",
    "avatarCalloutId_Bounce",
    "avatarCalloutId_Break",
    "avatarCalloutId_Bump",
    "avatarCalloutId_Burn",
    "avatarCalloutId_BurnStop",
    "avatarCalloutId_BurnYelp",
    "avatarCalloutId_BurstOut",
    "avatarCalloutId_CarryEffectLoop",
    "avatarCalloutId_CarryEffectStop",
    "avatarCalloutId_CarrySelectChange",
    "avatarCalloutId_CrashLand",
    "avatarCalloutId_DroneAppear",
    "avatarCalloutId_DroneDisappear",
    "avatarCalloutId_Drop",
    "avatarCalloutId_Ejected",
    "avatarCalloutId_Expire",
    "avatarCalloutId_Explode",
    "avatarCalloutId_ExplodeAlt",
    "avatarCalloutId_ExplodeBegin",
    "avatarCalloutId_Extinguished",
    "avatarCalloutId_Failure",
    "avatarCalloutId_Fall",
    "avatarCalloutId_FeedBack_Bitten",
    "avatarCalloutId_FeedBack_Faint",
    "avatarCalloutId_FeedBack_FaintFloor",
    "avatarCalloutId_FeedBack_FallCrashLand",
    "avatarCalloutId_FeedBack_Flip",
    "avatarCalloutId_FeedBack_Grabbed",
    "avatarCalloutId_FeedBack_GunFired",
    "avatarCalloutId_FeedBack_JumpedOn",
    "avatarCalloutId_FeedBack_KnockBack",
    "avatarCalloutId_FeedBack_KnockDown",
    "avatarCalloutId_FeedBack_Pickup",
    "avatarCalloutId_FeedBack_Scare",
    "avatarCalloutId_FeedBack_Shocked",
    "avatarCalloutId_FireGun",
    "avatarCalloutId_Footstep_Cobbles",
    "avatarCalloutId_Footstep_Cobbles_Alt",
    "avatarCalloutId_Footstep_Default",
    "avatarCalloutId_Footstep_Default_Alt",
    "avatarCalloutId_Footstep_Fabric",
    "avatarCalloutId_Footstep_FabricGrass",
    "avatarCalloutId_Footstep_FabricGrass_Alt",
    "avatarCalloutId_Footstep_Fabric_Alt",
    "avatarCalloutId_Footstep_Glass",
    "avatarCalloutId_Footstep_Glass_Alt",
    "avatarCalloutId_Footstep_Grass",
    "avatarCalloutId_Footstep_Grass_Alt",
    "avatarCalloutId_Footstep_Ice",
    "avatarCalloutId_Footstep_Ice_Alt",
    "avatarCalloutId_Footstep_Inflatable",
    "avatarCalloutId_Footstep_Inflatable_Alt",
    "avatarCalloutId_Footstep_Lava",
    "avatarCalloutId_Footstep_Lava_Alt",
    "avatarCalloutId_Footstep_Leather",
    "avatarCalloutId_Footstep_LeatherGrass",
    "avatarCalloutId_Footstep_LeatherGrass_Alt",
    "avatarCalloutId_Footstep_LeatherSand",
    "avatarCalloutId_Footstep_LeatherSand_Alt",
    "avatarCalloutId_Footstep_Leather_Alt",
    "avatarCalloutId_Footstep_LongGrass",
    "avatarCalloutId_Footstep_LongGrass_Alt",
    "avatarCalloutId_Footstep_Metal",
    "avatarCalloutId_Footstep_Metal_Alt",
    "avatarCalloutId_Footstep_Mud",
    "avatarCalloutId_Footstep_Mud_Alt",
    "avatarCalloutId_Footstep_Nuts",
    "avatarCalloutId_Footstep_Nuts_Alt",
    "avatarCalloutId_Footstep_Plastic",
    "avatarCalloutId_Footstep_Plastic_Alt",
    "avatarCalloutId_Footstep_Puddles",
    "avatarCalloutId_Footstep_Puddles_Alt",
    "avatarCalloutId_Footstep_RicketyWood",
    "avatarCalloutId_Footstep_RicketyWood_Alt",
    "avatarCalloutId_Footstep_Sand",
    "avatarCalloutId_Footstep_Sand_Alt",
    "avatarCalloutId_Footstep_Snow",
    "avatarCalloutId_Footstep_Snow_Alt",
    "avatarCalloutId_Footstep_Stone",
    "avatarCalloutId_Footstep_Stone_Alt",
    "avatarCalloutId_Footstep_Swamp",
    "avatarCalloutId_Footstep_Swamp_Alt",
    "avatarCalloutId_Footstep_Water",
    "avatarCalloutId_Footstep_Water_Alt",
    "avatarCalloutId_Footstep_Wood",
    "avatarCalloutId_Footstep_Wood_Alt",
    "avatarCalloutId_Grabbed",
    "avatarCalloutId_HitByBody",
    "avatarCalloutId_HitByKick",
    "avatarCalloutId_HitByKickFinish",
    "avatarCalloutId_HitByPunch",
    "avatarCalloutId_HitByPunchFinish",
    "avatarCalloutId_HitByPunchNoReact",
    "avatarCalloutId_HitByWrench",
    "avatarCalloutId_HitByWrenchNoReact",
    "avatarCalloutId_HitImpact",
    "avatarCalloutId_HitWall",
    "avatarCalloutId_Incidental_Bounce",
    "avatarCalloutId_Incidental_Hit",
    "avatarCalloutId_JumpIntoWater",
    "avatarCalloutId_JumpLand",
    "avatarCalloutId_JumpLanding_Cobbles",
    "avatarCalloutId_JumpLanding_Default",
    "avatarCalloutId_JumpLanding_Fabric",
    "avatarCalloutId_JumpLanding_FabricGrass",
    "avatarCalloutId_JumpLanding_Glass",
    "avatarCalloutId_JumpLanding_Grass",
    "avatarCalloutId_JumpLanding_Ice",
    "avatarCalloutId_JumpLanding_Inflatable",
    "avatarCalloutId_JumpLanding_Lava",
    "avatarCalloutId_JumpLanding_Leather",
    "avatarCalloutId_JumpLanding_LeatherGrass",
    "avatarCalloutId_JumpLanding_LeatherSand",
    "avatarCalloutId_JumpLanding_LongGrass",
    "avatarCalloutId_JumpLanding_Metal",
    "avatarCalloutId_JumpLanding_Mud",
    "avatarCalloutId_JumpLanding_Nuts",
    "avatarCalloutId_JumpLanding_Plastic",
    "avatarCalloutId_JumpLanding_Puddles",
    "avatarCalloutId_JumpLanding_RicketyWood",
    "avatarCalloutId_JumpLanding_Sand",
    "avatarCalloutId_JumpLanding_Snow",
    "avatarCalloutId_JumpLanding_Stone",
    "avatarCalloutId_JumpLanding_Swamp",
    "avatarCalloutId_JumpLanding_Water",
    "avatarCalloutId_JumpLanding_Wood",
    "avatarCalloutId_KnockDown",
    "avatarCalloutId_KnockDownImpact",
    "avatarCalloutId_KnockDownImpactWall",
    "avatarCalloutId_Laugh",
    "avatarCalloutId_LedgeGrab",
    "avatarCalloutId_LimbLoss",
    "avatarCalloutId_PermanentEffect",
    "avatarCalloutId_Pickup",
    "avatarCalloutId_Powerup",
    "avatarCalloutId_ProjectileTrail",
    "avatarCalloutId_Repair",
    "avatarCalloutId_Reset",
    "avatarCalloutId_RunFootstep_Cobbles",
    "avatarCalloutId_RunFootstep_Default",
    "avatarCalloutId_RunFootstep_Fabric",
    "avatarCalloutId_RunFootstep_FabricGrass",
    "avatarCalloutId_RunFootstep_Glass",
    "avatarCalloutId_RunFootstep_Grass",
    "avatarCalloutId_RunFootstep_Ice",
    "avatarCalloutId_RunFootstep_Inflatable",
    "avatarCalloutId_RunFootstep_Lava",
    "avatarCalloutId_RunFootstep_Leather",
    "avatarCalloutId_RunFootstep_LeatherGrass",
    "avatarCalloutId_RunFootstep_LeatherSand",
    "avatarCalloutId_RunFootstep_LongGrass",
    "avatarCalloutId_RunFootstep_Metal",
    "avatarCalloutId_RunFootstep_Mud",
    "avatarCalloutId_RunFootstep_Nuts",
    "avatarCalloutId_RunFootstep_Plastic",
    "avatarCalloutId_RunFootstep_Puddles",
    "avatarCalloutId_RunFootstep_RicketyWood",
    "avatarCalloutId_RunFootstep_Sand",
    "avatarCalloutId_RunFootstep_Snow",
    "avatarCalloutId_RunFootstep_Stone",
    "avatarCalloutId_RunFootstep_Swamp",
    "avatarCalloutId_RunFootstep_Water",
    "avatarCalloutId_RunFootstep_Wood",
    "avatarCalloutId_RunSfx",
    "avatarCalloutId_SecurityCamera_FlashBulb",
    "avatarCalloutId_SecurityCamera_FlashBulbFast",
    "avatarCalloutId_SecurityCamera_StartMoving",
    "avatarCalloutId_SecurityCamera_StopMoving",
    "avatarCalloutId_SecurityCamera_Tracking",
    "avatarCalloutId_ShortCircuit",
    "avatarCalloutId_Slam",
    "avatarCalloutId_Slide",
    "avatarCalloutId_SlideDelayed",
    "avatarCalloutId_SlideTrail",
    "avatarCalloutId_SmokeTrail_Destroyed",
    "avatarCalloutId_SpawnTrail",
    "avatarCalloutId_Success",
    "avatarCalloutId_SuckedUp",
    "avatarCalloutId_SuckedUpBits",
    "avatarCalloutId_Surfaced",
    "avatarCalloutId_SwimKickLeft",
    "avatarCalloutId_SwimKickRight",
    "avatarCalloutId_TakeOffTrail",
    "avatarCalloutId_Throw",
    "avatarCalloutId_TrailFly",
    "avatarCalloutId_TrailSwim",
    "avatarCalloutId_TurnOff",
    "avatarCalloutId_TurnOn",
    "avatarCalloutId_Vehicle_BlockAttach",
    "avatarCalloutId_Vehicle_ComponentBreakOff",
    "avatarCalloutId_Vehicle_ComponentBreakOffSfx",
    "avatarCalloutId_Vehicle_FireGun",
    "avatarCalloutId_Vehicle_JetThrust",
    "avatarCalloutId_Vehicle_RustBallExplode",
    "avatarCalloutId_Vehicle_SkidBig",
    "avatarCalloutId_Vehicle_SkidSmall",
    "avatarCalloutId_Vehicle_TowbarAttach",
    "avatarCalloutId_Vehicle_TowbarDetach",
    "avatarCalloutId_Vehicle_VacomaticBlowOut",
    "avatarCalloutId_Vehicle_VacomaticSuckIn",
    "avatarCalloutId_VocalAttack",
    "avatarCalloutId_WaterBubbles",
    "avatarCalloutId_WaterSplash",
    "avatarCalloutId_WaterSplashJumpOut",
    "avatarCalloutId_WeaponHitConnected",
    "avatarCalloutId_WeaponSwing",
    "avatarCalloutId_WrenchHit",
    "avatarCalloutId_WrenchHitNoReact",
};

// 0x82223760
int32_t AvatarCallout_FindId(const char* name)
{
    if (!*name)
        return 0;
    const int32_t index = WorldChallenges_FindSortedName(268, kCalloutNames, name);
    return index == -1 ? 0 : index + 1;
}

// 0x82223698. Runs the entity's callouts with the id, block by block; a block where one ran ends the search unless
// one of those has continuesToNextBlock set. False when none ran, or without an id or a world.
bool Entity_RunCallouts(Entity* entity, int32_t id, ParticleSpawnParams* params)
{
    if (!id || !entity || !entity->world)
        return false;
    AvatarCallout* callout = entity->callouts;
    bool ran = false;
    bool goOn = false;
    while (callout)
    {
        if (AvatarCallout_FindId(callout->name) == id)
        {
            AvatarCallout_Run(callout, params, entity);
            ran = true;
            if (callout->continuesToNextBlock)
                goOn = true;
        }
        if (callout->kind)
        {
            callout = reinterpret_cast<AvatarCallout*>(reinterpret_cast<uint8_t*>(callout) + callout->size);
            continue;
        }
        if (ran && !goOn)
            break;
        callout = callout->nextBlock;
        goOn = false;
    }
    return ran;
}

namespace
{
constexpr uint32_t kSpawnPosition = 1;     // ParticleSpawnParams::flags's flags
constexpr uint32_t kSpawnAngles = 4;
constexpr uint32_t kSpawnAttach = 8;
constexpr uint32_t kSpawnDirection = 0x20;
constexpr uint32_t kSpawnScale = 0x40;
constexpr uint32_t kSpawnPad = 0x80;
constexpr uint32_t kFxTurned = 4;          // AvatarAttachedFx::flags
constexpr uint32_t kFxScaled = 0x10;
constexpr uint32_t kEmitterFlagEndWhenDone = 8;      // ParticleEmitter::flags, set on the one-shot entries' emitters
constexpr int32_t kFxBone = 0;
constexpr int32_t kFxModelNode = 1;
constexpr int32_t kFxAttached = 2;

} // namespace

ParticleSpawnParams g_attachedFxSpawnParams; // 0x82E2B760, avatar_FillFxSpawnParams's and avatar_SpawnAttachedFx's

namespace
{
// A callout's payload after its 0x48-byte header, at the Xbox's offsets from the record's start.
template <typename T>
T CalloutValue(const AvatarCallout* callout, uint32_t offset)
{
    T value;
    std::memcpy(&value, reinterpret_cast<const uint8_t*>(callout) + offset, sizeof(value));
    return value;
}
template <typename T>
const T* CalloutData(const AvatarCallout* callout, uint32_t offset)
{
    return reinterpret_cast<const T*>(reinterpret_cast<const uint8_t*>(callout) + offset);
}

// The params' position when they have one, else the fallback.
Vec4 SpawnPositionOr(const ParticleSpawnParams* params, const Vec4& fallback)
{
    if (params && (params->flags & kSpawnPosition))
    {
        const float* const at = OptionalVector3_GetOrZero(params);
        return Vec4{at[0], at[1], at[2], 0.0f};
    }
    return fallback;
}

ParticleEmitter* EmitterAt(ParticleManager* emitters, int32_t handle)
{
    return emitters->tables[(handle >> 8) & 0xFF]->entries[handle & 0xFF];
}

const EntityBones* EntityBoneSlot(const Entity* entity)
{
    return entity->world && entity->model
               ? static_cast<const EntityBones*>(
                     reinterpret_cast<const ModelInstance*>(entity->model)->boneSlots[entity->world->frameIndex])
               : nullptr;
}

// Flag 8 without 1 or 2: spawned once, then dropped.
bool SpawnsOnce(uint32_t flags)
{
    return (flags & 8) && !(flags & 1) && !(flags & 2);
}

// A new entry's id, or 0 once a one-shot entry is spawned and dropped.
int32_t KeepOrSpawnOnce(Entity* entity, AvatarAttachedFx* fx)
{
    if (SpawnsOnce(fx->flags))
    {
        avatar_SpawnAttachedFx(entity, fx);
        InlineArray_Remove(&entity->attachedEffects, fx);
        return 0;
    }
    return fx->id;
}

// The cue on the world: at the position, or without one on the level's workspace.
void PlayWorldCue(Entity* entity, const uint32_t* cue, const Vec4* position)
{
    GameWorld* const world = entity->world;
    if (position)
    {
        World_PlayCue(world, cue, position, nullptr, 1.0f);
        return;
    }
    Audio_PlayCueHash(cue, world->audioWorkspace, 1.0f);
    LevelScript_RecordCue(nullptr, cue, nullptr, nullptr, world->audioWorkspace, false, nullptr, 1.0f);
}
} // namespace

// 0x82275780. Kinds 2, 3 and 9 do nothing.
void AvatarCallout_Run(AvatarCallout* callout, ParticleSpawnParams* params, Entity* entity)
{
    switch (callout->kind)
    {
    case 1:
        AvatarCallout_PlayCueAndParticles(callout, params, entity, nullptr);
        break;
    case 4:
    {
        const int32_t hasBone = CalloutValue<int32_t>(callout, 0x4C);
        const int16_t bone = static_cast<int16_t>(hasBone ? CalloutValue<int32_t>(callout, 0x50) : -1);
        avatar_PlayAttachedFx(entity, CalloutData<AssetId>(callout, 0x48), bone, CalloutValue<uint32_t>(callout, 0x54),
                              params);
        break;
    }
    case 5:
        avatar_AttachFxToModelNode(callout, params, entity);
        break;
    case 6:
        avatar_AttachFxToEntity(callout, params, entity);
        break;
    case 7:
        if (entity->netObject ? NetObj_IsLocal(entity->netObject) : entity->isLocal != 0)
            AvatarCallout_RumblePad(callout, params, entity);
        break;
    case 8:
    {
        const Vec4 position = SpawnPositionOr(params, entity->position);
        CameraEffects_StartFromAsset(CalloutData<uint32_t>(callout, 0x48), &position);
        break;
    }
    case 10:
        AvatarCallout_PlayCueAndEffect(callout, params, entity, nullptr, nullptr, nullptr);
        break;
    case 11:
        AvatarCallout_SpawnSprite(callout, entity);
        break;
    case 12:
        AudioEmitter_Release(
            &reinterpret_cast<WorldEntityObject*>(entity)->soundSlots[CalloutValue<int32_t>(callout, 0x48)].handle,
            true, 0);
        break;
    default:
        break;
    }
}

// 0x822755D0. The cue at 0x48 on the world when 0x50 is set (placed when 0x4C is), else on sound slot 0x4C; then
// the particles at 0x54 at params or the entity, their emitter flagged 8.
int32_t AvatarCallout_PlayCueAndParticles(const AvatarCallout* callout, ParticleSpawnParams* params, Entity* entity, int32_t* out)
{
    const uint32_t* const cue = CalloutData<uint32_t>(callout, 0x48);
    const int32_t slot = CalloutValue<int32_t>(callout, 0x4C);
    if (CalloutValue<int32_t>(callout, 0x50))
    {
        if (slot)
        {
            const Vec4 position = SpawnPositionOr(params, entity->position);
            PlayWorldCue(entity, cue, &position);
        }
        else
        {
            PlayWorldCue(entity, cue, nullptr);
        }
    }
    else if (*cue)
    {
        avatar_PlaySlotSound(entity, slot, cue, nullptr, nullptr, 0);
    }
    int32_t handle = -1;
    const AssetId* const particles = CalloutData<AssetId>(callout, 0x54);
    if (*particles)
    {
        ParticleManager* const emitters = &entity->world->particles;
        handle = ParticleManager_SpawnFromAsset(emitters, particles,
                                                params ? params : avatar_FillFxSpawnParams(entity));
        if (handle != -1)
            EmitterAt(emitters, handle)->flags |= kEmitterFlagEndWhenDone;
    }
    if (out)
        *out = handle;
    return handle;
}

// 0x823A5F08. Both of the Xbox's fsel picks come out at 1 over the scale.
ParticleSpawnParams* avatar_FillFxSpawnParams(Entity* entity)
{
    ParticleSpawnParams& params = g_attachedFxSpawnParams;
    params.position[0] = entity->position.x;
    params.position[1] = entity->position.y;
    params.position[2] = entity->position.z;
    params.flags = kSpawnPosition;
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    params.flags |= kSpawnAngles;
    params.angles[0] = angles[0];
    params.angles[1] = angles[1];
    params.angles[2] = angles[2];
    const float inverse = 1.0f / (entity->modelScale * entity->scaleZ);
    const Vec4& facing = entity->transform.r[2];
    params.direction[0] = facing.x * inverse;
    params.direction[1] = facing.y * inverse;
    params.direction[2] = facing.z * inverse;
    params.flags |= kSpawnDirection;
    return &params;
}

// 0x8229DBF8. With flag 0x10 its scale follows the entity's size, 5 to 35 giving 0.25 to 3.
AvatarAttachedFx* avatar_AddAttachedFxEntry(Entity* entity, InlineArray* array, const AssetId* asset, int32_t kind,
                                            uint32_t flags)
{
    auto* const fx = static_cast<AvatarAttachedFx*>(InlineArray_Push(array));
    fx->emitterHandle = -1;
    fx->bone = -1;
    fx->particles = *asset;
    fx->needsSpawn = 1;
    fx->flags = flags;
    fx->modelNode = nullptr;
    fx->attachKinds = 0;
    fx->kind = kind;
    // The Xbox counts in the word after the array, the entity's lastEffectId.
    fx->id = ++entity->lastEffectId;
    fx->hasPosition = 0;
    fx->hasAngles = 0;
    fx->scale = (flags & kFxScaled)
                    ? Math_Remap(entity->modelScale * entity->capsuleRadius * entity->scaleZ, 5.0f, 35.0f, 0.25f, 3.0f)
                    : 1.0f;
    return fx;
}

// 0x8229DCC0. A kind 0 entry on the bone, taking the params' position, angles and scale.
AvatarAttachedFx* avatar_AddBoneAttachedFxEntry(Entity* entity, InlineArray* array, const AssetId* asset,
                                                int16_t bone, uint32_t flags, const ParticleSpawnParams* params)
{
    AvatarAttachedFx* const fx = avatar_AddAttachedFxEntry(entity, array, asset, kFxBone, flags);
    if (!fx)
        return nullptr;
    if (params)
    {
        if (params->flags & kSpawnPosition)
        {
            fx->hasPosition = 1;
            const float* const at = OptionalVector3_GetOrZero(params);
            fx->position = Vec4{at[0], at[1], at[2], 0.0f};
        }
        if (params->flags & kSpawnAngles)
        {
            fx->hasAngles = 1;
            fx->angles[0] = params->angles[0];
            fx->angles[1] = params->angles[1];
            fx->angles[2] = params->angles[2];
        }
        if (params->flags & kSpawnScale)
            fx->scale = params->scale;
    }
    fx->bone = bone;
    return fx;
}

// 0x8229DAF8
int32_t avatar_PlayAttachedFx(Entity* entity, const AssetId* asset, int16_t bone, uint32_t flags,
                              const ParticleSpawnParams* params)
{
    if (!*asset)
        return 0;
    AvatarAttachedFx* const fx = avatar_AddBoneAttachedFxEntry(entity, &entity->attachedEffects, asset, bone, flags, params);
    return fx ? KeepOrSpawnOnce(entity, fx) : 0;
}

// 0x8229C910. Kind 5: the particles at 0x48 on the model node 0x4C names, with flags 0x50.
int32_t avatar_AttachFxToModelNode(const AvatarCallout* callout, const ParticleSpawnParams* params, Entity* entity)
{
    const AssetId* const asset = CalloutData<AssetId>(callout, 0x48);
    if (!*asset)
        return 0;
    const ModelNode* const node =
        avatar_FindModelNodeById(entity, static_cast<uint16_t>(CalloutValue<uint32_t>(callout, 0x4C)));
    if (!node)
        return 0;
    AvatarAttachedFx* const fx =
        avatar_AddAttachedFxEntry(entity, &entity->attachedEffects, asset, kFxModelNode, CalloutValue<uint32_t>(callout, 0x50));
    if (!fx)
        return 0;
    if (params && (params->flags & kSpawnScale))
        fx->scale = params->scale;
    fx->modelNode = node;
    return KeepOrSpawnOnce(entity, fx);
}

// 0x8229C9F0. Kind 6: the particles at 0x48 attached to the entity with kinds 0x50 (-1 when 0x4C is set), flags 0x54.
int32_t avatar_AttachFxToEntity(const AvatarCallout* callout, const ParticleSpawnParams* params, Entity* entity)
{
    const int32_t kinds = CalloutValue<int32_t>(callout, 0x4C) ? -1 : CalloutValue<int32_t>(callout, 0x50);
    const AssetId* const asset = CalloutData<AssetId>(callout, 0x48);
    if (!*asset)
        return 0;
    AvatarAttachedFx* const fx =
        avatar_AddAttachedFxEntry(entity, &entity->attachedEffects, asset, kFxAttached, CalloutValue<uint32_t>(callout, 0x54));
    if (!fx)
        return 0;
    if (params && (params->flags & kSpawnScale))
        fx->scale = params->scale;
    fx->attachKinds = kinds;
    return KeepOrSpawnOnce(entity, fx);
}

// 0x8229DDC8. A one-shot entry's emitter gets flag 8, any other's loses it; a one-shot entry answers false.
bool avatar_SpawnAttachedFx(Entity* entity, AvatarAttachedFx* fx)
{
    ParticleSpawnParams& params = g_attachedFxSpawnParams;
    params.flags = 0;
    if (fx->kind == kFxAttached)
    {
        g_particleSpawnAttach.mode = 0;
        g_particleSpawnAttach.entity = entity;
        g_particleSpawnAttach.attachPoint.kinds = static_cast<uint32_t>(fx->attachKinds);
        params.attach = &g_particleSpawnAttach;
        params.flags = kSpawnAttach;
    }
    Vec4 position;
    float angles[3];
    avatar_GetAttachedFxPlacement(entity, fx, &position, angles);
    const Vec4& at = fx->hasPosition ? fx->position : position;
    const float* const turn = fx->hasAngles ? fx->angles : angles;
    params.position[0] = at.x;
    params.position[1] = at.y;
    params.position[2] = at.z;
    params.angles[0] = turn[0];
    params.angles[1] = turn[1];
    params.angles[2] = turn[2];
    params.flags |= kSpawnPosition | kSpawnAngles;
    params.scale = fx->scale;
    params.flags |= kSpawnScale;
    ParticleManager* const emitters = &entity->world->particles;
    const int32_t handle = ParticleManager_SpawnFromAsset(emitters, &fx->particles, &params);
    fx->emitterHandle = handle;
    const bool once = SpawnsOnce(fx->flags);
    bool spawned = false;
    if (handle != -1)
    {
        ParticleEmitter* const emitter = EmitterAt(emitters, handle);
        if (once)
            emitter->flags |= kEmitterFlagEndWhenDone;
        else
            emitter->flags &= ~kEmitterFlagEndWhenDone;
        spawned = true;
    }
    return once ? false : spawned;
}

// 0x8229DF98. The bone's or model node's place, else the entity's; angles only with flag 4, else zero. A bone not in
// the skeleton leaves the position and angles as they were.
void avatar_GetAttachedFxPlacement(Entity* entity, const AvatarAttachedFx* fx, Vec4* position, float* angles)
{
    const bool turned = (fx->flags & kFxTurned) != 0;
    if (fx->kind == kFxBone && fx->bone != -1)
    {
        const int32_t slot = Entity_GetSkeletonBoneIndex(entity, fx->bone);
        if (slot != -1)
            Entity_GetBonePosition(entity, static_cast<uint16_t>(slot), position);
        if (turned)
        {
            const int32_t again = Entity_GetSkeletonBoneIndex(entity, fx->bone);
            if (again != -1)
                Entity_GetBoneAngles(entity, static_cast<uint16_t>(again), angles);
            return;
        }
    }
    else if (fx->kind == kFxModelNode)
    {
        ModelNode_GetPosition(fx->modelNode, &entity->transform, EntityBoneSlot(entity), position);
        if (turned)
        {
            ModelNode_GetAngles(fx->modelNode, &entity->transform, EntityBoneSlot(entity), angles);
            return;
        }
    }
    else
    {
        *position = entity->position;
        if (turned)
        {
            Entity_GetWorldAngles(entity, angles);
            return;
        }
    }
    angles[0] = 0.0f;
    angles[1] = 0.0f;
    angles[2] = 0.0f;
}

// 0x8229CBD0. The rumble at 0x48 on the params' pad (flag 0x80) or the entity's; with 0x4C set, only with a pad.
void AvatarCallout_RumblePad(const AvatarCallout* callout, const ParticleSpawnParams* params, Entity* entity)
{
    const Vec4 position = SpawnPositionOr(params, entity->position);
    const int32_t pad = params && (params->flags & kSpawnPad) ? params->padIndex : entity->padIndex;
    if (CalloutValue<int32_t>(callout, 0x4C) && pad == -1)
        return;
    const GameWorld* const world = entity->world;
    if (world->holds.holdCounts[1] == 0 && world->holds.releaseTimers[1] <= 0.0f)
        RumbleEffects_Play(CalloutData<uint32_t>(callout, 0x48), &position, 1.0f, static_cast<uint32_t>(pad));
}

// 0x8229CCC8. Placed at params, the model node 0x58 names (when 0x5C is set) and then bone 0x60 (when 0x64 is set,
// also written back to params): the cue as AvatarCallout_PlayCueAndParticles plays it, then the effect at 0x54.
int32_t AvatarCallout_PlayCueAndEffect(const AvatarCallout* callout, ParticleSpawnParams* params, Entity* entity,
                               int32_t* result, Effect** effect, const ModelNode** node)
{
    Vec4 position = SpawnPositionOr(params, entity->position);
    const ModelNode* found = nullptr;
    if (CalloutValue<int32_t>(callout, 0x5C))
    {
        found = avatar_FindModelNodeById(entity, static_cast<uint16_t>(CalloutValue<uint32_t>(callout, 0x58)));
        if (found)
            ModelNode_GetPosition(found, &entity->transform, EntityBoneSlot(entity), &position);
    }
    const uint32_t* const cue = CalloutData<uint32_t>(callout, 0x48);
    if (*cue)
    {
        const int32_t slot = CalloutValue<int32_t>(callout, 0x4C);
        if (CalloutValue<int32_t>(callout, 0x50))
            PlayWorldCue(entity, cue, slot ? &position : nullptr);
        else
            avatar_PlaySlotSound(entity, slot, cue, &position, found, 0);
    }
    if (node)
        *node = found;
    if (CalloutValue<int32_t>(callout, 0x64))
    {
        const int32_t bone = CalloutValue<int32_t>(callout, 0x60);
        if (bone != -1)
        {
            const int32_t slot = Entity_GetSkeletonBoneIndex(entity, static_cast<int16_t>(bone));
            if (slot != -1)
                Entity_GetBonePosition(entity, static_cast<uint16_t>(slot), &position);
        }
        if (params)
        {
            params->position[0] = position.x;
            params->position[1] = position.y;
            params->position[2] = position.z;
            params->flags |= kSpawnPosition;
        }
    }
    const int32_t spawned =
        avatar_SpawnCalloutEffect(entity, CalloutData<AssetId>(callout, 0x54), params, effect, &position);
    if (result)
        *result = spawned;
    return spawned;
}

// 0x8229CF18. The effect at params, the position or the entity, along params' direction or the view's z when the
// effect asset (types 0 and 3) asks; held open (-1) when out wants it.
int32_t avatar_SpawnCalloutEffect(Entity* entity, const AssetId* asset, const ParticleSpawnParams* params,
                               Effect** out, const Vec4* position)
{
    if (!*asset)
        return -1;
    auto* const words = static_cast<const uint32_t*>(Asset_Get(asset, 0));
    if (!words)
        return -1;
    const Vec4 at = SpawnPositionOr(params, position ? *position : entity->position);
    Vec4 axis{};
    bool hasAxis = false;
    if (words[0] == 0 || words[0] == 3)
    {
        const bool type0 = words[0] == 0;
        const uint32_t useDirection = words[type0 ? 0x170 / 4 : 0xC0 / 4];
        const uint32_t useView = words[type0 ? 0x178 / 4 : 0xC8 / 4];
        if (params && (params->flags & kSpawnDirection) && useDirection)
        {
            axis = Vec4{params->direction[0], params->direction[1], params->direction[2], 0.0f};
            hasAxis = true;
        }
        else if (useView)
        {
            const Matrix44& view = g_viewportViews[0].isActive ? g_viewportViews[0].view : g_viewMatrix;
            axis = Vec4{view.r[0].z, view.r[1].z, view.r[2].z, 0.0f};
            hasAxis = true;
        }
    }
    Asset_Release(const_cast<uint32_t*>(words));
    Effect* const spawned = World_SpawnEffect(entity->world, asset, &at, out ? -1.0f : 0.0f,
                                              hasAxis ? &axis : nullptr, nullptr, nullptr, nullptr);
    if (out)
        *out = spawned;
    return -1;
}

// 0x8229CAC8. Kind 11: textures 0x48 and 0x4C (optional), facing the eye when 0x50 is set; pixel constant 0x60, size
// 0x54 growing by 0x58 over life 0x5C, fade start 0x64, gravity 0x68, aspect 0x6C, colour 0x70 at full alpha.
void AvatarCallout_SpawnSprite(const AvatarCallout* callout, Entity* entity)
{
    const AssetId* const texture = CalloutData<AssetId>(callout, 0x48);
    if (!*texture)
        return;
    const auto* const first = static_cast<const TextureAsset*>(Asset_Get(texture, 0));
    const AssetId* const texture2 = CalloutData<AssetId>(callout, 0x4C);
    const auto* const second = *texture2 ? static_cast<const TextureAsset*>(Asset_Get(texture2, 0)) : nullptr;
    const float size = CalloutValue<float>(callout, 0x54);
    const float life = CalloutValue<float>(callout, 0x5C);
    const uint32_t colour = CalloutValue<uint32_t>(callout, 0x70) | 0xFF;
    new CalloutSpriteEffect(entity->world, CalloutValue<int32_t>(callout, 0x50) ? 4u : 0u, &entity->position, first, second,
                      CalloutValue<float>(callout, 0x60), size, CalloutValue<float>(callout, 0x58) / (size * life),
                      life, CalloutValue<float>(callout, 0x64), CalloutValue<float>(callout, 0x68),
                      CalloutValue<float>(callout, 0x6C), colour, colour);
}
