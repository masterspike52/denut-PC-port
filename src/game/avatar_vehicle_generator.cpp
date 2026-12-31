#include "game/avatar_vehicle_generator.h"

#include <algorithm>
#include <cstring>

#include "core/caff.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/avatars_misc_util.h"
#include "game/entity_math.h"
#include "game/level_elements.h"
#include "game/scene_control_common.h"
#include "game/vehicle_spawn.h"

using namespace avatars_misc;

namespace
{
constexpr int32_t kMostVehicles = 32;

EntityAvatarVehicleGeneratorState& Fields(Entity* entity)
{
    return entity->vehicleGenerator;
}
} // namespace

// 0x8242EFE0
const ObjectClass* EntityAvatarVehicleGenerator_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarVehicleGenerator_GetSize;
        table.init = EntityAvatarVehicleGenerator_Init;
        table.destroy = EntityAvatarVehicleGenerator_Destroy;
        table.handleMessage = EntityAvatarVehicleGenerator_HandleMessage;
        table.step = EntityAvatarVehicleGenerator_Step;
        table.stepAfterPhysics = ObjectClass_DoNothing;
        return table;
    }();
    return &objectClass;
}

// 0x8242EFC8. The Xbox's own entity is 2976 bytes.
void EntityAvatarVehicleGenerator_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarVehicleGeneratorParams);
}

// 0x8242F070
int32_t EntityAvatarVehicleGenerator_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarVehicleGeneratorState& own = Fields(entity);
    const auto& ownParams = *static_cast<const EntityAvatarVehicleGeneratorParams*>(params);
    own.maxVehicles = std::min(ownParams.maxVehicles, kMostVehicles);
    own.spawnsObject = ownParams.spawnsObject != 0;
    own.vehicleAsset = ownParams.vehicleAsset;
    own.driverAsset = ownParams.driverAsset;
    own.driverStrategy = ownParams.driverStrategy;
    own.spawnInterval = ownParams.spawnInterval;
    own.timeToNext = ownParams.firstDelay;
    own.spawnSpeed = ownParams.spawnSpeed;
    std::memcpy(own.unkA8, ownParams.unk1E0, sizeof(own.unkA8));
    entity->keepsGridBox = 1;
    entity->gridEntry.skipsAutoUpdate = 1;
    return 1;
}

// 0x8242F108
void EntityAvatarVehicleGenerator_Destroy(Object* object)
{
    InlineArray_Free(&Fields(AsEntity(object)).places);
}

// 0x8242F110
void EntityAvatarVehicleGenerator_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarVehicleGeneratorState& own = Fields(entity);
    avatar_Step(entity, world);
    if (own.maxVehicles - own.vehicleCount <= 0)
        return;
    if (own.timeToNext != 0.0f)
        own.timeToNext = std::max(own.timeToNext - entity->frameTime, 0.0f);
    if (own.isDisabled || own.timeToNext != 0.0f)
        return;

    const auto index = static_cast<int32_t>(scene_control::Random() * static_cast<float>(own.places.count));
    const auto& place = InlineArray_Begin<EntityAvatarVehicleGeneratorState::Place>(own.places)[index];
    Object* driver = nullptr;
    if (own.driverAsset)
    {
        driver = World_SpawnObjectFromAssetUnscaled(world, &place.position, place.angles, &own.driverAsset, nullptr,
                                                    own.driverStrategy ? &own.driverStrategy : nullptr, 0, 0, 0);
        if (!driver)
            return;
    }
    const Vec4 rotation = Quat_Normalize(Quat_FromEuler(place.angles));
    Entity* vehicle;
    if (own.spawnsObject)
    {
        vehicle = AsEntity(World_CreateObjectWithRotation(world, &own.vehicleAsset, &place.position, &rotation));
    }
    else
    {
        BlueprintAssetSpawner spawn(world, &own.vehicleAsset, &place.position, &rotation);
        spawn.isRaised = 1;
        if (driver)
            spawn.driver = static_cast<int32_t>(Caff_Address(driver)); // the spawner keeps it as a 32-bit address
        spawn.gameRef = static_cast<int32_t>(entity->gameRef);
        spawn.staysAfterGame = 0;
        vehicle = BlueprintSpawner_Spawn(&spawn);
        if (vehicle)
            vehicle->spawnBlueprintId = spawn.blueprintId;
    }
    own.vehicles[own.vehicleCount++] = vehicle;
    own.timeToNext = own.spawnInterval;
}

// 0x8242F778
void EntityAvatarVehicleGenerator_HandleMessage(Object* object, void* message)
{
    constexpr uint32_t kFirstPlaces = 8;
    constexpr Vec4 kZero = {0.0f, 0.0f, 0.0f, 0.0f};
    Entity* const entity = AsEntity(object);
    EntityAvatarVehicleGeneratorState& own = Fields(entity);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgAvatarSceneInsert)
    {
        avatar_HandleMessage(object, message);
        if (!entity->elementId)
            return;
        const LevelElementLists* const elements = entity->world->elementLists;
        InlineArray_Init(&own.places, sizeof(EntityAvatarVehicleGeneratorState::Place), kFirstPlaces, 0);
        for (const LevelElement* element = LevelElements_FindById(elements, entity->elementId); element;
             element = LevelElements_FindById(elements, element->linkedElementId))
        {
            auto* const place = static_cast<EntityAvatarVehicleGeneratorState::Place*>(InlineArray_Push(&own.places));
            place->position = Vec4_FromFloats(element->position);
            place->angles[0] = element->anglesAndScale[0];
            place->angles[1] = element->anglesAndScale[1];
            place->angles[2] = element->anglesAndScale[2];
        }
        return;
    }
    if (type == kObjMsgSceneAvatarInserted)
    {
        void* const inserted = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        for (Entity* const vehicle : own.vehicles)
        {
            if (own.spawnSpeed == 0.0f)
                break;
            if (vehicle != inserted || !vehicle->rigidBody)
                continue;
            float angles[3];
            Entity_GetWorldAngles(vehicle, angles);
            HavokRigidBody_SetVelocities(vehicle->rigidBody, Vector3_MoveAlongAngles(kZero, angles[0], angles[1], own.spawnSpeed),
                                 kZero);
        }
    }
    else if (type == kObjMsgSceneAvatarRemoved)
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        for (int32_t i = 0; i < own.vehicleCount; ++i)
        {
            if (own.vehicles[i] == removed)
            {
                own.vehicles[i] = own.vehicles[--own.vehicleCount];
                break;
            }
        }
    }
    avatar_HandleMessage(object, message);
}
