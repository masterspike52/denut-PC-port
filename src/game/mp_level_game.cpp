#include "game/mp_level_game.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <string>
#include <type_traits>

#include "core/array.h"
#include "core/asset_id.h"
#include "core/bit_stream.h"
#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/math.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "core/system_clock.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/inline_array.h"
#include "game/achievements.h"
#include "game/anim_events.h"
#include "game/audio_main.h"
#include "game/camera.h"
#include "game/chal_score_time.h"
#include "game/challenges.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/frontend.h"
#include "game/game_callback3.h"
#include "game/hud_indicators.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/mp_objectives.h"
#include "game/mp_results.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/net_game_fields.h"
#include "game/objects.h"
#include "game/party_slave.h"
#include "game/profiles.h"
#include "game/render_frame.h"
#include "game/replay_recorder.h"
#include "game/replay_saving.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/vehicle_spawn.h"
#include "game/world_challenges.h"
#include "game/world_path.h"
#include "game/worlds.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kGameRecordStart = 1;
constexpr uint16_t kElementStillCamera = 51;
constexpr int kStillCameras = 2;
constexpr uint32_t kStillCameraFlags = 1;
constexpr uint32_t kStillCameraMode = 3;
constexpr float kPi = 3.1415927f; // flt_82109804
constexpr float kNoTime = -1.0f;  // flt_820FF2E8
constexpr int32_t kStartPlayerSlots = 8;
const AssetId kNullAssetId = 0; // 0x82108278, the zero id the start compares with

// The inlined walk to the game's first type 1 record; null without one.
const ChallengeGameRecord* StartRecord(const WorldLevel* level)
{
    const ChallengeGameRecord* record = level->gameRecords;
    while (record && record->type && record->type != kGameRecordStart)
        record = reinterpret_cast<const ChallengeGameRecord*>(reinterpret_cast<const uint8_t*>(record) +
                                                                   record->size);
    return record && record->type == kGameRecordStart ? record : nullptr;
}

// The asset's 16-byte entries of {index, unk08, unk0C, cueHash} go in the level's challengeCues; then it's released.
void FillTable(WorldLevel* level, void* asset)
{
    if (!asset)
        return;
    const uint32_t count = Asset_GetSize(asset) / 16;
    const auto* words = static_cast<const uint32_t*>(asset);
    for (uint32_t i = 0; i < count; ++i, words += 4)
    {
        ChallengeCue& entry = level->challengeCues[words[0]];
        entry.cueHash = words[3];
        entry.unk08 = words[1];
        entry.unk0C = words[2];
    }
    Asset_Release(asset);
}

// The record's 0xB4 asset, in the same form.
void LoadStartTable(WorldLevel* level, const ChallengeGameRecord* record)
{
    FillTable(level, Asset_Get(record->soundTableId ? &record->soundTableId : nullptr, 0));
}

// Online, a player value only takes part while its playersInRound is set and its network object's isAi is 0.
bool TakesPart(const WorldLevel* level, uint32_t value)
{
    if (!g_isOnline)
        return true;
    if (!level->playersInRound[value])
        return false;
    MultiplayerObject* const net = NetPlayer_FindBySlot(static_cast<int32_t>(value));
    return net && static_cast<uint8_t>(PlayerFields(net)->isAi()->GetLocalValue()) == 0;
}
} // namespace

// 0x824FE248. Marks the player as chosen and keeps the asset in its value's score block.
// The Xbox hands it the level's 0x1B60.
void LevelGame_ConfirmPlayerVehicle(WorldLevel* level, const AssetId* id, Profile* player)
{
    if (g_isOnline)
        level->playerSlotReady[Player_SlotFromController(player)] = 1;
    else
        level->playersReady = 1;
    level->playerScores[Session_LookupPlayerValue(player)].vehicleId = *id;
}

// 0x824FC550. Points the multiplayer objects at the level, resets the game and loads "challenge_sfx" into the 0x1B98
// table, then enters state 0. The Xbox hands it the level's 0x1B60.
void LevelGame_Init(WorldLevel* level, GameWorld* world)
{
    MultiplayerObjectCursor cursor;
    for (NetPlayers_Begin(&cursor); !NetPlayers_IsAtEnd(&cursor); ++cursor.current)
    {
        MultiplayerObject* const object = cursor.current->second;
        object->level = level;
        object->goesBackwards = 0;
        object->hasNoRide = 0;
    }

    level->world = world;
    level->netGame = nullptr;
    level->gameIndicators = HudIndicators_CreateSet(&level->indicators, 0);
    level->nextGameId = 0;
    level->unk20B0[0] = 0;
    level->playerSlotCount = 0;
    level->shownRankMode = 1;
    level->shownLowerIsBetter = 1;
    level->playsResultDialog = 1;
    level->leaveDelay = kNoTime;
    level->hasTransitionHold = 0;
    level->holdsWorldGroups = 0;
    level->needsGroupReset = 0;
    level->respawnsVehicles = 0;
    level->givesPrize = 0;
    level->gameCleared = 0;
    level->isRestarting = 0;
    level->gameVehicleId = 0;
    level->unk1DC0 = 0;
    for (ChallengePlayerScores& player : level->playerScores)
    {
        player.time = 0.0f;
        player.score = 0;
        player.medal = 4;
        player.shownTime = 0.0f;
    }

    AssetId id;
    NamedAssets_Find("challenge_sfx", &id);
    FillTable(level, Asset_Get(&id, 0));

    for (auto& camera : level->stillCameras)
    {
        std::memset(&camera, 0, offsetof(std::remove_reference_t<decltype(camera)>, isSet));
        camera.isAdded = 0;
        camera.isSet = 0;
    }
    level->hasRounds = 0;
    LevelGame_SetState(level, 0);
}

// 0x824FE3E0. A player who left drops out of the counts; a removed avatar leaves the game's entities, vehicles and
// indicators. Then every objective gets the message. The Xbox hands it the level's 0x1B60.
void LevelGame_HandleMessage(WorldLevel* level, const WorldMessage* message)
{
    void* const object = static_cast<const WorldMessageObject*>(message)->object;
    if (message->type == kObjMsgLivePlayerLeft)
    {
        const uint32_t value = Session_LookupPlayerValue(static_cast<Profile*>(object));
        if (level->playersInRound[value])
        {
            level->playersInRound[value] = 0;
            Profile* const player = Session_FindPlayerByValue(value);
            if (player && player->isLocal)
                --level->sessionPlayerCount;
            --level->playerCount;
        }
    }
    else if (message->type == kObjMsgSceneAvatarRemoved)
    {
        if (level->playerEntities)
        {
            for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
            {
                if (level->playerEntities[i] == object)
                    level->playerEntities[i] = nullptr;
            }
        }
        for (ChallengePlayer& player : level->players)
        {
            if (player.vehicle == object)
            {
                player.vehicle = nullptr;
                break;
            }
        }
        if (HudIndicatorSet* const set = level->gameIndicators)
        {
            for (int32_t slot = 0; slot < 2; ++slot)
            {
                if (Profile* const player = Session_GetLocalPlayerInSlot(slot, false))
                    HudIndicators_Remove(set, player, static_cast<Object*>(object), nullptr);
            }
        }
    }

    for (uint32_t i = 0; i < level->objectiveGroupCount; ++i)
    {
        ObjectiveGroup& group = level->objectiveGroups[i];
        for (uint32_t j = 0; j < group.objectiveCount; ++j)
        {
            MatchObjective* const objective = group.objectives[j];
            if (!objective)
                continue;
            if (message->type == kObjMsgSceneAvatarRemoved && objective->indicators)
            {
                for (int32_t slot = 0; slot < 2; ++slot)
                {
                    if (Profile* const player = Session_GetLocalPlayerInSlot(slot, false))
                        HudIndicators_Remove(objective->indicators, player, static_cast<Object*>(object), nullptr);
                }
            }
            kObjectiveKinds[objective->kind].handleMessage(objective, message);
        }
    }
}

// 0x824B1740. Online: takes the player counts from the network maps, a team game's sides from the objects, and drops
// the values no network player has. The Xbox hands it the level's 0x1B60.
void LevelGame_SetUpOnlinePlayers(WorldLevel* level)
{
    const size_t count = g_slaveParty->netObjects->objectsByClass.at(1).size();
    const size_t count2 = g_slaveParty->netObjects->localObjectsByClass.at(1).size();
    level->playerCount = static_cast<uint8_t>(count);
    for (int i = 0; i < kStartPlayerSlots; ++i)
    {
        level->playerSides[i] = -1;
        level->playersInRound[i] = 1;
    }
    level->sessionPlayerCount = static_cast<uint8_t>(count2);
    MultiplayerObjectCursor cursor;
    for (NetPlayers_Begin(&cursor); !NetPlayers_IsAtEnd(&cursor); ++cursor.current)
    {
        MultiplayerObject* const object = cursor.current->second;
        if (Multiplayer_IsTeamGame())
        {
            const uint8_t side = static_cast<uint8_t>(object->side);
            level->playerSides[Session_LookupPlayerValue(object->profile)] = side;
        }
    }
    for (int i = 0; i < kStartPlayerSlots; ++i)
    {
        if (!NetPlayer_FindBySlot(i))
            level->playersInRound[i] = 0;
    }
}

// 0x82508050. Online: adds a still camera for each of the first two local players, placed and turned by the
// level's first type 51 element. The Xbox hands it the level's 0x1B60.
void LevelGame_AddStillCameras(WorldLevel* level)
{
    LevelElementLists* const lists = level->world->elementLists;
    const uint16_t id = LevelElements_FindIdByType(lists, kElementStillCamera, true, 0, true);
    if (!id)
        return;
    Vec4 position;
    float angles[3];
    LevelElements_GetPosition(lists, id, &position);
    LevelElements_GetAngles(lists, id, angles);
    angles[0] = -angles[0];
    angles[1] += kPi;
    for (uint32_t slot = 0; slot < kStillCameras; ++slot)
    {
        if (!Session_GetLocalPlayerInSlot(slot, false))
            continue;
        auto& still = level->stillCameras[slot];
        Camera_Init(&still.camera, "MP Challenge Still Camera", kStillCameraFlags);
        still.camera.aspectMode = kStillCameraMode;
        still.isSet = 1;
        still.camera.position = position;
        still.camera.pitch = angles[0];
        still.camera.yaw = angles[1];
        still.camera.roll = angles[2];
        CameraSystem_AddCamera(slot, &still.camera, 0);
        still.isAdded = 1;
    }
}

// 0x824FDC38. Starts the level's multiplayer game from its asset: loads the records, sets up the players and each
// one's start, then enters state 1. The Xbox hands it the level's 0x1B60; with showStart set the start display shows.
void LevelGame_Start(WorldLevel* level, const AssetId* id, int32_t showStart)
{
    level->gameId = *id;
    level->gameRecords = static_cast<const ChallengeGameRecord*>(Asset_Get(id, 1));
    level->showsStartDisplay = showStart;
    level->needsGroupReset = 0;
    level->playsResultDialog = 1;
    level->gameCleared = 0;
    level->addedTime = 0.0f;
    level->clockStopped = 0;
    level->clockHolds = 0;
    // With showStart set and no type 1 record, the Xbox reads the record's 0x2A0 from address 0.
    level->showsEndCountdown = showStart && StartRecord(level)->awardsBingoCard == 0 ? 1 : 0;
    g_levelFlagsOverride = 0;
    level->objectParamsId = StartRecord(level)->objectParamsId;
    level->secondObjectParamsId = StartRecord(level)->secondObjectParamsId;
    level->leaveDelay = kNoTime;
    LoadStartTable(level, StartRecord(level));
    const ChallengeGameRecord* const record = StartRecord(level);
    if (record->blockLimitsId)
        level->blockLimits = Asset_Get(&record->blockLimitsId, 1);

    const uint32_t players = StartRecord(level)->playerCount;
    if (level->playerEntities)
    {
        Mem_Free(level->playerEntities);
        level->playerEntities = nullptr;
    }
    level->playerEntities = static_cast<Entity**>(Mem_AllocZeroed(kStartPlayerSlots * sizeof(Entity*)));
    level->playerSlotCount = kStartPlayerSlots;
    if (g_isOnline)
    {
        level->isTeamGame = Multiplayer_IsTeamGame();
        level->playerSlotReady[0] = 0;
        level->playerSlotReady[1] = 0;
        if (g_matchSettings)
            LevelGame_SetUpOnlinePlayers(level);
        LevelGame_AddStillCameras(level);
    }
    else
    {
        level->isTeamGame = 0;
        level->playerCount = static_cast<uint8_t>(players);
        for (int i = 0; i < kStartPlayerSlots; ++i)
        {
            level->playerSides[i] = -1;
            level->playersInRound[i] = 1;
        }
        level->sessionPlayerCount = static_cast<uint8_t>(players);
        for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
        {
            if (!g_session.players[i])
                g_session.players[i] = g_session.remoteProfiles[i];
            Session_InsertPlayer(g_session.players[i], i);
        }
    }
    if (!level->holdsWorldGroups)
    {
        EntityGroupPauses_HoldOrRelease(&level->world->holds, 0xFFFF, 0);
        level->holdsWorldGroups = 1;
    }
    level->playersReady = 0;
    level->resumeState = 0;
    level->nextState = 0;
    level->gameVehicleId = StartRecord(level)->vehicleId;

    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
    {
        Profile* const player = g_session.players[i];
        const uint32_t value = Session_LookupPlayerValue(player);
        if (!TakesPart(level, value))
            continue;
        const AssetId* vehicle = &level->gameVehicleId;
        Entity* entity = nullptr;
        if (player && !player->isAI && static_cast<uint32_t>(player->padIndex) < 4)
            entity = level->world->players[player->padIndex].entity;
        ChallengePlayerScores& scores = level->playerScores[value];
        if (entity)
        {
            level->playerEntities[value] = entity;
            scores.hadEntity = 1;
            scores.startPosition = entity->position;
            scores.finishWait = 0.0f;
            scores.startEnclosedArea = entity->area;
            Entity_GetWorldAngles(entity, scores.startAngles);
        }
        else
        {
            scores.hadEntity = 0;
        }
        if (!*vehicle && entity && entity->fallbackBlueprintId)
            vehicle = &entity->fallbackBlueprintId;
        const ChallengeGameRecord* const start = StartRecord(level);
        level->gameRef = start ? start->gameRef : 0;
        if (!entity)
            continue;
        if (showStart && !level->isRestarting)
            IngameView_ShowChallengeStart(player, id, vehicle, Movie_SameAsset(&level->nextGameId, &kNullAssetId));
        else
            LevelGame_ConfirmPlayerVehicle(level, vehicle ? vehicle : &kNullAssetId, player);
    }
    if (level->gameState != 1)
        level->gameState = 1;
}

namespace
{
constexpr int32_t kObjMsgBanjoActorGruntbotChallengeSetup = 172; // objMsgId_Banjo_Actor_Gruntbot_ChallengeSetup
constexpr int32_t kGameRecordLink = 2;
constexpr int32_t kFirstObjectiveRecord = 4;
constexpr uint32_t kOnlineSlots = 2;
constexpr uint32_t kPlayerValues = 8;
constexpr uint32_t kSides = 2;

struct GruntbotChallengeSetupMessage : WorldMessage
{
    int32_t gameRef; // 0x04, the level's gameRef
    int32_t targetLimit;       // the start record's gruntbotSetup
};

// A type 2 record's fields.
struct LinkRecord
{
    int32_t unk00;
    int32_t unk04;
    int32_t unk08;
    int32_t size;            // 0x0C, its size
    int32_t resultRule;      // 0x10
    int32_t group;           // 0x14, the group it follows
    float timeLimit;         // 0x18
    int32_t passesUndecided; // 0x1C
    int32_t passGroup;       // 0x20
    int32_t failGroup;       // 0x24
    int32_t moodResult;      // 0x28
    int32_t showsCountdown;  // 0x2C
};

const ChallengeGameRecord* NextGameRecord(const ChallengeGameRecord* record)
{
    return reinterpret_cast<const ChallengeGameRecord*>(reinterpret_cast<const uint8_t*>(record) +
                                                               record->size);
}

// Type 0 records end the list; types 1 and 2 are the start and the links.
bool IsObjectiveRecord(const ChallengeGameRecord* record)
{
    return record->type != kGameRecordStart && record->type != kGameRecordLink;
}

// The first record after this one that passes the test, or null at the end. The Xbox then reads from null.
template <typename Test>
const ChallengeGameRecord* FindAfter(const ChallengeGameRecord* record, Test test)
{
    for (record = NextGameRecord(record); record && record->type; record = NextGameRecord(record))
    {
        if (test(record))
            return record;
    }
    return nullptr;
}
} // namespace

// 0x824FFB80. Sets up the group at the index with an objective for each type 4 and up record of its id. The Xbox
// starts that walk past the first record; objectives is left alone without any.
void LevelGame_SetUpObjectiveGroup(WorldLevel* level, uint32_t index, int32_t id)
{
    ObjectiveGroup& group = level->objectiveGroups[index];
    group.isRunning = 0;
    group.endsNow = 0;
    group.groupId = id;
    for (uint32_t i = 0; i < kPlayerValues; ++i)
    {
        group.scores[i] = 0;
        group.scorePairs[i][0] = 0;
        group.scorePairs[i][1] = 0;
        group.results[i] = 0;
        group.resultsReported[i] = 0;
    }
    const auto inGroup = [id](const ChallengeGameRecord* record)
    { return IsObjectiveRecord(record) && record->groupId == id; };
    uint32_t count = 0;
    for (const ChallengeGameRecord* record = level->gameRecords; record && record->type;
         record = NextGameRecord(record))
    {
        if (inGroup(record))
            ++count;
    }
    group.objectiveCount = count;
    if (count)
        group.objectives = static_cast<MatchObjective**>(
            Mem_Alloc(count * sizeof(MatchObjective*)));
    group.startTime = 0;
    group.hasTimeLimit = 0;
    group.playedTimeUpCue = 0;
    group.elapsedTime = 0.0f;
    group.timeLimit = 0.0f;
    GameWorld* const world = level->world;
    const ChallengeGameRecord* record = level->gameRecords;
    for (uint32_t i = 0; i < group.objectiveCount; ++i)
    {
        record = FindAfter(record, inGroup);
        const int32_t kind = record->type - kFirstObjectiveRecord;
        auto* const objective =
            static_cast<MatchObjective*>(Mem_AllocZeroed(kObjectiveKinds[kind].size));
        objective->kind = kind;
        objective->combineMode = record->combineMode;
        objective->groupId = id;
        objective->world = world;
        objective->indicators = nullptr;
        objective->isSetUp = 0;
        objective->hasStarted = 0;
        std::fill(std::begin(objective->results), std::end(objective->results), 0);
        kObjectiveKinds[objective->kind].init(objective);
        group.objectives[i] = objective;
    }
}

// 0x824FFD58. Makes the level's 0x1DD0 entries from its type 2 records. The Xbox counts from the first record but
// fills from the one after it.
void LevelGame_CreateGroupLinks(WorldLevel* level)
{
    uint32_t count = 0;
    for (const ChallengeGameRecord* record = level->gameRecords; record && record->type;
         record = NextGameRecord(record))
    {
        if (record->type == kGameRecordLink)
            ++count;
    }
    level->groupLinkCount = count;
    level->groupLinks = nullptr;
    if (count)
        level->groupLinks = static_cast<ObjectiveGroupLink*>(Mem_Alloc(count * sizeof(ObjectiveGroupLink)));
    const ChallengeGameRecord* record = level->gameRecords;
    for (uint32_t i = 0; i < level->groupLinkCount; ++i)
    {
        record = FindAfter(record, [](const ChallengeGameRecord* r) { return r->type == kGameRecordLink; });
        const auto* const link = reinterpret_cast<const LinkRecord*>(record);
        ObjectiveGroupLink& entry = level->groupLinks[i];
        entry.groupId = link->group;
        entry.timeLimit = link->timeLimit;
        entry.nextGroupOnPass = link->passGroup;
        entry.nextGroupOnFail = link->failGroup;
        entry.combineMode = link->resultRule;
        entry.moodResult = link->moodResult;
        entry.hasCountdown = link->showsCountdown != 0;
        entry.passesWhenUndecided = link->passesUndecided != 0;
    }
}

// 0x824FFEB8. State 1: online it waits until each chosen slot's network player is ready, then sets the game up from
// the start record and moves to state 2, or to 4 while isRestarting is set. The Xbox uses the start record unchecked.
void LevelGame_StepWaitForPlayersReady(WorldLevel* level)
{
    if (g_isOnline)
    {
        LevelGame_CreateNetGame(level);
        uint32_t chosen = 0;
        for (uint32_t i = 0; i < kOnlineSlots; ++i)
        {
            if (level->playerSlotReady[i])
                ++chosen;
        }
        uint32_t ready = 0;
        MultiplayerObjectCursor cursor;
        for (LocalNetPlayers_Begin(&cursor); !LocalNetPlayers_IsAtEnd(&cursor); ++cursor.current)
        {
            if (static_cast<uint8_t>(PlayerFields(cursor.current->second)->isAi()->GetLocalValue()) == 0)
                ++ready;
        }
        if (chosen == ready)
            level->playersReady = 1;
    }
    if (!level->playersReady)
        return;

    g_lastGameResult = 3;
    const ChallengeGameRecord* const start = StartRecord(level);
    std::copy(std::begin(start->medalMarks), std::end(start->medalMarks), level->medalMarks);
    level->showsMedals = !start->hasNoMedals && !g_isOnline ? 1 : 0;
    level->finishCountdownRunning = 0;
    level->finishTimeLeft = 0.0f;
    level->rankMode = start->rankMode;
    level->playersPlaced = 0;
    level->timeLimit = start->timeLimit;
    level->roundIndex = 0;
    level->gameTime = start->timeLimit;
    level->lastStartedRound = 0;
    level->roundStartTime = 0;
    level->scoreRefreshTime = 0;
    level->roundEndTime = 0;
    level->onlinePlayerCount = static_cast<uint32_t>(MultiplayerObjectMaps_Get(g_slaveParty->netObjects->objectsByClass, 1).size());
    level->fastestPlayer = 0;
    level->showsGameTime = 1;
    level->queuedTimeRunningOutDialog = 0;
    level->queuedFinishDialog = 0;
    Multiplayer_GetPlayTimer()->state = 0;
    PausableTimer_Run(Multiplayer_GetPlayTimer());
    level->gameEndlessResources = start->endlessResources;
    const uint8_t flag = start->wheelsNotDriven != 0;
    std::fill(std::begin(level->playerControlsLocked), std::end(level->playerControlsLocked), flag);
    level->controlsLocked = flag;
    std::fill(std::begin(level->playerFlightBlocked), std::end(level->playerFlightBlocked), uint8_t{0});
    level->flightBlocked = 0;

    Array* ids = Array_Create(sizeof(int32_t), 10);
    for (const ChallengeGameRecord* record = level->gameRecords; record && record->type;
         record = NextGameRecord(record))
    {
        if (!IsObjectiveRecord(record))
            continue;
        const int32_t* const begin = reinterpret_cast<const int32_t*>(ids->begin);
        const int32_t* const end = reinterpret_cast<const int32_t*>(ids->end);
        if (std::find(begin, end, record->groupId) == end)
            *static_cast<int32_t*>(Array_Push(&ids)) = record->groupId;
    }
    level->objectiveGroupCount = Array_Count(ids);
    if (level->objectiveGroupCount)
        level->objectiveGroups =
            static_cast<ObjectiveGroup*>(Mem_Alloc(level->objectiveGroupCount * sizeof(ObjectiveGroup)));
    for (uint32_t i = 0; i < level->objectiveGroupCount; ++i)
        LevelGame_SetUpObjectiveGroup(level, i, reinterpret_cast<const int32_t*>(ids->begin)[i]);
    Mem_Free(ids);
    LevelGame_CreateGroupLinks(level);

    for (auto& side : level->sides)
        side.playerCount = 0;
    for (uint32_t i = 0; i < kPlayerValues; ++i)
    {
        ChallengePlayerScores& scores = level->playerScores[i];
        ChallengePlayer& place = level->players[i];
        scores.isPlaying = 0;
        place.sideScores[0] = 0;
        place.sideScores[1] = 0;
        place.hasFinished[0] = 0;
        place.side = -1;
        place.position = Vec4{};
        place.color = 0;
        place.profile = nullptr;
        place.place = 0;
        place.finishedRound = 0;
        place.finishTime = 0;
        place.vehicle = nullptr;
        std::fill(std::begin(place.angles), std::end(place.angles), 0.0f);
        place.seatKind = 1;
        place.endCountdownShown = 0;
        place.endCountdownDone = 0;
        place.finishScoreSent = 0;
        place.allowsScoreScenes = 1;
        place.scoreTimeShown = 0;
        place.wantsFinishPositions = 0;
        place.refreshesFinishPositions = 0;
        place.finishPositionsShown = 0;
        place.finishPositionsTime = 0;
        if (g_isOnline)
        {
            if (MultiplayerObject* const net = NetPlayer_FindBySlot(static_cast<int32_t>(i)))
            {
                scores.isPlaying = 1;
                if (Multiplayer_IsTeamGame())
                {
                    const uint8_t side = static_cast<uint8_t>(net->side);
                    place.side = side;
                    ++level->sides[side].playerCount;
                }
                uint32_t colour;
                place.color = static_cast<int32_t>(*NetPlayer_GetColour(&colour, net));
                place.profile = net->profile;
            }
        }
        scores.result = 0;
        scores.gameEnded = 0;
        level->playersDone[i] = 0;
        scores.score = 0;
        scores.time = g_isOnline ? 0.0f : StartRecord(level)->timeLimit;
        scores.medal = 4;
        scores.finishWait = 0.0f;
        level->placedPlayers[i] = -1;
        scores.place = 0;
    }

    const uint32_t rule = static_cast<uint32_t>(start->targetScoreRule);
    const int32_t target = start->targetScore;
    for (uint32_t i = 0; i < kSides; ++i)
    {
        auto& side = level->sides[i];
        side.score = 0;
        if (rule == 0)
            side.targetScore = target;
        else if (rule == 1)
            side.targetScore = side.playerCount * target;
        side.finishedScore = 0;
        side.finishedCount = 0;
        side.allFinished = 0;
        side.slowestTime = 0.0f;
        const bool alone = Multiplayer_IsCoopGame() && i == 1 && level->rankMode == 1 && !level->sides[1].playerCount;
        side.hasNoPlayers = alone;
        if (alone)
        {
            side.allFinished = 1;
            side.score = side.targetScore;
        }
    }

    GruntbotChallengeSetupMessage message;
    WorldMessage_Init(&message, kObjMsgBanjoActorGruntbotChallengeSetup);
    message.gameRef = level->gameRef;
    message.targetLimit = start->gruntbotSetup;
    GameWorld* const world = level->world;
    for (WorldActorEntry* entry = world->actors; entry < world->actorsEnd; ++entry)
        entry->actor->HandleMessage(&message);

    if (level->isRestarting)
    {
        if (level->gameState != 4)
            level->gameState = 4;
    }
    else if (level->gameState != 2)
    {
        level->gameState = 2;
        if (LevelScript* const script = Level_CurrentScript())
            LevelScript_ReleaseRecording(script);
    }
}

// 0x824FF0A8
void LevelGame_LockPlayerControls(WorldLevel* level, Profile* player, uint8_t value)
{
    if (player)
        level->playerControlsLocked[Session_LookupPlayerValue(player)] = value;
    else
        std::fill(std::begin(level->playerControlsLocked), std::end(level->playerControlsLocked), value);
    level->controlsLocked = value;
}

// 0x824FF118
void LevelGame_SetFlightBlocked(WorldLevel* level, Profile* player, uint8_t value)
{
    if (player)
        level->playerFlightBlocked[Session_LookupPlayerValue(player)] = value;
    else
        std::fill(std::begin(level->playerFlightBlocked), std::end(level->playerFlightBlocked), value);
    level->flightBlocked = value;
}

// 0x824FEB30
void LevelGame_GetSideInfo(const WorldLevel* level, int32_t side, int32_t* score, int32_t* place,
                                uint32_t* colour, char16_t* name, size_t nameSize)
{
    if (!level->gameId)
        return;
    *score = level->sides[side].score;
    *place = level->sides[side].place;
    *colour = g_playerColours[g_sideColours[side]];
    const std::u16string text = side ? g_gruntysGangName : g_banjosBearsName;
    WString_CopyS(name, nameSize, text.c_str());
}

// 0x824FE7C8
void LevelGame_GetPlayerInfo(const WorldLevel* level, int32_t value, bool* valid, bool* local,
                                uintptr_t* entity, int32_t* score, int32_t* medal, uint32_t* place, int32_t* side,
                                int32_t* colour, char16_t* name, size_t nameSize, uint64_t* xuid)
{
    *valid = false;
    if (!level->gameId || !g_session.hasFirstPlayer)
        return;
    Profile* const first = g_session.players[0];
    const bool online = g_isOnline != 0;

    Profile* player = nullptr;
    if (online)
    {
        player = level->players[value].profile;
        *valid = level->playerScores[value].isPlaying && player;
        if (player && player->isLocal && player->isAI)
            *valid = false;
    }
    else if (value < level->playerCount)
    {
        player = Session_FindPlayerByValue(value);
        Entity* const own = level->playerEntities ? level->playerEntities[value] : nullptr;
        *valid = player && own && Entity_IsLocalHumanPlayer(own);
    }
    *local = player && player == first;
    if (!*valid)
        return;

    if (entity)
    {
        *entity = 0;
        if (g_isOnline)
        {
            if (player)
            {
                auto* const net = static_cast<PlayerNetObject*>(NetPlayer_FindByProfile(player));
                if (net && net->HasEntity())
                    *entity = reinterpret_cast<uintptr_t>(net->GetEntity());
            }
        }
        else if (level->playerEntities && value >= 0 && value < level->playerCount)
        {
            *entity = reinterpret_cast<uintptr_t>(level->playerEntities[value]);
        }
    }
    *score = level->playerScores[value].score;
    *medal = level->playerScores[value].medal;
    if (g_isOnline)
    {
        *side = level->players[value].side;
        *place = static_cast<uint32_t>(level->players[value].place);
        *colour = level->players[value].color;
    }
    if (!player)
        return;

    // The Xbox widens the user name a byte at a time.
    std::u16string text;
    for (const char c : player->userName)
        text.push_back(static_cast<char16_t>(static_cast<uint8_t>(c)));
    WString_CopyS(name, nameSize, text.c_str());
    *xuid = 0;
    if (!player->isLocal || (player->multiplayerPrivilege && !player->isSignedOut && !player->isGuest && !player->isAI))
        *xuid = player->xuid;
}

namespace
{
constexpr uint16_t kElementPlayerSpawn = 4;
constexpr uint16_t kElementCompetitorSpawn = 21;
constexpr AssetId kLastStorageId = 1000; // the ids up to it are the player's own blueprints
constexpr int32_t kObjMsgAvatarSetEnclosedArea = 59; // objMsgId_Avatar_SetEnclosedArea
constexpr int32_t kSpawnedEntity = 2;
constexpr int32_t kVehicleKinds[] = {2, 4, 8};

struct WorldMessageSetEnclosedArea : WorldMessage // 8 bytes on the Xbox
{
    int32_t area; // 0x04, the area, 0 for none
};

GameWorld* EntityWorld(const Entity* entity)
{
    return reinterpret_cast<GameWorld*>(entity->world);
}

// The spawner keeps the objects as 32-bit addresses.
int32_t AddressOf(const Entity* entity)
{
    return static_cast<int32_t>(Caff_Address(entity));
}
} // namespace

// 0x82549318. Whether the type 21 element is the player's online: by a type 4 element on its owner's list whose
// spawnId is the player's value, or without an owner by the net object's aiNumber.
bool LevelGame_IsSpawnOfOnlinePlayer(GameWorld* world, Profile* player, const LevelElementCompetitorSpawn* element,
                                     MultiplayerObject** found)
{
    const uint32_t value = Session_LookupPlayerValue(player);
    if (found)
        *found = nullptr;
    MultiplayerObject* const net = NetPlayer_FindBySlot(static_cast<int32_t>(value));
    if (!net)
        return false;
    const LevelElementLists* const lists = world->elementLists;
    if (element->groupElementId)
    {
        if (static_cast<uint8_t>(PlayerFields(net)->isAi()->GetLocalValue()))
            return false;
        const auto* const owner = static_cast<const LevelElementGroup*>(LevelElements_FindById(lists, element->groupElementId));
        const auto* const ids = reinterpret_cast<const Array*>(Caff_Pointer(owner->memberIds));
        for (uint32_t i = 0; i < Array_Count(ids); ++i)
        {
            const auto* const other = static_cast<const LevelElementPlayerSpawn*>(
                LevelElements_FindById(lists, *static_cast<const uint16_t*>(Array_At(ids, i))));
            if (other->type == kElementPlayerSpawn && static_cast<uint32_t>(other->spawnId) == value)
                return true;
        }
        return false;
    }
    if (!static_cast<uint8_t>(PlayerFields(net)->isAi()->GetLocalValue()) || net->aiNumber != element->spawnId)
        return false;
    if (found)
        *found = net;
    return true;
}

// 0x82500D98. Offline with hasEntity and the start's usesPlayersVehicle set it spawns the player's own blueprint, else
// the blueprint as it is. The Xbox doesn't check for the start record; everything from rider on goes to the spawner.
Entity* LevelGame_SpawnVehicle(WorldLevel* level, Profile* player, const AssetId* blueprint,
                                        bool hasEntity, const Vec4* position, const Vec4* rotation, Entity* rider,
                                        Entity* thirdRider, Entity* secondRider, int32_t gameRef, uint8_t staysAfterGame, int32_t typeBits,
                                        uint16_t elementId)
{
    Entity* vehicle = nullptr;
    if (hasEntity && StartRecord(level)->usesPlayersVehicle && !g_isOnline)
    {
        PlayerBlueprintSpawner spawn(level->world, position, rotation);
        spawn.player = player;
        spawn.staysAfterGame = staysAfterGame != 0;
        spawn.driver = AddressOf(rider);
        spawn.isCentred = 1;
        spawn.secondRider = AddressOf(secondRider);
        spawn.passenger = AddressOf(thirdRider);
        spawn.gameRef = gameRef;
        spawn.typeBits = typeBits;
        spawn.elementId = elementId;
        spawn.blueprintId = *blueprint;
        vehicle = PlayerBlueprintSpawner_Spawn(&spawn);
    }
    else
    {
        void* const asset = *blueprint && *blueprint <= kLastStorageId
                                ? Storage_LoadAssetSync(blueprint, player, 0, 0, 0)
                                : Asset_Get(blueprint, 1);
        // A BlueprintAssetSpawner on the Xbox, which releases the asset as it goes.
        BlueprintSpawner spawn(level->world, position, rotation);
        spawn.blueprint = static_cast<const VehicleBlueprint*>(asset);
        spawn.modelBlocks = nullptr;
        spawn.makesLooseBlocks = 1;
        spawn.isRaised = 1;
        spawn.isCentred = 1;
        spawn.gameRef = gameRef;
        spawn.staysAfterGame = staysAfterGame != 0;
        spawn.player = player;
        spawn.typeBits = typeBits;
        spawn.elementId = elementId;
        spawn.driver = AddressOf(rider);
        spawn.secondRider = AddressOf(secondRider);
        spawn.passenger = AddressOf(thirdRider);
        const AssetId id = *blueprint;
        vehicle = BlueprintSpawner_Spawn(&spawn);
        if (vehicle)
            vehicle->spawnBlueprintId = id;
        if (asset)
            Asset_Release(asset);
    }
    if (vehicle)
        vehicle->hasNoDrivenWheels = StartRecord(level)->wheelsNotDriven != 0;
    return vehicle;
}

// 0x82500B28. Sets the entity's enclosed area from the type 21 element, then with the start's seatsPlayerInVehicle puts
// it in the vehicle by the first kind it has room for; else moves it to the start's element or position, unless zero.
void LevelGame_PlacePlayer(WorldLevel* level, Entity* entity, uint32_t value, Entity* vehicle,
                                     const Vec4* position, const float* angles, uint16_t elementId)
{
    if (!Entity_IsLocalHumanPlayer(entity))
        return;
    if (elementId)
    {
        const auto* const element =
            static_cast<const LevelElementCompetitorSpawn*>(LevelElements_FindById(EntityWorld(entity)->elementLists, elementId));
        WorldMessageSetEnclosedArea message;
        WorldMessage_Init(&message, kObjMsgAvatarSetEnclosedArea);
        message.area = element->areaId;
        reinterpret_cast<WorldActorObject*>(entity)->HandleMessage(&message);
        if (!element->areaId)
            EnclosedAreas_RemoveEntity(&EntityWorld(entity)->enclosedAreas, entity);
    }
    const ChallengeGameRecord* const record = StartRecord(level);
    if (vehicle && record->seatsPlayerInVehicle)
    {
        for (const int32_t kind : kVehicleKinds)
        {
            if (!Vehicle_CountPlaces(vehicle, kind, 1, 0))
                continue;
            Vehicle_SetRider(vehicle, entity, kind, nullptr, 1);
            level->players[value].seatKind = kind;
            return;
        }
        Entity_MoveToPosition(entity, position, angles, 0, 0);
        return;
    }
    if (record->playerElementId)
    {
        const LevelElement* const start =
            LevelElements_FindById(level->world->elementLists, static_cast<uint16_t>(record->playerElementId));
        const Vec4 at{start->position[0], start->position[1], start->position[2], 0.0f};
        Entity_MoveToPosition(entity, &at, start->anglesAndScale, 0, 0);
        return;
    }
    if (position->x == 0.0f && position->y == 0.0f && position->z == 0.0f)
        return;
    Entity_MoveToPosition(entity, position, angles, 0, 0);
}

// 0x82500FC8
void Vehicle_HoldAt(Entity* vehicle, const Vec4& position, const float* angles)
{
    vehicle->hasNewTarget = 1;
    vehicle->stopsActuator = 1;
    vehicle->holdsTarget = 0;
    vehicle->movesToTarget = 1;
    vehicle->turnsToTarget = 1;
    vehicle->targetLinearDamping = 1.0f;
    vehicle->targetLinearSmoothing = 0.0f;
    vehicle->targetLinearPeriod = 0.2f;
    vehicle->targetAngularDamping = 1.0f;
    vehicle->targetTorqueSmoothing = 0.0f;
    vehicle->targetAngularPeriod = 0.2f;
    vehicle->targetPosition = position;
    vehicle->targetRotation = Quat_Normalize(Quat_FromEuler(angles));
    vehicle->targetForceScale = Vec4{1.0f, 0.0f, 1.0f, 1.0f};
}

namespace
{
constexpr uint32_t kGroupTypesOut = 0x80;
constexpr uint32_t kGroupTypesReset = 0x10000;
constexpr uint32_t kSceneObjectEndsOnReset = 0x1000;

// The groups the start record adds back on a reset, 0 without one.
uint32_t StartGroups(const WorldLevel* level)
{
    const ChallengeGameRecord* const record = StartRecord(level);
    return record ? record->resetGroups : 0;
}

// Runs the world's elements with the arguments World_RunElementLists takes after the lists.
void RunElements(GameWorld* world, uint32_t mask, uint32_t groups, uint32_t excluded, bool all)
{
    World_RunElementLists(world, world->elementLists->lowIds, world->elementLists->highIds, mask, groups, excluded, all);
}
} // namespace

// 0x825096F0. Takes out the world's 0x10000 types and runs them again, but for the start's groups; outside demo
// builds it also has the world post its type 68 message.
void LevelGame_RespawnResetTypes(WorldLevel* level)
{
    GameWorld* const world = level->world;
    if (!g_demoFlag[0])
        world->physics.resetsBreakables = 1;
    const uint32_t groups = StartGroups(level);
    World_RemoveMatchingObjects(world, 0, kGroupTypesReset, true);
    RunElements(world, 0, kGroupTypesReset, groups, false);
}

// 0x824FCA88. Runs the game's groups, takes out the 0x80 types, makes the start's two objects, takes out the start's
// groups, runs the 0x540 entries for the game's groups and tells the world its objects are ready.
void LevelGame_InitialiseObjects(WorldLevel* level)
{
    GameWorld* const world = level->world;
    const uint32_t groups = level->gameRef;
    const uint32_t start = StartGroups(level);
    RunElements(world, groups, 0, 0, false);
    LevelGame_RespawnResetTypes(level);
    World_RemoveMatchingObjects(world, 0, kGroupTypesOut, true);
    level->groupTypesOut = 1;
    if (level->objectParamsId)
        World_CreateObjectFromParams(&level->objectParamsId, world);
    if (level->secondObjectParamsId)
        World_CreateObjectFromParams(&level->secondObjectParamsId, world);
    if (start)
        World_RemoveMatchingObjects(world, start, 0, true);
    World_CreateCheckpointPaths(world, groups);
    level->needsGroupReset = 1;
    alignas(16) uint8_t message[0x30];
    WorldMessage_Init(message, kObjMsgBanjoChallengeObjectsInitialised);
    World_SendToObjects(world, message);
    WorldMessages_Post(world, message);
}

// 0x82500900. State 7: once the game's net object is ready (offline at once), takes out an entity of each of the
// start's removedObjectTypeNames, sets the groups up once and, online, runs the deferred elements; then state 8.
void LevelGame_StepInitialiseObjects(WorldLevel* level)
{
    if (g_isOnline && !level->netGame->isHostReady)
        return;
    if (level->gameRecords)
    {
        GameWorld* const world = level->world;
        for (int32_t k = 0; k < 8; ++k)
        {
            const ChallengeGameRecord* const record = StartRecord(level);
            const int32_t type = record ? ObjType_FindByName(record->removedObjectTypeNames[k]) : 0;
            if (!type)
                break;
            for (WorldActorEntry* entry = world->actors; entry < world->actorsEnd; ++entry)
            {
                if (entry->type != type)
                    continue;
                const auto* const object = reinterpret_cast<const WorldEntityObject*>(entry->actor);
                if (object->leavingGameRef || !object->gameRef)
                    continue;
                level->removedObjectIds[level->removedObjectCount] = object->elementId;
                if (level->removedObjectIds[level->removedObjectCount])
                {
                    Entity_RemoveWithChildren(reinterpret_cast<Entity*>(entry->actor), 0);
                    ++level->removedObjectCount;
                    break;
                }
            }
        }
        if (!level->needsGroupReset)
        {
            if (g_isOnline)
            {
                g_deferredElementIds.clear();
                g_runsDeferredElements = 0;
                g_deferredRun = 0;
            }
            LevelGame_InitialiseObjects(level);
            if (g_isOnline && g_lobby && g_lobby->DefersLevelElements() && SlaveParty_IsHosting())
            {
                g_runsDeferredElements = 1;
                LevelElements_RunDeferred(world);
                g_runsDeferredElements = 0;
            }
        }
    }
    level->gameState = 8;
}

// 0x824FCBB8. Ends the scene objects flagged 0x1000; then, while the groups need it or with force, takes out the
// game's groups and what they made, runs the start's again and puts the 0x80 types back.
void LevelGame_RestoreLevelObjects(WorldLevel* level, bool force, bool reset)
{
    GameWorld* const world = level->world;
    const uint32_t groups = level->gameRef;
    for (SceneListObject::Link* link = world->sceneObjects.next; link; link = link->next)
    {
        SceneListObject* const object = SceneListObject::FromLink(link);
        if (object->typeBits & kSceneObjectEndsOnReset)
            SceneListObject_QueueDestroy(object);
    }
    if (!level->needsGroupReset && !force)
        return;
    World_RemoveMatchingObjects(world, groups, 0, false);
    World_DestroyEffectsWithFlags(world, groups);
    if (reset)
        LevelGame_RespawnResetTypes(level);
    const uint32_t start = StartGroups(level);
    if (start)
        RunElements(world, start, 0, 0, true);
    if (level->groupTypesOut)
    {
        RunElements(world, 0, kGroupTypesOut, start, false);
        level->groupTypesOut = 0;
    }
    if (level->gameIndicators)
        HudIndicators_RemoveGroups(level->gameIndicators, groups);
    WorldLevel* const owner = world->level;
    auto* end = InlineArray_End<LevelElementDialogEventEntry>(owner->dialogEvents);
    for (auto* entry = InlineArray_Begin<LevelElementDialogEventEntry>(owner->dialogEvents); entry < end; ++entry)
    {
        if (entry->gameRef & groups)
        {
            InlineArray_Remove(&owner->dialogEvents, entry);
            --entry;
            --end;
        }
    }
    HudIndicators_RemoveGroups(owner->indicators.levelSet, groups);
    if (!g_isOnline)
        World_RemoveLocalVehicles(world, nullptr, 0);
    for (WorldPath* entry = world->paths; entry;)
    {
        WorldPath* const current = entry;
        entry = entry->next;
        if ((!groups && !current->groupMask) || (current->groupMask & groups))
            WorldPath_Destroy(current);
    }
    level->needsGroupReset = force;
}

// 0x825026D8. Marks the objects of the start record's two named types with its two named indicators, for each
// local player; a marked object with isFadedFirst set gets its indicator turned off again.
void LevelGame_AddObjectIndicators(WorldLevel* level)
{
    const ChallengeGameRecord* const record = StartRecord(level);
    const int32_t type = record ? ObjType_FindByName(record->objectTypeName) : 0;
    const int32_t type2 = record ? ObjType_FindByName(record->secondObjectTypeName) : 0;
    const int32_t indicator = record ? HudIndicators_FindTypeByName(record->indicatorTypeName) : 0;
    const int32_t indicator2 = record ? HudIndicators_FindTypeByName(record->secondIndicatorTypeName) : 0;
    const uint32_t groups = static_cast<uint32_t>(level->gameRef);
    GameWorld* const world = level->world;
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (!player || !((type && indicator) || (type2 && indicator2)))
            continue;
        for (WorldObjectEntry* entry = InlineArray_Begin<WorldObjectEntry>(world->objects);
             entry < InlineArray_End<WorldObjectEntry>(world->objects); ++entry)
        {
            WorldEntityObject* const object = entry->object;
            bool marked = false;
            if (object->tag == type && indicator)
            {
                HudIndicators_Add(world, level->gameIndicators, player, reinterpret_cast<Object*>(object), nullptr,
                                  indicator, 1, groups, nullptr, false);
                marked = true;
            }
            if (object->tag == type2 && indicator2)
            {
                HudIndicators_Add(world, level->gameIndicators, player, reinterpret_cast<Object*>(object), nullptr,
                                  indicator2, 1, groups, nullptr, false);
                marked = true;
            }
            auto* const entity = reinterpret_cast<Entity*>(object);
            if (marked && entity->isFadedFirst)
                HudIndicators_SetActiveForLocalPlayers(entity, level->gameIndicators, 0);
        }
    }
}

// 0x824FCFD0. State 6: each player's type 21 element spawns its assets and vehicle; with placeEntities the entity is
// put in place unless the element spawned it. The Xbox checks neither the net object, the vehicle nor the start record.
void LevelGame_SpawnPlayerVehicles(WorldLevel* level, bool placeEntities)
{
    GameWorld* const world = level->world;
    LevelElementLists* const lists = world->elementLists;
    const auto mask = static_cast<uint32_t>(level->gameRef);
    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
    {
        Profile* const player = g_session.players[i];
        const uint32_t value = Session_LookupPlayerValue(player);
        Entity* const before = level->playerEntities[value];
        MultiplayerObject* found = nullptr;
        Entity* vehicle = nullptr;
        bool place = true;
        // The Xbox fills the position from v77, zero; the angles are flt_82105ED0's.
        Vec4 position{0.0f, 0.0f, 0.0f, 0.0f};
        float angles[3] = {0.0f, 0.0f, 0.0f};

        LevelElementCompetitorSpawn* element = nullptr;
        uint16_t id = LevelElements_FindIdByType(lists, kElementCompetitorSpawn, true, mask, false);
        while (id)
        {
            element = static_cast<LevelElementCompetitorSpawn*>(LevelElements_FindById(lists, id));
            const bool mine = g_isOnline ? LevelGame_IsSpawnOfOnlinePlayer(world, player, element, &found)
                                            : static_cast<uint32_t>(element->spawnId) == value;
            if (mine)
                break;
            id = LevelElements_FindNextIdByType(lists, id, kElementCompetitorSpawn, true, mask);
        }

        if (id)
        {
            LevelElements_GetPosition(lists, id, &position);
            LevelElements_GetAngles(lists, id, angles);
            const LevelElement* const self = LevelElements_FindById(lists, id);
            const auto typeBits = static_cast<uint32_t>(self ? self->typeBits : 0);
            const Vec4 rotation = Quat_Normalize(Quat_FromEuler(angles));
            const uint8_t flag = element->staysAfterGame;
            const auto spawn = [&](const uint32_t* asset, const uint32_t* secondAsset, uint16_t elementId) {
                auto* const object = reinterpret_cast<Entity*>(World_SpawnObjectFromAsset(
                    world, &position, angles, 0.0f, asset, nullptr, *secondAsset ? secondAsset : nullptr, 0, elementId, mask, flag,
                    typeBits));
                if (object)
                    object->driveRulesId = element->miscAssetId;
                return object;
            };
            Entity* const object1 = element->thirdAsset ? spawn(&element->thirdAsset, &element->thirdStrategyAsset, 0) : nullptr;
            Entity* const object2 = element->secondAsset ? spawn(&element->secondAsset, &element->secondStrategyAsset, 0) : nullptr;
            Entity* object3 = nullptr;
            const AssetId* blueprint = &element->blueprint;
            if (element->firstAsset)
            {
                object3 = spawn(&element->firstAsset, &element->firstStrategyAsset, id);
                if (object3 && !element->blueprint)
                {
                    const LevelElement* const again = LevelElements_FindById(lists, id);
                    if (again && again->sitsOnBase)
                        Entity_PlaceByBase(reinterpret_cast<Object*>(object3));
                }
                if (g_isOnline)
                    Entity_SetPlayer(object3, found->profile);
                Entity*& own = level->playerEntities[value];
                if (!own || own->removalLink.prev)
                {
                    own = object3;
                    place = false;
                    level->players[value].seatKind = kSpawnedEntity;
                }
            }
            else if (!element->blueprint || StartRecord(level)->usesPlayersVehicle)
            {
                blueprint = &level->playerScores[value].vehicleId;
            }

            if (*blueprint)
            {
                vehicle = LevelGame_SpawnVehicle(level, player, blueprint,
                                                          Entity_IsLocalHumanPlayer(level->playerEntities[value]) != 0, &position,
                                                          &rotation, object3, object1, object2,
                                                          static_cast<int32_t>(mask), flag,
                                                          static_cast<int32_t>(typeBits), id);
                vehicle->onlineOwner = player;
                ChallengePlayer& placed = level->players[value];
                placed.vehicle = vehicle;
                placed.position = position;
                placed.angles[0] = angles[0];
                placed.angles[1] = angles[1];
                placed.angles[2] = angles[2];
                if (g_isOnline)
                    Vehicle_HoldAt(placed.vehicle, position, angles);
            }
        }

        if (placeEntities && place)
            LevelGame_PlacePlayer(level, before, value, vehicle, &position, angles, id);
    }
}

int32_t g_hasNewProgress = 0; // 0x82E19C08

namespace
{
constexpr int32_t kResultPass = 1;
constexpr int32_t kResultFail = 2;
constexpr int32_t kObjMsgActorMoodReaction = 88; // objMsgId_Actor_MoodReaction
constexpr uint32_t kAchievementPointlessCollector = 1;
constexpr int32_t kFailCue = 24;
constexpr int32_t kFinishedFlagSet = 4;
constexpr float kTimeCounterScale = 10000.0f;

// objMsgId_Actor_MoodReaction, 16 bytes on the Xbox.
struct MoodMessage : WorldMessage
{
    int32_t mood; // 0x04
    int32_t unk08;
    int32_t actsOut; // 0x0C
};

// What LevelGame_RankPlayers sorts, 12 bytes on the Xbox.
struct PlaceEntry
{
    WorldLevel* level;
    uint32_t value;
    uint32_t place;
};

// Shows the player's end countdown while the level has showsEndCountdown set, else marks the player done straight away.
void ShowEndCountdown(WorldLevel* level, Profile* player, const ChallengePlayerScores& scores, bool first,
                      bool byScore)
{
    if (!level->showsEndCountdown || !player || player->isAI)
    {
        level->playersDone[Session_LookupPlayerValue(player)] = 1;
        return;
    }
    const float value = byScore ? static_cast<float>(scores.score) : scores.time;
    LevelGame_ShowResultCountdown(player, first, level, scores.medal, byScore, StartRecord(level)->nameKey,
                               level->showsMedals, value);
}

void SendMood(Entity* entity, int32_t mood)
{
    MoodMessage message;
    WorldMessage_Init(&message, kObjMsgActorMoodReaction);
    message.mood = mood;
    message.unk08 = 1;
    message.actsOut = 1;
    reinterpret_cast<WorldActorObject*>(entity)->HandleMessage(&message);
}
} // namespace

// 0x825038F0. The end countdown's callback, with the level as its context: marks the player done.
void LevelGame_OnResultCountdownDone(GameWorld* context, Profile* player)
{
    reinterpret_cast<WorldLevel*>(context)->playersDone[Session_LookupPlayerValue(player)] = 1;
}

// 0x825536E0. Replaces the player's countdown with the end one, style 4 for a first place and 5 otherwise. The Xbox
// r7 slot is unused and the params' replayGame is left unset (0 in the port).
void LevelGame_ShowResultCountdown(Profile* player, bool first, WorldLevel* level, int32_t medal, bool byScore,
                                const char* name, int32_t showsMedals, float value)
{
    if (IngameView_GetCountdownScene(g_app->layoutStack, player))
        IngameView_HideCountdown(g_app->layoutStack, player, 1);
    ChallengeCountdownParams params{};
    params.onDone = LevelGame_OnResultCountdownDone;
    params.context = reinterpret_cast<GameWorld*>(level);
    params.player = player;
    params.state = first ? 4 : 5;
    params.rating = medal;
    params.result = value;
    params.isScore = byScore;
    params.nameKey = name;
    params.showsMedals = showsMedals;
    params.endsByItself = g_isOnline != 0;
    IngameView_HideScoreTimeAward(player);
    IngameView_ShowCountdown(g_app->layoutStack, player, &params);
}

// 0x824FF188. Keeps the player's best in the start record's game counter: the score, or the time in ten thousandths.
void LevelGame_SaveBestResult(WorldLevel* level, Profile* player)
{
    const ChallengeGameRecord* const record = StartRecord(level);
    const int32_t counter = WorldChallenges_FindGameCounter(record->bestResultCounterName);
    const ChallengePlayerScores& scores = level->playerScores[Session_LookupPlayerValue(player)];
    if (!counter)
        return;
    const auto best = static_cast<uint32_t>(player->counters[counter]);
    uint32_t result;
    if (record->rankMode == 0)
        result = static_cast<uint32_t>(static_cast<int64_t>(scores.time * kTimeCounterScale));
    else if (record->rankMode == 1)
        result = static_cast<uint32_t>(scores.score);
    else
        return;
    const bool better = record->lowerIsBetter == 0 ? best < result : best > result || (!best && result);
    if (!better)
        return;
    player->counters[counter] = static_cast<int32_t>(result);
    Player_NoteProgressTime(player);
}

// 0x82508290. Ends the player's game once at the place, keeping its value at placedPlayers[slot]: shows the countdown,
// then a pass records the challenge's flag, counter and best while a fail only plays cue 24. The Xbox hands it 0x1B60.
void LevelGame_FinishPlayer(WorldLevel* level, Profile* player, uint32_t place, uint32_t slot)
{
    const uint32_t value = Session_LookupPlayerValue(player);
    ChallengePlayerScores& scores = level->playerScores[value];
    scores.place = static_cast<int32_t>(place);
    level->placedPlayers[slot] = static_cast<int32_t>(value);
    const bool byScore = StartRecord(level)->rankMode == 1;
    if (player && !player->isAI)
        IngameView_HideScoreTimeAward(player);
    if (scores.gameEnded)
        return;
    scores.gameEnded = 1;

    if (scores.result == kResultPass)
    {
        if (!place)
        {
            const float spread = std::max(scores.time, level->gameTime) - std::min(scores.time, level->gameTime);
            const float left = StartRecord(level)->finishLimit - spread;
            level->finishTimeLeft = left > 0.0f ? left : 0.0f;
        }
        ShowEndCountdown(level, player, scores, place == 0, byScore);
        Entity* const entity = level->playerEntities[value];
        if (!entity)
            return;
        if (Entity_IsLocalHumanPlayer(entity))
        {
            AssetId id;
            NamedAssets_Find("pointless_collecting", &id);
            if (!Movie_SameAsset(&level->gameId, &id) && !StartRecord(level)->awardsBingoCard)
            {
                const auto kind = static_cast<uint32_t>(scores.medal);
                const int32_t cue = kind < 2 ? 23 : kind == 3 ? 21 : 22;
                if (level->world)
                    LevelGame_PlayCue(level, level->world, cue);
            }
            if (scores.medal > 2 && !StartRecord(level)->hasNoMedals)
            {
                if (!g_isOnline)
                    level->nextGameId = level->gameId;
            }
            else
            {
                const auto flag = static_cast<uint32_t>(WorldChallenges_FindJiggyFlag(level->gameRecords));
                if (StartRecord(level)->awardsBingoCard)
                {
                    if (flag)
                        Player_SetFlag(player, 0, flag, true);
                    Player_AddToGameCounter(player, WorldChallenges_FindGameCounter(StartRecord(level)->winCounterName), 1,
                                                0);
                }
                else if (flag && !(player->flags->data[flag >> 3] & (1 << (flag & 7))))
                {
                    NamedAssets_Find("pointless_collecting", &id);
                    level->givesPrize = !Movie_SameAsset(&level->gameId, &id);
                }
            }
            LevelGame_SaveBestResult(level, player);
        }
        else
        {
            level->playersDone[Session_LookupPlayerValue(player)] = 1;
        }
        Player_SetProgressFlag(g_session.players[0], kFinishedFlagSet, StartRecord(level)->finishedFlag, false);
        g_hasNewProgress = 1;
        SendMood(entity, 2);
    }
    else if (scores.result == kResultFail)
    {
        ShowEndCountdown(level, player, scores, false, byScore);
        Entity* const entity = level->playerEntities[value];
        if (!entity)
            return;
        if (Entity_IsLocalHumanPlayer(entity))
        {
            if (level->world)
                LevelGame_PlayCue(level, level->world, kFailCue);
            if (!g_isOnline)
                level->nextGameId = level->gameId;
        }
        else
        {
            level->playersDone[Session_LookupPlayerValue(player)] = 1;
        }
        SendMood(entity, 3);
    }
}

// 0x82509040. Orders two players for the end: passes, then fails, then the rest; then by the start record's ranking.
int LevelGame_ComparePlaceEntries(const void* a, const void* b)
{
    const auto* const first = static_cast<const PlaceEntry*>(a);
    const auto* const second = static_cast<const PlaceEntry*>(b);
    const WorldLevel* const level = first->level;
    const ChallengePlayerScores& left = level->playerScores[first->value];
    const ChallengePlayerScores& right = level->playerScores[second->value];
    if (left.result != right.result)
    {
        if (!left.result)
            return right.result == kResultPass ? 1 : -1;
        return left.result == kResultFail ? 1 : -1;
    }
    const ChallengeGameRecord* const record = StartRecord(level);
    const int32_t order = record->lowerIsBetter;
    if (record->rankMode == 0)
    {
        if (left.time == right.time)
            return 0;
        if (order == 0)
            return right.time < left.time ? -1 : 1;
        if (order != 1)
            return -1;
        return left.time < right.time ? -1 : 1;
    }
    if (record->rankMode != 1)
        return 0;
    if (left.score == right.score)
    {
        if (left.time == right.time)
            return 0;
        return left.time < right.time ? -1 : 1;
    }
    if (order == 0)
        return right.score < left.score ? -1 : 1;
    if (order == 1)
        return left.score < right.score ? -1 : 1;
    return -1;
}

// 0x82509188. Sorts the players and ends each one's game with a result, numbering places on from the first free slot
// of placedPlayers; tied players share a place. The Xbox hands it the level's 0x1B60.
void LevelGame_RankPlayers(WorldLevel* level)
{
    InlineArray entries;
    InlineArray_Init(&entries, sizeof(PlaceEntry), kStartPlayerSlots, 0);
    uint32_t first = kStartPlayerSlots;
    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
    {
        const uint32_t value = Session_LookupPlayerValue(g_session.players[i]);
        *static_cast<PlaceEntry*>(InlineArray_Push(&entries)) = PlaceEntry{level, value, 0};
        if (level->placedPlayers[value] == -1 && first >= value)
            first = value;
    }
    if (entries.end != entries.data)
    {
        InlineArray_Sort(&entries, LevelGame_ComparePlaceEntries);
        uint32_t place = 0;
        int32_t previous = 0;
        if (first)
        {
            previous = level->placedPlayers[first - 1];
            place = static_cast<uint32_t>(level->playerScores[previous].place);
        }
        uint32_t placed = first;
        PlaceEntry* const begin = InlineArray_Begin<PlaceEntry>(entries);
        for (uint32_t k = 0; k < entries.count; ++k)
        {
            PlaceEntry& entry = begin[k];
            if (placed)
            {
                Profile* const current = Session_FindPlayerByValue(static_cast<int32_t>(entry.value));
                const PlaceEntry before{level, Session_LookupPlayerValue(Session_FindPlayerByValue(previous)), 0};
                const PlaceEntry after{level, Session_LookupPlayerValue(current), 0};
                if (LevelGame_ComparePlaceEntries(&before, &after))
                    ++place;
            }
            entry.place = place;
            Profile* const player = Session_FindPlayerByValue(static_cast<int32_t>(entry.value));
            if (level->playerScores[Session_LookupPlayerValue(player)].result)
            {
                LevelGame_FinishPlayer(level, player, entry.place, k + first);
                placed = k + first + 1;
            }
            previous = static_cast<int32_t>(entry.value);
            place = entry.place;
        }
    }
    InlineArray_Free(&entries);
}

// 0x82503568. State 14: gives each player without a result the level's, a pass turning into a fail when the first
// place passed, ranks them once, then moves to state 15. The Xbox hands it the level's 0x1B60.
void LevelGame_StepGiveResults(WorldLevel* level)
{
    constexpr uint32_t kAllGroups = 0xFFFF;
    if (!level->holdsWorldGroups)
    {
        EntityGroupPauses_HoldOrRelease(&level->world->holds, kAllGroups, 0);
        level->holdsWorldGroups = 1;
    }
    for (DialogQueueTimer& queued : level->world->level->dialogQueue->timers)
    {
        queued.dialogId = 0;
        queued.timeLeft = 0.0f;
    }
    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
    {
        ChallengePlayerScores& scores = level->playerScores[Session_LookupPlayerValue(g_session.players[i])];
        if (scores.result)
            continue;
        // The Xbox also walks groupLinks for currentGroupId's group and copies the score onto itself, to no effect.
        int32_t result = level->defaultResult;
        const int32_t top = level->placedPlayers[0];
        if (result == kResultPass && top != -1 && level->playerScores[top].result == kResultPass)
            result = kResultFail;
        scores.result = result;
    }
    if (!level->playersPlaced)
    {
        LevelGame_RankPlayers(level);
        level->playersPlaced = 1;
    }
    level->resultDialogId = -1;
    g_lastGameResult = level->playerScores[0].result;
    AssetId id;
    NamedAssets_Find("pointless_collecting", &id);
    if (Movie_SameAsset(&level->gameId, &id))
        Player_AwardAchievement(level->playerEntities[0]->player, kAchievementPointlessCollector);
    level->isRestarting = 0;
    if (level->gameState != 15)
        level->gameState = 15;
}

namespace
{
constexpr uint32_t kTimeColour = 0xFFFFFFFF;      // dword_82D9F07C
constexpr uint32_t kTimeLimitColour = 0xE02020FF; // dword_82D9F080, when the first group has a time limit
constexpr int32_t kMoodAlways = 3;
constexpr int32_t kCueGroupStart = 25;

// The level's 0x1DD0 entry for the group, or null.
const ObjectiveGroupLink* FindFollow(const WorldLevel* level, int32_t group)
{
    for (uint32_t i = 0; i < level->groupLinkCount; ++i)
    {
        if (level->groupLinks[i].groupId == group)
            return &level->groupLinks[i];
    }
    return nullptr;
}

// Lets the world's groups go when the start record's holdsGroupsAtCountdown had them held.
void ReleaseGroups(WorldLevel* level)
{
    if (StartRecord(level)->holdsGroupsAtCountdown && level->holdsWorldGroups)
    {
        EntityGroupPauses_HoldOrRelease(&level->world->holds, 0xFFFF, 1);
        level->holdsWorldGroups = 0;
    }
}
} // namespace

// 0x82509570. Adds up each taking-part player's objective scores in the group: pairs in a team game, else single
// scores. The Xbox hands it the level's 0x1B60.
void LevelGame_SumGroupScores(WorldLevel* level, ObjectiveGroup* group)
{
    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
    {
        Profile* const player = g_session.players[i];
        if (!player)
            continue;
        const uint32_t value = Session_LookupPlayerValue(player);
        if (!level->playersInRound[value])
            continue;
        int32_t score = 0;
        int32_t pair[2] = {};
        for (uint32_t k = 0; k < group->objectiveCount; ++k)
        {
            MatchObjective* const objective = group->objectives[k];
            if (level->isTeamGame)
            {
                int32_t got[2] = {};
                kObjectiveKinds[objective->kind].getSideScores(objective, player, got);
                pair[0] += got[0];
                pair[1] += got[1];
            }
            else
            {
                score += kObjectiveKinds[objective->kind].getScore(objective, player);
            }
        }
        group->scores[value] = score;
        group->scorePairs[value][0] = pair[0];
        group->scorePairs[value][1] = pair[1];
    }
}

// 0x82501638. Ends the group and picks the one after it (offline by its playersResult, sending a mood when the follow
// says), then starts that one; a follow with hasCountdown set has the players count down in state 12 first.
void LevelGame_StartNextGroup(WorldLevel* level, ObjectiveGroup* group)
{
    int32_t next = 0;
    bool countdown = false;
    if (group)
    {
        for (uint32_t i = 0; i < group->objectiveCount; ++i)
            Objective_Stop(group->objectives[i]);
        LevelGame_SumGroupScores(level, group);
        // The Xbox reads the follow unchecked.
        const ObjectiveGroupLink* const follow = FindFollow(level, group->groupId);
        countdown = follow->hasCountdown != 0;
        if (g_isOnline)
        {
            next = follow->nextGroupOnPass;
            ++level->roundIndex;
        }
        else
        {
            // Path 0 picks 1 or 2 by the follow's passesWhenUndecided; past 2 the next group is 0 with no mood.
            int32_t path = group->playersResult;
            if (path == 0)
                path = follow->passesWhenUndecided ? 1 : 2;
            if (path == 1 || path == 2)
            {
                next = path == 1 ? follow->nextGroupOnPass : follow->nextGroupOnFail;
                if (follow->moodResult == kMoodAlways || follow->moodResult == path)
                {
                    MoodMessage message;
                    WorldMessage_Init(&message, kObjMsgActorMoodReaction);
                    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
                    {
                        const uint32_t value = Session_LookupPlayerValue(g_session.players[i]);
                        Entity* const entity = level->playerEntities[value];
                        if (!entity)
                            continue;
                        message.mood = group->results[value] == kResultPass ? 2 : 3;
                        message.unk08 = 1;
                        message.actsOut = 0;
                        reinterpret_cast<WorldActorObject*>(entity)->HandleMessage(&message);
                    }
                }
            }
        }
    }

    level->currentGroupId = next;
    ObjectiveGroup* const started = LevelGame_FindObjectiveGroup(level, next);
    if (!started)
        return;
    started->endsNow = 0;
    started->isRunning = 1;
    for (uint32_t i = 0; i < started->objectiveCount; ++i)
    {
        MatchObjective* const objective = started->objectives[i];
        kObjectiveKinds[objective->kind].start(objective);
        objective->hasStarted = 1;
    }
    for (int i = 0; i < kStartPlayerSlots; ++i)
    {
        started->scores[i] = 0;
        started->scorePairs[i][0] = 0;
        started->scorePairs[i][1] = 0;
        started->results[i] = 0;
        started->resultsReported[i] = 0;
        level->placedPlayers[i] = -1;
    }
    started->playersResult = 0;
    started->startTime = static_cast<int64_t>(PausableTimer_GetElapsed(Multiplayer_GetPlayTimer()));
    if (const ObjectiveGroupLink* const follow = FindFollow(level, started->groupId))
    {
        started->timeLimit = follow->timeLimit;
        started->playedTimeUpCue = 0;
        started->hasTimeLimit = follow->timeLimit > 0.0f;
    }
    if (g_isOnline)
    {
        MultiplayerObjectCursor cursor;
        for (LocalNetPlayers_Begin(&cursor); !LocalNetPlayers_IsAtEnd(&cursor); ++cursor.current)
        {
            SlavePlayerFieldBlock* const fields = SlavePlayerFields(cursor.current->second);
            NetField_SetByteInRange(&fields->challengeGroup, static_cast<uint8_t>(level->roundIndex));
            NetField_SetBool(&fields->canGroupExpire, true);
        }
    }
    if (!countdown)
        return;
    if (StartRecord(level)->holdsGroupsAtCountdown && !level->holdsWorldGroups)
    {
        EntityGroupPauses_HoldOrRelease(&level->world->holds, 0xFFFF, 0);
        level->holdsWorldGroups = 1;
    }
    level->resumeState = level->gameState;
    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
    {
        Profile* const player = g_session.players[i];
        if (player->isAI)
            continue;
        const bool first = Player_SlotFromController(player) == 0;
        IngameView_ShowStartCountdown(player, first ? LevelGame_OnGroupCountdownDone : nullptr, first ? level : nullptr);
    }
    if (level->gameState != 12)
        level->gameState = 12;
}

// 0x82502A90. The countdown a group start waited on is over: lets the groups go again, restarts the group's clock,
// plays cue 25 and goes back to the state the group started in.
void LevelGame_OnGroupCountdownDone(GameWorld* context, Profile*)
{
    auto* const level = reinterpret_cast<WorldLevel*>(context);
    ReleaseGroups(level);
    // The Xbox uses the group unchecked.
    LevelGame_FindObjectiveGroup(level, level->currentGroupId)->startTime =
        static_cast<int64_t>(PausableTimer_GetElapsed(Multiplayer_GetPlayTimer()));
    if (level->world)
        LevelGame_PlayCue(level, level->world, kCueGroupStart);
    LevelGame_SetState(level, level->resumeState);
}

// 0x82502940. State 11's countdown is over. With groups the first one starts and the game moves on (to 18 online,
// 13 offline), raising the world's groups and playing cue 25; without, every player passes and it goes to state 14.
void LevelGame_OnStartCountdownDone(GameWorld* context, Profile*)
{
    auto* const level = reinterpret_cast<WorldLevel*>(context);
    if (!level->objectiveGroupCount)
    {
        for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
            level->playerScores[Session_LookupPlayerValue(g_session.players[i])].result = kResultPass;
        LevelGame_SetState(level, 14);
        return;
    }
    LevelGame_StartNextGroup(level, nullptr);
    if (g_isOnline)
    {
        LevelGame_SetState(level, 18);
    }
    else if (level->gameState != 13)
    {
        level->gameState = 13;
        if (LevelScript* const script = Level_CurrentScript())
        {
            LevelScript_ReleaseRecording(script);
            LevelScript_OnLoaded(script);
        }
    }
    ReleaseGroups(level);
    if (level->world)
        LevelGame_PlayCue(level, level->world, kCueGroupStart);
}

// 0x825022E0. Shows the player the score and time scene with the start record's settings, then marks it shown.
// The Xbox hands it the level's 0x1B60 and reads the start record unchecked.
void LevelGame_ShowScoreTime(WorldLevel* level, Profile* player)
{
    if (player->isAI)
        return;
    const ChallengeGameRecord* const start = StartRecord(level);
    bool limited = start->isTimeLimited != 0;
    for (uint32_t i = 0; i < level->groupLinkCount; ++i)
        limited = limited || level->groupLinks[i].timeLimit > 0.0f;
    const float time = g_isOnline ? 0.0f : start->timeLimit;
    bool second = start->showsScore != 0;
    if (g_isOnline)
    {
        if (Multiplayer_Get()->category == 3)
            second = false;
        else
            second = second || Multiplayer_IsTeamGame() || start->rankMode == 1 || !start->lowerIsBetter;
    }
    int32_t kind = -1;
    if (start->timeUpRule == 0)
        kind = 1;
    else if (start->timeUpRule == 1)
        kind = 0;
    else if (start->timeUpRule == 2)
        kind = 2;
    const int32_t shown = start->shownPassScore ? start->shownPassScore : start->passScore;
    IngameView_ShowScoreTimeAward(player, limited, second, static_cast<uint32_t>(level->showsMedals),
                                  static_cast<uint32_t>(start->scoreIsPosition), static_cast<uint32_t>(start->showsHealth),
                                  &start->scoreIcon, static_cast<uint32_t>(start->rankMode), static_cast<uint32_t>(shown),
                                  time, static_cast<uint32_t>(kind), reinterpret_cast<const uint32_t*>(level->medalMarks),
                                  level->shownLowerIsBetter == 1, g_isOnline);
    level->players[Session_LookupPlayerValue(player)].scoreTimeShown = 1;
}

// 0x82501D98. State 11: online waits for the game object's start, then marks every player ready. Shows each player
// the score and time scene and counts down to the first group, then keeps the ranking settings and moves to 12.
void LevelGame_StepBeginStartCountdown(WorldLevel* level)
{
    if (g_isOnline && level->netGame)
    {
        if (!LevelGameObject_CanStart(level->netGame))
            return;
        MultiplayerObjectCursor cursor;
        for (LocalNetPlayers_Begin(&cursor); !LocalNetPlayers_IsAtEnd(&cursor); ++cursor.current)
            NetField_SetBool(&SlavePlayerFields(cursor.current->second)->hasStartedChallenge, true);
    }
    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
    {
        Profile* const player = g_session.players[i];
        const uint32_t value = Session_LookupPlayerValue(player);
        if (player->isAI)
            continue;
        LevelGame_ShowScoreTime(level, player);
        ChallengePlayerScores& scores = level->playerScores[value];
        float time = scores.time;
        uint32_t colour = kTimeColour;
        // Group 0's follow: its time limit, when it has one.
        const ObjectiveGroupLink* const follow = FindFollow(level, 0);
        if (follow && follow->timeLimit > 0.0f)
        {
            colour = kTimeLimitColour;
            time = follow->timeLimit;
        }
        scores.shownTime = time;
        ViewportLayoutStack* const owner = g_app->layoutStack;
        if (g_isOnline)
        {
            const ChallengePlayer& placed = level->players[value];
            std::u16string name;
            if (Multiplayer_IsTeamGame())
                name = placed.side ? g_gruntysGangName : g_banjosBearsName;
            else
                name.assign(placed.profile->userName.begin(), placed.profile->userName.end());
            ChalScoreTime_c_ShowRowForPlayer(player, 0, scores.score, 0, 0xFF, static_cast<uint32_t>(placed.color),
                                     name.c_str());
            if (UIScene* const scene = IngameView_GetChallengeScoreTimeScene(owner, player))
                ChalScoreTime_c_SetTime(scene, time);
            if (UIScene* const scene = IngameView_GetChallengeScoreTimeScene(owner, player))
                ChalScoreTime_c_HideRow(scene, 1);
        }
        else if (UIScene* const scene = IngameView_GetChallengeScoreTimeScene(owner, player))
        {
            ChalScoreTime_c_SetScore(scene, scores.score);
            ChalScoreTime_c_SetTime(scene, time);
            ChalScoreTime_c_LightMedal(scene, static_cast<uint32_t>(scores.medal));
        }
        if (UIScene* const scene = IngameView_GetChallengeScoreTimeScene(owner, player))
            XuiElement_SetTextColor(&static_cast<ChalScoreTime*>(scene)->elements[2], colour);
        const bool first = Player_SlotFromController(player) == 0;
        IngameView_ShowStartCountdown(player, first ? LevelGame_OnStartCountdownDone : nullptr, first ? level : nullptr);
    }
    LevelGame_AddObjectIndicators(level);
    const ChallengeGameRecord* const start = StartRecord(level);
    level->shownRankMode = start->rankMode;
    level->shownLowerIsBetter = start->lowerIsBetter;
    if (start->hasRounds)
    {
        level->hasRounds = 1;
        level->roundCount = start->roundCount;
        level->shownRound = 1;
    }
    else
    {
        level->hasRounds = 0;
        level->roundCount = 0;
        level->shownRound = 0;
    }
    if (level->gameState != 12)
        level->gameState = 12;
}

// 0x824FF978. Tears the game down: lets go of its hold and assets, queues the start record's closing dialog,
// returns to state 0 and starts the game held in nextGameId. The Xbox hands it the level's 0x1B60.
void LevelGame_TearDown(WorldLevel* level)
{
    level->gameId = 0;
    level->gameEndlessResources = 0;
    std::fill(std::begin(level->playerControlsLocked), std::end(level->playerControlsLocked), uint8_t{0});
    level->controlsLocked = 0;
    std::fill(std::begin(level->playerFlightBlocked), std::end(level->playerFlightBlocked), uint8_t{0});
    level->flightBlocked = 0;
    if (level->hasTransitionHold && --g_transitionHolds == 0)
        Transitions_RestoreAfterHold();
    level->hasTransitionHold = 0;
    level->resultDialogId = -1;
    level->movieStarted = 0;
    level->playsMovieAfterDialog = 0;
    if (level->queuesEndDialog)
    {
        // With no type 1 record the Xbox reads the dialog id from address 0xD4.
        const ChallengeGameRecord* const record = StartRecord(level);
        if (record && record->endDialogId && g_session.players[0])
            Dialog_QueueAsset(level->world->level->dialogQueue, &record->endDialogId, nullptr, g_session.players[0], "",
                                 1, nullptr, 0, nullptr, 0, 0, 0, 0);
        level->queuesEndDialog = 0;
    }
    if (!g_isOnline)
        Session_RetirePlayers(nullptr);
    if (level->playerEntities)
    {
        Mem_Free(level->playerEntities);
        level->playerEntities = nullptr;
    }
    if (level->holdsWorldGroups)
    {
        EntityGroupPauses_HoldOrRelease(&level->world->holds, 0xFFFF, 1);
        level->holdsWorldGroups = 0;
    }
    if (level->blockLimits)
    {
        Asset_Release(level->blockLimits);
        level->blockLimits = nullptr;
    }
    if (level->gameRecords)
    {
        Asset_Release(const_cast<ChallengeGameRecord*>(level->gameRecords));
        level->gameRecords = nullptr;
    }
    level->gameVehicleId = 0;
    level->unk1DC0 = 0;
    FileStreamer_WaitForPending(1);
    Audio_UnloadIdleWavebanks();
    LevelGame_SetState(level, 0);
    if (level->nextGameId)
    {
        LevelGame_Start(level, &level->nextGameId, level->showsStartDisplay);
        level->nextGameId = 0;
    }
}

// 0x82503C70. State 16: queues the start record's pass or fail dialog for the first player with a live entity, then
// tears the game down once it ends, or with playsMovieAfterDialog set moves to state 17. The Xbox hands it 0x1B60.
void LevelGame_StepResultDialog(WorldLevel* level)
{
    RingQueueHolder* const queue = level->world->level->dialogQueue;
    if (level->resultDialogId != -1)
    {
        const Dialog* const dialog = Dialog_FindById(queue, level->resultDialogId);
        if (dialog && dialog->lineIndex != -3)
            return;
        if (!level->playsMovieAfterDialog)
            LevelGame_TearDown(level);
        else if (level->gameState != 17)
            level->gameState = 17;
        return;
    }
    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
    {
        Profile* const player = g_session.players[i];
        const uint32_t value = Session_LookupPlayerValue(player);
        const Entity* const entity = level->playerEntities[value];
        if (!entity || !Entity_IsLocalHumanPlayer(entity))
            continue;
        // With no type 1 record the Xbox reads the dialog id from address 0xC8 or 0xCC.
        const ChallengeGameRecord* const record = StartRecord(level);
        const AssetId* id = nullptr;
        const char* suffix = "";
        if (level->playerScores[value].result == 1)
        {
            id = record ? &record->passDialogId : nullptr;
            const int32_t place = level->playerScores[value].medal;
            suffix = place <= 1 ? "a" : place == 2 ? "c" : "e";
        }
        else
        {
            id = record ? &record->failDialogId : nullptr;
        }
        if (id && *id)
            level->resultDialogId = Dialog_QueueAsset(queue, id, nullptr, player, suffix, 1, nullptr, 0, nullptr, 0, 0, 0, 0);
        break;
    }
    if (level->resultDialogId == -1)
        LevelGame_TearDown(level);
}

// 0x824FE2C8. Ends the round: with the groups out it plays the fail cue and gives state 20 3.5 seconds, else it
// clears the game away and tears it down at once.
void LevelGame_Abandon(WorldLevel* level, int32_t isQuitting, int32_t respawn)
{
    level->playsResultDialog = 0;
    level->queuesEndDialog = isQuitting && !g_isOnline;
    level->respawnsVehicles = respawn;
    level->isRestarting = 0;
    g_lastGameResult = 2;
    if (!isQuitting && !g_isOnline)
        level->nextGameId = level->gameId;
    if (!level->needsGroupReset)
    {
        LevelGame_Clear(level, 1);
        LevelGame_TearDown(level);
        return;
    }
    if (level->world)
        LevelGame_PlayCue(level, level->world, kFailCue);
    level->leaveDelay = 3.5f;
    LevelGame_SetState(level, 20);
}

// 0x82509368. Spawns the player's blueprint, the best golf cart without one, at the flag 0x100 shape it fits
// nearest the position; never in the spiral mountain act 2 second game.
void LevelGame_RespawnPlayersVehicle(WorldLevel* level, Entity* entity, Profile* player,
                                                      const Vec4* position)
{
    static const AssetId s_spiralMountainAct2Game = AssetId_FromName("aid_challenge_banjox_spiralmountain_act2_game2", 0); // 0x82E2961C
    if (Movie_SameAsset(&level->gameId, &s_spiralMountainAct2Game))
        return;
    AssetId* const blueprint = &entity->blueprintId;
    if (Movie_SameAsset(blueprint, &kNullAssetId))
        Unlockables_GetBestGolfCart(blueprint);
    if (!*blueprint)
        return;
    void* const asset = *blueprint > kLastStorageId ? Asset_Get(blueprint, 1)
                                                    : Storage_LoadAssetSync(blueprint, player, 0, 0, 0);
    Vec4 extent{0.0f, 0.0f, 0.0f, 0.0f};
    if (asset)
    {
        VehicleBlueprint_GetExtent(static_cast<const VehicleBlueprint*>(asset), &extent);
        Asset_Release(asset);
    }
    Vec4 at;
    if (!LevelShapes_FindPlaceThatFits(&level->world->levelShapes, position, &extent, &at, nullptr, nullptr))
        return;
    const Vec4 identity{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation
    PlayerBlueprintSpawner spawn(level->world, &at, &identity);
    spawn.player = entity->player;
    spawn.isRaised = 1;
    spawn.blueprintId = *blueprint;
    PlayerBlueprintSpawner_Spawn(&spawn);
}

namespace
{
constexpr int32_t kObjMsgBanjoChallengeNotifyFinish = 250; // objMsgId_Banjo_Challenge_NotifyFinish

void PostWorldMessage(GameWorld* world, int32_t type)
{
    alignas(16) uint8_t message[0x30];
    WorldMessage_Init(message, type);
    World_SendToObjects(world, message);
    WorldMessages_Post(world, message);
}

// Lets go of an objective that hasn't been let go of yet and frees it through its kind.
void ReleaseObjective(MatchObjective* objective)
{
    if (objective->isReleased)
        return;
    objective->isReleased = 1;
    objective->isSetUp = 0;
    if (objective->hasElementPlacement && objective->playerBody->placesCamera)
    {
        objective->playerBody->cameraJumps = 1;
        objective->playerBody->releasesCamera = 1;
    }
    objective->hasElementPlacement = 0;
    objective->elementPosition = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    objective->elementRotation = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    objective->playerBody = nullptr;
    if (objective->indicators)
    {
        HudIndicators_DestroySet(&objective->world->level->indicators, objective->indicators);
        objective->indicators = nullptr;
    }
    kObjectiveKinds[objective->kind].destroy(objective);
    Mem_Free(objective);
}
} // namespace

// 0x824FF2F0. Clears the game away: hides the players' displays, frees the objective groups and dialogs, resets the
// groups, puts the players back (offline, respawning their vehicles) and with restoreEntities the taken-out entities.
void LevelGame_Clear(WorldLevel* level, int32_t restoreEntities)
{
    GameWorld* const world = level->world;
    WorldRenderer* const renderer = world->renderer;
    if (renderer)
        WorldRenderer_DevicesFromWorkers(renderer);
    const bool respawn = level->needsGroupReset || level->respawnsVehicles;
    if (restoreEntities && level->playedCue)
    {
        WorldMusic* const block = world->music;
        WorldMusic_PopTrack(block, block->musicStack, &block->musicDepth);
        level->playedCue = 0;
    }
    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
    {
        Profile* const player = g_session.players[i];
        if (!player || player->isAI)
            continue;
        IngameView_HideCountdown(g_app->layoutStack, player, 0);
        IngameView_HideScoreTimeAward(player);
        IngameView_HideChallengeStart(player, 0, 0, 0);
    }
    PostWorldMessage(world, kObjMsgBanjoChallengeNotifyFinish);
    PostWorldMessage(world, kObjMsgSceneEnclosedAreasReset);
    for (uint32_t i = 0; i < level->objectiveGroupCount; ++i)
    {
        ObjectiveGroup& group = level->objectiveGroups[i];
        if (!group.objectives)
            continue;
        for (uint32_t k = 0; k < group.objectiveCount; ++k)
        {
            MatchObjective* const objective = group.objectives[k];
            group.objectives[k] = nullptr;
            ReleaseObjective(objective);
        }
        Mem_Free(group.objectives);
        group.objectives = nullptr;
        group.objectiveCount = 0;
    }
    Dialog_ClearAll(world->level->dialogQueue);
    if (level->objectiveGroups)
    {
        Mem_Free(level->objectiveGroups);
        level->objectiveGroups = nullptr;
        level->objectiveGroupCount = 0;
    }
    if (level->groupLinks)
    {
        Mem_Free(level->groupLinks);
        level->groupLinks = nullptr;
        level->groupLinkCount = 0;
    }
    if (level->gameRecords)
        LevelGame_RestoreLevelObjects(level, false, true);
    if (level->playerEntities)
    {
        for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
        {
            Profile* const player = g_session.players[i];
            if (!player)
                continue;
            const uint32_t value = Session_LookupPlayerValue(player);
            Entity* const entity = level->playerEntities[value];
            if (!entity || !Entity_IsLocalHumanPlayer(entity))
                continue;
            if (g_isOnline)
            {
                Entity_RemoveWithChildren(entity, 0);
                level->playerEntities[value] = nullptr;
                continue;
            }
            ChallengePlayerScores& start = level->playerScores[value];
            if (start.hadEntity)
                Entity_MoveToPosition(entity, &start.startPosition, start.startAngles, 0,
                                     static_cast<int32_t>(Caff_Address(start.startEnclosedArea)));
            if (!g_demoFlag[0] && respawn)
                LevelGame_RespawnPlayersVehicle(level, entity, player, &start.startPosition);
        }
    }
    if (g_isOnline && !level->stillCameras[0].isAdded && level->stillCameras[0].isSet && Session_GetLocalPlayerInSlot(0, false))
    {
        CameraSystem_AddCamera(0, &level->stillCameras[0].camera, 0);
        level->stillCameras[0].isAdded = 1;
    }
    if (restoreEntities)
    {
        for (int32_t i = 0; i < level->removedObjectCount; ++i)
        {
            if (LevelElement* const element = LevelElements_FindById(world->elementLists, level->removedObjectIds[i]))
                LevelElementType_bool(element, world, 1);
        }
    }
    level->removedObjectCount = 0;
    world->environment->challengeStarted = 0;
    if (renderer)
        WorldRenderer_DevicesToWorkers(renderer);
}

// 0x824FC790. The Xbox takes the game from the level's world; its scenes are the ones opened for that address.
void LevelGame_Destroy(WorldLevel* level, GameWorld* world)
{
    MultiplayerObjectCursor cursor;
    for (NetPlayers_Begin(&cursor); !NetPlayers_IsAtEnd(&cursor); ++cursor.current)
        cursor.current->second->level = nullptr;
    if (LevelGameObject* const object = level->netGame)
    {
        if (NetObj_IsLocal(object))
            delete object;
        else
            object->gameLevel = nullptr;
    }
    level->netGame = nullptr;
    if (level->gameIndicators)
    {
        HudIndicators_DestroySet(&world->level->indicators, level->gameIndicators);
        level->gameIndicators = nullptr;
    }
    SceneTable_ForEach(g_app->sceneTable, UIScene_CloseIfOfWorld, &level->world);
    if (level->gameRecords)
    {
        LevelGame_Clear(level, 0);
        LevelGame_TearDown(level);
    }
    for (auto& view : level->stillCameras)
    {
        if (view.isAdded)
        {
            CameraSystem_RemoveCamera(&view.camera);
            view.isAdded = 0;
        }
    }
    if (level->hasTransitionHold)
    {
        if (g_transitionHolds-- == 1)
            Transitions_RestoreAfterHold();
        level->hasTransitionHold = 0;
    }
}

namespace
{
constexpr int32_t kStampBits = 30;

// A machine's 0x1A0 stamp, or 0 when it has none.
uint32_t ReadStamp(const NetMachine* machine)
{
    uint8_t bytes[4] = {};
    machine->fields->seedOrTime()->CopyLocalBytes(bytes);
    BitStream stream = {0, 0, bytes, sizeof(bytes), bytes, sizeof(bytes)};
    return BitStream_ReadBits(&stream, kStampBits);
}
} // namespace

// 0x82508B48. State 23: records each online player's result from the game object, then the sides' in a team game, and
// shows the results; online, it first stamps them with the party clock less the earliest stamp's lag.
void LevelGame_RecordOnlineResults(WorldLevel* level)
{
    const ChallengeGameRecord* const record = StartRecord(level);
    MultiplayerResults_Get()->gameResults = new MatchResults(level->isTeamGame, static_cast<uint32_t>(record->rankMode),
                                                       static_cast<uint32_t>(record->lowerIsBetter), record->sideScoreRule,
                                                       record->sidePlaceRule, record->showsDnf != 0);
    for (int32_t i = 0; i < 8; ++i)
    {
        if (!level->playerScores[i].isPlaying)
            continue;
        bool has = false;
        int32_t place = 0;
        int32_t score = 0;
        uint32_t scores[2] = {};
        float time = 0.0f;
        bool finished = false;
        bool stayed = false;
        LevelGameObject_ReadPlayerResult(&LevelGameFields(level->netGame)->playerResults[i], &has, &place, &score,
                                 reinterpret_cast<int32_t*>(scores), &time, &finished, &stayed);
        if (!has)
            continue;
        const ChallengePlayer& entry = level->players[i];
        MultiplayerResults_RecordPlayer(MultiplayerResults_Get(), entry.profile, entry.side, entry.color, place, score, scores,
                                 time, finished, stayed);
    }
    if (Multiplayer_IsTeamGame())
    {
        for (int32_t side = 0; side < 2; ++side)
        {
            int32_t place = 0;
            int32_t score = 0;
            LevelGameObject_ReadTeamResult(level->netGame, side, &place, &score);
            MatchResults* const block = MultiplayerResults_Get()->gameResults;
            block->sides[side].side = side;
            block->sides[side].place = place;
            block->sides[side].score = score;
        }
    }
    MultiplayerResults_RankAndAward(MultiplayerResults_Get());
    MultiplayerSession* const party = g_slaveParty;
    if (party->state == 5 && party->clock.isSynced)
    {
        const uint64_t now = PartyClock_GetTime(&party->clock) / 1000u;
        uint64_t earliest = 0;
        for (const auto& [key, machine] : g_slaveParty->activeMachines)
        {
            const uint32_t stamp = ReadStamp(machine);
            if (stamp && (!earliest || stamp < earliest))
                earliest = stamp;
        }
        int64_t lag = 0;
        if (earliest)
            lag = std::max<int64_t>(static_cast<int64_t>(now - earliest), 0);
        const uint64_t stamp = now - static_cast<uint64_t>(lag);
        const uint64_t local = SystemClock_GetInstance()->GetMilliseconds() - static_cast<uint64_t>(lag);
        NetField* const field = g_slaveParty->localMachine->fields->seedOrTime();
        uint8_t bytes[4] = {};
        field->CopyLocalBytes(bytes);
        BitStream stream = {0, 0, bytes, sizeof(bytes), bytes, sizeof(bytes)};
        BitStream_WriteBits(&stream, static_cast<uint32_t>(stamp), kStampBits);
        NetField_SetBytes4(field, bytes);
        PartyMove* const ui = UIManager_Get()->partyMove;
        if (ui->offersPartyUp || !PartyMove_CanPartyUp(ui))
        {
            ui->offersPartyUp = 0;
            ui->offerTime = 0;
        }
        else
        {
            ui->offerTime = local;
            ui->offersPartyUp = 1;
        }
        ui->moveEnded = 0;
        ui->moveSucceeded = 0;
        ui->isMoving = 0;
        ui->wantsPartyUp = 0;
    }
    MultiplayerResults_ShowMatchResults(MultiplayerResults_Get(), level);
}

namespace
{
constexpr int32_t kObjMsgTimerExpired = 256; // objMsgId_Banjo_Challenge_TimerExpired
constexpr int32_t kTimerObjectType = 222;    // the objects the timer's end is sent to
constexpr int32_t kScoreHigh = 65435;
constexpr int32_t kScoreLow = -100;
constexpr uint32_t kHeldBack = 0x20;
constexpr uint32_t kPressedStart = 0x10;
constexpr int32_t kCombineFirst = 0; // 0x82501CD0's modes; 2 and 3 are these with the results swapped
constexpr int32_t kCombineAny = 1;
constexpr int32_t kCombineNone = 4;

// objMsgId_Banjo_Challenge_TimerExpired, 8 bytes on the Xbox.
struct TimerExpiredMessage : WorldMessage
{
    int32_t isPass; // 0x04, clear when the time running out is a fail
};

int32_t Clamp(int32_t value)
{
    return std::clamp(value, kScoreLow, kScoreHigh);
}
} // namespace

// 0x82508988. Adds the player's group scores and pairs into its totals and says whether they reached the target: the
// side's targetScore for pairs, the start record's passScore online for the score. Online they stay in -100 to 65435.
bool LevelGame_UpdatePlayerTotals(WorldLevel* level, Profile* player)
{
    const uint32_t value = Session_LookupPlayerValue(player);
    ChallengePlayerScores& scores = level->playerScores[value];
    ChallengePlayer& placed = level->players[value];
    bool reached = false;
    scores.score = 0;
    placed.sideScores[0] = 0;
    placed.sideScores[1] = 0;
    for (uint32_t i = 0; i < level->objectiveGroupCount; ++i)
    {
        const ObjectiveGroup& group = level->objectiveGroups[i];
        scores.score += group.scores[value];
        for (int k = 0; k < 2; ++k)
        {
            int32_t& pair = placed.sideScores[k];
            pair += group.scorePairs[value][k];
            const int32_t target = level->sides[k].targetScore;
            if (Multiplayer_IsCoopGame())
            {
                reached = pair > target;
            }
            else if (pair >= target)
            {
                pair = target;
                reached = true;
            }
            if (g_isOnline)
                pair = Clamp(pair);
        }
    }
    if (g_isOnline)
    {
        const int32_t target = StartRecord(level)->passScore;
        if (scores.score >= target)
        {
            scores.score = target;
            reached = true;
        }
        scores.score = Clamp(scores.score);
    }
    return reached;
}

// 0x825088E0. Whether the result ends the game: the started group's follow has no group after it for the result, or
// there's no follow. The Xbox reads the started group unchecked.
bool LevelGame_IsGameEndingResult(WorldLevel* level, int32_t result)
{
    const int32_t id = LevelGame_FindObjectiveGroup(level, level->currentGroupId)->groupId;
    const ObjectiveGroupLink* const follow = FindFollow(level, id);
    if (follow)
    {
        if (result == kResultPass)
            return follow->nextGroupOnPass == -1;
        if (result == kResultFail)
            return follow->nextGroupOnFail == -1;
    }
    return true;
}

// 0x82508168. Records the player's result in the group; when it ends the game for a player with a mind, it's also
// the player's, a pass turning into a fail when the first place passed. The Xbox also copies the scores onto themselves.
void LevelGame_SetGroupResult(WorldLevel* level, Profile* player, int32_t groupId, int32_t result,
                                       bool last)
{
    const uint32_t value = Session_LookupPlayerValue(player);
    LevelGame_UpdatePlayerTotals(level, player);
    LevelGame_FindObjectiveGroup(level, groupId)->results[value] = result;
    const Entity* const entity = level->playerEntities[value];
    if (!entity || !Entity_IsLocalHumanPlayer(entity) || !last)
        return;
    const int32_t top = level->placedPlayers[0];
    if (result == kResultPass && top != -1 && level->playerScores[top].result == kResultPass)
        result = kResultFail;
    level->playerScores[value].result = result;
}

// 0x82501CD0. Folds an objective's result into the running one: mode 0 needs the first, mode 1 any, 2 and 3 are
// those with a pass and fail swapped. The Xbox passes two more words it doesn't read.
int32_t LevelGame_CombineResults(uint32_t value, uint32_t mode, int32_t current)
{
    if (mode == kCombineFirst)
    {
        if (value == 1)
            return current != 0;
        return value == 2 ? current : 0;
    }
    if (mode == kCombineAny)
    {
        if (value == 0)
            return current;
        if (value == 1)
            return kResultPass;
        if (value == 2)
            return current == kResultPass ? kResultPass : kResultFail;
        return 0;
    }
    if (mode > 3)
        return 0;
    const int32_t folded = LevelGame_CombineResults(value, mode == 2 ? kCombineFirst : kCombineAny, current);
    if (folded == kResultFail)
        return kResultPass;
    return folded == kResultPass ? kResultFail : 0;
}

// 0x82504A98. Steps the group's objectives for each taking-part player still open with an entity, adds up their
// scores, and records a pass or fail once they decide one (online also when the totals reach the target).
void LevelGame_StepObjectives(WorldLevel* level, ObjectiveGroup* group, float dt)
{
    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
    {
        Profile* const player = g_session.players[i];
        const uint32_t value = Session_LookupPlayerValue(player);
        if (!level->playersInRound[value])
            continue;
        Entity* const entity = level->playerEntities[value];
        if (group->results[value] == kResultPass || group->results[value] == kResultFail || !entity)
            continue;
        int32_t score = 0;
        int32_t pair[2] = {};
        int32_t current = group->objectiveCount ? kResultFail : 0;
        for (uint32_t k = 0; k < group->objectiveCount; ++k)
        {
            MatchObjective* const objective = group->objectives[k];
            const ObjectiveKind& kind = kObjectiveKinds[objective->kind];
            if (objective->hasElementPlacement)
                ActorBody_SetCameraPlacement(objective->playerBody, &objective->elementPosition, &objective->elementRotation);
            else if (objective->playerBody && objective->playerBody->placesCamera)
            {
                objective->playerBody->cameraJumps = 1;
                objective->playerBody->releasesCamera = 1;
            }
            int32_t& got = objective->results[Session_LookupPlayerValue(player)];
            // The Xbox's second argument is whatever r4 held.
            if (!got)
                got = kind.update(objective, 0, level->world, entity, player, dt);
            if (level->isTeamGame)
            {
                int32_t added[2] = {};
                kind.getSideScores(objective, player, added);
                pair[0] += added[0];
                pair[1] += added[1];
            }
            else
            {
                score += kind.getScore(objective, player);
            }
            current = LevelGame_CombineResults(static_cast<uint32_t>(current), static_cast<uint32_t>(objective->combineMode),
                                                 got);
        }
        group->scores[value] = score;
        group->scorePairs[value][0] = pair[0];
        group->scorePairs[value][1] = pair[1];
        if (g_isOnline)
        {
            const bool reached = LevelGame_UpdatePlayerTotals(level, player);
            if (!Multiplayer_IsTeamGame() && reached)
                current = kResultPass;
        }
        if (current != kResultPass && current != kResultFail)
            continue;
        if (g_isOnline)
        {
            LevelGame_ReportPlayerFinished(level, value);
            group->results[value] = current;
        }
        else
        {
            const bool last = LevelGame_IsGameEndingResult(level, current);
            LevelGame_SetGroupResult(level, player, group->groupId, current, last);
            group->resultsReported[value] = 1;
        }
    }
}

// 0x82501B48. Steps the group's objectives and finishTimeLeft, then folds the players' results by the follow's
// combineMode (0 any, 1 or 2 the first): playersResult with a mind, othersResult without; one decides the group.
void LevelGame_StepGroup(WorldLevel* level, ObjectiveGroup* group,
                                const ObjectiveGroupLink* follow, float dt)
{
    LevelGame_StepObjectives(level, group, dt);
    if (level->finishTimeLeft > 0.0f)
    {
        level->finishTimeLeft -= dt;
        if (level->finishTimeLeft <= 0.0f)
            group->endsNow = 1;
    }
    // The Xbox reads the follow unchecked.
    uint32_t mode = kCombineNone;
    if (follow->combineMode == 0)
    {
        mode = kCombineAny;
        group->playersResult = 0;
        group->othersResult = 0;
    }
    else if (follow->combineMode == 1 || follow->combineMode == 2)
    {
        mode = kCombineFirst;
        group->playersResult = kResultFail;
        group->othersResult = kResultFail;
    }
    int32_t current = group->playersResult;
    uint32_t open = 0;
    uint32_t counted = 0;
    for (uint32_t i = 0; counted < static_cast<uint32_t>(level->playerCount) && i < std::size(level->playersInRound); ++i)
    {
        if (!level->playersInRound[i])
            continue;
        const auto result = static_cast<uint32_t>(group->results[i]);
        open += result == 0;
        current = LevelGame_CombineResults(result, mode, current);
        if (const Entity* const entity = level->playerEntities[i])
        {
            if (Entity_IsLocalHumanPlayer(entity))
                group->playersResult = LevelGame_CombineResults(result, mode, current);
            else
                group->othersResult = LevelGame_CombineResults(result, mode, current);
        }
        ++counted;
    }
    if (follow->combineMode == 2 && open == 1)
        current = kResultPass;
    if (current == kResultPass || current == kResultFail)
        group->endsNow = 1;
}

// 0x82503F78. For each player with an entity and a pad: online, holding BACK starts the player's replay playback and
// letting go stops it; START opens the pause menu while it's closed. The Xbox hands PauseMenu_Open the 0x1B60.
void LevelGame_UpdatePauseAndRewind(WorldLevel* level)
{
    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
    {
        Profile* const player = g_session.players[i];
        const Entity* const entity = level->playerEntities[Session_LookupPlayerValue(player)];
        if (!entity || !entity->pad)
            continue;
        const PadState& pad = entity->pad->state;
        const PadSample& sample = pad.samples[pad.latestIndex];
        if (Multiplayer_CanRewind() && g_session.hasFirstPlayer && entity->player)
        {
            const uint8_t held = (sample.held & kHeldBack) != 0;
            PlayerRewind* const entry = &PlayerRewinds_Get()->entries[entity->player->padIndex];
            if (entry->isActive && entry->chunks.size() >= 2 && held != entry->isPlaying)
            {
                if (held)
                    PlayerRewind_StartPlayback(entry);
                else
                    PlayerRewind_StopPlayback(entry);
            }
        }
        if (sample.pressed & kPressedStart && g_pauseScene == 0xFFFFFFFFu)
            PauseMenu_Open(&level->world, player);
    }
}

// 0x825094C8. Adds the frame's time plus extra to the counter, counting down when the start record has a time limit;
// the time stands still while clockStopped is set or the world's group 1 is held.
void LevelGame_AdvanceClock(WorldLevel* level, float dt, float extra, float* counter)
{
    const GameWorld* const world = level->world;
    if (level->clockStopped || world->holds.holdCounts[1] || world->holds.releaseTimers[1] > 0.0f)
        dt = 0.0f;
    if (StartRecord(level)->timeLimit > 0.0f)
        dt = -dt;
    *counter = dt + extra + *counter;
}

// 0x82503220. Gives each player a pass when its score reaches the start record's passScore, or with lowerIsBetter set
// when it stays under it, else a fail.
void LevelGame_SetResultsByScore(WorldLevel* level)
{
    const ChallengeGameRecord* const record = StartRecord(level);
    const int32_t target = record->passScore;
    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
    {
        ChallengePlayerScores& scores = level->playerScores[Session_LookupPlayerValue(g_session.players[i])];
        const bool pass = record->lowerIsBetter == 0 ? scores.score >= target : scores.score < target;
        scores.result = pass ? kResultPass : kResultFail;
    }
}

// 0x825040D0. Runs the players' clocks and the game's, then when the game's runs out sets the result by the start
// record's timeUpRule (0 a fail, 1 a pass, 2 by score) and sends the timer's end; true then.
bool LevelGame_StepClocks(WorldLevel* level, float dt)
{
    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
    {
        const uint32_t value = Session_LookupPlayerValue(g_session.players[i]);
        if (level->playerScores[value].result || level->players[value].hasFinished[0])
            continue;
        float& time = level->playerScores[value].time;
        LevelGame_AdvanceClock(level, dt, level->addedTime, &time);
        if (time < 0.0f)
            time = 0.0f;
    }
    LevelGame_AdvanceClock(level, dt, level->addedTime, &level->gameTime);
    level->addedTime = 0.0f;
    if (level->gameTime >= 0.0f)
        return false;
    const int32_t end = StartRecord(level)->timeUpRule;
    if (end == 0)
    {
        level->defaultResult = kResultFail;
    }
    else if (end == 1)
    {
        level->defaultResult = kResultPass;
    }
    else if (end == 2)
    {
        LevelGame_SetResultsByScore(level);
        level->defaultResult = 0;
    }
    level->gameTime = 0.0f;
    TimerExpiredMessage message;
    WorldMessage_Init(&message, kObjMsgTimerExpired);
    message.isPass = end != 0;
    World_SendToObjectsOfType(level->world, &message, kTimerObjectType);
    return true;
}

// 0x82503318. The player's medal from the start record's four marks at 0x2C8: 3, 2 or 1 for the band its score (by
// score) or time falls in, else 1 or 3 by which side of the second mark it's on.
void LevelGame_UpdateMedal(WorldLevel* level, Profile* player)
{
    const ChallengeGameRecord* const record = StartRecord(level);
    ChallengePlayerScores& scores = level->playerScores[Session_LookupPlayerValue(player)];
    const float value = record->rankMode == 1 ? static_cast<float>(scores.score) : scores.time;
    scores.medal = 4;
    for (int32_t medal = 3; medal > 0; --medal)
    {
        const float mark = record->medalMarks[medal];
        const float previous = record->medalMarks[std::max(medal - 1, 0)];
        const bool within = previous > mark ? value >= mark && value < previous : value >= previous && value < mark;
        if (within)
            scores.medal = medal;
    }
    if (scores.medal != 4)
        return;
    const bool beyond = record->lowerIsBetter ? value < record->medalMarks[1] : value > record->medalMarks[1];
    scores.medal = beyond ? 1 : 3;
}

// 0x82502B68. State 13, offline: runs the players' wait after a finish, the clocks and the group, shows each player's
// score, time and medal, and once the group is decided picks the next or ends the game at state 14.
void LevelGame_StepPlaying(WorldLevel* level)
{
    const GameWorld* const world = level->world;
    const float dt = level->clockHolds || world->clock.stopTime > 0.0f ? 0.0f : world->clock.timeScale * g_frameTime;
    // The Xbox uses the group unchecked.
    ObjectiveGroup* const group = LevelGame_FindObjectiveGroup(level, level->currentGroupId);
    const ObjectiveGroupLink* const follow = FindFollow(level, level->currentGroupId);

    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
    {
        float& wait = level->playerScores[i].finishWait;
        if (wait <= 0.0f)
            continue;
        wait -= dt;
        if (wait < 0.0f)
        {
            group->isRunning = 0;
            group->playersResult = kResultFail;
            level->defaultResult = kResultFail;
            LevelGame_UpdateMedal(level, g_session.players[i]);
            LevelGame_SetState(level, 14);
        }
        return;
    }

    LevelGame_UpdatePauseAndRewind(level);
    const bool timedOut = LevelGame_StepClocks(level, dt);
    group->elapsedTime += dt;
    const bool timeUp = group->timeLimit > 0.0f && group->elapsedTime > group->timeLimit;
    LevelGame_StepGroup(level, group, follow, dt);

    const ChallengeGameRecord* const record = StartRecord(level);
    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
    {
        Profile* const player = g_session.players[i];
        const uint32_t value = Session_LookupPlayerValue(player);
        LevelGame_UpdatePlayerTotals(level, player);
        LevelGame_UpdateMedal(level, player);
        ChallengePlayerScores& scores = level->playerScores[value];
        float time = scores.time;
        if (group->hasTimeLimit)
        {
            time = group->timeLimit - group->elapsedTime;
            if (!record->isTimeLimited && !player->isAI)
                ChalScoreTime_c_ShowTimeForPlayer(player, true);
        }
        else
        {
            if (!player->isAI)
                ChalScoreTime_c_ShowTimeForPlayer(player, record->isTimeLimited || record->rankMode != 1);
            const float limit = record->timeLimit;
            if (limit > 0.0f && limit - time < 0.0f)
                time = limit;
        }
        scores.shownTime = time;
        if (player->isAI)
            continue;
        AssetId id;
        NamedAssets_Find("pointless_collecting", &id);
        if (Movie_SameAsset(&level->gameId, &id))
        {
            auto* const scene = static_cast<ChalScoreTime*>(IngameView_GetChallengeScoreTimeScene(g_app->layoutStack, player));
            if (!scene)
                continue;
            char16_t text[0x800] = {};
            WString_Printf(text, std::size(text), u"%d", std::max(level->playerScores[0].score, 0));
            XuiTextElement_SetText(scene->elements[(0x174 - 0xC0) / 4], text);
            WString_Printf(text, std::size(text), u"%d", std::max(level->playerScores[1].score, 0));
            XuiTextElement_SetText(scene->elements[(0x178 - 0xC0) / 4], text);
            ChalScoreTime_c_SetTime(scene, time);
            continue;
        }
        const auto medal = static_cast<uint32_t>(scores.medal);
        UIScene* const scene = IngameView_GetChallengeScoreTimeScene(g_app->layoutStack, player);
        if (!scene)
            continue;
        ChalScoreTime_c_SetScore(scene, scores.score);
        ChalScoreTime_c_SetTime(scene, time);
        // The Xbox has this inlined.
        ChalScoreTime_c_LightMedal(scene, medal);
    }

    if (group->endsNow || timedOut || timeUp)
    {
        bool end = false;
        group->isRunning = 0;
        // The Xbox reads the follow unchecked.
        if (timedOut)
        {
            end = true;
        }
        else if (timeUp)
        {
            LevelGame_StartNextGroup(level, group);
        }
        else if (group->playersResult == kResultPass)
        {
            if (follow->nextGroupOnPass == -1)
            {
                level->defaultResult = kResultFail;
                end = true;
            }
            else
            {
                LevelGame_StartNextGroup(level, group);
            }
        }
        else if (follow->nextGroupOnFail != -1)
        {
            LevelGame_StartNextGroup(level, group);
        }
        else
        {
            if (group->playersResult == kResultFail || follow->combineMode == 2 || group->othersResult == kResultFail)
                level->defaultResult = kResultPass;
            else if (group->othersResult == kResultPass)
                level->defaultResult = kResultFail;
            end = true;
        }
        if (end)
        {
            for (uint32_t i = 0; i < group->objectiveCount; ++i)
                Objective_Stop(group->objectives[i]);
            for (int32_t i = 0; i < level->playerCount; ++i)
            {
                const uint32_t value = Session_LookupPlayerValue(Session_FindPlayerByValue(i));
                if (!level->playerScores[value].result && group->results[i])
                    level->playerScores[i].result = group->results[i];
            }
            LevelGame_SetState(level, 14);
        }
    }

    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
    {
        // The Xbox hands Entity_IsLocalHumanPlayer the entity unchecked.
        const Entity* const entity = level->playerEntities[Session_LookupPlayerValue(g_session.players[i])];
        if (Entity_IsLocalHumanPlayer(entity) && entity->body->isRecovering)
            level->playerScores[i].finishWait = 1.0f;
    }
}
