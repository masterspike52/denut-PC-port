#include "game/actor_body_human.h"

#include "core/frame_timer.h"
#include "game/actor_body_physics.h"
#include "game/actor_parts.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/script_conditions.h"
#include "game/state_common.h"
#include "game/worlds.h"

using namespace actor_state;

namespace
{
constexpr float kRadians = 0.017453292f;

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

bool HasState(const EntityAC8* body, int32_t state)
{
    return body->states.states && Common_util_821C5540(&body->states, state);
}
} // namespace

// 0x82436F58
const ObjectClass* EntityBodyHuman_GetClass()
{
    static const ActorBodyClass objectClass = []
    {
        ActorBodyClass table{};
        banjoactorBody_InitClass(&table);
        table.getSize = EntityBodyHuman_GetSize;
        table.init = EntityBodyHuman_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityBodyHuman_GetClass_callback_82226380;
        table.step = EntityBodyHuman_GetClass_callback;
        table.move = EntityBodyHuman_GetClass_callback_8222C9C0;
        table.moveUncollided = EntityBodyHuman_GetClass_callback_8222C9C0;
        return table;
    }();
    return &objectClass;
}

// 0x82436D60
const ObjectClass* EntityBodyCamera_GetClass()
{
    static const ActorBodyClass objectClass = []
    {
        ActorBodyClass table{};
        banjoactorBody_InitClass(&table);
        table.getSize = banjoactorBody_GetSize;
        table.init = ObjectClass_ReturnOne;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityBodyCamera_HandleMessage;
        table.endStep = EntityBodyCamera_Slot6;
        table.move = EntityBodyCamera_Slot7;
        return table;
    }();
    return &objectClass;
}

// 0x82436F40
void EntityBodyHuman_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityAC8);
    sizes->paramsSize = sizeof(EntityBodyHumanParams);
}

// 0x82437008
int32_t EntityBodyHuman_Init(Object* object, const ObjCreateParams* createParams)
{
    auto* const body = static_cast<EntityAC8*>(object);
    const auto* const params = static_cast<const EntityBodyHumanParams*>(createParams);
    Entity* const entity = body->entity;
    const int32_t has79 = HasState(body, 79);
    const int32_t assisted = (has79 && HasState(body, 43)) || params->forcesStepAssist;
    const float height = entity->modelScale * body->height * entity->scaleY;
    const float radius = entity->modelScale * entity->scaleZ * body->radius;
    body->capsule = EntityBodyHuman_GetClass_callback_helper_823422E0(body, height, radius, params->stepHeight,
                                                                     params->maxPushForce, params->maxSlopeDegrees * kRadians,
                                                                     params->pushDecay, has79, assisted);
    entity->mass = params->mass;
    if (radius == 0.0f)
        ++body->noCollisionCount;
    if (params->forcesStepAssist)
        SetFlag(body, kActorBodyFlagForceStepAssist);
    return 1;
}

// 0x82226380
void EntityBodyHuman_GetClass_callback_82226380(Object* object, void* message)
{
    if (static_cast<const WorldMessage*>(message)->type != kObjMsgBanjoActorApplyVelocityAccumulator)
    {
        banjoactorBody_HandleMessage(object, message);
        return;
    }
    EntityAC8_6F8* const physics = static_cast<EntityAC8*>(object)->capsule;
    auto* const push = static_cast<WorldMessageApplyVelocity*>(message);
    if (push->wearsOff)
    {
        physics->decayingPush = Add(physics->decayingPush, push->velocity);
        if (push->source)
            physics->decayingPusher = push->source;
    }
    else
    {
        physics->stepPush = Add(physics->stepPush, push->velocity);
        if (push->source)
            physics->stepPusher = push->source;
    }
    push->wasTaken = 1;
}

// 0x82221D38
void EntityBodyHuman_GetClass_callback(Object* object, Entity* entity, GameWorld* world, WorldPad* pad)
{
    auto* const body = static_cast<EntityAC8*>(object);
    banjoactorBody_Slot5(object, entity, world, pad);
    float angles[3];
    if (EntityBodyHuman_util(body, angles))
        Common_util_82224670(body->entity, angles, 0);
}

// 0x8222C9C0. With its medium at 1 it's kept floatDepth under the water's surface.
int32_t EntityBodyHuman_GetClass_callback_8222C9C0(Object* object, Entity* entity, GameWorld*)
{
    auto* const body = static_cast<EntityAC8*>(object);
    Entity* const own = body->entity;
    body->floorSurface = 0;
    body->floorFlags = 0;
    ClearFlag(body, kActorBodyFlagIsAtWaterTop);
    if (body->medium == 1 && body->contacts[2].isHit && !Flag(body, kActorBodyFlagIsOnTheFloor))
    {
        const float top = body->contacts[2].position.y - body->floatDepth;
        Vec4 position = own->wantedPosition;
        if (position.y + 0.05f >= top)
            SetFlag(body, kActorBodyFlagIsAtWaterTop);
        if (position.y >= top)
        {
            Vec4 velocity = own->velocity;
            velocity.y = 0.1f;
            position.y -= (position.y - top) * Frame_ShareOver(0.25f, own->frameTime);
            Actor_SetVelocity(body, &velocity, false);
            own->wantedPosition = position;
        }
    }
    EntityBodyHuman_GetClass_callback_helper(body, entity, body->noCollisionCount == 0);
    return 1;
}

// 0x8222C628
void EntityBodyHuman_GetClass_callback_helper(EntityAC8* body, Entity* entity, int32_t collide)
{
    const Entity* const own = body->entity;
    if (EntityAC8_6F8* const physics = body->capsule)
    {
        const float dt = entity->frameTime;
        if (collide)
        {
            Vec4 rotation;
            const Vec4 position = own->wantedPosition;
            EntityBodyHuman_GetClass_callback_helper_8222CAE0(body, &rotation);
            EntityBodyHuman_GetClass_callback_helper_82213438(physics, dt, position, rotation);
        }
        else
        {
            ClearFlag(body, kActorBodyFlagIsContactingWall);
            ClearFlag(body, kActorBodyFlagIsOnTheFloor);
            ClearFlag(body, kActorBodyFlagIsSliding);
            if (Common_util_82217A50(entity))
            {
                const Vec4 rotation = Quat_Normalize(Quat_FromMatrix(entity->transform));
                EntityBodyHuman_GetClass_callback_helper_82232820(physics, dt, entity->position, rotation);
                Common_util_82217AC8(entity);
            }
            else
            {
                Vec4 rotation;
                const Vec4 position = own->wantedPosition;
                EntityBodyHuman_GetClass_callback_helper_8222CAE0(body, &rotation);
                EntityBodyHuman_GetClass_callback_helper_82232820(physics, dt, position, rotation);
                PlaceAt(entity, position);
            }
        }
    }
    body->slideTime = Flag(body, kActorBodyFlagIsSliding) ? own->frameTime + body->slideTime : 0.0f;
}

// 0x8222CAE0
void EntityBodyHuman_GetClass_callback_helper_8222CAE0(const EntityAC8* body, Vec4* out)
{
    float angles[3];
    Common_util_82218850(body->entity, angles);
    *out = Quat_Normalize(Quat_FromEuler(angles));
}

// 0x82436E00
void EntityBodyCamera_HandleMessage(Object* object, void* message)
{
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarEscapedBackground:
    case kObjMsgActorActionBegin:
    case kObjMsgActorActionEnd:
        return;
    default:
        banjoactorBody_HandleMessage(object, message);
        return;
    }
}

// 0x82436EF0
void EntityBodyCamera_Slot6(Object* object, Entity* entity, GameWorld* world)
{
    float angles[3];
    Common_util_82218850(static_cast<const EntityAC8*>(object)->entity, angles);
    Common_util_82224670(entity, angles, 0);
    banjoactorBody_Slot6(object, entity, world);
}

// 0x82436E28
int32_t EntityBodyCamera_Slot7(Object* object, Entity* entity, GameWorld*)
{
    const Vec4 position = static_cast<const EntityAC8*>(object)->entity->wantedPosition;
    PlaceAt(entity, position);
    return 1;
}
