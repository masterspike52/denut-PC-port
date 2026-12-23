#include "game/avatar_component_crate.h"

#include <iterator>

#include "core/inline_array.h"
#include "core/math.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_showdown_town.h"
#include "game/game_callback3.h"
#include "game/garage_block_sets.h"
#include "game/info_point_display.h"
#include "game/level_script.h"
#include "game/model_instance.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"
#include "game/worlds.h"

using namespace avatars_misc;

namespace
{
constexpr uint32_t kFirstFlag = 1462;

// The number the hologram shows for each flag from kFirstFlag on (byte_82102E0C).
constexpr uint8_t kNumbers[] = {2,  6,  7,  8,  19, 12, 13, 18, 17, 11, 14, 15, 28, 27, 20, 21, 22, 23, 30,
                                31, 32, 33, 34, 37, 36, 38, 39, 42, 40, 43, 44, 46, 45, 47, 48, 49, 50, 51,
                                16, 3,  4,  5,  9,  10, 25, 24, 26, 29, 41, 35, 52, 53, 54, 55, 56, 57, 58};
static_assert(std::size(kNumbers) == 57);

Entity_AC0ComponentCrate& Fields(Entity* entity)
{
    return entity->componentCrate;
}

void ShowHologram(Entity_AC0ComponentCrate& own, int32_t shown)
{
    if (own.hologram->wantsShown == shown)
        return;
    own.hologram->wantsShown = shown;
    Common_util_82529638(own.hologram);
}

// Finds the place crates are taken to, once.
void FindPlace(Entity_AC0ComponentCrate& own, GameWorld* world)
{
    constexpr uint32_t kCratePlace = 0x400;
    if (own.hasLookedForPlace)
        return;
    const InlineArray& places = world->level->places;
    own.hasPlace = 0;
    for (const auto* place = InlineArray_Begin<LevelPlace>(places);
         place < InlineArray_End<LevelPlace>(places); ++place)
    {
        if (place->tag != kCratePlace)
            continue;
        own.placePosition = place->position;
        own.hasPlace = 1;
        break;
    }
    own.hasLookedForPlace = 1;
}

// Whether the player carries the crate, or drives what holds it.
bool IsTakenBy(Entity* entity, const Entity* player)
{
    const Entity_AC0ComponentCrate& own = Fields(entity);
    return player->carriedEntity == entity || (own.containerBlock && Common_util_82200AA0(own.containerBlock->vehicle) == player);
}

void SceneBegun(Entity* entity)
{
    constexpr uint32_t kProperty201B = 0x201B;
    constexpr uint32_t kProperty201D = 0x201D;
    constexpr uint32_t kProperty2023 = 0x2023;
    Entity_AC0ComponentCrate& own = Fields(entity);
    GameWorld* const world = entity->world;
    if (own.hologramTexture)
    {
        ModelInstance* tens = nullptr;
        ModelInstance* units = nullptr;
        const uint32_t index = own.unlockFlag - kFirstFlag;
        if (index < std::size(kNumbers))
        {
            const uint8_t number = kNumbers[index];
            if (number >= 10)
                tens = world->objectHolder->digitModels[number / 10];
            units = world->objectHolder->digitModels[number % 10];
        }
        // The position goes unused with an entity given.
        own.hologram = new HologramEffect(world, entity, &own.hologramTexture, nullptr, tens, units, 200.0f, 10.0f, 200.0f, 1.5f,
                                      6.0f, Vec4{}, 1, 0, 0);
    }
    if (void* const body = entity->rigidBody)
    {
        hkpWorldObject_AddProperty(body, kProperty201D, 1);
        hkpWorldObject_AddProperty(body, kProperty2023, 1);
        hkpWorldObject_AddProperty(body, kProperty201B, 0x400);
    }
}
} // namespace

// 0x8220B8B0
const ObjectClass* EntityAvatarComponentCrate_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarComponentCrate_GetSize;
        table.init = EntityAvatarComponentCrate_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarComponentCrate_HandleMessage;
        table.step = EntityAvatarComponentCrate_Slot5;
        return table;
    }();
    return &objectClass;
}

// 0x823FF0F0. The Xbox's own entity is 2800 bytes.
void EntityAvatarComponentCrate_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarComponentCrateParams);
}

// 0x823FF108. It isn't made once the player has what it unlocks.
int32_t EntityAvatarComponentCrate_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    Entity_AC0ComponentCrate& own = Fields(entity);
    const auto& own1C0 = *static_cast<const EntityAvatarComponentCrateParams*>(params);
    own.unk00 = own1C0.unk1C0;
    own.hologramTexture = own1C0.hologramTexture;
    own.unlockFlag = GameFlagByName(own1C0.unlockFlagName);
    own.hologram = nullptr;
    if (const ModelInstance* const model = Model(entity))
    {
        if (own1C0.tintIndex == 0)
            RenderGraphInstance_SetTint(model->renderGraph, 0, 0.7058824f, 0.45882353f, 0.53333336f);
        else if (own1C0.tintIndex == 3)
            RenderGraphInstance_SetTint(model->renderGraph, 0, 0.015686275f, 0.10980392f, 0.34509805f);
    }
    return !(own.unlockFlag && PlayerHasFlag(own.unlockFlag));
}

// 0x823FF268. Points who takes it to where it goes.
void EntityAvatarComponentCrate_Slot5(Entity* entity, GameWorld* world)
{
    constexpr int32_t kIndicatorCratePlace = 129;
    Entity_AC0ComponentCrate& own = Fields(entity);
    if (own.unlockFlag && PlayerHasFlag(own.unlockFlag) && own.hologram)
        ShowHologram(own, entity->hiddenCount == 0);
    Entity* const player = Common_util_821F4D38(world);
    if (player && IsTakenBy(entity, player) && !player->indicatorKind)
    {
        FindPlace(own, world);
        if (own.hasPlace)
        {
            player->indicatorKind = kIndicatorCratePlace;
            player->indicatorPosition[0] = own.placePosition.x;
            player->indicatorPosition[1] = own.placePosition.y;
            player->indicatorPosition[2] = own.placePosition.z;
            player->indicatorPosition[3] = own.placePosition.w;
        }
    }
    avatar_Slot5(entity, world);
}

// 0x823FF3C8
void EntityAvatarComponentCrate_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    Entity_AC0ComponentCrate& own = Fields(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarRegister:
        Unlockables_UnlockBlockSet(&entity->world->level->display->unlockedBlocks, own.unlockFlag, 1);
        Common_util_82384340(entity, 0);
        break;
    case kObjMsgAvatarSceneInsertHavok:
        if (entity->rigidBody)
            HavokEntity_SetQuality(entity->rigidBody, 5);
        break;
    case kObjMsgAvatarSerialise:
        if (entity->elementId)
        {
            const Vec4 position = entity->position;
            const Vec4 rotation = entity->rotation;
            const auto inContainer = static_cast<uint32_t>(EntityAvatarComponentCrate_util(entity->world, entity));
            Common_util_8239EEB0(static_cast<const WorldMessageSerialise*>(message)->task, &position, &rotation, 0,
                                 inContainer, entity->elementId, 0);
        }
        break;
    case kObjMsgSceneBegin:
        SceneBegun(entity);
        break;
    case kBlockMsgInContainer:
    {
        const auto& inside = *static_cast<const BlockMessageInContainer*>(message);
        own.containerBlock = inside.isInside ? inside.container : nullptr;
        break;
    }
    case kObjMsgBanjoAvatarSetIndicatorStatus:
        if (own.hologram)
            ShowHologram(own, static_cast<const WorldMessageIndicatorStatus*>(message)->status);
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}
