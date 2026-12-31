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

bool HasState(const ActorBody* body, int32_t state)
{
    return body->states.states && actorBody_FindState(&body->states, state);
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
        table.handleMessage = EntityBodyHuman_HandleMessage;
        table.step = EntityBodyHuman_Step;
        table.move = EntityBodyHuman_Move;
        table.moveUncollided = EntityBodyHuman_Move;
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
        table.endStep = EntityBodyCamera_EndStep;
        table.move = EntityBodyCamera_Move;
        return table;
    }();
    return &objectClass;
}

// 0x82436F40
void EntityBodyHuman_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(ActorBody);
    sizes->paramsSize = sizeof(EntityBodyHumanParams);
}

// 0x82437008
int32_t EntityBodyHuman_Init(Object* object, const ObjCreateParams* createParams)
{
    auto* const body = static_cast<ActorBody*>(object);
    const auto* const params = static_cast<const EntityBodyHumanParams*>(createParams);
    Entity* const entity = body->entity;
    const int32_t has79 = HasState(body, 79);
    const int32_t assisted = (has79 && HasState(body, 43)) || params->forcesStepAssist;
    const float height = entity->modelScale * body->height * entity->scaleY;
    const float radius = entity->modelScale * entity->scaleZ * body->radius;
    body->capsule = EntityBodyHuman_CreateCapsule(body, height, radius, params->stepHeight,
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
void EntityBodyHuman_HandleMessage(Object* object, void* message)
{
    if (static_cast<const WorldMessage*>(message)->type != kObjMsgBanjoActorApplyVelocityAccumulator)
    {
        banjoactorBody_HandleMessage(object, message);
        return;
    }
    ActorCapsule* const physics = static_cast<ActorBody*>(object)->capsule;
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
void EntityBodyHuman_Step(Object* object, Entity* entity, GameWorld* world, WorldPad* pad)
{
    auto* const body = static_cast<ActorBody*>(object);
    banjoactorBody_Step(object, entity, world, pad);
    float angles[3];
    if (actorBody_GetNextTurnAngles(body, angles))
        Entity_SetAngles(body->entity, angles, 0);
}

// 0x8222C9C0. With its medium at 1 it's kept floatDepth under the water's surface.
int32_t EntityBodyHuman_Move(Object* object, Entity* entity, GameWorld*)
{
    auto* const body = static_cast<ActorBody*>(object);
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
    EntityBodyHuman_MoveCapsule(body, entity, body->noCollisionCount == 0);
    return 1;
}

// 0x8222C628
void EntityBodyHuman_MoveCapsule(ActorBody* body, Entity* entity, int32_t collide)
{
    const Entity* const own = body->entity;
    if (ActorCapsule* const physics = body->capsule)
    {
        const float dt = entity->frameTime;
        if (collide)
        {
            Vec4 rotation;
            const Vec4 position = own->wantedPosition;
            EntityBodyHuman_GetWantedRotation(body, &rotation);
            EntityBodyHuman_DriveCapsuleTo(physics, dt, position, rotation);
        }
        else
        {
            ClearFlag(body, kActorBodyFlagIsContactingWall);
            ClearFlag(body, kActorBodyFlagIsOnTheFloor);
            ClearFlag(body, kActorBodyFlagIsSliding);
            if (Entity_GetParentKind(entity))
            {
                const Vec4 rotation = Quat_Normalize(Quat_FromMatrix(entity->transform));
                EntityBodyHuman_PlaceCapsuleAt(physics, dt, entity->position, rotation);
                Entity_UpdateTransform(entity);
            }
            else
            {
                Vec4 rotation;
                const Vec4 position = own->wantedPosition;
                EntityBodyHuman_GetWantedRotation(body, &rotation);
                EntityBodyHuman_PlaceCapsuleAt(physics, dt, position, rotation);
                PlaceAt(entity, position);
            }
        }
    }
    body->slideTime = Flag(body, kActorBodyFlagIsSliding) ? own->frameTime + body->slideTime : 0.0f;
}

// 0x8222CAE0
void EntityBodyHuman_GetWantedRotation(const ActorBody* body, Vec4* out)
{
    float angles[3];
    Entity_GetWantedAngles(body->entity, angles);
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
void EntityBodyCamera_EndStep(Object* object, Entity* entity, GameWorld* world)
{
    float angles[3];
    Entity_GetWantedAngles(static_cast<const ActorBody*>(object)->entity, angles);
    Entity_SetAngles(entity, angles, 0);
    banjoactorBody_EndStep(object, entity, world);
}

// 0x82436E28
int32_t EntityBodyCamera_Move(Object* object, Entity* entity, GameWorld*)
{
    const Vec4 position = static_cast<const ActorBody*>(object)->entity->wantedPosition;
    PlaceAt(entity, position);
    return 1;
}
