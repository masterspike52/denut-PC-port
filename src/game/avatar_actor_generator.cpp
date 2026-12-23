#include "game/avatar_actor_generator.h"

#include "core/inline_array.h"
#include "game/achievements.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_showdown_town.h"
#include "game/entity.h"
#include "game/level_elements.h"
#include "game/objects.h"

using namespace avatars_misc;

namespace
{
constexpr uint32_t kMostActors = 32;
}

// 0x822EE178
const ObjectClass* EntityAvatarActorGenerator_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarActorGenerator_GetSize;
        table.init = EntityAvatarActorGenerator_Init;
        table.destroy = EntityAvatarActorGenerator_Destroy;
        table.handleMessage = EntityAvatarShowDownTownPoliceSpawner_GetClass_callback_helper;
        table.step = EntityAvatarShowDownTownPoliceSpawner_GetClass_callback_helper_8223B590;
        table.stepAfterPhysics = j_Vehicle_IntegrateState_helper;
        return table;
    }();
    return &objectClass;
}

// 0x822EE160. The Xbox's own entity is 3216 bytes.
void EntityAvatarActorGenerator_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarActorGeneratorParams);
}

// 0x822EE208
int32_t EntityAvatarActorGenerator_Init(Object* object, const ObjCreateParams* createParams)
{
    const auto* const params = static_cast<const EntityAvatarActorGeneratorParams*>(createParams);
    Entity* const entity = AsEntity(object);
    Entity_AC0ActorGenerator& own = entity->actorGenerator;
    own.maxActors = params->maxActors;
    own.replacesGone = params->replacesGone;
    own.unk08 = params->unk1C8;
    own.actorAsset = params->actorAsset;
    own.actorExtraAsset = params->actorExtraAsset;
    own.picksFromList = params->picksFromList;
    own.actorListAsset = params->actorListAsset;
    const int32_t action = String_CompareNoCase_wrapper(params->droneActionName);
    own.droneAction = action == -1 ? 0 : static_cast<uint16_t>(action);
    own.appearance = params->appearance;
    own.spawnInterval = params->spawnInterval;
    own.spawnIntervalVariation = params->spawnIntervalVariation;
    own.timeToNext = params->firstDelay;
    own.pushVariation = params->pushVariation;
    own.push = Vec4_FromFloats(params->push);
    own.maxPushTurn = params->maxPushTurn;
    own.waitsForObject = params->waitsForObject;
    own.awaitedType = ObjType_FindByName(params->awaitedTypeName);
    own.awaitedDistance = params->awaitedDistance;
    own.awaitsOnlyFirst = params->awaitsOnlyFirst;
    own.hasMadeActor = 0;
    own.stepsSinceLook = 0;
    own.awaitedShape = nullptr;
    own.waitsForCounter = params->waitsForCounter;
    own.counter = WorldChallenges_FindGameCounter(params->counterName);
    own.counterTarget = static_cast<float>(params->counterTarget);
    own.blockerHeight = params->blockerHeight;
    own.blockerRadius = params->blockerRadius;
    own.minBlockerInterval = params->minBlockerInterval;
    own.maxBlockerInterval = params->maxBlockerInterval;
    if (static_cast<int32_t>(own.maxActors) > static_cast<int32_t>(kMostActors))
        own.maxActors = kMostActors;
    entity->keepsGridBox = 1;
    entity->gridEntry.skipsAutoUpdate = 1;
    InlineArray_Init(&own.actorsOut, sizeof(Entity*), kMostActors, 0);
    own.madeCount = 0;
    return 1;
}

// 0x822EE3A0
void EntityAvatarActorGenerator_Destroy(Object* object)
{
    InlineArray_Free(&AsEntity(object)->actorGenerator.actorsOut);
}
