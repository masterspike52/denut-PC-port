#include "game/net_game_fields.h"

#include <string>

#include "game/session.h"

namespace
{
constexpr uint32_t kLastLoadState = 6;
constexpr int kLobbyPlayers = 8;

MultiplayerObject* Watcher(void* watcher)
{
    return static_cast<MultiplayerObject*>(watcher);
}
} // namespace

// 0x8235B648, the deleting destructor
// 0x8235B3E0, its body: the members' destructors.
LobbyNetFieldDescs::~LobbyNetFieldDescs() = default;

// 0x823577C8
void LobbyNetFieldDescs::vf1()
{
    for (NetDefNetObjID_c& user : userIds)
    {
        NetDef_SetNoKey(&user);
        Group8267B128(&user, this, "User ID");
    }
    NetDef_SetRange(&targetLoadState, 0, 0, kLastLoadState);
    Group8267B128(&targetLoadState, this, "Target load state");
    NetDef_SetRange(&currentLoadState, 0, 0, kLastLoadState);
    Group8267B128(&currentLoadState, this, "Current load state");
    SetValueByte(&allRemotesStarted.defaultValue, 0);
    Group8267B128(&allRemotesStarted, this, "All remotes have started");
}

// 0x8235E678
LobbyUserIdField::LobbyUserIdField() = default;

// 0x8235EC80, the deleting destructor
// 0x8235FBD0, from the 0x38 sub-object
LobbyUserIdField::~LobbyUserIdField() = default;

// 0x8235E6E0
void LobbyUserIdField::vf3()
{
    if (watcher)
        LobbyUserIdField_vf3_helper(Watcher(watcher), watchedField);
}

// 0x8235E6E0
void LobbyUserIdField::vf11()
{
    if (watcher)
        LobbyUserIdField_vf3_helper(Watcher(watcher), watchedField);
}

// 0x823576F0
void LobbyUserIdField_vf3_helper(MultiplayerObject* lobby, NetField* field)
{
    constexpr uint16_t kPlayerClass = 1;
    auto* const fields = static_cast<LobbyNetFields*>(lobby->fields);
    int index = 0;
    while (index < kLobbyPlayers && field != &fields->userIds[index])
        ++index;
    if (index == kLobbyPlayers)
        return;
    NetObjKey key;
    Common_util_82356E58(&key, field);
    if (!key.isValid)
        return;
    MultiplayerObject* const player = Class821638AC_FindNetObj(lobby->party->netObjects, &key);
    if (!player || key.classId != kPlayerClass)
        return;
    player->playerValue = index;
    Session_InsertPlayer(player->profile, static_cast<uint32_t>(index));
    player->vf19();
}

// 0x8235B470
LobbyNetFields::LobbyNetFields(MultiplayerObject* object) : NetObjectFields(object) {}

// 0x8235B6A0, the deleting destructor
// 0x8235B5A8, its body: the members' destructors.
LobbyNetFields::~LobbyNetFields() = default;

// 0x82357938. The scalars start at their descriptions' defaults.
void LobbyNetFields::vf2()
{
    auto* const descs = static_cast<LobbyNetFieldDescs*>(this->descs);
    for (int i = 0; i < kLobbyPlayers; ++i)
        InstallField(this, &userIds[i], &descs->userIds[i]);
    InstallField(this, &targetLoadState, &descs->targetLoadState);
    Common_util_8227F428(&targetLoadState.current, &descs->targetLoadState.defaultValue);
    InstallField(this, &currentLoadState, &descs->currentLoadState);
    Common_util_8227F428(&currentLoadState.current, &descs->currentLoadState.defaultValue);
    InstallField(this, &allRemotesStarted, &descs->allRemotesStarted);
    Common_util_8227F428(&allRemotesStarted.current, &descs->allRemotesStarted.defaultValue);
}

// 0x824B90D8, the deleting destructor
// 0x824B8DA8, its body: the members' destructors.
MatchLobbyNetFieldDescs::~MatchLobbyNetFieldDescs() = default;

// 0x824B1B28
void MatchLobbyNetFieldDescs::vf1()
{
    LobbyNetFieldDescs::vf1();
    NetDef_SetRange(&gameEntryUid, 0, 0, 0xFFFFFFFF);
    gameEntryUid.minByte = 1;
    Group8267B128(&gameEntryUid, this, "Game Entry UID");
    NetDef_SetRange(&vehicleType, 0, 0, 1);
    Group8267B128(&vehicleType, this, "Vehicle type");
    SetValueByte(&isTeamGame.defaultValue, 0);
    Group8267B128(&isTeamGame, this, "Is Team Game");
    SetValueByte(&isCoopGame.defaultValue, 0);
    Group8267B128(&isCoopGame, this, "Is Coop Game");
    Group8267B128(&gameComponentOptions, this, "Game component options");
}

// 0x824BFDB0, the deleting destructor
GameEntryUidField::~GameEntryUidField() = default;

// 0x824BEA00
void GameEntryUidField::vf3()
{
    if (watcher)
        FnTable82142E80_shared(Watcher(watcher), watchedField, false);
}

// 0x824BEA20
void GameEntryUidField::vf11()
{
    if (watcher)
        FnTable82142E80_shared(Watcher(watcher), watchedField, true);
}

// 0x824B18E0
void FnTable82142E80_shared(MultiplayerObject* lobby, NetField* field, bool setLocally)
{
    if (!setLocally && field == &static_cast<MatchLobbyNetFields*>(lobby->fields)->gameEntryUid)
        g_liveChallenge = MultiPlayerMenu_util(static_cast<uint32_t>(field->vf14()));
}

// 0x824B8E48
MatchLobbyNetFields::MatchLobbyNetFields(MultiplayerObject* object) : LobbyNetFields(object) {}

// 0x824B9130, the deleting destructor
// 0x824B9028, its body: the members' destructors.
MatchLobbyNetFields::~MatchLobbyNetFields() = default;

// 0x824B1C98
void MatchLobbyNetFields::vf2()
{
    LobbyNetFields::vf2();
    auto* const descs = static_cast<MatchLobbyNetFieldDescs*>(this->descs);
    InstallField(this, &gameEntryUid, &descs->gameEntryUid);
    Common_util_8227F428(&gameEntryUid.current, &descs->gameEntryUid.defaultValue);
    InstallField(this, &vehicleType, &descs->vehicleType);
    Common_util_8227F428(&vehicleType.current, &descs->vehicleType.defaultValue);
    InstallField(this, &isTeamGame, &descs->isTeamGame);
    Common_util_8227F428(&isTeamGame.current, &descs->isTeamGame.defaultValue);
    InstallField(this, &isCoopGame, &descs->isCoopGame);
    Common_util_8227F428(&isCoopGame.current, &descs->isCoopGame.defaultValue);
    InstallField(this, &gameComponentOptions, &descs->gameComponentOptions);
    Common_util_8227F428(&gameComponentOptions.current, &descs->gameComponentOptions.defaultValue);
}

// 0x824B7EC0
LevelGameNetFieldDescs::LevelGameNetFieldDescs() = default;

// 0x824B8468, the deleting destructor
// 0x824B8040, its body: the members' destructors.
LevelGameNetFieldDescs::~LevelGameNetFieldDescs() = default;

// 0x823D77B0
void LevelGameNetFieldDescs::vf1()
{
    NetDef_SetRange(&targetLoadState, 0, 0, kLastLoadState);
    Group8267B128(&targetLoadState, this, "Target load state");
    NetDef_SetRange(&currentLoadState, 0, 0, kLastLoadState);
    Group8267B128(&currentLoadState, this, "Current load state");
    for (int i = 0; i < 8; ++i)
        Group8267B128(&playerResults[i], this, "Player {" + std::to_string(i) + "} result");
    for (int i = 0; i < 2; ++i)
        Group8267B128(&teamResults[i], this, "Team {" + std::to_string(i) + "} result");
    NetDef_SetRange(&startSyncTime, 0, 0, 0x3FFFFFFF);
    Group8267B128(&startSyncTime, this, "Start Sync Time");
    Group8267B128(&challengeGroup, this, "Challenge Group");
    Group8267B128(&teamScorer, this, "Challenge Group Team Scorer");
    Group8267B128(&teamScorerAcknowledge, this, "Challenge Group Team Scorer Acknowledge");
    Group8267B128(&awardPoints, this, "Challenge group award points");
}

// 0x824BFDB0, the deleting destructor
StartSyncTimeField::~StartSyncTimeField() = default;

// 0x824BE948
void StartSyncTimeField::vf3()
{
    if (watcher)
        Watcher(watcher)->vf2();
}

// 0x824BE948
void StartSyncTimeField::vf11()
{
    if (watcher)
        Watcher(watcher)->vf2();
}

// 0x824BFCF0, the deleting destructor
// 0x824C0FD0, from the 0x38 sub-object
TeamScorerField::~TeamScorerField() = default;

// 0x824BE9D8
void TeamScorerField::vf3()
{
    if (watcher)
        TeamScorerField_vf3_helper(Watcher(watcher), watchedField);
}

// 0x824BE9D8
void TeamScorerField::vf11()
{
    if (watcher)
        TeamScorerField_vf3_helper(Watcher(watcher), watchedField);
}

// 0x823D7090. This machine's acknowledgement is the scorer field's own values.
void TeamScorerField_vf3_helper(MultiplayerObject* game, NetField* field)
{
    auto* const fields = static_cast<LevelGameNetFields*>(game->fields);
    if (field != &fields->teamScorer)
        return;
    uint32_t values[4] = {};
    TeamScorerField_util(&fields->teamScorer, values);
    TeamScorerField_util_823D7E20(&fields->teamScorerAcknowledge, values);
}

// 0x824B8138
LevelGameNetFields::LevelGameNetFields(MultiplayerObject* object) : NetObjectFields(object) {}

// 0x824B84C0, the deleting destructor
// 0x824B8358, its body: the members' destructors.
LevelGameNetFields::~LevelGameNetFields() = default;

// 0x823D7AA8. The scalars start at their descriptions' defaults.
void LevelGameNetFields::vf2()
{
    auto* const descs = static_cast<LevelGameNetFieldDescs*>(this->descs);
    InstallField(this, &targetLoadState, &descs->targetLoadState);
    Common_util_8227F428(&targetLoadState.current, &descs->targetLoadState.defaultValue);
    InstallField(this, &currentLoadState, &descs->currentLoadState);
    Common_util_8227F428(&currentLoadState.current, &descs->currentLoadState.defaultValue);
    for (int i = 0; i < 8; ++i)
        InstallField(this, &playerResults[i], &descs->playerResults[i]);
    for (int i = 0; i < 2; ++i)
        InstallField(this, &teamResults[i], &descs->teamResults[i]);
    InstallField(this, &startSyncTime, &descs->startSyncTime);
    Common_util_8227F428(&startSyncTime.current, &descs->startSyncTime.defaultValue);
    InstallField(this, &challengeGroup, &descs->challengeGroup);
    InstallField(this, &teamScorer, &descs->teamScorer);
    InstallField(this, &teamScorerAcknowledge, &descs->teamScorerAcknowledge);
    InstallField(this, &awardPoints, &descs->awardPoints);
}