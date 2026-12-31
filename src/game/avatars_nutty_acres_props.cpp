#include <algorithm>

#include "core/caff.h"
#include "game/avatar_callouts.h"
#include "game/avatars_banjoland.h"
#include "game/avatars_nutty_acres.h"
#include "game/avatars_nutty_acres_util.h"
#include "game/collision_info.h"
#include "game/level_script.h"
#include "game/props.h"
#include "game/screen_effects.h"

using namespace nutty_acres;

namespace
{
constexpr int32_t kCalloutCooked = 1;
constexpr int32_t kCalloutCooled = 76;
constexpr int32_t kCalloutCooking = 195;
constexpr int32_t kCalloutHot = 196;
constexpr uint32_t kWaterCools = 0;
constexpr uint32_t kWaterCooks = 1;
constexpr uint32_t kRawColor = 0x500000FF;
constexpr uint32_t kCookedColor = 0xFFFFFFFF;
constexpr float kFlamesLast = 0.5f;
constexpr float kWarmTint = 0.4f;

EntityPropsNuttyAcresCookingEgg* AsEgg(Entity* entity)
{
    return static_cast<EntityPropsNuttyAcresCookingEgg*>(entity);
}

EntityPropsNuttyAcresStatue* AsStatue(Entity* entity)
{
    return static_cast<EntityPropsNuttyAcresStatue*>(entity);
}

// Whether flames touched it in the last half second.
bool UpdateFlames(EntityPropsNuttyAcresCookingEgg* self)
{
    const float dt = Entity_GetUnpausedFrameTime(self);
    if (HasContactOfKind(self, self->breathDamageRow))
        self->flamesTimeLeft = kFlamesLast;
    self->flamesTimeLeft = std::max(self->flamesTimeLeft - dt, 0.0f);
    return self->flamesTimeLeft > 0.0f;
}

bool InWater(EntityPropsNuttyAcresCookingEgg* self, GameWorld* world, uint32_t kind)
{
    return EntityPropsNuttyAcresCookingEgg_IsInWaterOfKind(self, world, kind) != 0;
}

bool Cools(EntityPropsNuttyAcresCookingEgg* self, GameWorld* world)
{
    return self->waterCoolTime > 0.0f && (self->coolsAsInWater || InWater(self, world, kWaterCools));
}

void StepCooked(EntityPropsNuttyAcresCookingEgg* self, GameWorld* world, float dt)
{
    if (Cools(self, world))
        self->changeProgress += dt / self->waterCoolTime;
    if (self->airCoolTime > 0.0f && !UpdateFlames(self) && !InWater(self, world, kWaterCooks))
        self->changeProgress += dt / self->airCoolTime;
    CalloutEffects_MoveToEntity(self, &self->cookedEffects);
    StopSound(self, 7);
    CalloutEffects_Stop(self, &self->cookingEffects);
}

void StepRaw(EntityPropsNuttyAcresCookingEgg* self, GameWorld* world, float dt)
{
    bool cooking = false;
    if (UpdateFlames(self))
    {
        cooking = true;
        self->changeProgress += dt / self->flamesCookTime;
    }
    if (InWater(self, world, kWaterCooks))
    {
        cooking = true;
        self->changeProgress += dt / self->waterCookTime;
    }
    if (Cools(self, world))
        self->changeProgress -= dt / self->waterCoolTime;
    if (cooking)
    {
        StartEffectsOnce(self, kCalloutCooking, &self->cookingEffects);
        CalloutEffects_MoveToEntity(self, &self->cookingEffects);
    }
    else
    {
        StopSound(self, 7);
        CalloutEffects_Stop(self, &self->cookingEffects);
    }
    StopSound(self, 4);
}
} // namespace

// 0x824422D8
void EntityPropsNuttyAcresCookingEgg_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityPropsNuttyAcresCookingEgg);
    sizes->paramsSize = sizeof(EntityPropsNuttyAcresCookingEggParams);
}

// 0x824422F0
const ObjectClass* EntityPropsNuttyAcresCookingEgg_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityPropsNuttyAcresCookingEgg_GetSize;
        table.init = EntityPropsNuttyAcresCookingEgg_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityPropsNuttyAcresCookingEgg_HandleMessage;
        table.step = EntityPropsNuttyAcresCookingEgg_Step;
        table.stepAfterPhysics = propsSubclass_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x82442380
int32_t EntityPropsNuttyAcresCookingEgg_Init(Object* object, const ObjCreateParams* createParams)
{
    const auto* const params = static_cast<const EntityPropsNuttyAcresCookingEggParams*>(createParams);
    auto* const self = AsEgg(AsEntity(object));
    const auto* const world = reinterpret_cast<const GameWorld*>(Caff_Pointer(params->worldAddress));
    self->isCooked = 0;
    self->isInFlames = 0;
    self->unkBC0 = params->unk2FC;
    self->flamesCookTime = params->flamesCookTime;
    self->waterCookTime = params->waterCookTime;
    self->airCoolTime = params->airCoolTime;
    self->waterCoolTime = params->waterCoolTime;
    self->initialSize = Size(self);
    self->breathDamageRow = CollisionDamageTable_FindRow(&world->collisionEffects, "weldarsbreath");
    return 1;
}

// 0x82442418
void EntityPropsNuttyAcresCookingEgg_Step(Entity* entity, GameWorld* world)
{
    auto* const self = AsEgg(entity);
    const float dt = Entity_GetUnpausedFrameTime(entity);
    if (self->isCooked)
        StepCooked(self, world, dt);
    else
        StepRaw(self, world, dt);

    if (self->changeProgress < 0.0f)
    {
        self->changeProgress = 0.0f;
    }
    else if (self->changeProgress >= 1.0f)
    {
        if (self->isCooked)
        {
            Entity_RunCallouts(entity, kCalloutCooled, nullptr);
        }
        else
        {
            StartEffectsOnce(entity, kCalloutHot, &self->cookedEffects);
            Entity_RunCallouts(entity, kCalloutCooked, nullptr);
        }
        self->flamesTimeLeft = 0.0f;
        self->isCooked = !self->isCooked;
        self->changeProgress = 0.0f;
    }

    if (self->isCooked)
    {
        self->tintWeight += dt;
    }
    else
    {
        self->tintWeight -= dt * 0.5f;
        if (self->flamesTimeLeft > 0.0f || self->isInFlames)
            self->tintWeight = self->tintWeight > kWarmTint ? kWarmTint : self->tintWeight + dt;
    }
    self->tintWeight = Clamp01(self->tintWeight);
    EntityPropsNuttyAcresCookingEgg_ApplyTintAndGlow(entity);
    if (!self->isCooked && CalloutEffects_HasRunning(entity, &self->cookedEffects))
        CalloutEffects_Stop(entity, &self->cookedEffects);
    props_Step(entity, world);
}

// 0x824428C8
void EntityPropsNuttyAcresCookingEgg_HandleMessage(Object* object, void* message)
{
    auto* const self = AsEgg(AsEntity(object));
    const float health = self->props.health;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsertHavok:
        if (self->rigidBody)
            HavokEntity_SetContactCallbackDelay(self->rigidBody, 5);
        break;
    case kObjMsgSceneBegin:
        StartEffects(self, kCalloutHot, &self->cookedEffects);
        break;
    case kObjMsgSceneEnd:
        CalloutEffects_Stop(self, &self->cookedEffects);
        break;
    case kObjMsgObjectGetInteractState:
        static_cast<WorldMessageInteractState*>(message)->state = health == 0.0f ? 2 : !self->isCooked;
        return;
    case kObjMsgObjectGetHealth:
        static_cast<WorldMessageHealth*>(message)->health = health;
        return;
    }
    props_HandleMessage(object, message);
}

// 0x824429D0
void EntityPropsNuttyAcresCookingEgg_ApplyTintAndGlow(Entity* entity)
{
    const auto* const self = AsEgg(entity);
    float color[4];
    Color_UnpackArgb(ScreenEffects_LerpColor(kRawColor, kCookedColor, self->tintWeight), color);
    const Vec4 tint = {color[0], color[1], color[2], color[3]};
    const int32_t pulse = !self->isCooked && self->changeProgress > 0.0f;
    avatar_SetTintColor(entity, &tint, 1.0f, 1);
    ModelInstance_SetGlow(Model(entity), self->tintWeight, 1.0f, 1, pulse);
}

// 0x82442A88
int32_t EntityPropsNuttyAcresCookingEgg_IsInWaterOfKind(Entity* entity, GameWorld* world,
                                                                          uint32_t kind)
{
    const Vec4 position = entity->position;
    const float radius = Size(entity);
    float height = 0.0f;
    Vec4 up;
    Vec4 push;
    LevelWaterHit hit{};
    const int32_t found = World_GetWaterAt(world, &position, &height, &up, &push, &hit);
    if (hit.waterKind != kind || !found)
        return 0;
    return height > position.y - radius - 0.5f + radius;
}

// 0x82442B40
void EntityPropsNuttyAcresStatue_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityPropsNuttyAcresStatue);
    sizes->paramsSize = sizeof(EntityPropsNuttyAcresStatueParams);
}

// 0x82442B58
const ObjectClass* EntityPropsNuttyAcresStatue_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityPropsNuttyAcresStatue_GetSize;
        table.init = EntityPropsNuttyAcresStatue_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityPropsNuttyAcresStatue_HandleMessage;
        table.step = props_Step;
        table.stepAfterPhysics = props_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x82442BE8
int32_t EntityPropsNuttyAcresStatue_Init(Object* object, const ObjCreateParams* createParams)
{
    const auto* const params = static_cast<const EntityPropsNuttyAcresStatueParams*>(createParams);
    auto* const self = AsStatue(AsEntity(object));
    self->upperMaterial = vehicleBlock_FindIndexByName(params->upperMaterialName);
    self->lowerMaterial = vehicleBlock_FindIndexByName(params->lowerMaterialName);
    self->materialHeight = params->materialHeight;
    return 1;
}

// 0x82442C38
void EntityPropsNuttyAcresStatue_HandleMessage(Object* object, void* message)
{
    if (static_cast<const WorldMessage*>(message)->type == kObjMsgAvatarFindCollisionId)
    {
        const auto* const self = AsStatue(AsEntity(object));
        auto* const query = static_cast<WorldMessageFindCollisionId*>(message);
        const Vec4 point = Vec4_Through(query->position, self->inverseTransform);
        query->soundIndex = point.y <= self->materialHeight ? self->lowerMaterial : self->upperMaterial;
    }
    props_HandleMessage(object, message);
}
