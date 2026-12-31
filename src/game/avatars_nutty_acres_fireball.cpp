#include "game/avatars_nutty_acres.h"

#include <algorithm>
#include <bit>

#include "game/avatar_callouts.h"
#include "game/avatar_net_objects.h"
#include "game/avatar_projectile.h"
#include "game/avatars_nutty_acres_util.h"
#include "game/entity_strategy.h"
#include "game/level_script.h"
#include "game/multiplayer.h"
#include "game/world_effects.h"
#include "game/world_query.h"

using namespace nutty_acres;

namespace
{
constexpr int32_t kObjMsgObjectGetIndicatorOverrideData = 157; // objMsgId_Object_GetIndicatorOverrideData
constexpr int32_t kCalloutWentCold = 76;
constexpr int32_t kCalloutChanging = 80;
constexpr int32_t kCalloutBurns = 196;
constexpr uint8_t kSurfaceSwamp = 11;
constexpr uint8_t kHotSurface = 12;
constexpr uint32_t kProbeLayers = 2;
constexpr float kProbeHeight = 10.0f;
constexpr float kColdTint = 0.4f;
constexpr uint32_t kOpaque = 0xFF;

struct WorldMessageIndicatorOverride : WorldMessage // 20 bytes on the Xbox
{
    int32_t showsHologram; // 0x04, whether the hologram may show
    Object* shownObject;   // 0x08, the object it shows
    AssetId shownAsset;    // 0x0C, the model it shows
    float arrowRange;      // 0x10, replaces the indicator type's when not negative
};

EntityAvatarNuttyAcresFireball* AsFireball(Entity* entity)
{
    return static_cast<EntityAvatarNuttyAcresFireball*>(entity);
}

// The effects at the model's locators: the hot ones and the cold ones.
void ShowFire(const Entity* entity, bool hot, bool cold)
{
    const ModelInstance* const model = Model(entity);
    ShowEffects(model, "heatHazeLocator", hot);
    ShowEffects(model, "hotparticles", hot);
    ShowEffects(model, "coldparticles", cold);
}

void UpdateFire(EntityAvatarNuttyAcresFireball* self)
{
    if (!self->heat.isHot)
    {
        if (!self->showsHotEffects && !self->showsColdEffects)
            return;
        ShowFire(self, false, false);
        self->showsColdEffects = 0;
        self->showsHotEffects = 0;
    }
    else if (self->heat.isChanging)
    {
        if (!self->showsHotEffects && self->showsColdEffects)
            return;
        ShowFire(self, false, true);
        self->showsColdEffects = 1;
        self->showsHotEffects = 0;
    }
    else
    {
        if (self->showsHotEffects && !self->showsColdEffects)
            return;
        ShowFire(self, true, false);
        self->showsHotEffects = 1;
        self->showsColdEffects = 0;
    }
}

// The effects while something changes it over; hot is what it was before the step.
void UpdateChanging(EntityAvatarNuttyAcresFireball* self, bool hot)
{
    if (!hot)
    {
        StopSound(self, 4);
        StopSound(self, 7);
        StopSound(self, 8);
        CalloutEffects_Stop(self, &self->changingEffects);
        self->startedChangingEffects = 0;
        return;
    }
    if (!self->heat.isChanging)
    {
        StopSound(self, 4);
        CalloutEffects_Stop(self, &self->changingEffects);
        self->startedChangingEffects = 0;
    }
    else if (!CalloutEffects_HasRunning(self, &self->changingEffects) && !self->startedChangingEffects)
    {
        StartEffects(self, kCalloutChanging, &self->changingEffects);
        self->startedChangingEffects = 1;
    }
    CalloutEffects_MoveToEntity(self, &self->changingEffects);
    CalloutEffects_MoveToEntity(self, &self->fireEffects);
}
} // namespace

// 0x82366860
uint32_t Color_LerpRGB(uint32_t a, uint32_t b, float t)
{
    uint32_t color = a & 0xFF;
    for (int32_t shift = 8; shift < 32; shift += 8)
    {
        const float from = static_cast<float>((b >> shift) & 0xFF);
        const float to = static_cast<float>((a >> shift) & 0xFF);
        const float value = std::clamp(to * t + from * (1.0f - t), 0.0f, 255.0f);
        color |= static_cast<uint32_t>(value) << shift;
    }
    return color;
}

// 0x824098B8
void EntityAvatarNuttyAcresFireball_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityAvatarNuttyAcresFireball);
    sizes->paramsSize = sizeof(EntityAvatarNuttyAcresFireballParams);
}

// 0x824098D0
const ObjectClass* EntityAvatarNuttyAcresFireball_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarNuttyAcresFireball_GetSize;
        table.init = EntityAvatarNuttyAcresFireball_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarNuttyAcresFireball_HandleMessage;
        table.createNetObject = EntityAvatarBallNetObj_New;
        table.step = EntityAvatarNuttyAcresFireball_Step;
        table.stepAfterPhysics = EntityAvatarNuttyAcresFireball_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x82409970. tintWeight goes by the state from before it's set, which is clear in a new object.
int32_t EntityAvatarNuttyAcresFireball_Init(Object* object, const ObjCreateParams* createParams)
{
    const auto* const params = static_cast<const EntityAvatarNuttyAcresFireballParams*>(createParams);
    auto* const self = AsFireball(AsEntity(object));
    self->unkAC0 = params->unk208;
    self->tintWeight = self->heat.isHot ? 0.0f : 1.0f;
    self->hotColour = params->hotColour;
    self->unkB30 = params->unk1EC;
    self->coldColour = params->coldColour;
    self->glowStrength = params->glowStrength;
    self->colourScale = params->colourScale <= 0.002f ? 1.0f : params->colourScale;
    self->pulseTime = params->pulseTime;
    self->endsWhenCold = params->endsWhenCold;
    self->staysOnceCollected = params->staysOnceCollected;
    self->timeSinceChange = 0.0f;
    self->wasCollected = 0;
    self->burnOutTime = params->burnOutTime;
    self->challengeKind = params->challengeKind;
    self->challengeBits = params->challengeBits;
    self->indicatorAsset = params->indicatorAsset;

    HeatState& state = self->heat;
    state.owner = self;
    state.depthShare = 0.5f;
    state.isInFlames = 0;
    state.breathHitTimeLeft = 0.0f;
    state.isHot = params->startsHot;
    state.liquidHitTimeLeft = 0.0f;
    state.startsHot = params->startsHot;
    state.probeRadius = Size(self);
    state.liquidDamageRow = -1;
    state.breathDamageRow = -1;
    state.breathChangeTime = params->breathChangeTime;
    state.flamesChangeTime = params->flamesChangeTime;
    state.isChanging = 0;
    state.selfHeatTime = 0.0f;
    state.hasChangedOver = 0;
    state.liquidHitChangeTime = params->liquidHitChangeTime;
    state.wasHitByLiquid = 0;
    state.waterChangeTime = params->waterChangeTime;
    state.freezeChangeTime = params->freezeChangeTime;
    state.burnOutTime = params->burnOutTime;
    state.recoverTime = params->recoverTime;
    if (g_isOnline)
        self->collisionFlags |= 8;
    return 1;
}

// 0x82409AE8
void EntityAvatarNuttyAcresFireball_Step(Entity* entity, GameWorld* world)
{
    auto* const self = AsFireball(entity);
    HeatState& state = self->heat;
    const float dt = Entity_GetUnpausedFrameTime(entity);
    const Vec4 position = self->position;
    const bool wasHot = state.isHot != 0;
    if (!self->staysOnceCollected || !self->wasCollected)
        HeatState_Step(&state, world, &position, entity);
    UpdateChanging(self, wasHot);
    if (state.hasChangedOver)
        EntityAvatarNuttyAcresFireball_ShowHeatChange(entity);

    if (state.isHot)
    {
        self->tintWeight += dt;
    }
    else
    {
        self->tintWeight -= dt * 0.5f;
        if (state.breathHitTimeLeft > 0.0f || state.isInFlames)
            self->tintWeight = self->tintWeight <= kColdTint ? self->tintWeight + dt : kColdTint;
    }
    UpdateFire(self);
    self->timeSinceChange += dt;
    self->tintWeight = Clamp01(self->tintWeight);
    EntityAvatarNuttyAcresFireball_UpdateGlowTint(entity);
    if (!state.isHot && CalloutEffects_HasRunning(entity, &self->fireEffects))
        CalloutEffects_Stop(entity, &self->fireEffects);
    avatar_Step(entity, world);
}

// 0x8240A120
void EntityAvatarNuttyAcresFireball_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    auto* const self = AsFireball(entity);
    const Vec4 from = self->position;
    if (!self->staysOnceCollected || !self->wasCollected)
        HeatState_ProbeSurfaces(&self->heat, world, &from, entity, self->position);
    avatar_StepAfterPhysics(entity, world);
}

// 0x8240A1A0
void EntityAvatarNuttyAcresFireball_HandleMessage(Object* object, void* message)
{
    auto* const self = AsFireball(AsEntity(object));
    const bool hot = self->heat.isHot != 0;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsertHavok:
        if (self->rigidBody)
            HavokEntity_SetContactCallbackDelay(self->rigidBody, 5);
        break;
    case kObjMsgAvatarHitByLiquid:
        self->heat.wasHitByLiquid = 1;
        break;
    case kObjMsgActorStandingOnSolidObject:
        if (hot)
            static_cast<WorldMessageStandingOnSolidObject*>(message)->material = kHotSurface;
        break;
    case kObjMsgSceneBegin:
        if (!self->world->level->gameId)
            StartEffects(self, kCalloutBurns, &self->fireEffects);
        EntityAvatarNuttyAcresFireball_SetUpHeatHaze(self);
        break;
    case kObjMsgSceneEnd:
        CalloutEffects_Stop(self, &self->fireEffects);
        break;
    case kObjMsgObjectGetInteractState:
        static_cast<WorldMessageInteractState*>(message)->state = !hot;
        return;
    case kObjMsgObjectGetHealth:
        static_cast<WorldMessageHealth*>(message)->health = 1.0f;
        return;
    case kObjMsgObjectGetIndicatorOverrideData:
        if (self->indicatorAsset)
        {
            auto* const indicator = static_cast<WorldMessageIndicatorOverride*>(message);
            indicator->shownObject = object;
            indicator->showsHologram = 1;
            indicator->shownAsset = self->indicatorAsset;
            indicator->arrowRange = -1.0f;
            return;
        }
        break;
    case kObjMsgBanjoAvatarFreeze:
        self->heat.freezeTimeLeft = static_cast<const WorldMessageFreeze*>(message)->duration;
        break;
    case kMsgBanjoChallengeStart:
        if (hot && !CalloutEffects_HasRunning(self, &self->fireEffects))
            EntityAvatarNuttyAcresFireball_ShowHeatChange(self);
        break;
    case kMsgBanjoChallengeFullyInitialised:
    case kMsgBanjoChallengeNotifyFinish:
        if (self->challengeKind)
        {
            int32_t index; // the Xbox does nothing with it either
            WorldChallenges_FindActOfLevel(&self->world->assetId, &index, nullptr);
        }
        break;
    case kObjMsgBanjoChallengeCollectedObject:
        self->wasCollected = 1;
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x8240A410
void EntityAvatarNuttyAcresFireball_UpdateGlowTint(Entity* entity)
{
    auto* const self = AsFireball(entity);
    const float progress = self->heat.changeProgress;
    float t = self->heat.isHot ? progress : 1.0f - progress;
    int32_t pulse = 0;
    if (self->burnOutTime > 0.0f)
    {
        t = Math_Remap(progress, 0.0f, 1.0f - t, 0.0f, 1.0f);
        if (self->timeSinceChange > self->burnOutTime - self->pulseTime)
            pulse = 1;
    }
    float color[4];
    Color_UnpackArgb(Color_LerpRGB(self->hotColour, self->coldColour, t) | kOpaque, color);
    const Vec4 tint = {color[0] * self->colourScale, color[1] * self->colourScale, color[2] * self->colourScale, color[3]};
    avatar_SetTintColor(entity, &tint, self->tintWeight, 1);
    ModelInstance_SetGlow(Model(entity), self->glowStrength * self->tintWeight, 1.0f, 1, pulse);
}

// 0x8240A528
void EntityAvatarNuttyAcresFireball_ShowHeatChange(Entity* entity)
{
    auto* const self = AsFireball(entity);
    self->timeSinceChange = 0.0f;
    if (self->heat.isHot)
    {
        StartEffectsOnce(entity, kCalloutBurns, &self->fireEffects);
        ModelEffects_StartByName(entity->world, Model(entity), "propLocator", 0.0f);
        return;
    }
    Entity_RunCallouts(entity, kCalloutWentCold, nullptr);
    if (self->endsWhenCold)
    {
        Entity_RunCallouts(entity, kCalloutWentCold, nullptr);
        Entity_RemoveWithChildren(entity, 0);
    }
    ModelEffects_StopByName(entity->world, Model(entity), "propLocator");
}

// 0x8240A610
void EntityAvatarNuttyAcresFireball_SetUpHeatHaze(Entity* entity)
{
    constexpr const char* kLocator = "heatHazeLocator";
    if (!AsFireball(entity)->heat.isHot)
        return;
    const ModelInstanceEffects* const effects = &Model(entity)->effects;
    const uint32_t value = std::bit_cast<uint32_t>(4.0f);
    for (EffectInstance* effect = LocatorList_FindInstanceByName(effects, kLocator); effect;)
    {
        effect->SetParameter(3, value);
        effect->SetParameter(2, value);
        const Effect* const next = LocatorList_FindNextByName(effects, kLocator, effect->ownerEffect);
        effect = next ? next->instance : nullptr;
    }
}

// 0x82549138
int32_t HeatState_ProbeSurfaces(HeatState* state, GameWorld* world, const Vec4* from,
                                                     Entity* entity, const Vec4& to)
{
    state->isInFlames = 0;
    Vec4 start = *from;
    start.y += kProbeHeight;
    projectile::Query query(world);
    query.entry->collisionLayers = kProbeLayers;
    query.Ignore(entity);
    Vec4 end = to;
    if (WorldQuery_SphereCast(query.entry, &start, &end, state->probeRadius, 0xFFFFFFFF, 0, 0, 0) == 1)
    {
        for (int32_t i = 0; i < query.entry->resultCount; ++i)
        {
            const uint8_t material = query.First(i).surface;
            if (material == kHotSurface)
                state->isInFlames = 1;
            else if (material == kSurfaceSwamp)
                state->touchesSwamp = 1;
        }
    }
    return state->isInFlames;
}
