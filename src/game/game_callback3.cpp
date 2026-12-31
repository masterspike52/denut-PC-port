#include "game/game_callback3.h"

#include <cstring>

#include "core/asset_id.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/frontend.h"
#include "game/level_load.h"
#include "game/session.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/loading_screen.h"
#include "game/mp_level_game.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/objects.h"
#include "game/profiles.h"
#include "game/script_conditions.h"
#include "game/worlds.h"

namespace
{
constexpr int32_t kGroups = 4;
constexpr uint32_t kAllGroups = 0xFFFF;
constexpr int32_t kCountdownKind = 9;
constexpr int32_t kQueuedMessageKind = 2;

// A section of the pending level load's asset: a kind (0 ends the list), then the bytes to the next.
struct PendingChallengeSection
{
    int32_t kind; // 0x00
    uint8_t unk04[8];
    uint32_t nextOffset; // 0x0C, the bytes to the next section
    uint8_t unk10[0xB8];
    uint32_t dialog; // 0xC8, in kind 1: the dialog FinishedGame_OnResultsClosed opens
    uint8_t unkCC[0x1D4];
    int32_t awardsBingoCard; // 0x2A0, in kind 1: bingo card params when set, jiggy params when clear
};

// The jiggy and bingo card params, as FinishedGame_OnResultsClosed fills them.
struct ChallengeAwardParams : AvatarParams
{
    uint8_t unk1C0[0xEC];
    uint32_t timesOut; // 0x2AC
    uint32_t owner;  // 0x2B0, an entity, as a 32-bit address
};

struct WorldMessageMoveToPosition : WorldMessage // objMsgId_Avatar_MoveToPosition, 96 bytes on the Xbox
{
    uint8_t unk04[0xC];
    Vec4 position;   // 0x10
    float angles[3]; // 0x20, angles
    uint8_t unk2C[4];
    Vec4 velocity;            // 0x30, a velocity
    Vec4 angularVelocity;     // 0x40, a turn rate
    int32_t movesResetPlace;  // 0x50
    int32_t cameraGroup;      // 0x54
    int32_t keepsCameraGroup; // 0x58
    uint8_t unk5C[4];
};

struct WorldMessageTalkToNPC : WorldMessage // objMsgId_Director_PlayerTalkToNPC, 12 bytes on the Xbox
{
    int32_t objectType; // 0x04, the id the world's 0x89C entries match
    Profile* player;    // 0x08, the entity's player
};

GameWorld* EntityWorld(const Entity* entity)
{
    return reinterpret_cast<GameWorld*>(entity->world);
}

// The world lists and the message calls hold the game's entities through other types.
Entity* AsEntity(WorldActorObject* target)
{
    return reinterpret_cast<Entity*>(target);
}

WorldActorObject* AsTarget(Entity* entity)
{
    return reinterpret_cast<WorldActorObject*>(entity);
}

GameWorld* CurrentWorld()
{
    return g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
}

// The entity of the world's 0x89C entry with the id, or null.
Entity* FindEntity(GameWorld* world, int32_t id)
{
    for (WorldActorEntry* entry = world->actors; entry < world->actorsEnd; ++entry)
    {
        if (entry->type == id)
            return AsEntity(entry->actor);
    }
    return nullptr;
}

// The first kind 1 section, or null when the list ends first.
const PendingChallengeSection* FindSection(const void* data)
{
    const auto* section = static_cast<const PendingChallengeSection*>(data);
    while (section && section->kind != 0)
    {
        if (section->kind == 1)
            return section;
        section = reinterpret_cast<const PendingChallengeSection*>(reinterpret_cast<const uint8_t*>(section) +
                                                                  section->nextOffset);
    }
    return nullptr;
}

// Which of the four groups EntityGroupPauses_SendToGroups sends the entity's message in.
int32_t EntityGroup(const Entity* entity)
{
    const uint8_t kind = entity->entityKind;
    if (kind == 2 || Entity_IsLocalHumanPlayer(entity))
        return 1;
    if (kind == 4)
        return 2;
    return kind == 5 ? 3 : 0;
}
} // namespace

// 0x82383D88. The entry whose challengeId or secondChallengeId is the asset.
ChallengeStartPlace* WorldTypeSettings_FindChallengeStartPlace(WorldTypeSettings* block, const AssetId* id)
{
    for (int32_t i = 0; i < block->npcChallengeCount; ++i)
    {
        ChallengeStartPlace* const entry = &block->npcChallenges[i];
        if (Movie_SameAsset(id, &entry->challengeId) || Movie_SameAsset(id, &entry->secondChallengeId))
            return entry;
    }
    return nullptr;
}

// 0x82383B88. Raises the counters of the groups in the mask, or drops them when lower is set.
// Groups raised to 1 with a zero float get message 72; a counter dropped to 0 sets its float to 0.5.
void EntityGroupPauses_HoldOrRelease(EntityGroupPauses* block, uint32_t groups, int32_t lower)
{
    if (lower)
    {
        for (int32_t i = 0; i < kGroups; ++i)
        {
            if ((groups >> i) & 1 && block->holdCounts[i]-- == 1)
                block->releaseTimers[i] = 0.5f;
        }
        return;
    }
    int32_t raised[kGroups] = {};
    bool any = false;
    for (int32_t i = 0; i < kGroups; ++i)
    {
        if ((groups >> i) & 1 && ++block->holdCounts[i] == 1 && block->releaseTimers[i] == 0.0f)
        {
            raised[i] = 1;
            any = true;
        }
    }
    if (!any)
        return;
    WorldMessage message;
    WorldMessage_Init(&message, kObjMsgActorActionEnd);
    EntityGroupPauses_SendToGroups(block, &message, raised);
}

// 0x82383CB0. Sends the message to each entity of the world's 0x89C list in a set group, unless its removalLink is set.
void EntityGroupPauses_SendToGroups(EntityGroupPauses* block, void* message, const int32_t* groups)
{
    for (int32_t group = 0; group < kGroups; ++group)
    {
        if (!groups[group])
            continue;
        GameWorld* const world = block->world;
        WorldActorEntry* const end = world->actorsEnd;
        for (WorldActorEntry* entry = world->actors; entry < end; ++entry)
        {
            const Entity* const entity = AsEntity(entry->actor);
            if (EntityGroup(entity) == group && !entity->removalLink.prev)
                entry->actor->HandleMessage(message);
        }
    }
}

// 0x821F4D38. The first entity of the world's 0x8B0 list that is local: by its net object, else by isLocal.
Entity* World_GetLocalPlayerActor(GameWorld* world)
{
    for (WorldPlayerActor* entry = world->playerActors; entry < world->playerActorsEnd; ++entry)
    {
        Entity* const entity = entry->actor;
        const bool local = entity->netObject ? NetObj_IsLocal(entity->netObject) : entity->isLocal != 0;
        if (local)
            return entity;
    }
    return nullptr;
}

// 0x821D23E0. Sends the entity message 46, between the handle kind calls of LevelScript_RecordTransformWithChild.
void Entity_MoveToPosition(Entity* entity, const Vec4* position, const float* angles, int32_t movesResetPlace, int32_t cameraGroup)
{
    LevelScript_RecordTransformWithChild(entity);
    WorldMessageMoveToPosition message;
    WorldMessage_Init(&message, kObjMsgAvatarMoveToPosition);
    message.position = *position;
    if (angles)
        std::memcpy(message.angles, angles, sizeof(message.angles));
    else
        Entity_GetWorldAngles(entity, message.angles);
    message.movesResetPlace = movesResetPlace;
    message.cameraGroup = cameraGroup;
    AsTarget(entity)->HandleMessage(&message);
    LevelScript_RecordTransformWithChild(entity);
}

// 0x822B0B20
void Entity_MoveToPositionWithVelocity(Entity* entity, const Vec4* position, const float* angles, const Vec4* velocity,
                              const Vec4* turn, int32_t keepsCameraGroup)
{
    WorldMessageMoveToPosition message;
    WorldMessage_Init(&message, kObjMsgAvatarMoveToPosition);
    message.position = *position;
    if (angles)
        std::memcpy(message.angles, angles, sizeof(message.angles));
    else
        Entity_GetWorldAngles(entity, message.angles);
    message.velocity = *velocity;
    message.angularVelocity = *turn;
    message.keepsCameraGroup = keepsCameraGroup;
    AsTarget(entity)->HandleMessage(&message);
}

// 0x823D5288. The countdown's callback: makes the jiggy or bingo card params object and opens the dialog.
// Without a kind 1 section the Xbox reads address 0x2A0; the port takes jiggy params and skips the dialog.
void FinishedGame_OnResultsClosed(GameWorld* world, Profile* player)
{
    if (g_finishedGameReplay)
    {
        Mem_Free(g_finishedGameReplay);
        g_finishedGameReplay = nullptr;
    }
    g_showsFinishedGame = 0;
    if (g_pendingLevelLoad.challenge)
    {
        if (void* const data = Asset_Get(&g_pendingLevelLoad.challenge, 1))
        {
            const PendingChallengeSection* const section = FindSection(data);
            if (g_spawnsGameAward)
            {
                GameWorld* const current = CurrentWorld();
                Entity* owner = nullptr;
                if (const ChallengeStartPlace* const found = WorldTypeSettings_FindChallengeStartPlace(&current->typeSettings, &g_pendingLevelLoad.challenge))
                    owner = FindEntity(current, found->npcType);
                if (!owner)
                    owner = World_GetLocalPlayerActor(current);

                AssetId id;
                NamedAssets_Find(section && section->awardsBingoCard ? "bingocard_params" : "jiggy_params", &id);
                auto* const params = static_cast<ChallengeAwardParams*>(Asset_AllocCopy(&id));
                params->takesBodyFromAsset = 0;
                params->timesOut = 1;
                params->owner = Caff_Address(owner);
                params->worldAddress = Caff_Address(CurrentWorld());
                Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, nullptr);
                Mem_Free(params);
            }
            if (g_lastGameResult == 1 && section)
            {
                const char* const suffix = g_finishedGamePlace <= 1 ? "a" : g_finishedGamePlace <= 2 ? "c" : "e";
                Dialog_QueueAsset(CurrentWorld()->level->dialogQueue, &section->dialog, 0, player, suffix, 1, nullptr,
                                     0, 0, 0, 0, 0, 0);
            }
            Asset_Release(data);
        }
    }
    EntityGroupPauses_HoldOrRelease(&world->holds, kAllGroups, 1);
}

// 0x82503A28. State 21: ends the round, then finishes the game with isRestarting set, else moves to state 22 and makes
// the params object once. Without a type 1 record the Xbox reads address 0x2A0; the port takes jiggy params.
void WorldLevel_EndGameAndGivePrize(WorldLevel* level)
{
    level->hasRounds = 0;
    if (!level->gameCleared)
    {
        LevelGame_Clear(level, 1);
        level->gameCleared = 1;
        return;
    }
    if (level->isRestarting)
    {
        LevelGame_TearDown(level);
        return;
    }
    if (level->gameState != 22)
        level->gameState = 22;
    if (!level->givesPrize)
        return;
    const ChallengeGameRecord* record = level->gameRecords;
    while (record && record->type && record->type != 1)
        record = reinterpret_cast<const ChallengeGameRecord*>(reinterpret_cast<const uint8_t*>(record) +
                                                                   record->size);
    if (record && record->type != 1)
        record = nullptr;

    AssetId id;
    NamedAssets_Find(record && record->awardsBingoCard ? "bingocard_params" : "jiggy_params", &id);
    auto* const params = static_cast<ChallengeAwardParams*>(Asset_AllocCopy(&id));
    params->takesBodyFromAsset = 0;
    params->timesOut = 1;
    GameWorld* const world = level->world;
    Entity* owner = nullptr;
    if (const ChallengeStartPlace* const found = WorldTypeSettings_FindChallengeStartPlace(&world->typeSettings, &level->gameId))
        owner = FindEntity(world, found->npcType);
    if (!owner)
        owner = level->playerEntities[0];
    params->owner = Caff_Address(owner);
    params->worldAddress = Caff_Address(world);
    Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, nullptr);
    Mem_Free(params);
    level->givesPrize = 0;
}

// 0x82553630. The context goes where the countdown's world would.
void IngameView_ShowStartCountdown(Profile* player, CountdownCallback callback, void* context)
{
    if (IngameView_GetCountdownScene(g_app->layoutStack, player))
        IngameView_HideCountdown(g_app->layoutStack, player, 1);
    ChallengeCountdownParams params{};
    params.onDone = callback;
    params.context = static_cast<GameWorld*>(context);
    params.player = player;
    params.state = 3;
    params.rating = 4;
    params.result = 0.0f;
    params.isScore = 0;
    params.nameKey = "";
    params.showsMedals = 0;
    params.endsByItself = 1;
    IngameView_ShowCountdown(g_app->layoutStack, player, &params);
}

// 0x825537B8. Replaces the player's countdown with one that calls FinishedGame_OnResultsClosed.
void IngameView_ShowFinishedGameResults(Profile* player, GameWorld* world, int32_t rating, int32_t isScore,
                                 const void* nameKey, int32_t showsMedals, const uint32_t* replayGame, float result)
{
    if (IngameView_GetCountdownScene(g_app->layoutStack, player))
        IngameView_HideCountdown(g_app->layoutStack, player, 1);
    ChallengeCountdownParams params{};
    params.onDone = FinishedGame_OnResultsClosed;
    params.context = world;
    params.player = player;
    params.state = kCountdownKind;
    params.rating = rating;
    params.result = result;
    params.isScore = isScore;
    params.nameKey = nameKey;
    params.showsMedals = showsMedals;
    params.endsByItself = 0;
    params.replayGame = *replayGame;
    IngameView_ShowCountdown(g_app->layoutStack, player, &params);
}

// 0x82543038. Places the entity for the pending level load, then queues message 160 or shows the countdown.
void Entity_ArriveForPendingChallenge(Entity* entity)
{
    if (!g_pendingLevelLoad.challenge)
        return;
    GameWorld* const world = EntityWorld(entity);
    if (const ChallengeStartPlace* const found = WorldTypeSettings_FindChallengeStartPlace(&world->typeSettings, &g_pendingLevelLoad.challenge))
    {
        const int32_t id = found->npcType;
        if (Entity* const target = FindEntity(world, id))
        {
            world->level->dialogQueue->levelLoadEntity = target;
            if (found->hasPosition)
            {
                const Vec4 position = found->position;
                const float angles[3] = {found->angles[0], found->angles[1], found->angles[2]};
                Entity_MoveToPosition(entity, &position, angles, 0, 0);
            }
            if (!g_showsFinishedGame)
            {
                WorldMessageTalkToNPC message;
                WorldMessage_Init(&message, kObjMsgDirectorPlayerTalkToNPC);
                message.player = entity->player;
                message.objectType = id;
                auto* const queued = static_cast<QueuedWorldMessage*>(InlineArray_Push(&world->queuedMessages));
                queued->stepsLeft = kQueuedMessageKind;
                // The Xbox copies the type's 12 bytes; the port copies the native message.
                std::memcpy(queued->message, &message, sizeof(message));
            }
        }
    }
    if (g_showsFinishedGame == 1)
    {
        EntityGroupPauses_HoldOrRelease(&world->holds, kAllGroups, 0);
        IngameView_ShowFinishedGameResults(entity->player, world, g_finishedGamePlace, g_finishedGameByScore, g_finishedGameName,
                                    g_finishedGameShowsMedals, &g_finishedGameAsset, g_finishedGameValue);
    }
}

// 0x823E95A0
const ChallengeAutobeginEntry* ChallengeAutobeginList_FindEntry(const void* list, const AssetId* challenge)
{
    const auto* entry = static_cast<const ChallengeAutobeginEntry*>(list);
    const auto count = static_cast<int32_t>(Asset_GetSize(const_cast<void*>(list)) / sizeof(ChallengeAutobeginEntry));
    for (int32_t i = 0; i < count; ++i, ++entry)
    {
        if (Movie_SameAsset(challenge, entry))
            return entry;
    }
    return nullptr;
}

// 0x825431A8. The Xbox compares the world's first word with the entry's scene.
bool ChallengeAutobeginList_StartChallenge(const AssetId* challenge, GameWorld* world)
{
    AssetId id = 0;
    NamedAssets_Find("challenge_autobegin_list", &id);
    if (!id)
        return false;
    void* const list = Asset_Get(&id, 1);
    if (!list)
        return false;
    bool started = false;
    void* dlcList = nullptr;
    const ChallengeAutobeginEntry* entry = ChallengeAutobeginList_FindEntry(list, challenge);
    if (!entry && g_loadedDlcCount > 0)
    {
        NamedAssets_Find("dlc_challenge_autobegin_list", &id);
        if (id)
        {
            dlcList = Asset_Get(&id, 1);
            if (dlcList)
                entry = ChallengeAutobeginList_FindEntry(dlcList, challenge);
        }
    }
    if (entry)
    {
        if (Movie_SameAsset(world, &entry->scene))
        {
            const Profile* const player = g_session.players[0];
            Entity* const avatar = player && !player->isAI && static_cast<uint32_t>(player->padIndex) < 4
                                       ? world->players[player->padIndex].entity
                                       : nullptr;
            if (avatar)
            {
                std::memcpy(&g_pendingLevelLoad, entry, sizeof(g_pendingLevelLoad));
                g_showsFinishedGame = 0;
                Entity_ArriveForPendingChallenge(avatar);
                started = true;
            }
        }
        else
        {
            Level_LeaveForScene(&entry->scene, world, 0, nullptr);
            std::memcpy(&g_pendingLevelLoad, entry, sizeof(g_pendingLevelLoad));
            g_showsFinishedGame = 0;
            started = true;
        }
    }
    Asset_Release(list);
    if (dlcList)
        Asset_Release(dlcList);
    return started;
}

// 0x824F23D8. Runs the level's time of day, then places the first local entity for a pending level load.
void WorldLevel_OnSceneBegun(intptr_t arg)
{
    auto* const world = reinterpret_cast<GameWorld*>(arg);
    WorldLevel* const level = world->level;
    LevelFillers_ApplyTimeOfDaySettings(&level->fillers);
    TownsfolkSpots_AddToGrid(&level->townsfolkSpots);
    LevelFillers_FillRegionsAround(&level->fillers, nullptr);
    Entity* const entity = World_GetLocalPlayerActor(world);
    if (entity && Entity_IsLocalHumanPlayer(entity))
        Entity_ArriveForPendingChallenge(entity);
}
