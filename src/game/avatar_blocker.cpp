#include "game/avatar_blocker.h"

#include "core/memory.h"
#include "game/avatars_misc_util.h"
#include "game/entity.h"
#include "game/worlds.h"
#include "libraries/havok.h"

using namespace avatars_misc;

namespace
{
EntityAvatarBlockerState& Fields(Entity* entity)
{
    return entity->blocker;
}

const HavokCdBody* Root(const HavokCdBody* body)
{
    while (const HavokCdBody* const parent = HavokCdBody_Parent(body))
        body = parent;
    return body;
}

// hkpMotion::MOTION_KEYFRAMED or MOTION_FIXED.
bool IsKeyframedOrFixed(const void* body)
{
    const uint8_t type = HavokEntity_MotionType(body);
    return type == 6 || type == 7;
}
} // namespace

void* EntityAvatarBlockerListener::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void EntityAvatarBlockerListener::operator delete(void* p)
{
    Mem_Free(p);
}

// 0x823F8918. Drops the contact with an object of the type, or with one that doesn't move by itself.
void EntityAvatarBlockerListener::contactPointAddedCallback(HavokContactPointAddedEvent* event)
{
    const HavokCdBody* const touching =
        event->callbackBody == HavokCollidable_Entity(Root(event->bodyA)) ? event->bodyB : event->bodyA;
    void* const other = HavokCollidable_Entity(Root(touching));
    if (!other)
        return;
    const auto* const owner = static_cast<const Entity*>(HavokEntity_UserData(other));
    if (owner && (owner->tag == objectType || IsKeyframedOrFixed(other)))
        event->isRejected = 1;
}

// 0x82238448
const ObjectClass* EntityAvatarBlocker_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarBlocker_GetSize;
        table.init = EntityAvatarBlocker_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarBlocker_HandleMessage;
        return table;
    }();
    return &objectClass;
}

// The Xbox shares this with the laser gate's.
void EntityAvatarBlocker_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarBlockerParams);
}

// 0x823F8A18
int32_t EntityAvatarBlocker_Init(Object* object, const ObjCreateParams* params)
{
    const auto& ownParams = *static_cast<const EntityAvatarBlockerParams*>(params);
    Fields(AsEntity(object)).passingType = ObjType_FindByName(ownParams.objectTypeName);
    return 1;
}

// 0x823F8A50
void EntityAvatarBlocker_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarBlockerState& own = Fields(entity);
    void* const body = entity->rigidBody;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneAvatarRemoved:
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object == entity && body)
        {
            hkpEntity_RemoveCollisionListener(body, static_cast<HavokCollisionListener*>(own.bodyListener));
            delete own.bodyListener;
            own.bodyListener = nullptr;
            HavokEntity_CompactCollisionListeners(body);
        }
        break;
    case kObjMsgSceneBegin:
        if (body) // the Xbox doesn't check
        {
            own.bodyListener = new EntityAvatarBlockerListener(own.passingType);
            hkpEntity_AddCollisionListener(body, static_cast<HavokCollisionListener*>(own.bodyListener));
            HavokEntity_CompactCollisionListeners(body);
        }
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}
