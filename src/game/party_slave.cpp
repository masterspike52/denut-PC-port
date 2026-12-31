#include "game/party_slave.h"

#include <array>
#include <cmath>
#include <cstring>
#include <new>

#include "core/asset_id.h"
#include "core/bit_stream.h"
#include "core/memory.h"
#include "core/system_clock.h"
#include "game/audio.h"
#include "game/entity.h"
#include "game/level_elements.h"
#include "game/level_load.h"
#include "game/live_challenges.h"
#include "game/live_session.h"
#include "game/mp_results.h"
#include "game/net_game_fields.h"
#include "game/objects.h"
#include "game/profiles.h"
#include "game/replay_saving.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/worlds.h"

uint8_t g_sendsNetObjects;                     // 0x82E1993E
uint32_t g_aiPlayerCount;                      // 0x82E19944
NetObjectClassInfo g_baseNetObjectClasses[6];  // 0x82E1BA80
NetObjectClassInfo g_gameNetObjectClasses[11]; // 0x82E289B0

namespace
{
constexpr uint16_t kGlobalClass = 0;
constexpr uint16_t kPlayerClass = 1;
constexpr uint16_t kPlayerIds = 8;
constexpr uint16_t kLobbyClass = 17;
constexpr int32_t kLobbyMaxRetries = 4;
constexpr uint32_t kSlotNotFound = 2; // a world in no slot reads as this

// UI_ShowMessageId's messages.
constexpr int32_t kMessageLeft = 2;      // a leave of kind 0 or 4
constexpr int32_t kMessageLeftMigrationFailed = 3; // reasons 8 to 14
constexpr int32_t kMessageLeftArbitrationFailed = 4; // reason 15
constexpr int32_t kMessageMigrationBegins = 10; // what OnMigrationBegin shows offline
constexpr int32_t kMessageMigrationFinished = 11; // what OnMigrationEnd shows offline once one is done

bool Online()
{
    return g_isOnline && UIManager_Get()->isInLobby;
}

bool IsHost(const MultiplayerSession* party)
{
    return party->localMachine && party->localMachine->isHost;
}

// The first world slot with a clear sceneId, or none.
GameWorld* FirstWorld()
{
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (!slot.sceneId)
            return slot.world;
    }
    return nullptr;
}

// The sceneId of the world's slot.
uint32_t WorldSlotState(const GameWorld* world)
{
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (slot.world == world)
            return slot.sceneId;
    }
    return kSlotNotFound;
}

GameWorld* CurrentWorld()
{
    return g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
}

// The world of the slot whose sceneId is 1, or none.
GameWorld* LoadedWorld()
{
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (slot.sceneId == 1)
            return slot.world;
    }
    return nullptr;
}

bool IsAI(MultiplayerObject* player)
{
    return static_cast<uint8_t>(PlayerFields(player)->isAi()->GetLocalValue()) != 0;
}

// Inlined in both of SlavePlayerObject's constructors.
SlavePlayerPriority* MakeSource(SlavePlayerObject* player)
{
    void* const block = Mem_Alloc(sizeof(SlavePlayerPriority));
    return block ? new (block) SlavePlayerPriority(player) : nullptr;
}

// Likewise: the player watches its state, score and ready fields.
void WatchFields(SlavePlayerObject* player)
{
    SlavePlayerFieldBlock* const fields = player->Fields();
    fields->playerState.watcher = player;
    fields->playerScore.watcher = player;
    fields->readyGroup.watcher = player;
}

// unk_82141F68 and unk_82141FA4, the packed widths of "Player state" and "Player score".
constexpr int32_t kStateWidths[5] = {16, 16, 16, 24, 1};
constexpr int32_t kScoreWidths[3] = {16, 16, 16};
constexpr int32_t kPackedBias = 100;
constexpr float kSecondsPerMs = 0.001f;
constexpr uint32_t kMinPriority = 50;
constexpr uint32_t kMaxPriority = 100;

// Inlined in Initialise: adds a value to the named Live context.
void AddLiveContextValue(MultiplayerSession* party, const std::string& context, uint32_t value, const std::string& name)
{
    LiveContextValue entry{};
    entry.id = value;
    entry.name = name;
    SlaveNetParty_FindLiveContextByName(party, context)->values.push_back(entry);
}

void AddClass(const NetObjectClassInfo& entry, MultiplayerSession* party)
{
    MultiplayerSession_AddNetObjectClass(entry.name, entry.classId, entry.maxObjects, entry.makeFields, entry.makeRemote, entry.destroy,
                                entry.fieldDescs, party, entry.handsOverObjects != 0);
}
} // namespace

// 0x8235E7B0
SlaveMachineDescs::SlaveMachineDescs() = default;

// 0x8235ECE8, the deleting destructor
SlaveMachineDescs::~SlaveMachineDescs() = default;

// 0x82362A80
void SlaveMachineDescs::AddFields()
{
    MachineNetFieldDescs::AddFields();
    NetDef_AddToBlock(&partyUpSession, this, "Party up session");
    NetDef_AddToBlock(&partyInfo, this, "Party Info");
    NetDef_AddToBlock(&partyUpTime, this, "Partyup time");
}

SlaveMachineFields::SlaveMachineFields(MultiplayerSession* party) : NetMachineFields(party)
{
    sessionField = &partyUpSession;
    stateOrInfoField = &partyInfo;
    seedOrTimeField = &partyUpTime;
}

// 0x8235A360, the deleting destructor
SlaveMachineFields::~SlaveMachineFields() = default;

// 0x82362B40
void SlaveMachineFields::InstallFields()
{
    auto* const descs = static_cast<SlaveMachineDescs*>(this->descs);
    NetMachineFields::InstallFields();
    InstallField(this, &partyUpSession, &descs->partyUpSession);
    InstallField(this, &partyInfo, &descs->partyInfo);
    InstallField(this, &partyUpTime, &descs->partyUpTime);
}

// 0x82362C38
void SlaveMachineFields::InitOwnerSides(NetMachine* host)
{
    NetMachineFields::InitOwnerSides(host);
    NetField_InitPeersSide(&partyUpSession, machine->IsLocalMachine(), machine);
    NetField_InitPeersSide(&partyInfo, machine->IsLocalMachine(), machine);
    NetField_InitPeersSide(&partyUpTime, machine->IsLocalMachine(), machine);
}

// 0x824BAC28
SlaveGlobalDescs::SlaveGlobalDescs() = default;

// 0x824BACD8, the deleting destructor
SlaveGlobalDescs::~SlaveGlobalDescs() = default;

// 0x824C23C0
void SlaveGlobalDescs::AddFields()
{
    NetDef_AddToBlock(&matchmakingInfo, this, "Matchmaking Info");
    matchmakingRetryInfo.defaultValue.contents = 0;
    matchmakingRetryInfo.minByte = 0;
    matchmakingRetryInfo.minWord = 0;
    matchmakingRetryInfo.maxWord = kLobbyMaxRetries;
    matchmakingRetryInfo.bitCount = NetDefBitCount(kLobbyMaxRetries);
    NetDef_AddToBlock(&matchmakingRetryInfo, this, "Matchmaking Retry Info");
}

// 0x824B7B08, the deleting destructor
SlaveGlobalFields::~SlaveGlobalFields() = default;

// 0x824C2470. The retry count starts at its description's default.
void SlaveGlobalFields::InstallFields()
{
    auto* const descs = static_cast<SlaveGlobalDescs*>(this->descs);
    InstallField(this, &matchmakingInfo, &descs->matchmakingInfo);
    InstallField(this, &matchmakingRetryInfo, &descs->matchmakingRetryInfo);
    NetFieldValue_Assign(&matchmakingRetryInfo.current, &descs->matchmakingRetryInfo.defaultValue);
}

// 0x824C02A0
NetFieldBlock* SlaveGlobalFields_Create(MultiplayerObject* object)
{
    return new SlaveGlobalFields(object);
}

SlaveGlobalObject::SlaveGlobalObject(MultiplayerSession* party) : PartyGlobalObject(party)
{
    this->party->globalObject = this;
}

SlaveGlobalObject::SlaveGlobalObject(const RemoteObjectParams* params) : PartyGlobalObject(params)
{
    party->globalObject = this;
}

// 0x824C2500 without the free; the base lets go of the party's globalObject.
SlaveGlobalObject::~SlaveGlobalObject() = default;

// 0x824C2500
void SlaveGlobalObject::Destroy(int32_t flags)
{
    this->~SlaveGlobalObject();
    if (flags & 1)
        Mem_Free(this);
}

// 0x826B9BC8
uint16_t SlaveGlobalObject::GetClassId()
{
    return 0;
}

// 0x824C02F0
void SlaveGlobalObject_Create(RemoteObjectParams* params)
{
    if (void* const block = Mem_Alloc(sizeof(SlaveGlobalObject)))
        new (block) SlaveGlobalObject(params);
}

// 0x824B9370, the deleting destructor
WorldPlayerDescs::~WorldPlayerDescs() = default;

// 0x823584B0
void WorldPlayerDescs::AddFields()
{
    StatsPlayerDescs::AddFields();
}

// 0x824B9628
SlavePlayerDescs::SlavePlayerDescs() = default;

// 0x824B9D78, the deleting destructor
// 0x824B9770, its body: the members' destructors.
SlavePlayerDescs::~SlavePlayerDescs() = default;

// 0x824B3158. "Player score" goes to every peer at once, and a create message first clears a peer's field states.
void SlavePlayerDescs::AddFields()
{
    StatsPlayerDescs::AddFields();
    SetValueByte(&loadState.defaultValue, 0);
    loadState.minByte = 0;
    loadState.maxByte = 6;
    loadState.minWord = NetDefBitCount(6);
    NetDef_AddToBlock(&loadState, this, "Challenge load state");
    NetDef_AddToBlock(&playerState, this, "Player state");
    NetDef_AddToBlock(&playerScore, this, "Player score");
    SetValueByte(&hasStartedChallenge.defaultValue, 0);
    NetDef_AddToBlock(&hasStartedChallenge, this, "Started Challenge");
    SetValueByte(&challengeGroup.defaultValue, 0);
    challengeGroup.minByte = 0;
    challengeGroup.maxByte = 31;
    challengeGroup.minWord = NetDefBitCount(31);
    NetDef_AddToBlock(&challengeGroup, this, "Challenge Group");
    SetValueByte(&readyGroup.defaultValue, 0);
    readyGroup.minByte = 0;
    readyGroup.maxByte = 31;
    readyGroup.minWord = NetDefBitCount(31);
    NetDef_AddToBlock(&readyGroup, this, "Ready for Challenge Group");
    SetValueByte(&canGroupExpire.defaultValue, 1);
    NetDef_AddToBlock(&canGroupExpire, this, "Challenge group can expire");
    livesCount.minByte = 0;
    SetValueByte(&livesCount.defaultValue, 3);
    livesCount.maxByte = 3;
    livesCount.minWord = NetDefBitCount(3);
    NetDef_AddToBlock(&livesCount, this, "Num Lives");
    SetValueByte(&isInQotkRegion.defaultValue, 0);
    NetDef_AddToBlock(&isInQotkRegion, this, "In QOTK Region");
    wantedTeam.minByte = 0;
    SetValueByte(&wantedTeam.defaultValue, 2);
    wantedTeam.maxByte = 2;
    wantedTeam.minWord = NetDefBitCount(2);
    NetDef_AddToBlock(&wantedTeam, this, "Wanted team");
    SetValueByte(&playedAgainstDev.defaultValue, 0);
    NetDef_AddToBlock(&playedAgainstDev, this, "Viral Played Against Dev");
    NetDef_AddToBlock(&objectGroupId, this, "Object collection group ID");
    playerScore.bypassesDirtyList = 1;
    playerScore.blockDescs->clearsPeerStates = 1;
}

// 0x824B9D10
// 0x824C0FD8, from the 0x38 sub-object
PlayerStateField::~PlayerStateField() = default;

// 0x824BEFB8
void PlayerStateField::OnRemoteChanged()
{
    if (watcher)
        SlavePlayerObject_OnPlayerStateChange(static_cast<SlavePlayerObject*>(watcher), watchedField);
}

// 0x824BEFB8
void PlayerStateField::OnLocalChanged()
{
    if (watcher)
        SlavePlayerObject_OnPlayerStateChange(static_cast<SlavePlayerObject*>(watcher), watchedField);
}

// 0x824B2650
void SlavePlayerObject_OnPlayerStateChange(SlavePlayerObject* player, NetField* field)
{
    if (field != &player->Fields()->playerState || !player->level)
        return;
    int32_t score = 0;
    int32_t pair[2] = {};
    uint32_t ms = 0;
    bool finished = false;
    PlayerStateField_Read(&player->Fields()->playerState, &score, pair, &ms, &finished);
    LevelGame_SetPlayerState(player->level, Session_FindPlayerByValue(player->playerValue), score, pair,
                             static_cast<float>(ms) * kSecondsPerMs, finished);
}

// 0x824B2898
void PlayerStateField_Read(NetField* field, int32_t* score, int32_t* pair, uint32_t* ms, bool* finished)
{
    uint8_t bytes[16];
    field->CopyLocalBytes(bytes);
    BitStream stream{0, 0, bytes, 10, bytes, 10};
    uint32_t values[5];
    for (int i = 0; i < 5; ++i)
        values[i] = BitStream_ReadBitsOrZero(&stream, kStateWidths[i]);
    *score = static_cast<int32_t>(values[0]) - kPackedBias;
    *ms = values[3];
    pair[0] = static_cast<int32_t>(values[1]) - kPackedBias;
    pair[1] = static_cast<int32_t>(values[2]) - kPackedBias;
    *finished = values[4] != 0;
}

// 0x824FE628. The Xbox hands it the level's 0x1B60.
void LevelGame_SetPlayerState(WorldLevel* level, Profile* player, int32_t score, const int32_t* pair,
                              float time, bool finished)
{
    const uint32_t value = Session_LookupPlayerValue(player);
    if (NetPlayer_FindBySlot(static_cast<int32_t>(value)) && finished)
        level->players[value].refreshesFinishPositions = 1;
    level->playerScores[value].score = score;
    level->players[value].sideScores[0] = pair[0];
    level->players[value].sideScores[1] = pair[1];
    level->playerScores[value].time = time;
    level->players[value].hasFinished[0] = finished ? 1 : 0;
}

// 0x8235AF28
// 0x8235FBF0, from the 0x38 sub-object
PlayerScoreField::~PlayerScoreField() = default;

// 0x824BF0A0
void PlayerScoreField::OnRemoteChanged()
{
    if (watcher)
        SlavePlayerObject_OnPlayerScoreChange(static_cast<SlavePlayerObject*>(watcher), watchedField);
}

// 0x824BF0A0
void PlayerScoreField::OnLocalChanged()
{
    if (watcher)
        SlavePlayerObject_OnPlayerScoreChange(static_cast<SlavePlayerObject*>(watcher), watchedField);
}

// 0x824B2738
void SlavePlayerObject_OnPlayerScoreChange(SlavePlayerObject* player, NetField* field)
{
    if (field != &player->Fields()->playerScore || !player->level)
        return;
    int32_t score = 0;
    int32_t pair[2] = {};
    PlayerScoreField_Read(&player->Fields()->playerScore, &score, pair);
    WorldLevel* const level = player->level;
    const uint32_t value = Session_LookupPlayerValue(Session_FindPlayerByValue(player->playerValue));
    level->playerScores[value].score = score;
    level->players[value].sideScores[0] = pair[0];
    level->players[value].sideScores[1] = pair[1];
}

// 0x824B2990
void PlayerScoreField_Read(NetField* field, int32_t* score, int32_t* pair)
{
    uint8_t bytes[16];
    field->CopyLocalBytes(bytes);
    BitStream stream{0, 0, bytes, 6, bytes, 6};
    uint32_t values[3];
    for (int i = 0; i < 3; ++i)
        values[i] = BitStream_ReadBitsOrZero(&stream, kScoreWidths[i]);
    *score = static_cast<int32_t>(values[0]) - kPackedBias;
    pair[0] = static_cast<int32_t>(values[1]) - kPackedBias;
    pair[1] = static_cast<int32_t>(values[2]) - kPackedBias;
}

// 0x8235EC18, PartyWatchedByteField's too
// 0x8235FBF8, from the 0x38 sub-object
ReadyGroupField::~ReadyGroupField() = default;

// 0x824BF818
void ReadyGroupField::OnRemoteChanged()
{
    if (watcher)
        SlavePlayerObject_OnReadyGroupChange(static_cast<SlavePlayerObject*>(watcher), watchedField);
}

// 0x824BF818
void ReadyGroupField::OnLocalChanged()
{
    if (watcher)
        SlavePlayerObject_OnReadyGroupChange(static_cast<SlavePlayerObject*>(watcher), watchedField);
}

// 0x824B2808
void SlavePlayerObject_OnReadyGroupChange(SlavePlayerObject* player, NetField* field)
{
    if (field != &player->Fields()->readyGroup || !player->level)
        return;
    Profile* const profile = Session_FindPlayerByValue(player->playerValue);
    LevelGame_SetPlayerFinishedRound(player->level, profile, static_cast<uint8_t>(player->Fields()->readyGroup.GetLocalValue()));
}

// 0x824FE710. The Xbox hands it the level's 0x1B60.
void LevelGame_SetPlayerFinishedRound(WorldLevel* level, Profile* player, uint8_t group)
{
    const uint32_t value = Session_LookupPlayerValue(player);
    level->players[value].finishedRound = group;
    level->players[value].finishTime = SystemClock_GetInstance()->GetMilliseconds();
}

// 0x824B93C8, the deleting destructor
WorldPlayerFields::~WorldPlayerFields() = default;

// 0x823584B8
void WorldPlayerFields::InstallFields()
{
    StatsPlayerFields::InstallFields();
}

// 0x824B9DD0, the deleting destructor
// 0x824B9BF8, its body: the members' destructors.
SlavePlayerFieldBlock::~SlavePlayerFieldBlock() = default;

// 0x824B3498. The scalars start at their descriptions' defaults.
void SlavePlayerFieldBlock::InstallFields()
{
    StatsPlayerFields::InstallFields();
    auto* const descs = static_cast<SlavePlayerDescs*>(this->descs);
    InstallField(this, &loadState, &descs->loadState);
    NetFieldValue_Assign(&loadState.current, &descs->loadState.defaultValue);
    InstallField(this, &playerState, &descs->playerState);
    InstallField(this, &playerScore, &descs->playerScore);
    InstallField(this, &hasStartedChallenge, &descs->hasStartedChallenge);
    NetFieldValue_Assign(&hasStartedChallenge.current, &descs->hasStartedChallenge.defaultValue);
    InstallField(this, &challengeGroup, &descs->challengeGroup);
    NetFieldValue_Assign(&challengeGroup.current, &descs->challengeGroup.defaultValue);
    InstallField(this, &readyGroup, &descs->readyGroup);
    NetFieldValue_Assign(&readyGroup.current, &descs->readyGroup.defaultValue);
    InstallField(this, &canGroupExpire, &descs->canGroupExpire);
    NetFieldValue_Assign(&canGroupExpire.current, &descs->canGroupExpire.defaultValue);
    InstallField(this, &livesCount, &descs->livesCount);
    NetFieldValue_Assign(&livesCount.current, &descs->livesCount.defaultValue);
    InstallField(this, &isInQotkRegion, &descs->isInQotkRegion);
    NetFieldValue_Assign(&isInQotkRegion.current, &descs->isInQotkRegion.defaultValue);
    InstallField(this, &wantedTeam, &descs->wantedTeam);
    NetFieldValue_Assign(&wantedTeam.current, &descs->wantedTeam.defaultValue);
    InstallField(this, &playedAgainstDev, &descs->playedAgainstDev);
    NetFieldValue_Assign(&playedAgainstDev.current, &descs->playedAgainstDev.defaultValue);
    InstallField(this, &objectGroupId, &descs->objectGroupId);
}

// 0x824C0360
NetFieldBlock* SlavePlayerFieldBlock_Create(MultiplayerObject* object)
{
    return new SlavePlayerFieldBlock(object);
}

// 0x824C03B0
void SlavePlayerObject_Create(RemoteObjectParams* params)
{
    if (void* const block = Mem_Alloc(sizeof(SlavePlayerObject)))
        new (block) SlavePlayerObject(params);
}

// 0x824B2ED0
uint32_t SlavePlayerObject_GetTeam(MultiplayerObject* player)
{
    MultiplayerInfo* const info = Multiplayer_GetInfo();
    if (info->isSeries && info->isSeriesRunning && Multiplayer_GetRound(Multiplayer_GetInfo()) &&
        MultiplayerResults_Get()->seriesResults->hasSides)
        return MultiplayerResults_Get()->seriesResults->players.at(player->profile->profileKey).side != 0 ? 1 : 0;
    return static_cast<uint8_t>(SlavePlayerFields(player)->wantedTeam.GetLocalValue());
}

// 0x82358140. Its AI number counts the party's other AI players.
GamePlayerObject::GamePlayerObject(MultiplayerSession* party, Profile* profile, bool privateSlot)
    : PlayerNetObject(party, profile, privateSlot)
{
    playerValue = 8;
    aiNumber = -1;
    int32_t before = 0;
    MultiplayerObjectCursor cursor;
    for (LocalNetPlayers_Begin(&cursor); !LocalNetPlayers_IsAtEnd(&cursor); ++cursor.current)
    {
        MultiplayerObject* const other = cursor.current->second;
        if (IsAI(other) && !NetObjID_Equals(&other->key, &key))
            ++before;
    }
    if (IsAI(this))
    {
        aiNumber = before;
        ++g_aiPlayerCount;
    }
}

GamePlayerObject::GamePlayerObject(const RemoteObjectParams* params) : PlayerNetObject(params)
{
    aiNumber = -1;
    playerValue = 8;
    if (IsAI(this))
        ++g_aiPlayerCount;
    Lobby_AssignPlayerSlot(this);
}

// 0x82358388. The message goes to the loaded world, else the current one.
GamePlayerObject::~GamePlayerObject()
{
    if (playerValue != 8)
    {
        WorldMessageObject message;
        WorldMessage_Init(&message, kObjMsgLivePlayerLeft);
        message.object = Session_FindPlayerByValue(playerValue);
        GameWorld* world = LoadedWorld();
        if (!world)
            world = CurrentWorld();
        if (world)
            WorldMessages_Post(world, &message);
    }
    if (IsAI(this))
        --g_aiPlayerCount;
}

// 0x82358330
void GamePlayerObject::Destroy(int32_t flags)
{
    this->~GamePlayerObject();
    if (flags & 1)
        Mem_Free(this);
}

// 0x82358708
bool GamePlayerObject::CarriesVoice()
{
    return UIManager_Get()->wasPlayingAway != 0;
}

// 0x823584C0. A local player's voice goes out on the party's route.
void GamePlayerObject::Update()
{
    PlayerNetObject_SyncTrueSkill(this);
    if (NetObj_IsLocal(this) && UIManager_Get()->wasPlayingAway && NetPlayer_IsTalking(this) && NetObj_IsLocal(this))
    {
        NetVoiceRoute* const route = MultiplayerSession_FindVoiceRoute(party, 0);
        if (route && !Profiles_IsCommunicationBlocked())
            VoiceChat_SendQueuedVoice(VoiceChat_GetInstance(), route, this);
    }
}

// 0x826B9BC8
bool GamePlayerObject::HasEntity()
{
    return false;
}

// 0x826B9BC8
Object* GamePlayerObject::GetEntity()
{
    return nullptr;
}

// 0x824E3AD0
void GamePlayerObject::UpdateColourAndSide() {}

// 0x824B21E8, the deleting destructor; the base takes it out of the lists.
SlavePlayerPriority::~SlavePlayerPriority() = default;

// 0x824B2A68. While g_netObjSpan is set, a ride at the origin gets 100, falling to 50 at that distance.
NetUpdatePriority SlavePlayerPriority::GetPriority(NetPriorityOrigin* origin)
{
    uint32_t priority = kMinPriority;
    const MultiplayerObject* const ride = object->entityObject;
    if (ride && ride->linkedObject)
    {
        const Vec4& at = reinterpret_cast<const Entity*>(ride->linkedObject)->position;
        const float dx = origin->position[0] - at.x;
        const float dy = origin->position[1] - at.y;
        const float dz = origin->position[2] - at.z;
        float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        const float span = g_netObjSpan;
        if (span > 0.0f)
        {
            if (distance >= span)
                distance = span;
            int32_t value = 50 - static_cast<int32_t>((span - distance) / span * -50.0f);
            if (value < 50)
                value = 50;
            priority = value >= 100 ? kMaxPriority : static_cast<uint32_t>(value);
        }
    }
    return {priority};
}

// 0x824B2248
SlavePlayerObject::SlavePlayerObject(MultiplayerSession* party, Profile* profile, bool privateSlot)
    : GamePlayerObject(party, profile, privateSlot)
{
    sawLobby[0] = 0;
    entityObject = nullptr;
    level = nullptr;
    colour = 8;
    side = 2;
    pickedCustomVehicle = 0;
    goesBackwards = 0;
    hasNoRide = 0;
    NetField_SetBool(&Fields()->playedAgainstDev, profile->hasDevAchievement != 0);
    SlavePlayerObject::UpdateColourAndSide();
    WatchFields(this);
    prioritySource = MakeSource(this);
    sawLobby[0] = g_matchSettings ? 1 : 0;
    UIManager_QueuePlayerNotice(UIManager_Get(), false, this);
}

// 0x824B2398. Unlike the local one it leaves pickedCustomVehicle to hasNoRide as they were.
SlavePlayerObject::SlavePlayerObject(const RemoteObjectParams* params) : GamePlayerObject(params)
{
    colour = 8;
    sawLobby[0] = 0;
    entityObject = nullptr;
    level = nullptr;
    side = 2;
    SlavePlayerObject::UpdateColourAndSide();
    WatchFields(this);
    prioritySource = MakeSource(this);
    sawLobby[0] = g_matchSettings ? 1 : 0;
    UIManager_QueuePlayerNotice(UIManager_Get(), false, this);
}

// 0x824B24D0. Its ride lets go of it.
SlavePlayerObject::~SlavePlayerObject()
{
    UIManager_QueuePlayerNotice(UIManager_Get(), true, this);
    if (entityObject)
    {
        entityObject->player = nullptr;
        entityObject = nullptr;
    }
    if (prioritySource)
    {
        prioritySource->~SlavePlayerPriority();
        Mem_Free(prioritySource);
    }
}

// 0x824B2340
void SlavePlayerObject::Destroy(int32_t flags)
{
    this->~SlavePlayerObject();
    if (flags & 1)
        Mem_Free(this);
}

// 0x824B2558. Notes once the lobby holds the settings.
bool SlavePlayerObject::TryFinishSetup()
{
    if (!sawLobby[0])
        sawLobby[0] = g_matchSettings ? 1 : 0;
    return false;
}

// 0x824B2580
void SlavePlayerObject::Update()
{
    GamePlayerObject::Update();
    Profile* const profile = this->profile;
    if (NetObj_IsLocal(this))
        NetField_SetBool(&Fields()->playedAgainstDev, profile->hasDevAchievement != 0);
    else if (static_cast<uint8_t>(Fields()->playedAgainstDev.GetLocalValue()))
        profile->hasDevAchievement = 1;
}

// 0x824B2618
bool SlavePlayerObject::HasEntity()
{
    return entityObject && entityObject->linkedObject;
}

// 0x824B2640. The Xbox doesn't check for a ride.
Object* SlavePlayerObject::GetEntity()
{
    return entityObject->linkedObject;
}

// 0x824B2FE8. Without a colour match in the table the colour is 0.
void SlavePlayerObject::UpdateColourAndSide()
{
    const int32_t slot = playerValue;
    if (slot == 8)
        return;
    Profile* const profile = this->profile;
    MultiplayerInfo* const info = Multiplayer_GetInfo();
    if (info->isSeries && info->isSeriesRunning && Multiplayer_GetRound(Multiplayer_GetInfo()))
    {
        const SeriesPlayerTotal& entry = MultiplayerResults_Get()->seriesResults->players.at(profile->profileKey);
        this->colour = 0;
        for (int32_t i = 0; i < 8; ++i)
        {
            if (g_playerColours[i] == static_cast<uint32_t>(entry.colour))
            {
                this->colour = i;
                break;
            }
        }
    }
    else
    {
        this->colour = slot;
    }
    side = Multiplayer_IsCoopGame() ? (IsAI(this) ? 1 : 0) : static_cast<uint32_t>(slot & 1);
    profile->team = static_cast<int32_t>(side);
    uint32_t colour;
    profile->playerColour = *NetPlayer_GetColour(&colour, this);
}

SlaveLobby::SlaveLobby(MultiplayerSession* party) : LobbyNetObject(party, kLobbyClass)
{
    g_lobby = this;
    SlaveLobby_SyncMatchSettings(this);
}

SlaveLobby::SlaveLobby(const RemoteObjectParams* params) : LobbyNetObject(params)
{
    g_lobby = this;
    SlaveLobby_SyncMatchSettings(this);
}

// 0x824B11A8 without the free
SlaveLobby::~SlaveLobby()
{
    g_matchSettings = nullptr;
    SlaveLobby_UnloadLevel();
}

// 0x824B11A8
void SlaveLobby::Destroy(int32_t flags)
{
    this->~SlaveLobby();
    if (flags & 1)
        Mem_Free(this);
}

// 0x826B9BC8
bool SlaveLobby::TryFinishSetup()
{
    return false;
}

// 0x824B1228
NetObjOwnershipPermission SlaveLobby::GetOwnershipPermission()
{
    return {1, 0};
}

// 0x826B0B70
uint16_t SlaveLobby::GetClassId()
{
    return kLobbyClass;
}

// 0x824B1240. A local co-op test game also waits for every AI player to be made.
bool SlaveLobby::IsReady()
{
    MatchLobbyNetFields* const fields = MatchLobbyFields(this);
    bool ready = LobbyNetObject::IsReady();
    ready = ready && NetField_HasReachedAll(&fields->gameEntryUid);
    ready = ready && NetField_HasReachedAll(&fields->vehicleType);
    ready = ready && NetField_HasReachedAll(&fields->isTeamGame);
    ready = ready && NetField_HasReachedAll(&fields->isCoopGame);
    ready = ready && NetField_HasReachedAll(&fields->gameComponentOptions);
    if (ready && NetObj_IsLocal(this) && Multiplayer_IsCoopGame())
        return g_aiPlayerCount == Multiplayer_Get()->aiPlayers.size();
    return ready;
}

// 0x824B13E0
bool SlaveLobby::HavePlayerFieldsReachedAll()
{
    const bool fields = LobbyNetObject::HavePlayerFieldsReachedAll();
    const uint32_t state = WorldSlotState(CurrentWorld());
    return fields && state == 1;
}

// 0x824B1468. Offline, a local co-op test game with two players adds the challenge's AI players.
void SlaveLobby::AddAiPlayers()
{
    const bool two = MultiplayerObjectMaps_Get(g_slaveParty->netObjects->objectsByClass, kPlayerClass).size() == 2;
    if (Online() || !NetObj_IsLocal(this) || !Multiplayer_IsCoopGame() || !two)
        return;
    CurrentLiveChallenge* const game = Multiplayer_Get();
    if (g_aiPlayerCount >= game->aiPlayers.size())
        return;
    for (const LiveChallengeAiPlayer& ai : game->aiPlayers)
    {
        Profile* const profile = Profile_CreateAI(ai.name);
        g_session.players[g_session.playerCount++] = profile;
        MultiplayerSession_CreatePlayer(g_slaveParty, profile);
    }
}

// 0x824B15C8. The test tracks load with the world's releasesBundles clear.
void SlaveLobby::LoadMatchLevel()
{
    const AssetId* const level = SlaveLobby_GetMatchLevel();
    UIManager* const ui = UIManager_Get();
    if (DialogManager* const dialogs = FirstWorld()->level->dialogQueue)
        Dialog_ClearAll(dialogs);
    ui->partyNotices.clear();
    ui->messages.clear();

    // dword_82E29604 and dword_82E29608.
    static const AssetId airbrawl = AssetId_FromName("aid_script_banjox_live_testtrack_airbrawl", 0);
    static const AssetId dragstrip = AssetId_FromName("aid_script_banjox_live_testtrack_dragstrip", 0);
    const bool testTrack = Movie_SameAsset(level, &airbrawl) || Movie_SameAsset(level, &dragstrip);
    g_currentWorldSlot->world->releasesBundles = testTrack ? 0 : 1;
    Level_Request(reinterpret_cast<intptr_t>(g_currentWorldSlot->world), level, 1, 1, 0, 1);
}

// 0x824B1870
bool SlaveLobby::CanJoin()
{
    return LobbyNetObject_GetLoadState(this) == 0;
}

// 0x824B1898
int32_t SlaveLobby::GetJoinResponse()
{
    return LobbyNetObject_GetLoadState(this) == 0 ? 0 : 7;
}

// 0x824B18C8
uint32_t SlaveLobby::GetMaxPlayers()
{
    return g_liveChallenge->maxPlayers;
}

// 0x824BC6E0
bool SlaveLobby::DefersLevelElements()
{
    return !Multiplayer_IsCoopGame();
}

// 0x824C0DA8
void SlaveLobby_Create(RemoteObjectParams* params)
{
    if (void* const block = Mem_Alloc(sizeof(SlaveLobby)))
        new (block) SlaveLobby(params);
}

// 0x824B1E48. A series keeps its loaded world while the results have it short of the series' last game.
void SlaveLobby_UnloadLevel()
{
    GameWorld* const world = CurrentWorld();
    if (WorldSlotState(world) == 1)
    {
        bool keep = false;
        const MultiplayerInfo* const info = Multiplayer_GetInfo();
        if (g_session.hasFirstPlayer && info->isSeries && info->isSeriesRunning && MultiplayerResults_Get()->isSeries)
        {
            const uint32_t rounds = MultiplayerResults_Get()->seriesResults->roundCount;
            keep = rounds == Multiplayer_GetInfo()->gamesStarted &&
                   rounds < static_cast<uint32_t>(Multiplayer_GetInfo()->seriesGames);
        }
        Level_Unload(reinterpret_cast<uintptr_t>(world), keep);
    }
    else if (Movie_SameAsset(SlaveLobby_GetMatchLevel(), &g_requestedLevel))
    {
        Level_FinishLoad(1, true);
        g_requestedLevel = 0;
    }
    Session_ReleaseHolders(true);
}

// 0x824B2158
const AssetId* SlaveLobby_GetMatchLevel()
{
    CurrentLiveChallenge* const game = g_liveChallenge;
    if (Multiplayer_IsCoopGame())
        return &game->coopLevel;
    if (game->level && !game->teamLevel)
        return &game->level;
    return Multiplayer_IsTeamGame() ? &game->teamLevel : &game->level;
}

// 0x824B1970
void SlaveLobby_SyncMatchSettings(SlaveLobby* lobby)
{
    g_matchSettings = lobby;
    MatchLobbyNetFields* const fields = MatchLobbyFields(lobby);
    fields->gameEntryUid.watcher = static_cast<MultiplayerObject*>(lobby);
    if (!NetObj_IsLocal(lobby))
    {
        const auto id = static_cast<uint32_t>(fields->gameEntryUid.GetLocalValue());
        g_liveChallenge = LiveChallenges_GetById(id);
        g_vehicleType = Multiplayer_GetVehicleType();
        g_isTeamGame = Multiplayer_IsTeamGame();
        g_isCoop = Multiplayer_IsCoopGame();
        return;
    }

    if (g_liveChallenge)
    {
        NetField_SetUIntInRange(&fields->gameEntryUid, g_liveChallenge->id);
    }
    else
    {
        const auto id = static_cast<uint32_t>(fields->gameEntryUid.GetLocalValue());
        g_liveChallenge = LiveChallenges_GetById(id);
    }
    NetField_SetByteInRange(&fields->vehicleType, static_cast<uint8_t>(g_vehicleType));
    NetField_SetBool(&fields->isTeamGame, g_isTeamGame != 0);
    NetField_SetBool(&fields->isCoopGame, g_isCoop != 0);
    if (g_componentOptions)
    {
        Multiplayer_SetComponentOptions(g_componentOptions);
        g_componentOptions = nullptr;
    }
}

// 0x8235B7A8
void MultiplayerSession_AddWorldObjectClasses(MultiplayerSession* party)
{
    for (const NetObjectClassInfo& entry : g_baseNetObjectClasses)
        AddClass(entry, party);
}

// 0x824B40C0, the deleting destructor
SlaveNetParty::~SlaveNetParty() = default;

// 0x824BB1B8
void SlaveNetParty::Initialise()
{
    MultiplayerSession::Initialise();
    SlaveNetParty_AddLiveContext(this, 32779, "Game Mode");
    AddLiveContextValue(this, "Game Mode", 0, "Single Player");
    AddLiveContextValue(this, "Game Mode", 1, "Multiplayer");
    SlaveNetParty_AddLiveContext(this, 32778, "Game Type");
    AddLiveContextValue(this, "Game Type", 0, "Ranked");
    AddLiveContextValue(this, "Game Type", 1, "Standard");
    SlaveNetParty_AddLiveContext(this, 3, "User Content Disabled");
    AddLiveContextValue(this, "User Content Disabled", 0, "No");
    AddLiveContextValue(this, "User Content Disabled", 1, "Yes");
    SlaveNetParty_AddLiveContext(this, 7, "Merging Mode");
    AddLiveContextValue(this, "Merging Mode", 0, "No");
    AddLiveContextValue(this, "Merging Mode", 1, "Yes");
}

// 0x824BC5F0
MultiplayerObject* SlaveNetParty::CreatePlayer(Profile* player, bool usesPrivateSlot)
{
    void* const block = Mem_Alloc(sizeof(SlavePlayerObject));
    if (!block)
        return nullptr;
    return new (block) SlavePlayerObject(this, player, usesPrivateSlot);
}

// 0x824BC968
void SlaveNetParty::OnMigrationBegin(bool)
{
    if (!Online())
        UI_ShowMessageId(UIManager_Get(), kMessageMigrationBegins);
}

// 0x824BC9C0
void SlaveNetParty::OnMigrationEnd(bool done)
{
    if (done && !Online())
        UI_ShowMessageId(UIManager_Get(), kMessageMigrationFinished);
}

// 0x824BB9C0. Offline outside co-op, while the lobby is past state 0.
bool SlaveNetParty::AllowsHostMigration()
{
    if (Multiplayer_IsCoopGame() || Online())
        return false;
    return g_lobby && LobbyNetObject_GetLoadState(g_lobby) != 0;
}

// 0x824BC6E0
bool SlaveNetParty::BalancesObjectOwners()
{
    return !Multiplayer_IsCoopGame();
}

// 0x824BC710. Online, a client's session goes on the UI's list once joined and off it once left; offline, the
// leave's reason picks a message.
void SlaveNetParty::OnPhaseChange(int32_t, int32_t to)
{
    SlaveParty_OnStateChange(to);
    std::array<uint8_t, 8> id;
    switch (to)
    {
    case 1:
        if (Online() && !IsHost(this))
        {
            std::memcpy(id.data(), &session->sessionInfo.sessionId, id.size());
            UIManager_Get()->kickedMatches.insert(id);
        }
        break;
    case 2:
        if (Online())
        {
            std::memcpy(id.data(), &session->sessionInfo.sessionId, id.size());
            UIManager_Get()->kickedMatches.erase(id);
        }
        break;
    case 3:
    {
        if (Online())
            break;
        const int32_t reason = leaveReason;
        int32_t kind;
        if (reason >= 22)
            kind = 6;
        else if (reason < 8)
            kind = 0;
        else if (reason <= 14)
            kind = 1;
        else if (reason == 15)
            kind = 2;
        else if (reason <= 19)
            kind = 3;
        else if (reason == 20)
            kind = 5;
        else
            kind = 4;
        if (kind == 0 || kind == 4)
            UI_ShowMessageId(UIManager_Get(), kMessageLeft);
        else if (kind == 1)
            UI_ShowMessageId(UIManager_Get(), kMessageLeftMigrationFailed);
        else if (kind == 2)
            UI_ShowMessageId(UIManager_Get(), kMessageLeftArbitrationFailed);
        break;
    }
    default:
        break;
    }
}

// 0x8235B810. Whether the lobby, at state 0, has room for another player.
bool SlaveNetParty::AnswersSearches()
{
    if (!SlaveParty_IsHosting())
        return false;
    const uint32_t players = g_lobby->GetMaxPlayers();
    if (!g_lobby->CanJoin())
        return false;
    return MultiplayerObjectMaps_Get(g_slaveParty->netObjects->objectsByClass, kPlayerClass).size() < players;
}

// 0x8235B8D0
int32_t SlaveNetParty::GetJoinResponse(int32_t players, int32_t, int32_t totalPlayers, int32_t held, uint8_t, uint8_t, uint8_t)
{
    if (const int32_t response = g_lobby->GetJoinResponse())
        return response;
    const auto needed = static_cast<uint32_t>(players + totalPlayers + held);
    const uint32_t room = g_lobby->GetMaxPlayers();
    const bool fits = MultiplayerObjectMaps_Get(g_slaveParty->netObjects->objectsByClass, kPlayerClass).size() < room && needed <= room;
    return fits ? 0 : 7;
}

// 0x8235D048
void SlaveNetParty::MakeMachineFieldDescs()
{
    machineFieldDescs = new SlaveMachineDescs();
}

// 0x8235D0A0
void SlaveNetParty::MakeMachineFields(NetMachine* machine)
{
    machine->fields = new SlaveMachineFields(machine->party);
}

// 0x8235D158
void SlaveNetParty::MakeGlobalObject()
{
    if (void* const block = Mem_Alloc(sizeof(SlaveGlobalObject)))
        new (block) SlaveGlobalObject(this);
}

// 0x824BAAC8
void SlaveNetParty::AddNetObjectClasses()
{
    MultiplayerSession_AddNetObjectClass("Global", kGlobalClass, 1, SlaveGlobalFields_Create, SlaveGlobalObject_Create, nullptr,
                                new SlaveGlobalDescs(), this, false);
    MultiplayerSession_AddNetObjectClass("Player", kPlayerClass, kPlayerIds, SlavePlayerFieldBlock_Create,
                                SlavePlayerObject_Create, nullptr, new SlavePlayerDescs(), this, false);
    MultiplayerSession_AddWorldObjectClasses(this);
    for (const NetObjectClassInfo& entry : g_gameNetObjectClasses)
        AddClass(entry, this);
}

// 0x824BC548
void SlaveNetParty::MakeLobby()
{
    if (void* const block = Mem_Alloc(sizeof(SlaveLobby)))
        new (block) SlaveLobby(this);
}

// 0x8235BAE0
void SlaveNetParty::SendToHost(PartyMessage* message)
{
    MultiplayerSession_SendMessage(this, message, NetMachine_GetPeer(MultiplayerSession_FindHost(this)));
}

// 0x8235BB30
void SlaveNetParty::SendToObjectOwner(PartyMessage* message, Object* object)
{
    MultiplayerSession_SendToObjectOwner(this, message, object->netObject);
}

bool SlaveNetParty::HasNoPlayerInGarage()
{
    return SlaveParty_HasNoPlayerInGarage(this);
}

// 0x823536A0
void SlaveParty_OnStateChange(int32_t to)
{
    g_makesNetObjects = 0;
    g_sendsNetObjects = 0;
    MultiplayerSession* const party = g_slaveParty;
    switch (to)
    {
    case 0:
        g_isLeavePending = 0;
        g_leaveReason = 0;
        break;
    case 1:
        g_deferredRunObjectCounts.clear();
        g_deferredElementIds.clear();
        g_runsDeferredElements = 0;
        g_deferredRun = 0;
        break;
    case 2:
        g_makesNetObjects = 1;
        g_sendsNetObjects = 1;
        if (SlaveParty_IsHosting())
        {
            party->MakeLobby();
            NetObj_SendCreateToAll(g_lobby);
        }
        MultiplayerSession_SyncLocalPlayers(party, true);
        break;
    case 3:
        g_tookOverLobby = 0;
        break;
    default:
        break;
    }
}
