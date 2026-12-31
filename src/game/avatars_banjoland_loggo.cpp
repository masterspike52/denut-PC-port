#include <cstdint>

#include "core/inline_array.h"
#include "game/avatar_effects.h"
#include "game/avatars_banjoland.h"
#include "game/avatars_banjoland_util.h"
#include "game/entity_phantom.h"

using namespace banjoland;

namespace
{
constexpr int32_t kStateOpen = 0;
constexpr int32_t kStateClosed = 1;
constexpr int32_t kStateOpening = 2;
constexpr int32_t kStateClosing = 3;

constexpr const char* kDoors[6] = {"|loggoDoor01", "|loggoDoor02", "|loggoDoor03",
                                   "|loggoDoor04", "|loggoDoor05", "|loggoDoor06"};

EntityAvatarBanjolandLoggoState& Loggo(Entity* entity)
{
    return entity->banjolandLoggo;
}

// Whether what's in the cylinder is of its type and nothing else is; false while it's empty.
bool OnlyItsType(const EntityAvatarBanjolandLoggoState& own)
{
    bool match = false;
    bool other = false;
    Entity* const* const end = InlineArray_End<Entity*>(own.reachPhantom.entities);
    for (Entity* const* entry = InlineArray_Begin<Entity*>(own.reachPhantom.entities); entry < end; ++entry)
    {
        if ((*entry)->tag == own.openForType)
            match = true;
        else
            other = true;
        if (match && other)
            break;
    }
    return match && !other;
}
} // namespace

// 0x823F45E0
void EntityAvatarBanjolandLoggo_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarBanjolandLoggoParams);
}

// 0x823F45F8
const ObjectClass* EntityAvatarBanjolandLoggo_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarBanjolandLoggo_GetSize;
        table.init = EntityAvatarBanjolandLoggo_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarBanjolandLoggo_HandleMessage;
        table.step = avatar_Step;
        table.stepAfterPhysics = EntityAvatarBanjolandLoggo_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x823F4688
int32_t EntityAvatarBanjolandLoggo_Init(Object* object, const ObjCreateParams* createParams)
{
    EntityAvatarBanjolandLoggoState& own = Loggo(AsEntity(object));
    const auto* const params = static_cast<const EntityAvatarBanjolandLoggoParams*>(createParams);
    own.reachLength = params->reachLength;
    own.reachRadius = params->reachRadius;
    own.openForType = ObjType_FindByName(params->openForTypeName);
    own.state = kStateClosed;
    own.doorTime = params->doorTime;
    own.doorSpeed = params->doorSpeed;
    return 1;
}

// 0x823F46F8. A door that turns back half way takes as long as it had been moving.
void EntityAvatarBanjolandLoggo_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    EntityAvatarBanjolandLoggoState& own = Loggo(entity);
    EntityPhantom_Update(&own.reachPhantom, nullptr, nullptr);
    const bool open = OnlyItsType(own);
    own.doorTimeLeft = own.doorTimeLeft > 0.0f ? own.doorTimeLeft - entity->frameTime : 0.0f;
    switch (own.state)
    {
    case kStateOpen:
        if (!open)
        {
            own.doorTimeLeft = own.doorTime;
            own.state = kStateClosing;
        }
        break;
    case kStateClosed:
        if (open)
        {
            own.doorTimeLeft = own.doorTime;
            own.state = kStateOpening;
        }
        break;
    case kStateOpening:
        if (!open)
        {
            own.doorTimeLeft = own.doorTime - own.doorTimeLeft;
            own.state = kStateClosing;
        }
        else if (own.doorTimeLeft <= 0.0f)
        {
            own.state = kStateOpen;
            own.doorTimeLeft = 0.0f;
        }
        break;
    case kStateClosing:
        if (open)
        {
            own.doorTimeLeft = own.doorTime - own.doorTimeLeft;
            own.state = kStateOpening;
        }
        else if (own.doorTimeLeft <= 0.0f)
        {
            own.state = kStateClosed;
            own.doorTimeLeft = 0.0f;
        }
        break;
    default:
        break;
    }

    // Closing doors go toward the entity's middle, opening ones away from it.
    for (void* const body : own.doorBodies)
    {
        const Vec4 from = HavokEntity_Position(body);
        const Vec4 rotation = HavokRigidBody_Rotation(body);
        Vec4 inward = Subtract(entity->position, from);
        inward.y = 0.0f;
        inward = Vec3_Normalize(inward);
        const float way = own.doorSpeed * own.doorTimeLeft * (own.state == kStateOpening ? -1.0f : 1.0f);
        const Vec4 position = AddScaled(from, inward, way);
        hkpKeyFrameUtility_applyHardKeyFrame(&position, &rotation, InverseStep(own.doorTimeLeft), body);
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x823F4A28
void EntityAvatarBanjolandLoggo_HandleMessage(Object* object, void* message)
{
    avatar_HandleMessage(object, message);
    Entity* const entity = AsEntity(object);
    EntityAvatarBanjolandLoggoState& own = Loggo(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsert:
        EntityPhantom_SetUpCylinder(&own.reachPhantom, entity, own.reachLength, own.reachRadius, nullptr, nullptr, 0, 2);
        EntityPhantom_AddToWorld(&own.reachPhantom);
        break;
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        EntityPhantom_DropEntity(&own.reachPhantom, removed);
        if (removed == entity)
            EntityPhantom_TearDown(&own.reachPhantom);
        break;
    }
    case kObjMsgSceneBegin:
        for (int32_t i = 0; i < 6; ++i)
        {
            HavokRigidBody* const body = avatar_FindPhysicsPartsByName(entity, kDoors[i], nullptr)->body;
            own.doorBodies[i] = body;
            hkpRigidBody_SetMotionType(body, 6, 1, 0);
            HavokEntity_SetFilterInfoWord(body, 3);
        }
        break;
    default:
        break;
    }
}
