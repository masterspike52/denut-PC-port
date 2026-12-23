#include "game/avatar_pit_stop.h"

#include "game/avatars_misc_util.h"
#include "game/challenges.h"
#include "game/entity_math.h"
#include "game/model_instance.h"
#include "game/session.h"
#include "game/worlds.h"

using namespace avatars_misc;

namespace
{
constexpr int32_t kPlayerSlots = 2;

Challenges*& Garage(Entity* entity)
{
    return entity->pitStop.garage;
}
} // namespace

// 0x8240CDD0
const ObjectClass* EntityAvatarPitStop_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarPitStop_GetSize;
        table.init = EntityAvatarPitStop_Init;
        table.destroy = EntityAvatarPitStop_Destroy;
        table.handleMessage = EntityAvatarPitStop_HandleMessage;
        table.step = EntityAvatarPitStop_Slot5;
        table.stepAfterPhysics = EntityAvatarPitStop_Slot6;
        return table;
    }();
    return &objectClass;
}

// 0x8240CDB8. The Xbox's own entity is 2768 bytes.
void EntityAvatarPitStop_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarPitStopParams);
}

// 0x8240CE60
int32_t EntityAvatarPitStop_Init(Object* object, const ObjCreateParams* params)
{
    constexpr uint32_t kGraphWorldAmbient = 0x80000000;
    constexpr uint32_t kGraphFlag8000000 = 0x08000000;
    Entity* const entity = AsEntity(object);
    const auto& own1C0 = *static_cast<const EntityAvatarPitStopParams*>(params);
    entity->gridEntry.skipsAutoUpdate = 1;
    Garage(entity) = EntityAvatarPitStop_CreateGarage(&own1C0.garageParams, &own1C0.editorParams, entity);
    if (ModelInstance* const model = Model(entity))
    {
        model->renderGraph->flags |= kGraphWorldAmbient;
        model->renderGraph->flags &= ~kGraphFlag8000000;
        ModelAttachments_Reset(model, &entity->transform, false, 0);
        Common_util_822E7848(model, &entity->transform);
        Common_util_822E7910(model);
    }
    return 1;
}

// 0x8240CF18
void EntityAvatarPitStop_Destroy(Object* object)
{
    Challenges*& garage = Garage(AsEntity(object));
    if (garage)
        EntityAvatarPitStop_DestroyGarage(garage);
    garage = nullptr;
}

// 0x8240CF58
void EntityAvatarPitStop_Slot5(Entity* entity, GameWorld* world)
{
    if (Garage(entity))
        UsesStr_blueprintsdisplay_newconfirm(Garage(entity), world);
    avatar_Slot5(entity, world);
}

// 0x8240CFA8
void EntityAvatarPitStop_Slot6(Entity* entity, GameWorld* world)
{
    if (Garage(entity))
        EntityAvatarPitStop_GetClass_callback_helper(Garage(entity), world);
    avatar_Slot6(entity, world);
}

// 0x8240CFF8. While the level runs, the garage is the level's too, and the pit stop is out of both players' view.
void EntityAvatarPitStop_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    Challenges* const garage = Garage(entity);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgSceneBegin)
    {
        GameWorld* const world = entity->world;
        if (!world->level->challenges)
            world->level->challenges = garage;
        garage->world = world;
        for (int32_t slot = 0; slot < kPlayerSlots; ++slot)
            EntityAvatarPitStop_util(garage->pitStop, slot, 1);
    }
    else if (type == kObjMsgSceneEnd)
    {
        if (entity->world->level->challenges == garage)
            entity->world->level->challenges = nullptr;
    }
    if (garage)
    {
        for (int32_t slot = 0; slot < kPlayerSlots; ++slot)
        {
            if (Profile* const player = Session_GetLocalPlayerInSlot(slot, false))
                EntityAvatarPitStop_HandleGarageMessage(garage, message, player);
        }
    }
    avatar_HandleMessage(object, message);
}
