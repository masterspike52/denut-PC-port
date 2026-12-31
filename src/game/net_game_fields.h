#pragma once

#include <cstdint>

#include "game/multiplayer.h"
#include "game/net_defs.h"

// The fields of the lobbies' net objects and of a level's multiplayer game object, with their descriptions.

// vtable 0x821169E4, 1052 bytes on the Xbox: a lobby's descriptions, made into LobbyNetFields.
struct LobbyNetFieldDescs : LiveNetFieldDescs
{
    ~LobbyNetFieldDescs() override; // 0x8235B3E0; 0x8235B648 deletes
    void AddFields() override;            // 0x823577C8

    NetDefNetObjID_c userIds[8];     // 0x34, "User ID", one for each player value
    NetDefU32_c targetLoadState;     // 0x2F4, "Target load state", 0 to 6
    NetDefU32_c currentLoadState{2}; // 0x35C, "Current load state": each machine's own
    NetDefBool_c allRemotesStarted;  // 0x3C4, "All remotes have started"
};

// vtable 0x821169F0: a "User ID" field, a new value of which puts its player in the session.
class LobbyUserIdField : public NetWatchedField<NetBytesFieldOf<4>>
{
public:
    LobbyUserIdField();           // 0x8235E678
    ~LobbyUserIdField() override; // 0x8235EC80 deletes; 0x8235FBD0 from the 0x38 sub-object
    void OnRemoteChanged() override;          // 0x8235E6E0
    void OnLocalChanged() override;         // 0x8235E6E0
};
// The player object whose key the field holds takes the field's place as its player value.
void LobbyNetObject_OnUserIdChanged(MultiplayerObject* lobby, NetField* field); // 0x823576F0

// vtable 0x821169D8, 892 bytes on the Xbox: a lobby's fields. Its LobbyNetObject watches the first eight.
class LobbyNetFields : public NetObjectFields
{
public:
    explicit LobbyNetFields(MultiplayerObject* object); // 0x8235B470
    ~LobbyNetFields() override;                         // 0x8235B5A8; 0x8235B6A0 deletes
    void InstallFields() override;                                // 0x82357938

    LobbyUserIdField userIds[8];       // 0xB4, "User ID"
    NetWordField targetLoadState{4};   // 0x2D4, "Target load state"
    NetWordField currentLoadState{4};  // 0x30C, "Current load state"
    NetByteField allRemotesStarted{0}; // 0x344, "All remotes have started"
};
// Inlined: a lobby's fields.
inline LobbyNetFields* LobbyFields(const MultiplayerObject* lobby)
{
    return static_cast<LobbyNetFields*>(lobby->fields);
}

// vtable 0x82142E78, 1516 bytes on the Xbox: the match's lobby's descriptions, with its settings.
struct MatchLobbyNetFieldDescs : LobbyNetFieldDescs
{
    ~MatchLobbyNetFieldDescs() override; // 0x824B8DA8; 0x824B90D8 deletes
    void AddFields() override;                 // 0x824B1B28

    NetDefU32_c gameEntryUid;              // 0x41C, "Game Entry UID", sent in as few bits as it needs
    NetDefU8_c vehicleType;                // 0x484, "Vehicle type", 0 or 1
    NetDefBool_c isTeamGame;               // 0x4E4, "Is Team Game"
    NetDefBool_c isCoopGame;               // 0x53C, "Is Coop Game"
    NetDefVariable_c gameComponentOptions; // 0x594, "Game component options"
};

// vtable 0x82142E80: the "Game Entry UID" field, whose challenge becomes the current game.
class GameEntryUidField : public NetWatchedField<NetWordField>
{
public:
    GameEntryUidField() : NetWatchedField<NetWordField>(4) {}
    ~GameEntryUidField() override; // 0x824BFDB0 deletes
    void OnRemoteChanged() override;           // 0x824BEA00, the hook with 0
    void OnLocalChanged() override;          // 0x824BEA20, and with 1
};
void MatchLobby_OnGameEntryChanged(MultiplayerObject* lobby, NetField* field, bool setLocally); // 0x824B18E0

// vtable 0x82142E6C, 1184 bytes on the Xbox: the match's lobby's fields.
class MatchLobbyNetFields : public LobbyNetFields
{
public:
    explicit MatchLobbyNetFields(MultiplayerObject* object); // 0x824B8E48
    ~MatchLobbyNetFields() override;                         // 0x824B9028; 0x824B9130 deletes
    void InstallFields() override;                                     // 0x824B1C98

    GameEntryUidField gameEntryUid;       // 0x37C, "Game Entry UID"
    NetByteField vehicleType{2};          // 0x3C0, "Vehicle type"
    NetByteField isTeamGame{0};           // 0x3F8, "Is Team Game"
    NetByteField isCoopGame{0};           // 0x430, "Is Coop Game"
    NetWordField gameComponentOptions{8}; // 0x468, "Game component options", a ComponentOptionsVDT
};
// Inlined: the match's lobby's fields.
inline MatchLobbyNetFields* MatchLobbyFields(const MultiplayerObject* lobby)
{
    return static_cast<MatchLobbyNetFields*>(lobby->fields);
}

// vtable 0x82142DC4, 1596 bytes on the Xbox: a level's multiplayer game's descriptions, made into LevelGameNetFields.
struct LevelGameNetFieldDescs : LiveNetFieldDescs
{
    LevelGameNetFieldDescs();           // 0x824B7EC0
    ~LevelGameNetFieldDescs() override; // 0x824B8040; 0x824B8468 deletes
    void AddFields() override;                // 0x823D77B0

    NetDefU32_c targetLoadState;     // 0x34, "Target load state", 0 to 6
    NetDefU32_c currentLoadState{2}; // 0x9C, "Current load state": each machine's own
    // 0x104, "Player {i} result", as LevelGameObject_ReadPlayerResult reads them.
    NetDefPackedBitsOneToAll_c<1, 3, 16, 16, 16, 24, 1, 1> playerResults[8]; // 0x104
    NetDefPackedBitsOneToAll_c<1, 16> teamResults[2];     // 0x3C4, "Team {i} result"
    NetDefU32_c startSyncTime;                              // 0x474, "Start Sync Time", 0 to 0x3FFFFFFF
    NetDefPackedBitsOneToAll_c<5, 30> challengeGroup;        // 0x4DC, "Challenge Group"
    NetDefPackedBitsOneToAll_c<1, 5, 3, 1> teamScorer;   // 0x534, "Challenge Group Team Scorer"
    NetDefPackedBitsAllToArray_c<1, 5, 3, 1> teamScorerAcknowledge; // 0x58C, "Challenge Group Team Scorer Acknowledge"
    NetDefPackedBitsOneToAll_c<1, 5, 3> awardPoints;      // 0x5E4, "Challenge group award points"
};

// vtable 0x82142D30: the "Start Sync Time" field. Its hooks only ask the watcher for its fields.
class StartSyncTimeField : public NetWatchedField<NetWordField>
{
public:
    StartSyncTimeField() : NetWatchedField<NetWordField>(4) {}
    ~StartSyncTimeField() override; // 0x824BFDB0 deletes
    void OnRemoteChanged() override;            // 0x824BE948
    void OnLocalChanged() override;           // 0x824BE948
};

// vtable 0x82142CE8: the "Challenge Group Team Scorer" field, a new value of which is acknowledged.
class TeamScorerField : public NetWatchedField<NetBytesFieldOf<2>>
{
public:
    ~TeamScorerField() override; // 0x824BFCF0 deletes; 0x824C0FD0 from the 0x38 sub-object
    void OnRemoteChanged() override;         // 0x824BE9D8
    void OnLocalChanged() override;        // 0x824BE9D8
};
void LevelGameObject_OnTeamScorerChanged(MultiplayerObject* game, NetField* field); // 0x823D7090

// vtable 0x82142BFC, 1156 bytes on the Xbox: a level's multiplayer game's fields.
class LevelGameNetFields : public NetObjectFields
{
public:
    explicit LevelGameNetFields(MultiplayerObject* object); // 0x824B8138
    ~LevelGameNetFields() override;                         // 0x824B8358; 0x824B84C0 deletes
    void InstallFields() override;                                    // 0x823D7AA8

    NetWordField targetLoadState{4};          // 0xB4, "Target load state"
    NetWordField currentLoadState{4};         // 0xEC, "Current load state"
    NetBytesFieldOf<10> playerResults[8];     // 0x124, "Player {i} result"
    NetBytesFieldOf<3> teamResults[2];        // 0x2E4, "Team {i} result"
    StartSyncTimeField startSyncTime;         // 0x354, "Start Sync Time"
    NetBytesFieldOf<5> challengeGroup;        // 0x398, "Challenge Group"
    TeamScorerField teamScorer;               // 0x3D0, "Challenge Group Team Scorer"
    NetBytesFieldOf<2> teamScorerAcknowledge; // 0x414, "Challenge Group Team Scorer Acknowledge"
    NetBytesFieldOf<2> awardPoints;           // 0x44C, "Challenge group award points"
};
// Inlined: a level's multiplayer game's fields.
inline LevelGameNetFields* LevelGameFields(const MultiplayerObject* game)
{
    return static_cast<LevelGameNetFields*>(game->fields);
}
