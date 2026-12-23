#include "game/props_cpu.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>

#include "game/achievements.h"
#include "game/animation.h"
#include "game/audio_main.h"
#include "game/avatar_callouts.h"
#include "game/avatars_banjoland.h"
#include "game/avatars_misc_util.h"
#include "game/entity_math.h"
#include "game/info_point_display.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/r1_audio.h"
#include "game/scene_control_common.h"
#include "game/session.h"
#include "game/world_effects.h"

using namespace avatars_misc;

namespace
{
constexpr int32_t kMsgHitByActor = 40; // objMsgId_Avatar_HitByActor
constexpr int32_t kLevelCPU = 3;       // of a world's levelNumber
constexpr uint32_t kAchievementLegs = 0x1A;
constexpr float kQuantiseRate = 32.0f;
constexpr float kQuantiseMost = 42.0f;
constexpr float kPi = 3.1415927f;
constexpr float kPiOver4 = 0.7853982f;    // flt_82DA32F4
constexpr float kEffect0Wait = 35.0f;     // flt_82DA28A0
constexpr float kEffect1Wait = 30.0f;

constexpr int32_t kFanBlows = 0;
constexpr int32_t kFanHot = 1;
constexpr int32_t kFanOff = 2;

constexpr int32_t kCalloutOverheat = 77;
constexpr int32_t kCalloutCooling = 80;
constexpr int32_t kCalloutBlows = 195;
constexpr int32_t kCalloutHum = 248;

// Of the entity's soundSlots.
constexpr int32_t kSoundCooling = 4;
constexpr int32_t kSoundHum = 7;
constexpr int32_t kSoundHot = 8;

constexpr uint16_t kNodeWinds[2] = {0x25, 0x26};

constexpr const char* kWindLocator = "windLocator1"; // off_82D8F788
// off_82D8F78C
constexpr const char* kEffectLocators[] = {"effectLocator1", "effectLocator2", "effectLocator3", "effectLocator4",
                                           "effectLocator5", "effectLocator6", "effectLocator7"};

Entity_AC0PropsCPUChip& Chip(Entity* entity)
{
    return entity->propsCPUChip;
}

Entity_AC0PropsCPUFanUnit& Fan(Entity* entity)
{
    return entity->propsCPUFanUnit;
}

// Plays the cue and starts the picture's effect of the kind, unless one was started lately.
void Garble(Entity* entity, uint32_t cue, uint32_t kind, float wait)
{
    Entity_AC0PropsCPUChip& own = Chip(entity);
    GameWorld* const world = entity->world;
    Common_util_82261608(&world->audioWorkspace, &own.cueEmitter, &cue, nullptr, 0, nullptr, nullptr, 1.0f);
    if (own.nextEffectDelay <= 0.0f)
    {
        new ScreenCorruptionEffect(world, false, own.glitchTime, kind, -1);
        own.nextEffectDelay = wait;
    }
}

void SetHeat(Entity* entity, int32_t hot, float heating, float cooling)
{
    HeatState& heat = Fan(entity).heat;
    heat.owner = entity;
    heat.isHot = hot;
    heat.isChanging = 0;
    heat.isInFlames = 0;
    heat.breathHitTimeLeft = 0.0f;
    heat.liquidHitTimeLeft = 0.0f;
    heat.probeRadius = Size(entity);
    heat.depthShare = 0.5f;
    heat.startsHot = hot;
    heat.breathChangeTime = heating;
    heat.flamesChangeTime = heating;
    heat.selfHeatTime = 0.0f;
    heat.liquidHitChangeTime = cooling;
    heat.waterChangeTime = cooling;
    heat.freezeChangeTime = 0.0f;
    heat.burnOutTime = 0.0f;
    heat.recoverTime = heating;
    heat.wasHitByLiquid = 0;
    heat.hasChangedOver = 0;
    heat.breathDamageRow = -1;
    heat.liquidDamageRow = -1;
}

void SetWinds(Entity_AC0PropsCPUFanUnit& own, int32_t on)
{
    own.firstWind->nextIsActive = on;
    own.secondWind->nextIsActive = on;
}

void PlayBlades(Entity* entity)
{
    AnimMixParams mix;
    mix.blendType = 32;
    mix.layerFade = 0.2f;
    mix.endMode = 64;
    mix.playFade = 0.2f;
    avatar_PlayAnimInSlot(entity, 0, &mix, &Fan(entity).bladeAnimation);
}

void EndWind(LevelPusher*& wind)
{
    if (!wind)
        return;
    wind->isReleased = 1;
    wind = nullptr;
}

void LeaveWind(const LevelPusher* wind, void* body)
{
    if (wind && wind->phantom && body)
        LevelPusherPhantom_RemoveEntity(wind->phantom, body);
}
} // namespace

// 0x824401A0
const ObjectClass* EntityPropsCPUChip_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityPropsCPUChip_GetSize;
        table.init = EntityPropsCPUChip_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityPropsCPUChip_HandleMessage;
        table.step = EntityPropsCPUChip_Slot5;
        table.stepAfterPhysics = MultiRef_callback_823F3CE8;
        return table;
    }();
    return &objectClass;
}

// 0x82440188. The Xbox's own entity is 3104 bytes.
void EntityPropsCPUChip_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityPropsCPUChipParams);
}

// 0x82440230
int32_t EntityPropsCPUChip_Init(Object* object, const ObjCreateParams* params)
{
    if (!props_Init(object, params))
        return 0;
    const auto& chip = *static_cast<const EntityPropsCPUChipParams*>(params);
    Entity_AC0PropsCPUChip& own = Chip(AsEntity(object));
    own.glitchImpulse = chip.glitchImpulse;
    own.garblesSound = chip.garblesSound;
    own.playsFirstEffect = chip.playsFirstEffect;
    own.playsSecondEffect = chip.playsSecondEffect;
    own.glitchTime = chip.glitchTime;
    own.glitchTimeLeft = 0.0f;
    own.secondEffectCue = chip.secondEffectCue;
    own.firstEffectCue = chip.firstEffectCue;
    own.cueEmitter = {nullptr, 0xFFFFFFFF, -1};
    Common_util_821ED008(nullptr, 1.0f);
    return 1;
}

// 0x824402E8. The Xbox doesn't check that the avatar has all eight legs.
void EntityPropsCPUChip_Slot5(Entity* entity, GameWorld* world)
{
    Entity_AC0PropsCPUChip& own = Chip(entity);
    EntityPropsCPUChip_UpdateBitQuantiseEffect(entity);
    if (own.glitchTimeLeft > 0.0f && own.garblesSound)
    {
        const bool leaving =
            world->state == 1 && world->queuedStateCount > 0 && world->queuedStateCount < 4 && world->queuedStates[world->queuedStateCount - 1] != 1;
        R1_Audio_AudioDSPManager_c_EnableBitQuantiseEffect_thunk(!leaving);
    }
    if (world->levelNumber == kLevelCPU && std::all_of(std::begin(own.legs), std::end(own.legs), [](Entity_758* leg) {
            return leg && HavokEntity_World(leg->body);
        }))
    {
        for (uint32_t slot = 0; slot < static_cast<uint32_t>(g_session.playerCount); ++slot)
            Player_AwardAchievement(Session_GetLocalPlayerInSlot(slot, false), kAchievementLegs);
    }
    if (own.nextEffectDelay != 0.0f)
        own.nextEffectDelay = std::max(own.nextEffectDelay - entity->frameTime, 0.0f);
    props_Slot5(entity, world);
}

// 0x82440440
void EntityPropsCPUChip_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    Entity_AC0PropsCPUChip& own = Chip(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgHitByActor:
        own.wasHitByActor = 1;
        break;
    case kObjMsgAvatarSceneInsert:
    {
        const GameWorld* const world = static_cast<const WorldMessageWorld*>(message)->world;
        if (world->levelNumber != kLevelCPU)
            break;
        const InlineArray& parts = static_cast<const Entity*>(world->background)->movingPartList;
        for (int32_t i = 0; i < static_cast<int32_t>(std::size(own.legs)); ++i)
        {
            char name[256];
            std::snprintf(name, sizeof(name), "|REFERENCE_BrainChipLeg%d|", i + 1);
            const AssetId id = AssetId_FromName(name, 0);
            Entity_758* const end = InlineArray_End<Entity_758>(parts);
            Entity_758* const leg = std::find_if(InlineArray_Begin<Entity_758>(parts), end,
                                                 [id](const Entity_758& part) { return part.attachmentNameId == id; });
            own.legs[i] = leg < end ? leg : nullptr;
        }
        break;
    }
    case kObjMsgSceneEnd:
        R1_Audio_AudioDSPManager_c_EnableBitQuantiseEffect_thunk(false);
        Common_util_8239F790(&own.cueEmitter, true, 0);
        break;
    case kObjMsgSceneStackDemotion:
        if (own.glitchTimeLeft > 0.0f && own.garblesSound)
            R1_Audio_AudioDSPManager_c_EnableBitQuantiseEffect_thunk(false);
        break;
    case kObjMsgSceneStackPromotion:
        if (own.glitchTimeLeft > 0.0f && own.garblesSound)
            R1_Audio_AudioDSPManager_c_EnableBitQuantiseEffect_thunk(true);
        break;
    case kObjMsgObjectGetInteractState:
        static_cast<WorldMessageInteractState*>(message)->state = 1;
        return;
    default:
        break;
    }
    props_HandleMessage(object, message);
}

// 0x824405D8
void EntityPropsCPUChip_UpdateBitQuantiseEffect(Entity* entity)
{
    Entity_AC0PropsCPUChip& own = Chip(entity);
    float hardest = 0.0f;
    EntityPropsCPUChip_util(entity, own.damageColumn, own.minDamage, &hardest);
    if (own.glitchTimeLeft > 0.0f)
    {
        own.glitchTimeLeft -= scene_control::Random() * (entity->frameTime * 2.0f);
        if (own.garblesSound)
        {
            const float left = own.glitchTimeLeft / own.glitchTime;
            const float wave = std::cos(left * kPi * 10.0f - kPiOver4);
            R1_Audio_AudioDSPManager_c_SetBitQuantiseEffect_thunk(kQuantiseRate,
                                                                  (wave + 1.0f) * 0.5f * left * kQuantiseMost);
        }
        if (own.glitchTimeLeft <= 0.0f)
        {
            Common_util_8239F790(&own.cueEmitter, true, 0);
            if (own.garblesSound)
                R1_Audio_AudioDSPManager_c_EnableBitQuantiseEffect_thunk(false);
        }
    }
    if ((hardest > own.glitchImpulse || (own.wasHitByActor && own.startsAttached)) && own.glitchTimeLeft <= 0.0f)
    {
        if (own.garblesSound)
        {
            R1_Audio_AudioDSPManager_c_SetBitQuantiseEffect_thunk(kQuantiseRate, 0.0f);
            R1_Audio_AudioDSPManager_c_EnableBitQuantiseEffect_thunk(true);
        }
        if (own.playsFirstEffect)
            Garble(entity, own.firstEffectCue, 0, kEffect0Wait);
        if (own.playsSecondEffect)
            Garble(entity, own.secondEffectCue, 1, kEffect1Wait);
        own.glitchTimeLeft = own.glitchTime;
    }
    own.wasHitByActor = 0;
}

// 0x82440880
const ObjectClass* EntityPropsCPUFanUnit_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityPropsCPUFanUnit_GetSize;
        table.init = EntityPropsCPUFanUnit_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityPropsCPUFanUnit_HandleMessage;
        table.step = EntityPropsCPUFanUnit_Slot5;
        return table;
    }();
    return &objectClass;
}

// 0x82440868. The Xbox's own entity is 3264 bytes.
void EntityPropsCPUFanUnit_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityPropsCPUFanUnitParams);
}

// 0x82440910
int32_t EntityPropsCPUFanUnit_Init(Object* object, const ObjCreateParams* params)
{
    const auto& fan = *static_cast<const EntityPropsCPUFanUnitParams*>(params);
    Entity* const entity = AsEntity(object);
    Entity_AC0PropsCPUFanUnit& own = Fan(entity);
    own.state = kFanBlows;
    own.glowColour = fan.glowColour;
    own.windRadius = fan.windRadius;
    own.windLength = fan.windLength;
    own.turnedBlowDirection = Vec4_FromFloats(fan.blowDirection);
    own.blowDirection = Vec4_FromFloats(fan.blowDirection);
    own.windStrength = fan.windStrength;
    own.hotChallengeBits = fan.hotChallengeBits;
    own.offChallengeBits = fan.offChallengeBits;
    own.coolTime = fan.coolTime;
    own.heatTime = fan.heatTime;
    own.bladeRunTime = 0.0f;
    own.areBladesPlaying = 0;
    own.bladeRunUpTime = fan.bladeRunUpTime;
    own.bladeAnimation = fan.bladeAnimation;
    SetHeat(entity, 0, fan.heatTime, fan.coolTime);
    own.indicatorType = WorldChallenges_FindSortedName_wrapper(fan.indicatorName);
    return 1;
}

// 0x82440A80
void EntityPropsCPUFanUnit_Slot5(Entity* entity, GameWorld* world)
{
    Entity_AC0PropsCPUFanUnit& own = Fan(entity);
    Vec4 places[2]{};
    for (int32_t i = 0; i < 2; ++i)
    {
        if (const EntityAudioPoint10* const node = avatar_FindModelNodeById(entity, kNodeWinds[i]))
            Common_util_821EE470(node, &entity->transform, nutty_acres::Bones(entity), &places[i]);
    }
    if (own.state == kFanBlows)
    {
        LevelPusher* const winds[2] = {own.firstWind, own.secondWind};
        for (int32_t i = 0; i < 2; ++i)
        {
            winds[i]->placementChanged = 1;
            winds[i]->nextPosition = places[i];
            winds[i]->nextRotation = entity->rotation;
        }
        float angles[3];
        Common_util_82217FD0(entity, angles);
        own.turnedBlowDirection = Vector3_RotateByEuler(angles, own.blowDirection);
    }
    if (own.state == kFanHot)
    {
        if (own.heat.isHot)
        {
            if (!own.heat.isChanging)
                StopSound(entity, kSoundCooling);
            else if (!AudioEmitter_IsPlaying(&entity->soundSlots[kSoundCooling].handle))
                Common_util_82223698(entity, kCalloutCooling, nullptr);
        }
        else
        {
            if (own.areBladesPlaying)
                Common_util_8229B650(entity, 0);
            else if (own.bladeAnimation)
                PlayBlades(entity);
            Common_util_82223698(entity, kCalloutHum, nullptr);
            Common_util_82223698(entity, kCalloutBlows, nullptr);
            own.state = kFanBlows;
            Common_util_825564F8(world->level->display->healthBadges, reinterpret_cast<Object*>(entity));
            UsesStr_windLocator1(entity, kFanBlows);
            StopSound(entity, kSoundCooling);
            StopSound(entity, kSoundHot);
            SetWinds(own, 1);
        }
    }
    UsesStr_weldarsbreath_82548C60(&own.heat, world, &places[0], entity);
    EntityPropsCPUFanUnit_GetClass_callback_helper(entity);
    avatar_Slot5(entity, world);
}

// 0x82440D90
void EntityPropsCPUFanUnit_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    Entity_AC0PropsCPUFanUnit& own = Fan(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarHitByLiquid:
        own.heat.wasHitByLiquid = 1;
        break;
    case kObjMsgSceneAvatarRemoved:
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object == entity)
        {
            EndWind(own.firstWind);
            EndWind(own.secondWind);
        }
        break;
    case kObjMsgSceneBegin:
        own.firstWind = Common_util_82536018(entity->world->level, 0, own.windStrength, own.windLength, own.windRadius, own.windRadius,
                                         nullptr, nullptr, entity->position, kIdentityRotation, 0, 0, 0);
        own.secondWind = Common_util_82536018(entity->world->level, 0, own.windStrength, own.windLength, own.windRadius, own.windRadius,
                                         nullptr, nullptr, entity->position, kIdentityRotation, 0, 0, 0);
        own.firstWind->nextStrength = own.windStrength;
        own.secondWind->nextStrength = own.windStrength;
        if (own.state == kFanBlows)
        {
            Common_util_82223698(entity, kCalloutHum, nullptr);
            Common_util_82223698(entity, kCalloutBlows, nullptr);
            SetWinds(own, 1);
            UsesStr_windLocator1(entity, kFanBlows);
            if (own.bladeAnimation)
            {
                PlayBlades(entity);
                own.areBladesPlaying = 1;
            }
        }
        break;
    case kObjMsgSceneRigidBodyRemoved:
    {
        void* const body = static_cast<const WorldMessageRigidBody*>(message)->body;
        LeaveWind(own.firstWind, body);
        LeaveWind(own.secondWind, body);
        break;
    }
    case kObjMsgObjectGetInteractState:
        static_cast<WorldMessageInteractState*>(message)->state = own.state != kFanBlows;
        return;
    case kObjMsgObjectGetHealth:
        static_cast<WorldMessageHealth*>(message)->health =
            own.state == kFanHot && own.heat.isHot ? own.heat.changeProgress : 0.0f;
        return;
    case kObjMsgBanjoChallengeObjectsInitialised:
    {
        const uint32_t challenges = entity->world->level->gameRef;
        if (own.hotChallengeBits & challenges)
        {
            own.state = kFanHot;
            SetWinds(own, 0);
            Common_util_82223698(entity, kCalloutOverheat, nullptr);
            own.bladeRunTime = 0.0f;
            UsesStr_windLocator1(entity, kFanHot);
            if (own.areBladesPlaying)
                Common_util_8229B5A8(entity, 0);
            SetHeat(entity, 1, 0.0f, own.coolTime);
        }
        if (own.offChallengeBits & challenges)
        {
            own.state = kFanOff;
            UsesStr_windLocator1(entity, kFanOff);
            if (own.areBladesPlaying)
                Avatar_SetAnimLayerSpeed(entity, 0, 0.25f);
            SetWinds(own, 0);
        }
        break;
    }
    case kMsgNotifyFinish:
        if ((own.hotChallengeBits | own.offChallengeBits) & entity->world->level->gameRef)
        {
            own.state = kFanBlows;
            UsesStr_windLocator1(entity, kFanBlows);
            SetWinds(own, 1);
            if (own.areBladesPlaying)
                Common_util_8229B650(entity, 0);
            SetHeat(entity, 0, own.heatTime, own.coolTime);
        }
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x824412B8
void EntityPropsCPUFanUnit_GetClass_callback_helper(Entity* entity)
{
    Entity_AC0PropsCPUFanUnit& own = Fan(entity);
    if (own.state == kFanHot)
    {
        if (own.heat.isHot)
        {
            const float heat = 1.0f - own.heat.changeProgress;
            float colour[4];
            Color_UnpackArgb(own.glowColour, colour);
            const Vec4 tint = {colour[0], colour[1], colour[2], 1.0f};
            avatar_SetTintColor(entity, &tint, heat, 1);
            ModelInstance_SetGlow(Model(entity), heat, 1.0f, 1, 1);
        }
        StopSound(entity, kSoundHum);
        if (Common_util_82271610(entity, &own.effects))
            Common_util_821B6020(entity, &own.effects);
    }
    else if (own.state == kFanBlows)
    {
        if (own.areBladesPlaying)
        {
            if (own.bladeRunTime <= own.bladeRunUpTime)
                own.bladeRunTime += entity->frameTime;
            Avatar_SetAnimLayerSpeed(entity, 0, own.bladeRunTime / own.bladeRunUpTime);
        }
        ModelInstance_SetGlow(Model(entity), 0.0f, 1.0f, 1, 1);
    }
}

// 0x82441440
void UsesStr_windLocator1(Entity* entity, int32_t state)
{
    if (!HasEffects(entity))
        return;
    for (const char* const name : kEffectLocators)
        ShowLocators(entity, name, state != kFanBlows && state != kFanOff);
    if (state == kFanBlows)
        ShowLocators(entity, kWindLocator, true);
    else if (state == kFanHot || state == kFanOff)
        ShowLocators(entity, kWindLocator, false);
}
