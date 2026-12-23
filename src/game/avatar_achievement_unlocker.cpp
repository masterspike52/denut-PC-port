#include "game/avatar_achievement_unlocker.h"

#include "core/math.h"
#include "game/achievements.h"
#include "game/avatars_misc_util.h"
#include "game/session.h"
#include "game/worlds.h"

using namespace avatars_misc;

namespace
{
Entity_AC0AchievementUnlocker& Fields(Entity* entity)
{
    return entity->achievementUnlocker;
}

bool IsNear(const Entity_AC0AchievementUnlocker& own)
{
    for (int32_t i = 0; i < HavokPhantom_OverlapCount(own.phantom); ++i)
    {
        const Entity* const found = OverlapEntity(own.phantom, i);
        if (found && found->tag == own.objectType)
            return true;
    }
    return false;
}
} // namespace

// 0x823F1318. The Xbox's own entity is 2784 bytes.
void EntityAvatarAchievementUnlocker_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarAchievementUnlockerParams);
}

// 0x823F1330
const ObjectClass* EntityAvatarAchievementUnlocker_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarAchievementUnlocker_GetSize;
        table.init = EntityAvatarAchievementUnlocker_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarAchievementUnlocker_HandleMessage;
        table.step = ObjectClass_DoNothing;
        table.stepAfterPhysics = EntityAvatarAchievementUnlocker_Slot6;
        return table;
    }();
    return &objectClass;
}

// 0x823F13C0. Without an achievement or a known type it isn't made.
int32_t EntityAvatarAchievementUnlocker_Init(Object* object, const ObjCreateParams* params)
{
    Entity_AC0AchievementUnlocker& own = Fields(AsEntity(object));
    const auto& own1C0 = *static_cast<const EntityAvatarAchievementUnlockerParams*>(params);
    own.reach = own1C0.reach;
    own.achievement = static_cast<uint16_t>(own1C0.achievement);
    own.objectType = ObjType_FindByName(own1C0.objectTypeName);
    return own.achievement && own.objectType;
}

// 0x823F1420
void EntityAvatarAchievementUnlocker_HandleMessage(Object* object, void* message)
{
    constexpr uint32_t kPhantomFilter = 1;
    Entity* const entity = AsEntity(object);
    Entity_AC0AchievementUnlocker& own = Fields(entity);
    const auto& changed = *static_cast<const WorldMessageAvatarInserted*>(message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneAvatarInserted:
        if (changed.object == entity)
        {
            const Vec4 half = {own.reach, own.reach, own.reach, own.reach};
            own.phantom = NewPhantom(Vec4_Sub(entity->position, half), Vec4_Add(entity->position, half), kPhantomFilter);
            HavokWorldObject_SetUserData(own.phantom, entity);
            Common_util_8238EB08(&changed.world->physics, own.phantom, 0);
        }
        break;
    case kObjMsgSceneAvatarRemoved:
        if (changed.object == entity && own.phantom)
        {
            FreePhantom(changed.world, own.phantom);
            own.phantom = nullptr;
        }
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x823F1550. It looks every two seconds, and skips the avatars' own step.
void EntityAvatarAchievementUnlocker_Slot6(Entity* entity, GameWorld*)
{
    constexpr float kInterval = 2.0f;
    Entity_AC0AchievementUnlocker& own = Fields(entity);
    if (!own.phantom)
        return;
    own.lookDelay -= entity->frameTime;
    if (own.lookDelay > 0.0f)
        return;
    own.lookDelay += kInterval;
    if (!IsNear(own))
        return;
    for (uint32_t slot = 0; slot < static_cast<uint32_t>(g_session.playerCount); ++slot)
        Player_AwardAchievement(Session_GetLocalPlayerInSlot(slot, false), own.achievement);
}
