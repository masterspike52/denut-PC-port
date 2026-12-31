#include "game/avatar_blimp.h"

#include "core/math.h"
#include "game/asset_handlers.h"
#include "game/avatars_misc_util.h"
#include "game/body_actions.h"
#include "game/entity_math.h"
#include "game/level_elements.h"
#include "game/rope.h"
#include "game/rope_ends.h"
#include "game/script_conditions.h"
#include "game/worlds.h"

using namespace avatars_misc;

namespace
{
EntityAvatarBlimpState& Fields(Entity* entity)
{
    return entity->blimp;
}

void DropAction(EntityAvatarBlimpState& own)
{
    if (!own.liftAction)
        return;
    HavokReferencedObject_RemoveReference(own.liftAction);
    own.liftAction = nullptr;
}
} // namespace

// 0x823F8420
const ObjectClass* EntityAvatarBlimp_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarBlimp_GetSize;
        table.init = EntityAvatarBlimp_Init;
        table.destroy = EntityAvatarBlimp_Destroy;
        table.handleMessage = EntityAvatarBlimp_HandleMessage;
        table.stepAfterPhysics = EntityAvatarBlimp_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// The Xbox shares this with the ghost character's; its own entity is 2800 bytes.
void EntityAvatarBlimp_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarBlimpParams);
}

// 0x823F84B0. It starts its rope's length above where it was put.
int32_t EntityAvatarBlimp_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarBlimpState& own = Fields(entity);
    const auto& ownParams = *static_cast<const EntityAvatarBlimpParams*>(params);
    own.ropeLength = ownParams.ropeLength;
    own.ropeAttachPoint = Vec4_FromFloats(ownParams.ropeAttachPoint);
    Vec4 position = entity->position;
    position.y += own.ropeLength;
    if (Entity_GetParentKind(entity))
        position = Vec4_Through(position, entity->attachment->inverseParentFrame);
    entity->translation = position;
    entity->wantedPosition = position;
    entity->hasTransform = 0;
    Entity_UpdateTransform(entity);
    own.ropeParams = ownParams.ropeParams;
    own.liftAction = NewAction<BlimpAction>();
    return 1;
}

// 0x823F8618
void EntityAvatarBlimp_Destroy(Object* object)
{
    DropAction(Fields(AsEntity(object)));
}

// 0x823F8688
void EntityAvatarBlimp_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    EntityAvatarBlimpState& own = Fields(entity);
    if (!own.hasRope)
    {
        EntityAvatarBlimp_CreateRope(entity);
        own.hasRope = 1;
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x823F86E0. Sticky balls don't stick to it.
void EntityAvatarBlimp_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarBlimpState& own = Fields(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        if (removed == entity)
        {
            if (own.liftAction && HavokAction_World(own.liftAction))
                WorldPhysics_RemoveAction(&entity->world->physics, own.liftAction);
            DropAction(own);
            if (own.rope)
            {
                Entity_RemoveWithChildren(own.rope, 0);
                own.rope = nullptr;
            }
        }
        else if (removed == own.rope)
        {
            own.rope = nullptr;
        }
        break;
    }
    case kObjMsgSceneBegin:
        if (own.liftAction && entity->rigidBody)
        {
            hkpUnaryAction_SetEntity(own.liftAction, entity->rigidBody);
            AddAction(&entity->world->physics, own.liftAction);
        }
        break;
    case kObjMsgBanjoAvatarStickyBallCheckAttach:
        static_cast<WorldMessageStickyBallCheckAttach*>(message)->mayStick = 0;
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x823F8848. The rope's first body stays where the blimp was put.
void EntityAvatarBlimp_CreateRope(Entity* entity)
{
    constexpr Vec4 kDown = {0.0f, -1.0f, 0.0f, 0.0f};
    constexpr Vec4 kUnitX = {1.0f, 0.0f, 0.0f, 0.0f};
    constexpr float kRopePoint = 1.8f;
    if (!entity->rigidBody)
        return;
    EntityAvatarBlimpState& own = Fields(entity);
    Vec4 start = entity->position;
    start.y -= own.ropeLength;
    RopeAttachPoint end;
    RopeAttachPoint_Init(&end, entity, &own.ropeAttachPoint, &kDown, &kUnitX, kRopePoint);
    end.body = entity->rigidBody;
    own.rope = AsEntity(World_CreateRope(entity->world, &own.ropeParams, &start, &entity->position, own.ropeLength, false,
                                              nullptr, false, &end, 0, 1));
    if (own.rope) // the Xbox doesn't check
        static_cast<Rope*>(own.rope)->keyframesFirst = 1;
}
