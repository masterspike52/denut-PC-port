#include <cmath>
#include <cstdint>

#include "game/anim_player.h"
#include "game/avatar_callouts.h"
#include "game/avatar_effects.h"
#include "game/avatars_banjoland.h"
#include "game/avatars_banjoland_util.h"
#include "game/challenges.h"
#include "game/entity_strategy.h"
#include "game/info_point_display.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/profiles.h"
#include "game/props.h"

using namespace banjoland;

namespace
{
constexpr int32_t kCalloutAccept = 1; // avatarCalloutId_Accept
constexpr uint32_t kGridTypeInfoPoint = 0x20;
constexpr uint32_t kFlashColor = 0x808080FF;
constexpr float kLightOff = 3.1f; // a U offset past the light

EntityAvatarBanjolandChristmasTreeLightState& Light(Entity* entity)
{
    return entity->banjolandChristmasTreeLight;
}

EntityAvatarBanjolandInfoPointState& InfoPoint(Entity* entity)
{
    return entity->banjolandInfoPoint;
}

// By whole numbers to 0 up to 1.
float WrapOne(float value)
{
    const float whole = static_cast<float>(std::nearbyint(static_cast<double>(value) - 0.49999999));
    return static_cast<float>(static_cast<double>(value) - whole);
}
} // namespace

// 0x823F3CE8
void propsSubclass_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    avatar_StepAfterPhysics(entity, world);
    props_ApplyDrag(entity);
    props_UpdateBody(entity);
}

// 0x823F3B80
void EntityAvatarBanjolandChristmasTreeLight_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarBanjolandChristmasTreeLightParams);
}

// 0x823F3B98
const ObjectClass* EntityAvatarBanjolandChristmasTreeLight_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarBanjolandChristmasTreeLight_GetSize;
        table.init = EntityAvatarBanjolandChristmasTreeLight_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = props_HandleMessage;
        table.step = props_Step;
        table.stepAfterPhysics = propsSubclass_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x823F3C28
int32_t EntityAvatarBanjolandChristmasTreeLight_Init(Object* object, const ObjCreateParams* createParams)
{
    if (!props_Init(object, createParams))
        return 0;
    Entity* const entity = AsEntity(object);
    const auto* const params = static_cast<const EntityAvatarBanjolandChristmasTreeLightParams*>(createParams);
    EntityAvatarBanjolandChristmasTreeLightState& own = Light(entity);
    own.modelEffects = Model(entity)->renderGraph->effects;
    RenderGraphEmitter* const emitter = own.modelEffects->emitters;
    RenderGraphEmitter_SetUpdate(emitter, EntityAvatarBanjolandChristmasTreeLight_UpdateNodeTransform, entity);
    emitter->offsetU += params->startOffset;
    own.needsStartOffset = 1;
    own.startOffset = params->startOffset;
    own.runOnTime = params->runOnTime;
    own.needsNewSpeed = 1;
    own.minSpeed = params->minSpeed;
    own.maxSpeed = params->maxSpeed;
    own.normalSpeed = params->normalSpeed;
    return 1;
}

// 0x823F3D30. The Xbox would set needsNewSpeed again for an offset that isn't a number; nothing else does.
void EntityAvatarBanjolandChristmasTreeLight_UpdateNodeTransform(const RenderGraphEmitterDesc*, RenderGraphEffects*,
                                                                 RenderGraphEmitter* emitter, float dt, void* context)
{
    Entity* const entity = static_cast<Entity*>(context);
    EntityAvatarBanjolandChristmasTreeLightState& own = Light(entity);
    if (own.needsStartOffset)
    {
        emitter->offsetU = own.startOffset;
        own.needsStartOffset = 0;
    }
    else if (own.isAttached)
    {
        emitter->offsetU = WrapOne(own.normalSpeed * dt + emitter->offsetU);
    }
    else
    {
        if (own.runOnTime != 0.0f)
            own.runOnTime = std::fmax(own.runOnTime - entity->frameTime, 0.0f);
        if (own.runOnTime <= 0.0f)
        {
            emitter->offsetU = kLightOff;
        }
        else
        {
            const float pick = Random();
            if (own.needsNewSpeed)
            {
                const float speed = pick <= 0.75f ? own.minSpeed : own.maxSpeed;
                own.needsNewSpeed = 0;
                own.currentSpeed = (speed - speed * 0.5f) * Random() + speed * 0.5f;
            }
            emitter->offsetU = WrapOne(own.currentSpeed * dt + emitter->offsetU);
        }
    }
    Matrix_Translation(&emitter->uvTransform, emitter->offsetU, 0.0f, 0.0f);
}

// 0x823F3F00
void EntityAvatarBanjolandInfoPoint_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarBanjolandInfoPointParams);
}

// 0x822603D0
const ObjectClass* EntityAvatarBanjolandInfoPoint_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarBanjolandInfoPoint_GetSize;
        table.init = EntityAvatarBanjolandInfoPoint_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarBanjolandInfoPoint_HandleMessage;
        table.step = EntityAvatarBanjolandInfoPoint_Step;
        table.stepAfterPhysics = propsSubclass_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x823F3F18
int32_t EntityAvatarBanjolandInfoPoint_Init(Object* object, const ObjCreateParams* params)
{
    if (!props_Init(object, params))
        return 0;
    Entity* const entity = AsEntity(object);
    InfoPoint(entity).wantsFlash = 0;
    entity->gridEntry.typeBits |= kGridTypeInfoPoint;
    return 1;
}

// 0x823F3F68
void EntityAvatarBanjolandInfoPoint_Step(Entity* entity, GameWorld* world)
{
    if (InfoPoint(entity).wantsFlash)
        Entity_SetTintAndGlow(entity, 1, kFlashColor, 0.16f, 1.0f, 4.0f, 1, 1);
    InfoPoint(entity).wantsFlash = 0;
    props_Step(entity, world);
}

// 0x823F3FF0
void EntityAvatarBanjolandInfoPoint_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarBanjolandInfoPointState& own = InfoPoint(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgActorNPCAccept:
        own.wantsFlash = own.isAttached;
        break;
    case kMsgActorNPCPreTalkTo:
        if (own.isAttached && Entity_IsAwaitedByScript(entity))
        {
            // The message's 0x04 is who talks to it.
            const Entity* const who = static_cast<const WorldMessagePlayerTalkToQuery*>(message)->asker;
            Profile* const player = who->player;
            InfoPointView* const views = who->world->level->display->infoPointViews;
            Entity_RunCallouts(entity, kCalloutAccept, nullptr);
            Vec4 position;
            Vec4 rotation;
            const int32_t found =
                EntityAvatarBanjolandInfoPoint_GetCameraPlace(entity, &position, &rotation);
            InfoPointView& view = views[Player_SlotFromController(player)];
            if (found)
            {
                view.position = position;
                view.rotation = rotation;
                view.hasCamera = 1;
            }
            else
            {
                view.hasCamera = 0;
            }
        }
        break;
    case kMsgActorPlayerTalkToQuery:
        if (own.isAttached && Entity_IsAwaitedByScript(entity))
            Entity_AnswerTalkQuery(entity, static_cast<WorldMessagePlayerTalkToQuery*>(message), 0, 0, -1.0f);
        break;
    default:
        break;
    }
    props_HandleMessage(object, message);
}

// 0x823F4120
int32_t EntityAvatarBanjolandInfoPoint_GetCameraPlace(Entity* entity, Vec4* position, Vec4* rotation)
{
    if (!entity->linkedElementId)
        return 0;
    const LevelElementLists* const elements = entity->world->elementLists;
    float angles[3];
    LevelElements_GetPosition(elements, entity->linkedElementId, position);
    LevelElements_GetAngles(elements, entity->linkedElementId, angles);
    *rotation = Quat_Normalize(Quat_FromEuler(angles));
    return 1;
}
