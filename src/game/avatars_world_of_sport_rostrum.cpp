#include <cmath>
#include <cstdint>

#include "core/inline_array.h"
#include "core/math.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_world_of_sport.h"
#include "game/entity_math.h"
#include "game/entity_phantom.h"
#include "game/entity_strategy.h"
#include "game/hud_indicators.h"
#include "game/rope_ends.h"
#include "game/session.h"
#include "game/vehicle_core.h"

using namespace avatars_misc;

namespace
{
constexpr int32_t kPlaceCount = 3;

Entity_AC0WorldOfSportRostrum& Rostrum(Entity* entity)
{
    return entity->worldOfSportRostrum;
}

void DropIndicators(Entity* entity)
{
    Entity_AC0WorldOfSportRostrum& own = Rostrum(entity);
    if (!own.indicators)
        return;
    HudIndicators_DestroySet(&entity->world->level->indicators, own.indicators);
    own.indicators = nullptr;
}

// Picks the first three of the type in the world for the places.
void PickStanders(Entity* entity)
{
    Entity_AC0WorldOfSportRostrum& own = Rostrum(entity);
    for (Entity*& stander : own.standers)
        stander = nullptr;
    const InlineArray& objects = entity->world->objects;
    int32_t count = 0;
    for (auto* entry = InlineArray_Begin<WorldObjectEntry>(objects);
         entry < InlineArray_End<WorldObjectEntry>(objects) && count < kPlaceCount; ++entry)
    {
        if (entry->type == own.standerType)
            own.standers[count++] = reinterpret_cast<Entity*>(entry->object);
    }
}
} // namespace

// 0x82435B68
void EntityAvatarWorldOfSportRostrum_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarWorldOfSportRostrumParams);
}

// 0x82435B80
const ObjectClass* EntityAvatarWorldOfSportRostrum_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarWorldOfSportRostrum_GetSize;
        table.init = EntityAvatarWorldOfSportRostrum_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarWorldOfSportRostrum_HandleMessage;
        table.stepAfterPhysics = EntityAvatarWorldOfSportRostrum_Slot6;
        return table;
    }();
    return &objectClass;
}

// 0x82435C10
int32_t EntityAvatarWorldOfSportRostrum_Init(Object* object, const ObjCreateParams* createParams)
{
    Entity_AC0WorldOfSportRostrum& own = Rostrum(AsEntity(object));
    const auto* const params = static_cast<const EntityAvatarWorldOfSportRostrumParams*>(createParams);
    own.boxSize = Vec4_FromFloats(params->boxSize);
    own.placeHeight = params->placeHeight;
    own.placeRange = params->placeRange;
    own.placeHeightRange = params->placeHeightRange;
    own.maxStandSpeed = params->maxStandSpeed;
    own.placedCount = 0;
    own.standerType = ObjType_FindByName(params->standerTypeName);
    return 1;
}

// 0x82435CA0
void EntityAvatarWorldOfSportRostrum_Slot6(Entity* entity, GameWorld* world)
{
    constexpr int32_t kIndicatorPlace = 37;
    constexpr int32_t kIndicatorStander = 198;
    constexpr float kIndicatorHeight = 4.0f;
    Entity_AC0WorldOfSportRostrum& own = Rostrum(entity);
    bool found[kPlaceCount] = {};
    if (own.standersPhantom.isSetUp)
    {
        own.placedCount = 0;
        for (int32_t& taken : own.arePlacesTaken)
            taken = 0;
        Common_util_821F4F80(&own.standersPhantom, nullptr, nullptr);
        for (Entity** it = InlineArray_Begin<Entity*>(own.standersPhantom.entities);
             it < InlineArray_End<Entity*>(own.standersPhantom.entities); ++it)
        {
            Entity* const other = *it;
            if (other->tag != own.standerType ||
                !EntityAvatarWorldOfSportRostrum_GetClass_callback_helper(entity, other))
                continue;
            ++own.placedCount;
            for (int32_t i = 0; i < kPlaceCount; ++i)
            {
                if (own.standers[i] == other)
                    found[i] = true;
            }
        }
    }

    for (int32_t i = 0; i < kPlaceCount; ++i)
    {
        const int32_t vacant = own.arePlacesTaken[i] == 0;
        if (own.indicators && own.havePlaceIndicators[i] != vacant)
        {
            Vec4 position = Vec4_Through(own.placeOffsets[i], entity->transform);
            position.y += kIndicatorHeight;
            if (vacant)
                HudIndicators_AddForLocalPlayers(entity, own.indicators, kIndicatorPlace, &position);
            else
                HudIndicators_RemoveForLocalPlayers(entity, own.indicators, &position);
            own.havePlaceIndicators[i] = vacant;
        }
        const int32_t missing = !found[i];
        if (own.standers[i] && own.indicators && own.haveStanderIndicators[i] != missing)
        {
            if (missing)
                HudIndicators_AddForLocalPlayers(own.standers[i], own.indicators, kIndicatorStander, nullptr);
            else
                HudIndicators_RemoveForLocalPlayers(own.standers[i], own.indicators, nullptr);
            own.haveStanderIndicators[i] = missing;
        }
    }
    avatar_Slot6(entity, world);
}

// 0x82435EF8
void EntityAvatarWorldOfSportRostrum_HandleMessage(Object* object, void* message)
{
    constexpr uint8_t kChallengeKind = 3;
    constexpr uint32_t kPlaceNodes[kPlaceCount] = {0x25, 0x26, 0x27};
    Entity* const entity = AsEntity(object);
    Entity_AC0WorldOfSportRostrum& own = Rostrum(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsert:
        Common_util_823A7450(&own.standersPhantom, entity, own.boxSize.x, own.boxSize.y, own.boxSize.z, nullptr, nullptr, 0, 2);
        Common_util_823A7500(&own.standersPhantom);
        break;
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        Common_util_823A7620(&own.standersPhantom, removed);
        for (Entity*& stander : own.standers)
        {
            if (stander == removed)
                stander = nullptr;
        }
        if (removed != entity)
            break;
        if (own.standersPhantom.isSetUp)
            Common_util_823A75A0(&own.standersPhantom);
        DropIndicators(entity);
        break;
    }
    case kObjMsgSceneBegin:
        for (int32_t i = 0; i < kPlaceCount; ++i)
        {
            EntityAvatarWorldOfSportRostrum_util_823A8CD8(EntityAvatarWorldOfSportRostrum_util(entity, kPlaceNodes[i]),
                                                          entity, &own.placeOffsets[i]);
        }
        break;
    case kObjMsgObjectGetInteractState:
    {
        auto* const state = static_cast<WorldMessageInteractState*>(message);
        state->state = own.placedCount != kPlaceCount;
        state->points = own.placedCount;
        return;
    }
    case kObjMsgBanjoAvatarStickyBallCheckAttach:
        static_cast<WorldMessageStickyBallCheckAttach*>(message)->mayStick = 0;
        break;
    case kMsgBanjoChallengeFullyInitialised:
    {
        int32_t index = 0;
        uint8_t kind = 0;
        Common_util_824A2270(&entity->world->assetId, &index, &kind);
        if (kind != kChallengeKind)
            break;
        own.placedCount = 0;
        if (InChallenge(entity))
        {
            PickStanders(entity);
            own.indicators = HudIndicators_CreateSet(&entity->world->level->indicators, 0);
        }
        break;
    }
    case kMsgBanjoChallengeNotifyFinish:
        own.placedCount = 0;
        DropIndicators(entity);
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x82436180
int32_t EntityAvatarWorldOfSportRostrum_GetClass_callback_helper(Entity* entity, const Entity* other)
{
    Entity_AC0WorldOfSportRostrum& own = Rostrum(entity);
    if (Vec4_Length3(other->velocity) >= own.maxStandSpeed)
        return 0;
    const float reach = own.placeRange;
    for (int32_t i = 0; i < kPlaceCount; ++i)
    {
        const Vec4 place = Vec4_Through(own.placeOffsets[i], entity->transform);
        const float x = other->position.x - place.x;
        const float z = other->position.z - place.z;
        if (x >= -reach && x <= reach && z >= -reach && z <= reach &&
            std::fabs(place.y - other->position.y + own.placeHeight) < own.placeHeightRange && !own.arePlacesTaken[i])
        {
            own.arePlacesTaken[i] = 1;
            return 1;
        }
    }
    return 0;
}

// 0x823A8C58
const EntityAudioPoint10* EntityAvatarWorldOfSportRostrum_util(const Entity* entity, uint32_t id)
{
    return avatar_FindModelNodeById(entity, static_cast<uint16_t>(id));
}

// 0x823A8CD8
int32_t EntityAvatarWorldOfSportRostrum_util_823A8CD8(const EntityAudioPoint10* node, const Entity* entity, Vec4* out)
{
    Common_util_821EE470(node, &g_identityMatrix, vehicle_core::BoneSlot(entity), out);
    return 1;
}

// 0x8253CF90
void HudIndicators_RemoveForLocalPlayers(Entity* entity, HudIndicatorSet* set, const Vec4* position)
{
    constexpr uint32_t kLocalPlayers = 2;
    for (uint32_t slot = 0; slot < kLocalPlayers; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (!player)
            continue;
        HudIndicators_Remove(set ? set : entity->world->level->indicators.levelSet, player,
                             position ? nullptr : reinterpret_cast<Object*>(entity), position);
    }
}
