#include <cstdint>
#include <string>

#include "core/bit_stream.h"
#include "core/caff.h"
#include "core/memory.h"
#include "core/system_clock.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/level_elements.h"
#include "game/live_challenges.h"
#include "game/live_session.h"
#include "game/multiplayer.h"
#include "game/net_game_fields.h"
#include "game/party_slave.h"
#include "game/profiles.h"
#include "game/replay_download.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/worlds.h"

namespace
{
constexpr int32_t kSideWidths[4] = {1, 5, 3, 1}; // unk_821220F4
constexpr int32_t kPlayerValues = 8;
constexpr int32_t kLocalProfiles = 4;
constexpr uint64_t kUpsellMs = 30000;
constexpr uint16_t kGameObjectClass = 18; // its class in g_slaveParty's 0x10C list
constexpr uint32_t kSkillWriteView = 0xFFFF0000;  // X_STATS_VIEW_SKILL
constexpr uint32_t kRelativeScore = 0x1000800A;   // X_PROPERTY_RELATIVE_SCORE
constexpr uint32_t kSessionTeam = 0x1000800B;     // X_PROPERTY_SESSION_TEAM

// The game watches its "Start Sync Time" and "Challenge Group Team Scorer" fields.
void WatchFields(LevelGameObject* game)
{
    LevelGameNetFields* const fields = LevelGameFields(game);
    MultiplayerObject* const watcher = game;
    fields->teamScorer.watcher = watcher;
    fields->startSyncTime.watcher = watcher;
}

// Inlined on the Xbox: the world of the slot at 1.
GameWorld* ActiveWorld()
{
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (slot.sceneId == 1)
            return slot.world;
    }
    return nullptr;
}

// Inlined on the Xbox: a stats upload for the player with one view of two properties.
StatsUpload* StartUpload(LevelGameObject* game, int32_t value, const Profile* player, MultiplayerSession* party)
{
    void* const block = Mem_Alloc(sizeof(StatsUpload));
    StatsUpload* const upload =
        block ? StatsUpload_Init(static_cast<StatsUpload*>(block),
                                           party->session ? &party->session->handle : nullptr, Mem_DefaultAlloc, Mem_DefaultFree)
              : nullptr;
    game->statsUploads[value] = upload;
    const uint64_t xuid = player->xuid;
    // The Xbox goes on through a null upload when the allocation fails.
    StatsUpload_FreeEntries(upload);
    upload->entries = static_cast<StatsWriteEntry*>(upload->allocate(sizeof(StatsWriteEntry)));
    *upload->entries = {};
    upload->entryCount = 1;
    upload->xuid = xuid;
    StatsUpload_ReserveProperties(upload, kSkillWriteView, 2);
    return upload;
}

// Inlined on the Xbox: whether every machine has the local side at 3 and the score fields.
bool ScoresSent(LevelGameObject* game)
{
    bool sent = LevelGameObject_AreLinksAtLoadState(game, 3);
    LevelGameNetFields* const fields = LevelGameFields(game);
    for (NetField& score : fields->playerResults)
        sent = sent && NetField_HasReachedAll(&score);
    for (NetField& score : fields->teamResults)
        sent = sent && NetField_HasReachedAll(&score);
    return sent;
}

// Inlined on the Xbox: with the party at 5, its 0x254 byte at 8 (or its challenge's flag clear once its 0x130 byte
// is 2 or more), shows the DLC upsell dialog whenever the party timer enters a new 30 seconds.
void ShowDlcUpsell(LevelGameObject* game)
{
    bool show = false;
    MultiplayerSession* const party = g_partyParty;
    if (party->state == 5)
    {
        PartyGlobalFields* const fields = PartyFields(party);
        if (static_cast<uint8_t>(fields->matchType.GetLocalValue()) < 2)
        {
            show = static_cast<uint8_t>(fields->buckets.GetLocalValue()) == 8;
        }
        else
        {
            LiveChallengeChoice challenge;
            NetField_GetChallengeChoice(&challenge, &fields->gameType);
            show = !challenge.isRandom;
        }
    }
    if (!show)
        return;
    CurrentLiveChallenge* const info = Multiplayer_Get();
    if (!g_session.hasFirstPlayer || !info || g_loadedDlcCount > 0 || !info->isDlc)
        return;
    if (Multiplayer_GetPlayTimer()->state != 1)
        return;
    const uint64_t now = PausableTimer_GetElapsed(Multiplayer_GetPlayTimer());
    if (static_cast<uint32_t>(now / kUpsellMs) > static_cast<uint32_t>(game->lastUpsellTime / kUpsellMs))
    {
        if (GameWorld* const world = ActiveWorld())
        {
            uint32_t id = LivePartyParams_Get("dlc_upsell_dialog");
            Dialog_QueueAsset(world->level->dialogQueue, &id, nullptr, g_session.players[0], "", 1, nullptr, 0,
                                 nullptr, 0, 1, 0, 0);
        }
    }
    game->lastUpsellTime = now;
}

// Inlined on the Xbox: state 4 waits for the stats uploads, then tells the session and moves on.
void SendStats(LevelGameObject* game)
{
    if (!game->hasStartedUploads)
    {
        LevelGameObject_StartStatsUploads(game);
        return;
    }
    bool done = true;
    for (StatsUpload*& upload : game->statsUploads)
    {
        if (!upload)
            continue;
        StatsUpload_Poll(upload);
        if (upload->state == 1)
        {
            done = false;
        }
        else
        {
            StatsUpload_Destroy(upload);
            upload = nullptr;
        }
    }
    if (!done)
        return;
    g_slaveParty->session->RequestEnd();
    LevelGameObject_AdvanceLoadState(game, false);
    for (int32_t i = 0; i < kLocalProfiles; ++i)
    {
        Profile* const profile = Profile_FindLocal(i);
        if (profile && !profile->isSignedOut)
            profile->gameEndTime = static_cast<int32_t>(SystemClock_GetInstance()->GetMilliseconds());
    }
}
} // namespace

// 0x823D7280
bool LevelGameObject_LinkLevel(LevelGameObject* game)
{
    if (!game->gameLevel && LevelGameObject_GetLoadState(game) < 5)
    {
        GameWorld* const world = ActiveWorld();
        if (world && world->level)
        {
            WorldLevel* const level = world->level;
            game->gameLevel = level;
            // The Xbox formats the level's address in hex into a stream it then drops.
            level->netGame = game;
            game->side = static_cast<uint32_t>(level->roundIndex);
        }
    }
    return game->gameLevel != nullptr;
}

// 0x823D73E0
void LevelGameObject_AdvanceLoadState(LevelGameObject* game, bool catchUp)
{
    LevelGameNetFields* const fields = LevelGameFields(game);
    const int32_t local = fields->targetLoadState.GetLocalValue();
    if (NetObj_IsLocal(game))
    {
        if (local < 5)
            NetField_SetUIntInRange(&fields->targetLoadState, static_cast<uint32_t>(local + 1));
        return;
    }
    const int32_t remote = fields->currentLoadState.GetLocalValue();
    if (!catchUp || remote < local)
        NetField_SetUIntInRange(&fields->currentLoadState, static_cast<uint32_t>(remote + 1));
}

// 0x823D74C8
bool LevelGameObject_AreLinksAtLoadState(LevelGameObject* game, int32_t state)
{
    bool all = true;
    for (const auto& [key, machine] : g_slaveParty->links)
    {
        switch (machine->linkState)
        {
        case 1: {
            const int32_t value = LevelGameFields(game)->currentLoadState.GetValueForMachine(machine);
            all = all && value == state;
            break;
        }
        case 2:
            break;
        default:
            all = false;
            break;
        }
    }
    return all;
}

// 0x823D7600
bool LevelGameObject_HasLinkReachedLoadState(LevelGameObject* game, int32_t state)
{
    bool any = false;
    for (const auto& [key, machine] : game->party->links)
    {
        const int32_t value = LevelGameFields(game)->currentLoadState.GetValueForMachine(machine);
        any = any || value >= state;
    }
    return any;
}

// 0x823D76E8
bool LevelGameObject_AreLocalObjectsSent()
{
    GameWorld* const world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    bool all = true;
    for (WorldObjectEntry* entry = InlineArray_Begin<WorldObjectEntry>(world->objects);
         entry < InlineArray_End<WorldObjectEntry>(world->objects); ++entry)
    {
        MultiplayerObject* const object = entry->object->netObject;
        if (!object || !NetObj_IsLocal(object))
            continue;
        const bool reached = NetObj_IsCreatedOnAllLinks(object);
        all = all && reached;
    }
    return all;
}

// 0x823D60F8
void LevelGameObject_StartStatsUploads(LevelGameObject* game)
{
    MultiplayerSession* const party = g_slaveParty;
    if ((!party->session->isRankedMatch && !SlaveParty_IsHosting()) || party->mode == 1 || party->mode == 3)
    {
        game->hasStartedUploads = 1;
        return;
    }
    bool has = false;
    int32_t place = 0;
    int32_t score = 0;
    int32_t pair[2] = {};
    float time = 0.0f;
    bool finished = false;
    bool stayed = false;
    LevelGameNetFields* const fields = LevelGameFields(game);
    if (Multiplayer_IsTeamGame())
    {
        int32_t first = 0;
        int32_t second = 0;
        int32_t unused = 0;
        LevelGameObject_ReadTeamResult(game, 0, &first, &unused);
        LevelGameObject_ReadTeamResult(game, 1, &second, &unused);
        const bool even = first == second;
        for (int32_t value = 0; value < kPlayerValues; ++value)
        {
            LevelGameObject_ReadPlayerResult(&fields->playerResults[value], &has, &place, &score, pair, &time, &finished, &stayed);
            if (!has)
                continue;
            Profile* const player = Session_FindPlayerByValue(value);
            const int32_t side = game->gameLevel->players[Session_LookupPlayerValue(player)].side;
            int32_t flag = 0;
            int32_t sideScore = 0;
            LevelGameObject_ReadTeamResult(game, side, &flag, &sideScore);
            const int32_t relative = !flag && !even ? 1 : 0;
            StatsUpload* const upload = StartUpload(game, value, player, party);
            StatsUpload_SetInt32(upload, kSkillWriteView, kRelativeScore, relative);
            StatsUpload_SetInt32(upload, kSkillWriteView, kSessionTeam, side);
            StatsUpload_Start(upload);
        }
    }
    else
    {
        for (int32_t value = 0; value < kPlayerValues; ++value)
        {
            LevelGameObject_ReadPlayerResult(&fields->playerResults[value], &has, &place, &score, pair, &time, &finished, &stayed);
            if (!has)
                continue;
            Profile* const player = Session_FindPlayerByValue(value);
            StatsUpload* const upload = StartUpload(game, value, player, party);
            StatsUpload_SetInt32(upload, kSkillWriteView, kRelativeScore, 8 - place);
            StatsUpload_SetInt32(upload, kSkillWriteView, kSessionTeam, value);
            StatsUpload_Start(upload);
        }
    }
    game->hasStartedUploads = 1;
}

// 0x823D6538
void LevelGameObject_UpdateAfterTakeover(LevelGameObject* game)
{
    if (!NetObj_IsCreatedOnAllLinks(game) || !NetObj_HaveFieldsReachedAll(game) ||
        MultiplayerSession_IsMigratingHost(game->party))
        return;
    const int32_t state = LevelGameObject_GetLoadState(game);
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    bool deferred = false;
    switch (state)
    {
    case 0:
        game->isHostReady = SlaveParty_IsHosting();
        if (!game->isHostReady)
            return;
        break;
    case 1:
        deferred = true;
        break;
    case 2:
        if (LevelGameObject_HasLinkReachedLoadState(game, 3))
            LevelGameObject_AdvanceLoadState(game, true);
        else
            deferred = true;
        break;
    case 3:
        if (!LevelGameObject_CanStart(game))
            LevelGameObject_ScheduleStart(game);
        if (LevelGameObject_HasLinkReachedLoadState(game, 4))
            LevelGameObject_AdvanceLoadState(game, true);
        break;
    default:
        break;
    }
    if (deferred)
    {
        if (static_cast<float>(static_cast<double>(now - game->deferTime)) <= 2.0f)
            return;
        g_runsDeferredElements = 1;
        LevelElements_RunDeferred(game->gameLevel->world);
        g_runsDeferredElements = 0;
    }
    LevelGameObject_RecoverTeamScorer(game);
    game->ownerChanged = 0;
}

// 0x823D6670
void LevelGameObject_RecoverTeamScorer(LevelGameObject* game)
{
    uint32_t best[4] = {};
    LevelGameNetFields* const fields = LevelGameFields(game);
    TeamScorerField_Read(&fields->teamScorer, best);
    bool has = best[0] != 0;
    uint32_t greatest = best[1];
    for (const auto& [key, machine] : game->party->links)
    {
        uint8_t bytes[8] = {};
        fields->teamScorerAcknowledge.CopyBytesForMachine(bytes, machine);
        BitStream stream{0, 0, bytes, 2, bytes, 2};
        uint32_t values[4] = {};
        for (int32_t i = 0; i < 4; ++i)
            values[i] = static_cast<uint32_t>(BitStream_ReadBitsChecked(&stream, kSideWidths[i]));
        if (values[0] && (!has || values[1] > greatest))
        {
            TeamScorerField_Write(&fields->teamScorer, values);
            has = values[0] != 0;
            greatest = values[1];
        }
    }
}

// 0x823D5808
void LevelGameObject_Update(LevelGameObject* game)
{
    if (!LevelGameObject_LinkLevel(game))
        return;
    if (game->ownerChanged)
    {
        LevelGameObject_UpdateAfterTakeover(game);
        return;
    }
    if (NetObj_IsLocal(game) && !NetObj_IsCreatedOnAllLinks(game))
        return;
    game->wasTimeoutChecked = 0;
    switch (LevelGameObject_GetLoadState(game))
    {
    case 0:
        if (game->isLevelReady)
            LevelGameObject_AdvanceLoadState(game, false);
        game->hasStartedUploads = 0;
        break;
    case 1:
        if (!game->areObjectsSent)
            game->areObjectsSent = LevelGameObject_AreLocalObjectsSent();
        if (game->areObjectsSent && game->party->clock.isSynced)
            LevelGameObject_AdvanceLoadState(game, false);
        break;
    case 2:
        if (!NetObj_IsLocal(game) || LevelGameObject_AreLinksAtLoadState(game, 2))
            LevelGameObject_AdvanceLoadState(game, true);
        break;
    case 3:
        if (!NetObj_IsLocal(game))
            LevelGameObject_AdvanceLoadState(game, true);
        else if (game->hasSentResults && ScoresSent(game))
            LevelGameObject_AdvanceLoadState(game, true);
        ShowDlcUpsell(game);
        break;
    case 4:
        SendStats(game);
        break;
    default:
        break;
    }

    game->playerValue = LevelGameObject_GetLoadState(game);
    MultiplayerObjectCursor cursor;
    for (LocalNetPlayers_Begin(&cursor); !LocalNetPlayers_IsAtEnd(&cursor); ++cursor.current)
    {
        MultiplayerObject* const player = cursor.current->second;
        const auto state = static_cast<uint8_t>(LevelGameObject_GetLoadState(game));
        NetField_SetByteInRange(&SlavePlayerFields(player)->loadState, state);
    }
}

// 0x823D5748
LevelGameObject::LevelGameObject(WorldLevel* level) : MultiplayerObject(g_slaveParty, kGameObjectClass)
{
    gameLevel = level;
    isLevelReady = 0;
    areObjectsSent = 0;
    hasSentResults = 0;
    ownerChanged = 0;
    playerValue = 0;
    deferTime = 0;
    lastUpsellTime = 0;
    side = 0;
    hasStartedUploads = 0;
    isHostReady = 1;
    WatchFields(this);
    for (StatsUpload*& upload : statsUploads)
        upload = nullptr;
}

LevelGameObject::LevelGameObject(const RemoteObjectParams* params) : MultiplayerObject(params)
{
    gameLevel = nullptr;
    isLevelReady = 0;
    areObjectsSent = 0;
    hasSentResults = 0;
    ownerChanged = 0;
    playerValue = 0;
    deferTime = 0;
    lastUpsellTime = 0;
    side = 0;
    hasStartedUploads = 0;
    isHostReady = 1;
    WatchFields(this);
    for (StatsUpload*& upload : statsUploads)
        upload = nullptr;
}

// 0x823D5688 without the free
LevelGameObject::~LevelGameObject()
{
    if (WorldLevel* const level = gameLevel)
    {
        if (level->netGame == this)
        {
            level->netGame = nullptr;
            if (level->gameState)
            {
                level->nextState = static_cast<uint32_t>(level->gameState);
                if (level->gameState != 3)
                    level->gameState = 3;
            }
        }
        gameLevel = nullptr;
    }
    for (StatsUpload*& upload : statsUploads)
    {
        if (upload)
        {
            StatsUpload_Destroy(upload);
            upload = nullptr;
        }
    }
}

// 0x823D5688
void LevelGameObject::Destroy(int32_t flags)
{
    this->~LevelGameObject();
    if (flags & 1)
        Mem_Free(this);
}

// 0x824B11A0
Object* LevelGameObject::GetConstFields()
{
    return reinterpret_cast<Object*>(fields);
}

// 0x824B11A0
uint8_t* LevelGameObject::GetFields()
{
    return reinterpret_cast<uint8_t*>(fields);
}

// 0x823D5800
bool LevelGameObject::TryFinishSetup()
{
    return LevelGameObject_LinkLevel(this);
}

// 0x8267EE90
std::string LevelGameObject::FormatDebugString(bool html)
{
    return NetObj_FormatDebugString(this, html);
}

// 0x826B9BD0
bool LevelGameObject::CanPassToHost()
{
    return true;
}

// 0x82356FE8
float LevelGameObject::GetDestroyDelay()
{
    return 5.0f;
}

// 0x826B9BD0
bool LevelGameObject::CanRequestOwnership()
{
    return true;
}

// 0x824B1228
NetObjOwnershipPermission LevelGameObject::GetOwnershipPermission()
{
    return {1, 0};
}

// 0x823D64B8
void LevelGameObject::OnOwnerChanged(NetMachine*)
{
    if (!NetObj_IsLocal(this))
        return;
    NetField_SetUIntInRange(&LevelGameFields(this)->targetLoadState, static_cast<uint32_t>(playerValue));
    ownerChanged = 1;
    deferTime = SystemClock_GetInstance()->GetMilliseconds();
}

// 0x824E3AD0
void LevelGameObject::FillPriorityOrigin(NetPriorityOrigin*) {}

// 0x82357AA8
NetObjHandoverPriority LevelGameObject::GetHandoverPriority()
{
    return {0.0f};
}

// 0x826B9BC8
bool LevelGameObject::TakesNearbyObjects()
{
    return false;
}

// 0x826B9BD0
bool LevelGameObject::ShouldSendUpdateTo(NetMachine*)
{
    return true;
}

// 0x823D5680
uint16_t LevelGameObject::GetClassId()
{
    return kGameObjectClass;
}

// 0x826B9BC8
bool LevelGameObject::CarriesVoice()
{
    return false;
}

// 0x824C1690. Bit widths from unk_82143384.
void NetField_SetChallengeChoice(NetField* field, const LiveChallengeChoice* challenge)
{
    static constexpr int32_t kWidths[2] = {6, 1};
    uint8_t bytes[16] = {};
    BitStream stream{0, 0, bytes, 1, bytes, 1};
    const uint32_t values[2] = {challenge->id, challenge->isRandom ? 1u : 0u};
    for (int32_t i = 0; i < 2; ++i)
        BitStream_WriteBits(&stream, values[i], kWidths[i]);
    NetField_SetPackedByte(field, bytes);
}

// 0x824C1728. Bit widths from unk_82143384.
LiveChallengeChoice* NetField_GetChallengeChoice(LiveChallengeChoice* out, NetField* field)
{
    static constexpr int32_t kWidths[2] = {6, 1};
    uint8_t bytes[16];
    field->CopyLocalBytes(bytes);
    BitStream stream{0, 0, bytes, 1, bytes, 1};
    uint32_t values[2];
    for (int32_t i = 0; i < 2; ++i)
        values[i] = static_cast<uint32_t>(BitStream_ReadBitsChecked(&stream, kWidths[i]));
    out->id = values[0];
    out->isRandom = values[1] != 0;
    out->challenge = LiveChallenges_GetById(values[0]);
    out->category = out->challenge->category;
    return out;
}
