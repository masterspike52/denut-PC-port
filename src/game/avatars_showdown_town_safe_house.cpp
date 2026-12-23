#include <algorithm>
#include <iterator>
#include <string>

#include "game/achievements.h"
#include "game/anim_events.h"
#include "game/avatars_showdown_town.h"
#include "game/avatars_showdown_town_util.h"
#include "game/avatars_world_of_sport.h"
#include "game/cutscene.h"
#include "game/model_instance.h"
#include "game/mp_level_game.h"
#include "game/ui.h"
#include "game/vehicle_block_math.h"

using namespace showdown_town;

namespace
{
constexpr float kNoLimit = 1.0e14f;
constexpr float kHalfPi = 1.5707964f;
constexpr int32_t kProgressSet = 4;

Entity_AC0SafeHouse& House(Entity* entity)
{
    return entity->safeHouse;
}

int32_t& Number(const Entity_AC0SafeHouse& own)
{
    return g_session.players[0]->counters[own.numberCounter];
}

// Turns the hinge's motor on without limits, or off within a quarter turn each way.
void SetHinge(void* constraint, bool motor)
{
    void* const data = HavokConstraint_Data(constraint);
    vehicleBlockWing_util_8296E678(data, constraint, motor);
    const float limit = motor ? kNoLimit : kHalfPi;
    HavokLimitedHinge_SetAngleLimits(data, -limit, limit);
}

// Queues the dialog unless one is up.
void Say(Entity* entity, const AssetId* dialog, const char16_t* text)
{
    Entity_AC0SafeHouse& own = House(entity);
    if (!*dialog || own.queuedDialogId != -1)
        return;
    own.queuedDialogId = Common_util_823F0890(entity->world->level->dialogQueue, dialog,
                                     reinterpret_cast<SceneListObject*>(entity), g_session.players[0], "", 1,
                                     nullptr, 0, text, 0, 0, 0, 0);
}

// The number is picked the first time, and the doors are held by their motors until they open.
void SceneBegun(Entity* entity)
{
    Entity_AC0SafeHouse& own = House(entity);
    if (!Number(own))
    {
        const auto number = static_cast<int32_t>(BlockMath::RandomUnit() * 8999.0f + 1000.0f);
        if (Number(own) != number)
        {
            Number(own) = number;
            Player_NoteProgressTime(g_session.players[0]);
        }
    }
    const Entity_758* const doors = entity->movingParts;
    own.firstDoorBody = doors[0].body;
    own.firstHinge = hkpEntity_GetConstraint(own.firstDoorBody, 0);
    own.secondDoorBody = doors[1].body;
    own.secondHinge = hkpEntity_GetConstraint(own.secondDoorBody, 0);
    Common_util_8296A518(own.firstDoorBody, 1);
    Common_util_8296A518(own.secondDoorBody, 1);
    SetHinge(own.firstHinge, true);
    SetHinge(own.secondHinge, true);
    const bool opened = PlayerHasFlag(own.openFlag);
    if (opened)
        EntityAvatarShowDownTownSafeHouse_GetClass_callback_helper(entity, 0);
    Common_util_82542F10(entity, !opened, 1, Number(own), 0.0f, 0.0f, 0);
}
} // namespace

// 0x821ED0A8
const ObjectClass* EntityAvatarShowDownTownSafeHouse_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarShowDownTownSafeHouse_GetSize;
        table.init = EntityAvatarShowDownTownSafeHouse_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarShowDownTownSafeHouse_HandleMessage;
        table.step = avatar_Slot5;
        table.stepAfterPhysics = EntityAvatarShowDownTownSafeHouse_Slot6;
        return table;
    }();
    return &objectClass;
}

// 0x82424820
void EntityAvatarShowDownTownSafeHouse_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarShowDownTownSafeHouseParams);
}

// 0x82424838
int32_t EntityAvatarShowDownTownSafeHouse_Init(Object* object, const ObjCreateParams* createParams)
{
    Entity* const entity = AsEntity(object);
    const auto* const params = static_cast<const EntityAvatarShowDownTownSafeHouseParams*>(createParams);
    Entity_AC0SafeHouse& own = House(entity);
    if (auto* const model = reinterpret_cast<ModelInstance*>(entity->model))
    {
        ModelAttachments_Reset(model, &entity->transform, false, 0);
        Common_util_822E7848(model, &entity->transform);
        Common_util_822E7910(model);
    }
    own.numberCounter = WorldChallenges_FindGameCounter(params->numberCounterName);
    own.progressBit = params->progressBit;
    own.openFlag = GameFlagByName(params->openFlagName);
    own.unlockFlag = GameFlagByName(params->unlockFlagName);
    own.openCutscene = params->openCutscene;
    own.lockedDialog = params->lockedDialog;
    own.numberDialog = params->numberDialog;
    ++entity->noCarryCount;
    own.queuedDialogId = -1;
    return 1;
}

// 0x82424938
void EntityAvatarShowDownTownSafeHouse_Slot6(Entity* entity, GameWorld* world)
{
    hkpEntity_Activate(House(entity).firstDoorBody);
    hkpEntity_Activate(House(entity).secondDoorBody);
    avatar_Slot6(entity, world);
}

// 0x82424988
void EntityAvatarShowDownTownSafeHouse_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    Entity_AC0SafeHouse& own = House(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneBegin:
        SceneBegun(entity);
        break;
    case kObjMsgSceneCutsceneFree:
        if (own.playingCutscene && own.playingCutscene == static_cast<const WorldMessageObject*>(message)->object)
        {
            own.playingCutscene = nullptr;
            Common_util_82383B88(&entity->world->holds, kAllGroups, 1);
        }
        break;
    case kObjMsgBanjoBoltHeadActivated:
        static_cast<WorldMessageBoltHeadActivated*>(message)->canTurnAgain = 0;
        EntityAvatarShowDownTownSafeHouse_GetClass_callback_helper(entity, 1);
        break;
    case kObjMsgBanjoBoltHeadLockOn:
    {
        auto* const lockOn = static_cast<WorldMessageBoltHeadLockOn*>(message);
        if (PlayerHasFlag(own.unlockFlag))
        {
            constexpr size_t kMostDigits = 4;
            const std::string digits = std::to_string(Number(own));
            char16_t text[kMostDigits + 1] = {};
            std::copy_n(digits.begin(), std::min(digits.size(), kMostDigits), std::begin(text));
            Say(entity, &own.numberDialog, text);
            lockOn->canBeTurned = 1;
        }
        else
        {
            Say(entity, &own.lockedDialog, nullptr);
            lockOn->canBeTurned = 0;
        }
        break;
    }
    case kObjMsgBanjoDialogEnded:
        if (own.queuedDialogId == static_cast<const WorldMessageDialogEnded*>(message)->dialog->id)
            own.queuedDialogId = -1;
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x82424D68
void EntityAvatarShowDownTownSafeHouse_GetClass_callback_helper(Entity* entity, int32_t first)
{
    Entity_AC0SafeHouse& own = House(entity);
    if (own.isOpen || !own.firstHinge || !own.secondHinge)
        return;
    SetHinge(own.firstHinge, false);
    SetHinge(own.secondHinge, false);
    own.isOpen = 1;
    if (!first)
        return;
    GameWorld* const world = entity->world;
    Player_SetFlag(g_session.players[0], 0, own.openFlag, true);
    Common_util_824AC2D8(g_session.players[0], kProgressSet, own.progressBit, false);
    g_hasNewProgress = 1;
    CutscenePlayer* const player = world->cutscenePlayer;
    if (!player || !own.openCutscene)
        return;
    // Its entry goes behind those already in the list, not in front as CutscenePlayer_Play's does.
    constexpr uint32_t kFlags = 0x10;
    Common_util_82383B88(&world->holds, kAllGroups, 0);
    auto* const entry = static_cast<QueuedCutscene*>(InlineArray_Push(&player->cutscenes));
    Cutscene* const cutscene = Cutscene_Begin(player, &own.openCutscene, kFlags, &player->camera);
    entry->unk04 = 1;
    entry->cutscene = cutscene;
    entry->unk08 = 0;
    entry->endsWhenDone = 1;
    own.playingCutscene = cutscene;
}
