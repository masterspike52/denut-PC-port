#include "game/avatar_portal.h"

#include <algorithm>
#include <cstring>
#include <iterator>

#include "core/block_pool.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/achievements.h"
#include "game/anim_layers.h"
#include "game/anim_player.h"
#include "game/animation.h"
#include "game/app.h"
#include "game/avatar_callouts.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_showdown_town.h"
#include "game/cutscene.h"
#include "game/engine.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/frontend.h"
#include "game/game_callback3.h"
#include "game/hud_indicators.h"
#include "game/ingame_scenes.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/level_load.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/named_assets.h"
#include "game/scene_control_common.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/world_challenges.h"
#include "game/world_effects.h"
#include "game/worlds.h"

using namespace avatars_misc;

namespace
{
constexpr int32_t kJiggiesCounter = 57; // counters index 57, offset 0xE4
constexpr int32_t kPlayerSlots = 2;
constexpr uint32_t kFlagMayEnter = 1699;
constexpr uint32_t kFlagContainerDialog = 0x6F1;
constexpr uint32_t kFlagDlcDialog = 0x57D;
constexpr int32_t kEnterMenu = 512;
constexpr float kDigitScale = 3.6f;

// The Xbox's own states.
enum : int32_t
{
    kClosed,
    kActivated,
    kOpen,
};

// dword_82102BFC: the flag of each world's first act; the others' follow it.
constexpr uint32_t kFirstActFlags[9] = {0, 0, 13, 7, 1, 31, 25, 19, 222};

// unk_82102BCC: the acts whose portal has parameter 3 set.
struct WorldAct
{
    int32_t world;
    uint8_t act;
};
constexpr WorldAct kMarkedActs[] = {{2, 3}, {3, 3}, {4, 4}, {5, 4}, {5, 5}, {6, 5}};

struct PortalProximity : WorldMessage // objMsgId_Avatar_PortalProximity
{
    int32_t canEnter; // 0x04, set by an actor that may go through
    Entity* actor;    // 0x08, the actor
};

EntityAvatarPortalState& Fields(Entity* entity)
{
    return entity->portal;
}

uint32_t JiggyCount()
{
    return static_cast<uint32_t>(g_session.players[0]->counters[kJiggiesCounter]);
}

// The radius of the model's bounding sphere.
float ModelRadius(const ModelInstance* model)
{
    constexpr int kSizeSlot = 5;
    const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->asset->parts));
    float radius;
    std::memcpy(&radius, static_cast<const uint8_t*>(chunks->chunks[kSizeSlot]) + 0x10, sizeof(radius));
    return radius;
}

const WorldChallengesAct& ActOf(int32_t world, uint8_t act)
{
    return g_worldChallenges[world]->acts[act - 1];
}

// Whether the act has challenges whose flag isn't set yet.
bool HasOpenChallenges(const WorldChallengesAct& act)
{
    int32_t done = 0;
    for (int32_t i = 0; i < act.challengeCount; ++i)
        done += PlayerHasFlag(static_cast<uint32_t>(act.challenges[i].jiggyFlag)) ? 1 : 0;
    return done < act.challengeCount;
}

void Activate(Entity* entity)
{
    Entity_PlayAnimByName(entity, "activating", nullptr);
    ModelObjectValues_Set(&Model(entity)->objectValues, 1, 1);
    Fields(entity).state = kActivated;
}

Animation* Playing(const Entity* entity)
{
    return entity->animSlots ? entity->animSlots->slots[0]->animation : nullptr;
}

void RemoveIndicators(Entity* entity)
{
    if (!Fields(entity).indicatorType)
        return;
    HudIndicatorSet* const set = entity->world->level->indicators.levelSet;
    for (uint32_t slot = 0; slot < kPlayerSlots; ++slot)
    {
        if (Profile* const player = Session_GetLocalPlayerInSlot(slot, false))
            HudIndicators_Remove(set, player, reinterpret_cast<Object*>(entity), nullptr);
    }
}

// Marks the actor as at a portal and gives whether it presses the button.
bool PressesEnter(Entity* actor)
{
    constexpr uint32_t kAtPortal = 0x4000; // in the actor's blockedButtons
    constexpr uint32_t kButtonEnter = 0x4000;
    const WorldPad* const pad = Entity_GetUsablePad(actor);
    if (!pad)
        return false;
    actor->blockedButtons |= kAtPortal;
    return (pad->state.samples[pad->state.latestIndex].pressed & kButtonEnter) != 0;
}

// Whether the actor's ride has something in a container.
bool RideHoldsObjects(const Entity* actor)
{
    if (!actor->ride)
        return false;
    BlockMessageContainerCount count{};
    WorldMessage_Init(&count, kVehicleMsgGetNumberOfContainerObjects);
    SendTo(actor->ride, &count);
    return count.countedCount != 0;
}

// The button takes the actor through, or has one of two dialogs once first.
void Enter(Entity* entity, GameWorld* world, Entity* actor)
{
    EntityAvatarPortalState& own = Fields(entity);
    Profile* const player = g_session.players[0];
    AssetId dialog = 0;
    if (own.fullContainerDialog && RideHoldsObjects(actor) && !PlayerHasFlag(kFlagContainerDialog))
    {
        Player_SetFlag(player, 0, kFlagContainerDialog, true);
        EntityAvatarPortal_HideEnterPrompt(entity, actor);
        WorldScriptRequests_RequestDialog(&world->scriptRequests, &own.fullContainerDialog, 1);
    }
    else if (Movie_SameAsset(&g_dlcTestTrackLevelId, &own.level) && !PlayerHasFlag(kFlagDlcDialog) &&
             NamedAssets_Find("dlc_enterdlc1doordialogue", &dialog))
    {
        Player_SetFlag(player, 0, kFlagDlcDialog, true);
        EntityAvatarPortal_HideEnterPrompt(entity, actor);
        WorldScriptRequests_RequestDialog(&world->scriptRequests, &dialog, 1);
        own.awaitsDialog = 1;
    }
    else
    {
        EntityAvatarPortal_PullPlayerIn(entity, actor);
    }
}

// The prompt is up while someone who may go through is in front.
void StepPrompt(Entity* entity, GameWorld* world, Entity* actor)
{
    EntityAvatarPortalState& own = Fields(entity);
    const bool inFront = !own.isFrontOnly || Vec4_Dot3(Vec4_Sub(actor->position, entity->position), own.frontAxis) > 0.0f;
    if (!own.isPromptShown)
    {
        if (inFront && PlayerHasFlag(kFlagMayEnter) && !own.awaitsDialog)
            EntityAvatarPortal_ShowEnterPrompt(entity, actor);
    }
    else if (PressesEnter(actor))
    {
        Enter(entity, world, actor);
    }
    else if (!inFront)
    {
        EntityAvatarPortal_HideEnterPrompt(entity, actor);
    }
}

// An open portal with a flag fades out as the player comes near.
void StepOpen(Entity* entity)
{
    constexpr int32_t kSoundOpen = 4;
    constexpr float kFadeInDistance = 13.0f;
    constexpr float kFadeOutDistance = 10.0f;
    EntityAvatarPortalState& own = Fields(entity);
    const Animation* const animation = Playing(entity);
    if (own.isOpeningAnimated)
    {
        if (!animation || Animation_IsFinished(animation))
            own.isOpeningAnimated = 0;
        return;
    }
    if (own.openingAndActCues[0] && !own.hasPlayedOpeningCue)
    {
        avatar_PlaySlotSound(entity, kSoundOpen, &own.openingAndActCues[0], nullptr, nullptr, 0);
        own.hasPlayedOpeningCue = 1;
    }
    if (!own.gameFlag || !own.localPlayer)
        return;

    const float distance = Vec4_Distance3(own.localPlayer->position, entity->position);
    if (own.isFadedOut)
    {
        if (distance > kFadeInDistance)
        {
            Entity_PlayAnimByName(entity, "fadein", nullptr);
            own.isFadedOut = 0;
        }
    }
    else if (distance < kFadeOutDistance)
    {
        Entity_PlayAnimByName(entity, "fadeout", nullptr);
        own.isFadedOut = 1;
    }
    else if (animation && AnimClip_GetWrapMode(&animation->clip) == 1)
    {
        Entity_PlayAnimByName(entity, "open", nullptr);
        Avatar_SetAnimLayerSpeed(entity, 0, scene_control::RandomBetween(0.9f, 1.1f));
    }
}

// The digit's entry in the draw list, or null once it's full.
WorldDrawEntry* DrawDigit(const EntityAvatarPortalState::Digit& digit, WorldDrawList* list)
{
    constexpr uint32_t kDrawnWhenTiny = 0x400000;
    WorldDrawEntry* const entry = WorldDrawList_AddEntry(list);
    if (!entry)
        return nullptr;
    *entry->frames = digit.transform;
    std::fill(std::begin(entry->color), std::end(entry->color), 1.0f);
    entry->model = digit.model;
    entry->radius = digit.modelRadius * kDigitScale;
    entry->center = digit.transform.r[3];
    for (uint32_t& flags : entry->flags)
        flags |= kDrawnWhenTiny;
    return entry;
}

void AvatarRemoved(Entity* entity, const WorldMessageAvatarInserted& removed)
{
    EntityAvatarPortalState& own = Fields(entity);
    if (removed.object == entity)
    {
        if (own.phantom)
        {
            FreePhantom(static_cast<GameWorld*>(removed.world), own.phantom);
            own.phantom = nullptr;
        }
        if (own.levelInfoScene != kNoScene)
            App_CloseScene(g_app, &own.levelInfoScene, 0);
        RemoveIndicators(entity);
    }
    else if (own.visitor && removed.object == own.visitor)
    {
        EntityAvatarPortal_HideEnterPrompt(entity, own.visitor);
    }
}

void Inserted(Entity* entity)
{
    EntityAvatarPortalState& own = Fields(entity);
    own.frontAxis = Vec4_Scaled(entity->transform.r[2], 1.0f / (entity->modelScale * entity->scaleZ));
    Entity_GetSideAxis(entity, &own.sideAxis);
    Entity_GetUpAxis(entity, &own.upAxis);
    if (Movie_SameAsset(&g_dlcTestTrackLevelId, &own.level))
    {
        EntityAvatarPortal_AddIndicators(entity);
    }
    else if (!own.gameFlag || own.state == kOpen)
    {
        EntityAvatarPortal_AddIndicators(entity);
        EntityAvatarPortal_AddFirstPortalIndicator(entity);
    }
    EntityAvatarPortal_CreateTriggerPhantom(entity);
}
} // namespace

// 0x8240D0F8
const ObjectClass* EntityAvatarPortal_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarPortal_GetSize;
        table.init = EntityAvatarPortal_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarPortal_HandleMessage;
        table.step = EntityAvatarPortal_Step;
        table.stepAfterPhysics = EntityAvatarPortal_StepAfterPhysics;
        table.addToDrawList = EntityAvatarPortal_AddToDrawList;
        return table;
    }();
    return &objectClass;
}

// 0x8240D0E0. The Xbox's own entity is 3200 bytes.
void EntityAvatarPortal_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarPortalParams);
}

// 0x8240D198
int32_t EntityAvatarPortal_Init(Object* object, const ObjCreateParams* params)
{
    constexpr int32_t kIndicatorDlc = 32;
    constexpr uint32_t kFlagAllWorlds = 222;
    constexpr uint32_t kAchievement = 57;
    Entity* const entity = AsEntity(object);
    EntityAvatarPortalState& own = Fields(entity);
    const auto& ownParams = *static_cast<const EntityAvatarPortalParams*>(params);
    const auto* const world = reinterpret_cast<const GameWorld*>(Caff_Pointer(params->worldAddress));
    entity->gridEntry.skipsAutoUpdate = 1;
    std::copy(std::begin(ownParams.phantomSize), std::end(ownParams.phantomSize), own.phantomSize);
    own.isFrontOnly = static_cast<uint8_t>(ownParams.isFrontOnly);
    own.indicatorType = HudIndicators_FindTypeByName(ownParams.indicatorName);
    own.levelInfoScene = kNoScene;
    own.digitHeight = ownParams.digitHeight;
    own.awaitsDialog = 0;
    own.gameFlag = GameFlagByName(ownParams.gameFlagName);

    // Being in an act's level counts as having got to it.
    int32_t index = 0;
    uint8_t act = 0xFF;
    if (g_session.hasFirstPlayer && WorldChallenges_FindActOfLevel(&world->assetId, &index, &act) && kFirstActFlags[index])
    {
        Player_SetFlag(g_session.players[0], 0, act + kFirstActFlags[index] - 1, true);
        if (g_loadedDlcCount > 0 && PlayerHasFlag(kFlagAllWorlds))
            Player_AwardAchievement(g_session.players[0], kAchievement);
    }
    if (own.gameFlag)
        EntityAvatarPortal_SetUpDestination(entity, &ownParams);

    own.level = ownParams.level;
    if (Movie_SameAsset(&g_dlcTestTrackLevelId, &own.level) && WorldChallenges_FindActOfLevel(&own.level, &index, &act) &&
        HasOpenChallenges(ActOf(index, act)))
        own.indicatorType = kIndicatorDlc;
    own.openingCutscene = ownParams.openingCutscene;
    own.fullContainerDialog = ownParams.fullContainerDialog;
    own.openedDialog = ownParams.openedDialog;
    if (own.requiredJiggies)
    {
        own.digits[0].digit = static_cast<int32_t>(own.requiredJiggies / 10);
        own.digits[1].digit = static_cast<int32_t>(own.requiredJiggies % 10);
        for (EntityAvatarPortalState::Digit& digit : own.digits)
            digit.model = world->objectHolder->digitModels[digit.digit];
        own.hasDigitModels = own.digits[0].model && own.digits[1].model;
        if (own.hasDigitModels)
        {
            for (EntityAvatarPortalState::Digit& digit : own.digits)
                digit.modelRadius = ModelRadius(digit.model);
        }
    }
    std::copy(std::begin(ownParams.openingAndActCues), std::end(ownParams.openingAndActCues), own.openingAndActCues);

    own.state = kClosed;
    if (!own.gameFlag)
    {
        EntityAvatarPortal_SetState(entity, kOpen);
    }
    else if (PlayerHasFlag(own.gameFlag))
    {
        if (JiggyCount() < own.requiredJiggies)
            Activate(entity);
        else
            EntityAvatarPortal_SetState(entity, kOpen);
        Avatar_SetAnimLayerTime(entity, 0, 1.0f);
    }
    return own.level != 0;
}

// 0x8240D558
int32_t EntityAvatarPortal_SetUpDestination(Entity* entity, const EntityAvatarPortalParams* params)
{
    constexpr int32_t kIndicatorOpenChallenges = 52;
    constexpr int32_t kIndicatorNew = 53;
    constexpr int32_t kOneActWorld = 7;
    EntityAvatarPortalState& own = Fields(entity);
    own.requiredJiggies = params->requiredJiggies;
    int32_t index = 0;
    uint8_t act = 0xFF;
    if (WorldChallenges_FindActOfLevel(&params->level, &index, &act) && index > 1)
    {
        own.levelWorld = index;
        own.levelAct = act;
        own.worldPictureOffset = static_cast<float>(index - 2) * (1.0f / 6.0f);
        own.actPictureOffset = index == kOneActWorld ? 0.0f : static_cast<float>(act - 1) * (1.0f / 7.0f);
        const WorldChallengesAct& record = ActOf(index, act);
        if (record.challengeCount > 0)
        {
            if (!PlayerHasFlag(kFirstActFlags[index] + act - 1))
                own.indicatorType = kIndicatorNew;
            else if (HasOpenChallenges(record))
                own.indicatorType = kIndicatorOpenChallenges;
        }
    }
    else
    {
        own.actPictureOffset = 0.0f;
        own.worldPictureOffset = 0.0f;
    }
    EntityAvatarPortal_HookPictureEmitters(entity);
    for (const WorldAct& marked : kMarkedActs)
    {
        if (marked.act == act && marked.world == index)
        {
            Entity_SetModelValue(entity, 3, 1, false);
            break;
        }
    }
    return 1;
}

// 0x8240D758
void EntityAvatarPortal_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarPortalState& own = Fields(entity);
    if (own.awaitsDialog && world->scriptRequests.requests.data == world->scriptRequests.requests.end &&
        !RingQueue_Count(world->level->dialogQueue) && own.visitor)
    {
        EntityAvatarPortal_PullPlayerIn(entity, own.visitor);
        own.awaitsDialog = 0;
    }
    // A portal without a flag is gone while a game runs.
    if (!own.gameFlag)
    {
        if (world->level->gameId)
        {
            if (!own.isHidden)
            {
                HoldBody(entity);
                Hide(entity);
                own.isHidden = 1;
            }
        }
        else if (own.isHidden && !own.hasPlayerEntered)
        {
            FreeBody(entity);
            Unhide(entity);
            own.isHidden = 0;
        }
    }
    if (!own.isHidden && !own.wasUsed)
    {
        if (own.visitor)
            StepPrompt(entity, world, own.visitor);
        if (own.state == kOpen)
            StepOpen(entity);
        if (own.state && own.hasDigitModels)
            EntityAvatarPortal_PlaceDigits(entity);
    }
    avatar_Step(entity, world);
}

// 0x8240DD10. An activated portal shows how many jiggies it needs.
WorldDrawEntry* EntityAvatarPortal_AddToDrawList(Entity* entity, void* const* localPlayers, WorldDrawList* list)
{
    const EntityAvatarPortalState& own = Fields(entity);
    if (entity->model)
        Entity_AddToDrawList(entity, localPlayers, list);
    if (own.state == kClosed || own.state == kOpen || !own.hasDigitModels)
        return nullptr;
    WorldDrawEntry* const entry = DrawDigit(own.digits[1], list);
    if (!entry || !own.digits[0].digit)
        return entry;
    return DrawDigit(own.digits[0], list);
}

// 0x8240DED8
void EntityAvatarPortal_HandleMessage(Object* object, void* message)
{
    constexpr int32_t kMsgGeneralReset = 3; // objMsgId_General_Reset
    Entity* const entity = AsEntity(object);
    EntityAvatarPortalState& own = Fields(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgGeneralActivate:
        if (EntityAvatarPortal_TryActivate(entity))
        {
            // The Xbox reads past the cues for a seventh act.
            const int32_t cue = std::max(own.levelAct - 1, 0) + 1;
            if (cue < static_cast<int32_t>(std::size(own.openingAndActCues)) && own.openingAndActCues[cue])
                scene_control::PlayCue(entity->world, &own.openingAndActCues[cue]);
        }
        break;
    case kMsgGeneralReset:
        EntityAvatarPortal_TryActivate(entity);
        break;
    case kObjMsgAvatarSceneInsert:
        avatar_HandleMessage(object, message);
        Inserted(entity);
        return;
    case kObjMsgSceneAvatarRemoved:
        AvatarRemoved(entity, *static_cast<const WorldMessageAvatarInserted*>(message));
        break;
    case kObjMsgSceneBegin:
        if (own.gameFlag)
            own.localPlayer = World_GetLocalPlayerActor(entity->world);
        break;
    case kObjMsgSceneCutsceneFree:
    {
        const auto* const cutscene =
            static_cast<const Cutscene*>(static_cast<const WorldMessageObject*>(message)->object);
        if (Movie_SameAsset(&own.openingCutscene, &cutscene->assetId))
            EntityAvatarPortal_TryActivate(entity);
        break;
    }
    case scene_control::kObjMsgBanjoChallengeStart:
        RemoveIndicators(entity);
        break;
    case scene_control::kObjMsgBanjoChallengeNotifyFinish:
        EntityAvatarPortal_AddIndicators(entity);
        break;
    case kObjMsgBanjoJiggyBanked:
        if (own.state == kActivated && !own.hasAskedForCutscene && JiggyCount() >= own.requiredJiggies)
            EntityAvatarPortal_RequestOpeningCutscene(entity);
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x8240E2B0. An open portal's phantom finds who is at it.
void EntityAvatarPortal_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    constexpr int32_t kGroup = 1;
    EntityAvatarPortalState& own = Fields(entity);
    const bool active = own.state == kOpen && !world->holds.holdCounts[kGroup] && world->holds.releaseTimers[kGroup] <= 0.0f &&
                        !own.isHidden && !own.wasUsed;
    if (active && own.phantom)
    {
        if (!HavokPhantom_World(own.phantom))
        {
            WorldPhysics_AddPhantom(&world->physics, own.phantom, 0);
        }
        else
        {
            Entity* const last = own.visitor;
            own.visitor = nullptr;
            const int32_t count = HavokPhantom_OverlapCount(own.phantom);
            for (int32_t i = 0; i < count; ++i)
            {
                Entity* const found = OverlapEntity(own.phantom, i);
                if (!found)
                    continue;
                PortalProximity proximity{};
                WorldMessage_Init(&proximity, kVehicleMsgPortalProximity);
                SendTo(found, &proximity);
                if (proximity.canEnter)
                {
                    own.visitor = proximity.actor;
                    break;
                }
            }
            if (last && !own.visitor && own.isPromptShown)
                EntityAvatarPortal_HideEnterPrompt(entity, last);
        }
    }
    else if (!active && own.phantom)
    {
        if (HavokPhantom_World(own.phantom))
            WorldPhysics_RemovePhantom(&world->physics, own.phantom, 0);
        if (own.isPromptShown)
        {
            EntityAvatarPortal_HideEnterPrompt(entity, own.visitor);
            own.visitor = nullptr;
        }
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x8240E478
void EntityAvatarPortal_PullPlayerIn(Entity* entity, Entity* player)
{
    constexpr float kTargetHeight = 2.5f;
    constexpr int32_t kCalloutEnter = 248;
    GameWorld* const world = entity->world;
    EntityAvatarPortal_HideEnterPrompt(entity, player);
    Vec4 target = entity->position;
    target.y += kTargetHeight;
    new EntityBreakUpEffect(world, player, 0, 0, nullptr, &target, EntityAvatarPortal_LoadLevel, entity);
    if (Entity* const ride = player->ride)
        new EntityBreakUpEffect(world, nullptr, 0, 0, ride, &target, nullptr, nullptr);
    Entity_RunCallouts(entity, kCalloutEnter, nullptr);
    EntityGroupPauses_HoldOrRelease(&world->holds, kAllGroups, 0);
    Fields(entity).visitor = nullptr;
    Fields(entity).wasUsed = 1;
}

// 0x8221B718. The level starts at the element the portal's linkedElementId names, when it has one.
void EntityAvatarPortal_LoadLevel(void* data)
{
    constexpr uint16_t kDlcStart = 959;
    auto* const entity = static_cast<Entity*>(data);
    EntityAvatarPortalState& own = Fields(entity);
    own.hasPlayerEntered = 1;
    if (Level_IsShowdownTown(&own.level))
    {
        Level_LoadTimeOfDayScene(entity->world);
        return;
    }
    const uint16_t start = Movie_SameAsset(&g_dlcTestTrackLevelId, &own.level) ? kDlcStart : entity->linkedElementId;
    if (!start)
    {
        Level_LeaveForScene(&own.level, entity->world, 1, nullptr);
        return;
    }
    const LevelElementLists* const lists = entity->world->elementLists;
    Vec4 position{};
    float angles[3] = {};
    LevelElements_GetPosition(lists, start, &position);
    LevelElements_GetAngles(lists, start, angles);
    Matrix44 transform = Matrix44_RotationQuaternion(Quat_Normalize(Quat_FromEuler(angles)));
    transform.r[3] = Vec4{position.x, position.y, position.z, 1.0f};
    Level_LeaveForScene(&own.level, entity->world, 1, &transform);
}

// 0x8240E580
void EntityAvatarPortal_ShowEnterPrompt(Entity* entity, Entity* player)
{
    constexpr int32_t kScenePortalInfo = 51;
    constexpr int32_t kLevelWithInfo = 1;
    EntityAvatarPortalState& own = Fields(entity);
    if (Movie_SameAsset(&g_dlcTestTrackLevelId, &own.level) && g_loadedDlcCount <= 0)
        return;
    own.isPromptShown = 1;
    Profile* const profile = player->player;
    if (entity->world->levelNumber == kLevelWithInfo && !Movie_SameAsset(&g_garageLevelId, &own.level))
    {
        own.levelInfoScene = kNoScene;
        if (own.level)
        {
            const PortalInfoParams info = {own.level, static_cast<int32_t>(Caff_Address(player)), 0.0f};
            own.levelInfoScene = App_OpenScene(g_app, kScenePortalInfo, &info, static_cast<uint32_t>(profile->padIndex),
                                      0, 0, 0, 0, 0);
        }
    }
    IngameView_ShowButtonMenu(profile, kEnterMenu);
    const char* label = "enterportal";
    if (Level_IsShowdownTown(&own.level))
        label = "enterportalsdt";
    else if (Movie_SameAsset(&g_garageLevelId, &own.level))
        label = "enterportalmumbo";
    else if (Movie_SameAsset(&g_dlcTestTrackLevelId, &own.level))
        label = "enterportaldlc1";
    FullButtonMenu_SetXLabel(profile, label);
}

// 0x8240E6E0
void EntityAvatarPortal_HideEnterPrompt(Entity* entity, Entity* player)
{
    EntityAvatarPortalState& own = Fields(entity);
    own.isPromptShown = 0;
    if (own.levelInfoScene != kNoScene)
        App_CloseScene(g_app, &own.levelInfoScene, 0);
    IngameView_HideButtonMenu(player->player, kEnterMenu, 0);
    IngameView_UpdateFaceButtonMenu(player);
}

// 0x8240E750
int32_t EntityAvatarPortal_TryActivate(Entity* entity)
{
    const EntityAvatarPortalState& own = Fields(entity);
    if (own.state == kOpen || !g_session.hasFirstPlayer)
        return 0;
    if (own.state == kClosed && !(own.gameFlag && PlayerHasFlag(own.gameFlag)))
        return 0;
    if (JiggyCount() >= own.requiredJiggies)
    {
        EntityAvatarPortal_SetState(entity, kOpen);
        EntityAvatarPortal_AddIndicators(entity);
        return 1;
    }
    if (own.state != kClosed)
        return 0;
    Activate(entity);
    return 1;
}

// 0x8240E860
void EntityAvatarPortal_SetState(Entity* entity, uint32_t state)
{
    EntityAvatarPortalState& own = Fields(entity);
    switch (state)
    {
    case kClosed:
        own.state = kClosed;
        break;
    case kActivated:
        Activate(entity);
        break;
    case kOpen:
        if (own.gameFlag)
        {
            if (own.state == kClosed)
                Entity_PlayAnimByName(entity, "openingandactivating", nullptr);
            else if (own.state == kActivated)
                Entity_PlayAnimByName(entity, "opening", nullptr);
            own.isOpeningAnimated = 1;
            ModelObjectValues_Set(&Model(entity)->objectValues, 1, 0);
        }
        own.state = kOpen;
        if (entity->world)
            EntityAvatarPortal_AddFirstPortalIndicator(entity);
        break;
    default:
        break;
    }
}

// 0x8240E950. A one-sided portal's box only reaches out of its front.
void EntityAvatarPortal_CreateTriggerPhantom(Entity* entity)
{
    constexpr int32_t kBoxShapeSize = 0x30;
    constexpr int32_t kShapeMemoryClass = 39;
    constexpr float kShapeRadius = 0.05f; // flt_82D7669C
    constexpr uint32_t kFilterInfo = 0x18;
    EntityAvatarPortalState& own = Fields(entity);
    const float width = own.phantomSize[0];
    const float height = own.phantomSize[1];
    const float depth = own.phantomSize[2];
    const Vec4 half = {width * 0.5f, height * 0.5f, own.isFrontOnly ? depth * 0.5f : depth, 0.0f};
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kBoxShapeSize, kShapeMemoryClass);
    static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = kBoxShapeSize;
    HavokReferencedObject* const shape = hkpBoxShape_ctor(memory, &half, kShapeRadius);

    Matrix44 transform{};
    hkRotation_setFromQuaternion(&transform, &entity->rotation);
    transform.r[3] = Vec4_AddScaled(Vec4_AddScaled(entity->position, own.upAxis, height * 0.5f), own.frontAxis,
                                    own.isFrontOnly ? depth * 0.5f : 0.0f);
    Vec4 aabb[2];
    HavokShape_GetAabb(shape, &transform, 0.0f, aabb);
    own.phantom = NewPhantom(aabb[0], aabb[1], kFilterInfo);
    HavokWorldObject_SetUserData(own.phantom, entity);
    hkReferencedObject_removeReference(shape);
}

// 0x8240EAF8
void EntityAvatarPortal_PlaceDigits(Entity* entity)
{
    EntityAvatarPortalState& own = Fields(entity);
    const float height = own.digitHeight;
    const float scale = height * kDigitScale;
    own.digitTime += entity->frameTime;
    const float sine = Math_PolynomialSin(own.digitTime);
    const float cosine = Math_PolynomialCos(own.digitTime);
    const float wobble[3] = {sine * 0.2f, cosine * -0.2f, cosine * 0.1f};
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    for (int32_t i = 0; i < 3; ++i)
        angles[i] += wobble[i];

    // The digits stand side by side, or the ones alone in the middle.
    const float spread = own.requiredJiggies > 9 ? height * 0.5f : 0.0f;
    const float sides[2] = {-spread, spread};
    Vec4 middle = Vec4_AddScaled(entity->position, own.frontAxis, height);
    middle = Vec4_AddScaled(middle, own.sideAxis, height * 0.2f);
    middle = Vec4_AddScaled(middle, own.upAxis, height * 8.0f);
    for (int32_t i = 0; i < 2; ++i)
    {
        EntityAvatarPortalState::Digit& digit = own.digits[i];
        const Vec4 position =
            Vec4_Add(Vector3_RotateByEuler(wobble, Vec4_Scaled(own.sideAxis, sides[i])), middle);
        digit.transform = Matrix44_Multiply(Matrix44_Scaling(scale, scale, scale),
                                        Matrix44_RotationQuaternion(Quat_Normalize(Quat_FromEuler(angles))));
        digit.transform.r[3] = Vec4{position.x, position.y, position.z, 1.0f};
        digit.position = position;
        std::copy(std::begin(angles), std::end(angles), digit.angles);
    }
}

// 0x8240F8C0
void EntityAvatarPortal_ShiftPicture(const RenderGraphEmitterDesc*, RenderGraphEffects*,
                                              RenderGraphEmitter* emitter, float, void* context)
{
    const float offset = *static_cast<const float*>(context);
    emitter->offsetU = offset;
    Matrix_Translation(&emitter->uvTransform, offset, 0.0f, 0.0f);
}

// 0x8240F8E0
void EntityAvatarPortal_HookPictureEmitters(Entity* entity)
{
    const ModelInstance* const model = Model(entity);
    if (!model || !model->renderGraph->effects)
        return;
    EntityAvatarPortalState& own = Fields(entity);
    struct Picture
    {
        const char* name;
        float* offset;
    };
    const Picture pictures[] = {
        {"file81", &own.actPictureOffset}, {"file82", &own.actPictureOffset}, {"file79", &own.worldPictureOffset}, {"file80", &own.worldPictureOffset}};
    for (const Picture& picture : pictures)
    {
        RenderGraphEmitter* emitter = nullptr;
        RenderGraphEffects_FindEmitters(model->renderGraph->effects, picture.name, 1, &emitter);
        if (emitter)
            RenderGraphEmitter_SetUpdate(emitter, EntityAvatarPortal_ShiftPicture, picture.offset);
    }
}

// 0x8240F9F8
int32_t EntityAvatarPortal_AddIndicators(Entity* entity)
{
    const int32_t type = Fields(entity).indicatorType;
    if (!type)
        return 0;
    int32_t added = 0;
    for (uint32_t slot = 0; slot < kPlayerSlots; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (!player)
            continue;
        HudIndicators_Add(entity->world, entity->world->level->indicators.levelSet, player,
                          reinterpret_cast<Object*>(entity), nullptr, type, 1, 0, nullptr, false);
        added = 1;
    }
    return added;
}

// 0x8240FA80
void EntityAvatarPortal_AddFirstPortalIndicator(Entity* entity)
{
    constexpr int32_t kFirstWorld = 2;
    constexpr uint32_t kFlagFirstAct = 13;
    constexpr int32_t kIndicatorFirstPortal = 37;
    constexpr float kInFront = 2.0f;
    const EntityAvatarPortalState& own = Fields(entity);
    if (own.state != kOpen || own.levelWorld != kFirstWorld || own.levelAct != 1 || PlayerHasFlag(kFlagFirstAct))
        return;
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    const Vec4 position =
        Vec4_Add(entity->position, Vector3_MoveAlongYaw(Vec4{0.0f, 0.0f, 0.0f, 0.0f}, angles[1], kInFront));
    HudIndicators_AddForLocalPlayers(entity, nullptr, kIndicatorFirstPortal, &position);
}

// 0x8240FB50
void EntityAvatarPortal_RequestOpeningCutscene(Entity* entity)
{
    EntityAvatarPortalState& own = Fields(entity);
    if (own.openingCutscene)
    {
        WorldScriptRequests* const block = &entity->world->scriptRequests;
        InlineArray& requests = block->requests;
        auto* const request = static_cast<WorldScriptRequest*>(InlineArray_Push(&requests));
        request->kind = 0;
        request->priority = 0;
        request->assetId = own.openingCutscene;
        InlineArray_Sort(&requests, WorldScriptRequest_ComparePriority);
        WorldScriptRequests_TakeNext(block);
        if (own.openedDialog)
            WorldScriptRequests_RequestDialog(block, &own.openedDialog, 0);
    }
    own.hasAskedForCutscene = 1;
}
