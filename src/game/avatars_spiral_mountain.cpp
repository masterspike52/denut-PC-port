#include "game/avatars_spiral_mountain.h"

#include "game/actuator.h"
#include "game/asset_handlers.h"
#include "game/avatars_nutty_acres_util.h"
#include "game/entity_strategy.h"
#include "game/props.h"
#include "game/vortex_action.h"
#include "game/worlds.h"

using namespace nutty_acres;

namespace
{
constexpr int32_t kCalloutSpinning = 194;
constexpr uint32_t kBoxFilterInfo = 2;

EntityAvatarSpiralMountainDumpster* AsDumpster(Entity* entity)
{
    return static_cast<EntityAvatarSpiralMountainDumpster*>(entity);
}

EntityAvatarSpiralMountainHoneyComb* AsHoneyComb(Entity* entity)
{
    return static_cast<EntityAvatarSpiralMountainHoneyComb*>(entity);
}

void StopSpinning(EntityAvatarSpiralMountainHoneyComb* self)
{
    if (self->vortex)
    {
        WorldPhysics_RemoveAction(&self->world->physics, self->vortex);
        HavokReferencedObject_RemoveReference(self->vortex);
        self->vortex = nullptr;
    }
    self->isSpinning = 0;
}
} // namespace

// 0x8242B770
void EntityAvatarSpiralMountainDumpster_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityAvatarSpiralMountainDumpster);
    sizes->paramsSize = sizeof(EntityAvatarSpiralMountainDumpsterParams);
}

// 0x8226E288
const ObjectClass* EntityAvatarSpiralMountainDumpster_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarSpiralMountainDumpster_GetSize;
        table.init = EntityAvatarSpiralMountainDumpster_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarSpiralMountainDumpster_HandleMessage;
        table.step = avatar_Step;
        table.stepAfterPhysics = EntityAvatarSpiralMountainDumpster_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x8242B788
int32_t EntityAvatarSpiralMountainDumpster_Init(Object* object, const ObjCreateParams* createParams)
{
    const auto* const params = static_cast<const EntityAvatarSpiralMountainDumpsterParams*>(createParams);
    auto* const self = AsDumpster(AsEntity(object));
    self->boxSize = Vec4{params->boxSize[0], params->boxSize[1], params->boxSize[2], 0.0f};
    self->maxSpeed = params->maxSpeed;
    self->wantedType = ObjType_FindByName(params->wantedTypeName);
    self->hasObject = 0;
    return 1;
}

// 0x8242B808
void EntityAvatarSpiralMountainDumpster_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    auto* const self = AsDumpster(entity);
    self->hasObject = 0;
    if (self->box.isSetUp)
    {
        EntityPhantom_Update(&self->box, nullptr, nullptr);
        Entity* const* const end = InlineArray_End<Entity*>(self->box.entities);
        for (Entity* const* it = InlineArray_Begin<Entity*>(self->box.entities); it < end; ++it)
        {
            if ((*it)->tag == self->wantedType && Vec4_Length3((*it)->velocity) < self->maxSpeed)
                self->hasObject = 1;
        }
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x8242B930
void EntityAvatarSpiralMountainDumpster_HandleMessage(Object* object, void* message)
{
    auto* const self = AsDumpster(AsEntity(object));
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsert:
        EntityPhantom_SetUpBox(&self->box, self, self->boxSize.x, self->boxSize.y, self->boxSize.z, nullptr, nullptr, 0,
                             kBoxFilterInfo);
        EntityPhantom_AddToWorld(&self->box);
        break;
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        EntityPhantom_DropEntity(&self->box, removed);
        if (removed == object)
            EntityPhantom_TearDown(&self->box);
        break;
    }
    case kObjMsgObjectGetInteractState:
        static_cast<WorldMessageInteractState*>(message)->state = !self->hasObject;
        return;
    case kMsgBanjoChallengeFullyInitialised:
    case kMsgBanjoChallengeNotifyFinish:
        self->hasObject = 0;
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x8242BA08
void EntityAvatarSpiralMountainHoneyComb_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityAvatarSpiralMountainHoneyComb);
    sizes->paramsSize = sizeof(EntityAvatarSpiralMountainHoneyCombParams);
}

// 0x8242BA20
const ObjectClass* EntityAvatarSpiralMountainHoneyComb_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarSpiralMountainHoneyComb_GetSize;
        table.init = EntityAvatarSpiralMountainHoneyComb_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarSpiralMountainHoneyComb_HandleMessage;
        table.step = EntityAvatarSpiralMountainHoneyComb_Step;
        table.stepAfterPhysics = EntityAvatarSpiralMountainHoneyComb_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x8242BAB0
int32_t EntityAvatarSpiralMountainHoneyComb_Init(Object* object, const ObjCreateParams* createParams)
{
    const auto* const params = static_cast<const EntityAvatarSpiralMountainHoneyCombParams*>(createParams);
    auto* const self = AsHoneyComb(AsEntity(object));
    self->spinSpeed = params->spinSpeed;
    self->isSpinning = 1;
    self->startPosition = self->position;
    return 1;
}

// 0x8242BAE0
void EntityAvatarSpiralMountainHoneyComb_Step(Entity* entity, GameWorld* world)
{
    auto* const self = AsHoneyComb(entity);
    const Vec4 position = self->position;
    StartEffectsOnce(entity, kCalloutSpinning, &self->effects);
    CalloutEffects_MoveTo(entity, &self->effects, &position);
    if (self->isSpinning && self->collisionInfo.contacts.count)
        self->wasTouched = 1;
    props_Step(entity, world);
}

// 0x8242BB90. While it spins, a torque keeps it turning about y at its speed.
void EntityAvatarSpiralMountainHoneyComb_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    auto* const self = AsHoneyComb(entity);
    if (self->wasTouched)
        StopSpinning(self);
    if (self->isSpinning)
    {
        void* const body = self->rigidBody;
        const float speed = HavokRigidBody_AngularVelocity(body).y;
        if (speed < self->spinSpeed)
        {
            Matrix44 inertia;
            HavokMotion_GetInertiaLocal(HavokEntity_Motion(body), &inertia);
            const float dt = self->frameTime;
            const Vec4 torque = {0.0f, (self->spinSpeed - speed) * inertia.r[1].y / dt, 0.0f, 0.0f};
            HavokRigidBody_ApplyTorque(body, dt, &torque);
        }
    }
    avatar_StepAfterPhysics(entity, world);
    props_ApplyDrag(entity);
    props_UpdateBody(entity);
}

// 0x8242BCD0. It stops for any avatar that is removed, not only itself.
void EntityAvatarSpiralMountainHoneyComb_HandleMessage(Object* object, void* message)
{
    auto* const self = AsHoneyComb(AsEntity(object));
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgSceneAvatarRemoved)
    {
        StopSpinning(self);
    }
    else if (type == kObjMsgSceneBegin && !self->vortex)
    {
        void* const body = self->rigidBody;
        self->vortex = BasketballHoopAction_New();
        hkpArrayAction_AddEntity(self->vortex, body);
        AddAction(&self->world->physics, self->vortex);
        hkpRigidBody_SetDeactivatorType(body, 1);
        hkpEntity_Activate(body);
    }
    props_HandleMessage(object, message);
}
