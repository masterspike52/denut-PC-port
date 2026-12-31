#pragma once

#include <cstdint>
#include <string>

#include "game/multiplayer.h"
#include "game/net_defs.h"
#include "game/party_party.h"

class PartyMessage;
struct WorldLevel;

// vtable 0x821165B4, 492 bytes on the Xbox: the "Slave" party's machine field descriptions.
struct SlaveMachineDescs : MachineNetFieldDescs
{
    SlaveMachineDescs(); // 0x8235E7B0
    ~SlaveMachineDescs() override; // 0x8235ECE8 deletes
    void AddFields() override;           // 0x82362A80

    SessionBitsDesc partyUpSession;                          // 0xE4, "Party up session"
    NetDefPackedBitsOneToAll_c<1, 1, 1, 16> partyInfo; // 0x13C, "Party Info", vtable 0x821165A4
    NetDefPackedBitsOneToAll_c<30> partyUpTime;        // 0x194, "Partyup time", vtable 0x821165BC
};

// vtable 0x821165DC, 472 bytes on the Xbox: the "Slave" party's machine fields.
struct SlaveMachineFields : NetMachineFields
{
    explicit SlaveMachineFields(MultiplayerSession* party); // inlined in 0x8235D0A0
    ~SlaveMachineFields() override; // 0x8235A360 deletes
    void InstallFields() override;            // 0x82362B40
    void InitOwnerSides(NetMachine* host) override; // 0x82362C38

    NetBytesFieldOf<62> partyUpSession; // 0x130, "Party up session"
    NetBytesFieldOf<3> partyInfo;       // 0x168, "Party Info"
    NetBytesFieldOf<4> partyUpTime;     // 0x1A0, "Partyup time", vtable 0x821165F0
};

// vtable 0x82142BE0, 244 bytes on the Xbox: the "Slave" party's "Global" descriptions.
struct SlaveGlobalDescs : LiveNetFieldDescs
{
    SlaveGlobalDescs();            // 0x824BAC28
    ~SlaveGlobalDescs() override; // 0x824BACD8 deletes
    void AddFields() override;          // 0x824C23C0

    NetDefPackedBitsOneToAll_c<2, 8> matchmakingInfo; // 0x34, "Matchmaking Info", vtable 0x82142BC4
    NetDefU32_c matchmakingRetryInfo{2};              // 0x8C, "Matchmaking Retry Info", 0 to 4
};

// vtable 0x82142BD4, 292 bytes on the Xbox: the "Slave" party's "Global" fields.
class SlaveGlobalFields : public NetObjectFields
{
public:
    explicit SlaveGlobalFields(MultiplayerObject* object) : NetObjectFields(object) {} // 0x824B7A00
    ~SlaveGlobalFields() override; // 0x824B7B08 deletes
    void InstallFields() override;           // 0x824C2470

    NetBytesFieldOf<2> matchmakingInfo;   // 0xB4, "Matchmaking Info", vtable 0x82142D80
    NetWordField matchmakingRetryInfo{4}; // 0xEC, "Matchmaking Retry Info"
};
// Inlined: the "Slave" party's fields.
inline SlaveGlobalFields* SlaveFields(const MultiplayerSession* slave)
{
    return static_cast<SlaveGlobalFields*>(slave->globalObject->fields);
}
// The "Slave" party's "Global" class's 0x24.
NetFieldBlock* SlaveGlobalFields_Create(MultiplayerObject* object); // 0x824C02A0

// vtable 0x821433FC, 104 bytes on the Xbox: the "Slave" party's "Global" object, its globalObject.
class SlaveGlobalObject : public PartyGlobalObject
{
public:
    explicit SlaveGlobalObject(MultiplayerSession* party);        // inlined in 0x8235D158
    explicit SlaveGlobalObject(const RemoteObjectParams* params); // inlined in 0x824C02F0
    ~SlaveGlobalObject(); // 0x824C2500 without the free

    void Destroy(int32_t flags) override; // 0x824C2500
    uint16_t GetClassId() override;         // 0x826B9BC8
};
// The "Slave" party's "Global" class's 0x28.
void SlaveGlobalObject_Create(RemoteObjectParams* params); // 0x824C02F0

// vtable 0x82142F00, 852 bytes on the Xbox: the world's own class for a player's descriptions, which adds nothing.
struct WorldPlayerDescs : StatsPlayerDescs
{
    ~WorldPlayerDescs() override; // 0x824B9370 deletes
    void AddFields() override;          // 0x823584B0
};

// vtable 0x82142FF4, 1948 bytes on the Xbox: the "Slave" party's "Player" descriptions.
struct SlavePlayerDescs : WorldPlayerDescs
{
    SlavePlayerDescs(); // 0x824B9628
    ~SlavePlayerDescs() override; // 0x824B9D78 deletes
    void AddFields() override;          // 0x824B3158

    NetDefU8_c loadState; // 0x354, "Challenge load state", 0 to 6
    // 0x3B4, "Player state": the score and a pair, each 100 up, the time in ms and a set bit; vtable 0x82142F28.
    NetDefPackedBitsOneToAll_c<16, 16, 16, 24, 1> playerState; // 0x3B4
    NetDefPackedBitsOneToAll_c<16, 16, 16> playerScore;        // 0x40C, "Player score", likewise; vtable 0x82142F90
    NetDefBool_c hasStartedChallenge; // 0x464, "Started Challenge"
    NetDefU8_c challengeGroup;        // 0x4BC, "Challenge Group", 0 to 31
    NetDefU8_c readyGroup;            // 0x51C, "Ready for Challenge Group", 0 to 31
    NetDefBool_c canGroupExpire;      // 0x57C, "Challenge group can expire", set to start
    NetDefU8_c livesCount;            // 0x5D4, "Num Lives", 0 to 3, 3 to start
    NetDefBool_c isInQotkRegion;      // 0x634, "In QOTK Region"
    NetDefU8_c wantedTeam;            // 0x68C, "Wanted team", 0 to 2, 2 (either) to start
    NetDefBool_c playedAgainstDev;    // 0x6EC, "Viral Played Against Dev"
    NetDefPackedBitsOneToAll_c<5, 1> objectGroupId; // 0x744, "Object collection group ID", vtable 0x82142FE4
};

class SlavePlayerObject;

// vtable 0x82142F38: the "Player state" field, whose change goes to the level's scores.
class PlayerStateField : public NetWatchedField<NetBytesFieldOf<10>>
{
public:
    ~PlayerStateField() override; // 0x824B9D10 deletes; 0x824C0FD8 from the 0x38 sub-object
    void OnRemoteChanged() override;          // 0x824BEFB8
    void OnLocalChanged() override;         // 0x824BEFB8
};
// Once the field changed, the player's state goes to its level: its score, pair and time, and whether it finished.
void SlavePlayerObject_OnPlayerStateChange(SlavePlayerObject* player, NetField* field); // 0x824B2650
// Reads the 10 packed bytes back, the score and the pair 100 down.
void PlayerStateField_Read(NetField* field, int32_t* score, int32_t* pair, uint32_t* ms,
                                       bool* finished); // 0x824B2898
// Notes the player value's score, pair, time and finish; a finish of a player with a net object refreshes the finish
// positions. The Xbox builds a debug line of the player's name that nothing reads.
void LevelGame_SetPlayerState(WorldLevel* level, Profile* player, int32_t score, const int32_t* pair,
                              float time, bool finished); // 0x824FE628

// vtable 0x82142FA0: the "Player score" field, whose change goes to the level's scores.
class PlayerScoreField : public NetWatchedField<NetBytesFieldOf<6>>
{
public:
    ~PlayerScoreField() override; // 0x8235AF28 deletes; 0x8235FBF0 from the 0x38 sub-object
    void OnRemoteChanged() override;          // 0x824BF0A0
    void OnLocalChanged() override;         // 0x824BF0A0
};
void SlavePlayerObject_OnPlayerScoreChange(SlavePlayerObject* player, NetField* field); // 0x824B2738
// Reads the 6 packed bytes back, each 100 down.
void PlayerScoreField_Read(NetField* field, int32_t* score, int32_t* pair); // 0x824B2990

// vtable 0x82142FFC: the "Ready for Challenge Group" field, whose change goes to the level.
class ReadyGroupField : public NetWatchedField<NetByteField>
{
public:
    explicit ReadyGroupField(uint32_t kind) : NetWatchedField<NetByteField>(kind) {}
    ~ReadyGroupField() override; // 0x8235EC18 deletes; 0x8235FBF8 from the 0x38 sub-object
    void OnRemoteChanged() override;         // 0x824BF818
    void OnLocalChanged() override;        // 0x824BF818
};
void SlavePlayerObject_OnReadyGroupChange(SlavePlayerObject* player, NetField* field); // 0x824B2808
// Notes the group the player value is ready for, and when. The Xbox builds a debug line nothing reads.
void LevelGame_SetPlayerFinishedRound(WorldLevel* level, Profile* player, uint8_t group); // 0x824FE710

// vtable 0x82142EF4, 684 bytes on the Xbox: the world's own class for a player's fields, which adds nothing.
class WorldPlayerFields : public StatsPlayerFields
{
public:
    explicit WorldPlayerFields(MultiplayerObject* object) : StatsPlayerFields(object) {}
    ~WorldPlayerFields() override; // 0x824B93C8 deletes
    void InstallFields() override;           // 0x823584B8
};

// vtable 0x82142F1C, 1392 bytes on the Xbox: the "Slave" party's player fields.
class SlavePlayerFieldBlock : public WorldPlayerFields
{
public:
    explicit SlavePlayerFieldBlock(MultiplayerObject* object) : WorldPlayerFields(object) {} // 0x824B9860
    ~SlavePlayerFieldBlock() override; // 0x824B9DD0 deletes
    void InstallFields() override;               // 0x824B3498

    NetByteField loadState{2};           // 0x2AC, "Challenge load state"
    PlayerStateField playerState;        // 0x2E4, "Player state"
    PlayerScoreField playerScore;        // 0x328, "Player score"
    NetByteField hasStartedChallenge{0}; // 0x36C, "Started Challenge"
    NetByteField challengeGroup{2};      // 0x3A4, "Challenge Group"
    ReadyGroupField readyGroup{2};       // 0x3DC, "Ready for Challenge Group"
    NetByteField canGroupExpire{0};      // 0x420, "Challenge group can expire"
    NetByteField livesCount{2};          // 0x458, "Num Lives"
    NetByteField isInQotkRegion{0};      // 0x490, "In QOTK Region"
    NetByteField wantedTeam{2};          // 0x4C8, "Wanted team"
    NetByteField playedAgainstDev{0};    // 0x500, "Viral Played Against Dev"
    NetBytesFieldOf<1> objectGroupId;    // 0x538, "Object collection group ID"
};
// Inlined: a "Slave" party's player's fields.
inline SlavePlayerFieldBlock* SlavePlayerFields(const MultiplayerObject* player)
{
    return static_cast<SlavePlayerFieldBlock*>(player->fields);
}
// The "Slave" party's "Player" class's 0x24 and 0x28.
NetFieldBlock* SlavePlayerFieldBlock_Create(MultiplayerObject* object); // 0x824C0360
void SlavePlayerObject_Create(RemoteObjectParams* params);            // 0x824C03B0

// vtable 0x82116238, 120 bytes on the Xbox: a player object over PlayerNetObject that numbers its AI players, and
// tells the world when a player that had a slot leaves.
class GamePlayerObject : public PlayerNetObject
{
public:
    GamePlayerObject(MultiplayerSession* party, Profile* profile, bool privateSlot); // 0x82358140
    // A remote one also takes its slot from the lobby's player fields.
    explicit GamePlayerObject(const RemoteObjectParams* params); // inlined in 0x824B2398
    ~GamePlayerObject(); // 0x82358388

    void Destroy(int32_t flags) override; // 0x82358330
    bool CarriesVoice() override;             // 0x82358708
    void Update() override;               // 0x823584C0
    bool HasEntity() override;            // 0x826B9BC8
    Object* GetEntity() override;         // 0x826B9BC8
    void UpdateColourAndSide() override;  // 0x824E3AD0
};

// vtable 0x8214201C: a "Slave" player's update priority, 50 to 100 the nearer its ride is to the origin.
class SlavePlayerPriority : public NetPrioritySource
{
public:
    using NetPrioritySource::NetPrioritySource;
    ~SlavePlayerPriority() override; // 0x824B21E8 deletes
    NetUpdatePriority GetPriority(NetPriorityOrigin* origin) override; // 0x824B2A68
};

// vtable 0x82142028, 152 bytes on the Xbox: the "Slave" party's player object. Its fields' state, score and ready
// fields have it as their watcher.
class SlavePlayerObject : public GamePlayerObject
{
public:
    SlavePlayerObject(MultiplayerSession* party, Profile* profile, bool privateSlot); // 0x824B2248
    explicit SlavePlayerObject(const RemoteObjectParams* params); // 0x824B2398
    ~SlavePlayerObject(); // 0x824B24D0

    void Destroy(int32_t flags) override; // 0x824B2340
    bool TryFinishSetup() override;              // 0x824B2558
    void Update() override;               // 0x824B2580
    bool HasEntity() override;            // 0x824B2618, whether it has a ride with a linked object
    Object* GetEntity() override;         // 0x824B2640, that object
    // Its colour and side once it has a slot: the colour from the series results in a series with sides, else its
    // slot; the side its "Is AI" field in co-op, else the slot's low bit. Both go in its profile.
    void UpdateColourAndSide() override; // 0x824B2FE8

    SlavePlayerFieldBlock* Fields() { return static_cast<SlavePlayerFieldBlock*>(fields); }

    SlavePlayerPriority* prioritySource = nullptr; // 0x78 on the Xbox, where the base keeps linkedObject
};

// The "Slave" party's lobby object, vtable 0x82141E18 over LobbyNetObject; it holds the match settings as
// g_matchSettings.
class SlaveLobby : public LobbyNetObject
{
public:
    explicit SlaveLobby(MultiplayerSession* party);        // inlined in 0x824BC548
    explicit SlaveLobby(const RemoteObjectParams* params); // inlined in 0x824C0DA8
    ~SlaveLobby(); // 0x824B11A8 without the free: lets go of the settings

    void Destroy(int32_t flags) override;     // 0x824B11A8
    bool TryFinishSetup() override;                  // 0x826B9BC8
    NetObjOwnershipPermission GetOwnershipPermission() override; // 0x824B1228
    uint16_t GetClassId() override;             // 0x826B0B70, 17
    bool IsReady() override;                    // 0x824B1240, also once the settings fields reached every machine
    bool HavePlayerFieldsReachedAll() override; // 0x824B13E0, also once the current world is loaded
    void AddAiPlayers() override;               // 0x824B1468, makes the test game's AI players
    void LoadMatchLevel() override;             // 0x824B15C8, loads the match's level
    bool CanJoin() override;                    // 0x824B1870, whether it's at state 0
    int32_t GetJoinResponse() override;         // 0x824B1898, 7 past state 0
    uint32_t GetMaxPlayers() override;          // 0x824B18C8, the challenge's most players
    bool DefersLevelElements() override;        // 0x824BC6E0
};
// The game's lobby class's 0x28: a remote lobby, which takes the settings.
void SlaveLobby_Create(RemoteObjectParams* params); // 0x824C0DA8
// The lobby's going: the match's world unloads, or its level stops loading, and the session's holders go.
void SlaveLobby_UnloadLevel(); // 0x824B1E48
// The match's level: the co-op one, or the team one for a team game.
const AssetId* SlaveLobby_GetMatchLevel(); // 0x824B2158
extern uint32_t g_aiPlayerCount; // the AI players GamePlayerObject has counted
// Takes the lobby as g_matchSettings: a local one gets the menu's settings, a remote one gives them.
void SlaveLobby_SyncMatchSettings(SlaveLobby* lobby); // 0x824B1970

// A net object class the "Slave" party adds in its AddNetObjectClasses, 56 bytes on the Xbox.
struct NetObjectClassInfo // 0x82E289B0
{
    std::string name;                                        // 0x00, its name
    void (*makeRemote)(RemoteObjectParams* params);          // 0x1C, makes a remote object
    void (*destroy)(MultiplayerObject* object);              // 0x20, destroys one
    NetFieldBlock* (*makeFields)(MultiplayerObject* object); // 0x24, makes an object's fields
    NetFieldBlockDesc* fieldDescs;                           // 0x28, its fields
    uint16_t classId;                                        // 0x2C, its class id
    uint16_t maxObjects;                                     // 0x30, how many object ids it hands out
    uint8_t handsOverObjects;                                // 0x34, NetObjectClass's
};
// The world's object classes, 2 to 7, that Network_FillBaseNetObjectClasses (0x82CEF4F0) fills in at startup.
extern NetObjectClassInfo g_baseNetObjectClasses[6];
// The game's, 8 to 18, from "banjoactorNetObj_c" to "challengeManNetObj_c", that Network_FillGameNetObjectClasses
// (0x82CF06C8) fills in.
extern NetObjectClassInfo g_gameNetObjectClasses[11];
// Adds the world's object classes to the party.
void MultiplayerSession_AddWorldObjectClasses(MultiplayerSession* party); // 0x8235B7A8

// The "Slave" party, vtable 0x82004C00: the match itself, with the game's net objects.
struct SlaveNetParty : MultiplayerSession
{
    using MultiplayerSession::MultiplayerSession; // inlined in Network_InitSessions
    ~SlaveNetParty() override; // 0x824B40C0 deletes
    void Initialise() override;        // 0x824BB1B8, adds its Live contexts
    MultiplayerObject* CreatePlayer(Profile* player, bool usesPrivateSlot) override; // 0x824BC5F0
    void OnMigrationBegin(bool) override;                 // 0x824BC968
    void OnMigrationEnd(bool done) override;            // 0x824BC9C0
    bool AllowsHostMigration() override;                     // 0x824BB9C0
    bool BalancesObjectOwners() override;                     // 0x824BC6E0
    void OnPhaseChange(int32_t from, int32_t to) override; // 0x824BC710
    bool AnswersSearches() override;                     // 0x8235B810
    int32_t GetJoinResponse(int32_t players, int32_t localPlayers, int32_t totalPlayers, int32_t held, uint8_t force,
                uint8_t constantFlags, uint8_t variableFlags) override; // 0x8235B8D0
    void MakeMachineFieldDescs() override;                    // 0x8235D048
    void MakeMachineFields(NetMachine* machine) override; // 0x8235D0A0
    void MakeGlobalObject() override;                    // 0x8235D158
    void AddNetObjectClasses() override;                    // 0x824BAAC8
    void MakeLobby() override;                                      // 0x824BC548
    void SendToHost(PartyMessage* message) override;                 // 0x8235BAE0
    void SendToObjectOwner(PartyMessage* message, Object* object) override; // 0x8235BB30
    bool HasNoPlayerInGarage() override;                                      // 0x824BC640, SlaveParty_HasNoPlayerInGarage
    void OnPlayersForceLeave() override {}                                    // 0x824E3AD0
};
// The party's phase changed: phase 1 drops the deferred elements, 2 starts the players and lobby over, 3 stops the
// lobby's local update.
void SlaveParty_OnStateChange(int32_t to); // 0x823536A0
extern uint8_t g_sendsNetObjects; // set with g_makesNetObjects in phase 2
