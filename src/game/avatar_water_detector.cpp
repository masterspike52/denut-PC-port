#include "game/avatar_water_detector.h"

#include "game/avatar_callouts.h"
#include "game/avatars_misc_util.h"
#include "game/entity_math.h"

using namespace avatars_misc;

namespace
{
constexpr int32_t kCalloutWet = 263;

EntityAvatarWaterDetectorState& Fields(Entity* entity)
{
    return entity->waterDetector;
}
} // namespace

// 0x8242F948
const ObjectClass* EntityAvatarWaterDetector_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarWaterDetector_GetSize;
        table.init = EntityAvatarWaterDetector_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarWaterDetector_HandleMessage;
        table.step = EntityAvatarWaterDetector_Step;
        return table;
    }();
    return &objectClass;
}

// 0x8242F930. The Xbox's own entity is 2784 bytes.
void EntityAvatarWaterDetector_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarWaterDetectorParams);
}

// 0x8242F9D8
int32_t EntityAvatarWaterDetector_Init(Object* object, const ObjCreateParams* params)
{
    EntityAvatarWaterDetectorState& own = Fields(AsEntity(object));
    const auto& detector = *static_cast<const EntityAvatarWaterDetectorParams*>(params);
    own.unk00 = 0.01f;
    own.hasBeenInWater = 0;
    own.hasSetCurrent = 0;
    own.currentTime = detector.currentTime;
    own.currentRadius = detector.currentRadius;
    own.currentStrength = detector.currentStrength;
    return 1;
}

// 0x8242FA18
void EntityAvatarWaterDetector_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarWaterDetectorState& own = Fields(entity);
    LevelWater* const water = world->water;
    Vec4 point = entity->position;
    point.y -= Size(entity);
    float height = 0.0f;
    if (water)
        LevelWater_GetHeight(water, &point.x, &height, nullptr, 0);
    if (entity->isProbeInWater && !own.hasBeenInWater)
    {
        own.hasBeenInWater = 1;
        if (!own.hasSetCurrent)
        {
            if (LevelWaterBody* const body = water->bodyCount > 0 ? water->bodies[0] : nullptr)
            {
                body->hasCurrent = 1;
                body->currentX = point.x;
                body->currentZ = point.z;
                body->currentStrength = own.currentStrength;
                body->currentRadius = own.currentRadius;
                body->currentDuration = own.currentTime;
                body->currentTime = 0.0f;
            }
            Entity_RunCallouts(entity, kCalloutWet, nullptr);
            own.hasSetCurrent = 1;
        }
    }
    avatar_Step(entity, world);
}

// 0x8242FB30
void EntityAvatarWaterDetector_HandleMessage(Object* object, void* message)
{
    if (static_cast<const WorldMessage*>(message)->type == kObjMsgObjectGetInteractState)
    {
        static_cast<WorldMessageInteractState*>(message)->state = Fields(AsEntity(object)).hasBeenInWater == 0;
        return;
    }
    avatar_HandleMessage(object, message);
}
