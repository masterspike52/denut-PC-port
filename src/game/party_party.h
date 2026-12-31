#pragma once

#include <cstdint>
#include <string>

#include "core/asset_id.h"
#include "game/multiplayer.h"
#include "game/net_defs.h"

struct MultiplayerInfo;
struct Profile;
struct UIManager;
class MultiPlayerMenu_ComponentOptionsMenu_c;

// The 511 bits of the "Party" party's session vars and its auto join vars.
using NetDefPacked511 = NetDefPackedBitsOneToAll_c<288, 64, 128, 1, 1, 4, 1, 10, 8, 1, 3, 1, 1>;

// vtable 0x82142A94, 140 bytes on the Xbox: the "Party" party's "Global" descriptions start with the auto join vars.
struct PartyAutoJoinDescs : LiveNetFieldDescs
{
    ~PartyAutoJoinDescs() override; // 0x824B7278; 0x824B7340 deletes
    void AddFields() override;            // 0x82362970

    NetDefPacked511 autoJoinVars; // 0x34, "Auto party join system vars"
};

// vtable 0x82142B10, 1436 bytes on the Xbox: the "Party" party's "Global" descriptions, made into PartyGlobalFields.
struct PartyGlobalDescs : PartyAutoJoinDescs
{
    PartyGlobalDescs();            // 0x824BAED0
    ~PartyGlobalDescs() override; // 0x824BB040 deletes
    void AddFields() override;          // 0x824C1810

    NetDefPacked511 sessionVars;                        // 0x8C, "Party session vars"
    NetDefU8_c matchType;                               // 0xE4, "Match Type", 0 to 4, 1 to start
    NetDefU8_c privateMatchType;                        // 0x144, "Private Match Type", 0 to 3
    NetDefU8_c teamMode;                                // 0x1A4, "Team or solo UI Mode", 0 to 2
    NetDefU8_c vehicleMode;                             // 0x204, "Vehicle UI Mode", 0 to 2
    NetDefVariable_c componentOptions;                  // 0x264, "Component options UI", a ComponentOptionsVDT
    NetDefU8_c buckets;                                 // 0x2BC, "Buckets", 0 to 8
    NetDefPackedBitsOneToAll_c<6, 1> gameType;          // 0x31C, "Game Type"
    NetDefVariable_c currentSeries;                     // 0x374, "Current Series", a GameLiveSeriesVDT
    NetDefU8_c seriesIndex;                             // 0x3CC, "Current Series Index", 0 to 63
    NetDefBool_c isSeriesRunning;                       // 0x42C, "Series is running"
    NetDefBool_c isPartyLocked;                         // 0x484, "Party is locked"
    NetDefPackedBitsOneToAll_c<4, 1, 1> autoMatchState; // 0x4DC, "Party Auto MM State"
    NetDefU32_c lastGameStartTime;                      // 0x534, "Last Game Start Time", 0 to 0x3FFFFFFF
};

// vtable 0x82142EEC, 852 bytes on the Xbox: the Stats party's "Player" descriptions and a TrueSkill.
struct StatsPlayerDescs : PlayerNetFieldDescs
{
    StatsPlayerDescs();            // 0x824B9188
    ~StatsPlayerDescs() override; // 0x824B9220; 0x824B92C0 deletes
    void AddFields() override;          // 0x82357E18

    NetDefPackedBitsOneToAll_c<1, 6, 16, 16> trueSkill; // 0x2FC, "TrueSkill": set, games, mu and sigma in 10000ths
};

// vtable 0x82142F14, 940 bytes on the Xbox: the "Party" party's "Player" descriptions, made into PartyPlayerFieldBlock.
struct PartyPlayerDescs : StatsPlayerDescs
{
    ~PartyPlayerDescs() override; // 0x824B9420; 0x824B9578 deletes
    void AddFields() override;          // 0x82358628

    NetDefBool_c isBlueprintLocked; // 0x354, "Blue print is locked", set to start
};

// vtable 0x82142A40: the session vars field, which tells the party's 0x12F0 block of a change.
class PartySessionVarsField : public NetWatchedField<NetBytesFieldOf<64>>
{
public:
    ~PartySessionVarsField() override; // 0x824BFA78 deletes; 0x824C0FC8 from the 0x38 sub-object
    void OnRemoteChanging() override;               // 0x824BCA40
    void OnRemoteChanged() override;               // 0x824BCA20
};
// Once the session vars changed, the block wants a move while their bit 3 is set and bit 4 is clear.
void PartyMover_OnMoveFieldChange(PartyMover* block, NetField* field, bool before); // 0x8269A848

// vtable 0x82142B38: a watched word field; while it has a watcher, it tells PartyNetParty_OnFieldChange.
class PartyWatchedWordField : public NetWatchedField<NetWordField>
{
public:
    explicit PartyWatchedWordField(uint32_t kind) : NetWatchedField<NetWordField>(kind) {}
    ~PartyWatchedWordField() override; // 0x824BFDB0 deletes; 0x824C0FC0 from the 0x38 sub-object
    void OnRemoteChanging() override;               // 0x824BD1F8
    void OnRemoteChanged() override;               // 0x824BD1B8
    void OnLocalChanging() override;               // 0x824BD218
    void OnLocalChanged() override;              // 0x824BD1D8
};

// vtable 0x82142B74: likewise a watched byte field.
class PartyWatchedByteField : public NetWatchedField<NetByteField>
{
public:
    explicit PartyWatchedByteField(uint32_t kind) : NetWatchedField<NetByteField>(kind) {}
    ~PartyWatchedByteField() override; // 0x8235EC18 deletes; 0x8235FBF8 from the 0x38 sub-object
    void OnRemoteChanging() override;               // 0x824BD1F8
    void OnRemoteChanged() override;               // 0x824BD1B8
    void OnLocalChanging() override;               // 0x824BD218
    void OnLocalChanged() override;              // 0x824BD1D8
};

// vtable 0x82142A88, 248 bytes on the Xbox: the "Party" party's "Global" fields start with the session vars.
class PartyAutoJoinFields : public NetObjectFields
{
public:
    explicit PartyAutoJoinFields(MultiplayerObject* object) : NetObjectFields(object) {}
    ~PartyAutoJoinFields() override; // 0x824B72D8; 0x824B7398 deletes
    void InstallFields() override;             // 0x823629C8

    PartySessionVarsField autoJoinVars; // 0xB4, "Auto party join system vars"
};

// vtable 0x82142B04, 1068 bytes on the Xbox: the "Party" party's "Global" fields, its globalObject's block.
class PartyGlobalFields : public PartyAutoJoinFields
{
public:
    explicit PartyGlobalFields(MultiplayerObject* object); // 0x824B73F0
    ~PartyGlobalFields() override; // 0x824B78E0; 0x824B7888 deletes
    void InstallFields() override;           // 0x824C1C00

    NetBytesFieldOf<64> sessionVars;           // 0xF8, "Party session vars"
    NetByteField matchType{2};                 // 0x130, "Match Type"
    NetByteField privateMatchType{2};          // 0x168, "Private Match Type"
    NetByteField teamMode{2};                  // 0x1A0, "Team or solo UI Mode"
    NetByteField vehicleMode{2};               // 0x1D8, "Vehicle UI Mode"
    PartyWatchedWordField componentOptions{8}; // 0x210, "Component options UI"
    NetByteField buckets{2};                   // 0x254, "Buckets"
    NetBytesFieldOf<1> gameType;               // 0x28C, "Game Type"
    PartyWatchedWordField currentSeries{8};    // 0x2C4, "Current Series"
    NetByteField seriesIndex{2};               // 0x308, "Current Series Index"
    PartyWatchedByteField isSeriesRunning{0};  // 0x340, "Series is running"
    NetByteField isPartyLocked{0};             // 0x384, "Party is locked"
    NetBytesFieldOf<1> autoMatchState;         // 0x3BC, "Party Auto MM State"
    NetWordField lastGameStartTime{4};         // 0x3F4, "Last Game Start Time"
};
// Inlined: the "Party" party's fields.
inline PartyGlobalFields* PartyFields(const MultiplayerSession* party)
{
    return static_cast<PartyGlobalFields*>(party->globalObject->fields);
}
// The "Party" party's "Global" class's 0x24.
NetFieldBlock* PartyGlobalFields_Create(MultiplayerObject* object); // 0x824C0400

// vtable 0x82142EC0, 684 bytes on the Xbox: the Stats party's player fields and the TrueSkill.
class StatsPlayerFields : public PlayerNetFields
{
public:
    explicit StatsPlayerFields(MultiplayerObject* object) : PlayerNetFields(object) {}
    ~StatsPlayerFields() override; // 0x824B9270; 0x824B9318 deletes
    void InstallFields() override;           // 0x82357E78

    NetBytesFieldOf<5> trueSkill; // 0x274, "TrueSkill"
};

// vtable 0x82142F08, 740 bytes on the Xbox: the "Party" party's player fields.
class PartyPlayerFieldBlock : public StatsPlayerFields
{
public:
    explicit PartyPlayerFieldBlock(MultiplayerObject* object); // 0x824B9470
    ~PartyPlayerFieldBlock() override; // 0x824B9528; 0x824B95D0 deletes
    void InstallFields() override;               // 0x82358690

    NetByteField isBlueprintLocked{0}; // 0x2AC, "Blue print is locked"
};
// Inlined: a "Party" party's player's fields.
inline PartyPlayerFieldBlock* PartyPlayerFields(const MultiplayerObject* player)
{
    return static_cast<PartyPlayerFieldBlock*>(player->fields);
}
// The "Party" party's "Player" class's 0x24.
NetFieldBlock* PartyPlayerFieldBlock_Create(MultiplayerObject* object); // 0x824C04A0

// The watcher the "Party" party's object puts on its 0x210, 0x2C4 and 0x340 fields; only its address is used.
extern uint8_t g_partySessionWatcher;

// vtable 0x82116E60, 104 bytes on the Xbox: the "Party" party's "Global" object over PartyGlobalObject. Its
// constructors, inlined in their makers, hand the session vars field to the party's 0x12F0 block.
class PartySessionObject : public PartyGlobalObject
{
public:
    explicit PartySessionObject(MultiplayerSession* party);
    explicit PartySessionObject(const RemoteObjectParams* params);
    ~PartySessionObject(); // 0x82362A10 without the free

    void Destroy(int32_t flags) override; // 0x824C2368
    uint16_t GetClassId() override;         // 0x826B9BC8

    PartyGlobalFields* Fields() { return static_cast<PartyGlobalFields*>(fields); }
};

// vtable 0x821433C0: the object PartyNetParty makes, whose series, round and options fields are watched.
class PartyWatchedSessionObject : public PartySessionObject
{
public:
    explicit PartyWatchedSessionObject(MultiplayerSession* party);        // inlined in 0x824B49B8
    explicit PartyWatchedSessionObject(const RemoteObjectParams* params); // 0x824C2290

    void OnOwnerChanged(NetMachine* oldOwner) override; // 0x824C2038
};
// The "Party" party's "Global" class's 0x28.
void PartyWatchedSessionObject_Create(RemoteObjectParams* params); // 0x824C0450

// A watched field of the "Party" party's object changed: the series and its running flag go to the series info,
// and the options to the menu's options list.
void PartyNetParty_OnFieldChange(NetField* field, bool local, bool before); // 0x824C2180
// After the series field changed, takes the host's series into the info; after the running flag cleared, ends it.
void MultiplayerInfo_OnSeriesFieldChange(MultiplayerInfo* info, NetField* field, bool local); // 0x824E4690
// The series' game count by its type.
void MultiplayerInfo_CountSeriesGames(MultiplayerInfo* info); // 0x824E4990
// Takes the host's component options into the list, telling a client of each that changed.
void MultiPlayerMenu_NotifyOptionChanges(MultiPlayerMenu_ComponentOptionsMenu_c* list, const ComponentOptionsVDT* options); // 0x82571C60
// The component kind's name, "mpmenus_Weapons" and on, from g_multiplayerText.
std::u16string MultiPlayerMenu_GetLocStringByIndex(uint32_t index); // 0x824B6BB8

// A component kind's options: the text key of each, and how many.
struct ComponentOptions
{
    const char* const* textKeys; // 0x00
    uint32_t unk04;
};
extern const ComponentOptions kComponentOptions[5]; // off_82D8CFD8, by component kind
// Per component kind, the icon of each option: weapons, propulsion, gadgets, wheels, wings.
extern AssetId g_weaponOptionIcons[3];
extern AssetId g_propulsionOptionIcons[3];
extern AssetId g_gadgetOptionIcons[2];
extern AssetId g_wheelOptionIcons[2];
extern AssetId g_wingOptionIcons[2];
// The icon of the option the party's options give the kind; null unconnected, without options or past the kinds.
const AssetId* Party_GetComponentOptionIcon(uint32_t kind); // 0x824B6AB0
// A bit per disabled weapon, propulsion, gadget, wheel or wing option, and the free ammo and fuel; 0 unconnected.
uint32_t UIManager_GetComponentOptionBits(const UIManager* manager); // 0x824CB1C0

// vtable 0x82116288, 112 bytes on the Xbox: the "Party" party's player object, which notes its players coming and
// going and sends a local one's TrueSkill.
class PartyPlayerObject : public PlayerNetObject
{
public:
    PartyPlayerObject(MultiplayerSession* party, Profile* profile, bool privateSlot)
        : PlayerNetObject(party, profile, privateSlot) {} // inlined in 0x824BC4D8
    explicit PartyPlayerObject(const RemoteObjectParams* params) : PlayerNetObject(params) {} // inlined in 0x824C04F0
    ~PartyPlayerObject(); // 0x823585C0

    void Destroy(int32_t flags) override; // 0x82358568
    bool TryFinishSetup() override;              // 0x826B9BC8
    bool CarriesVoice() override;             // 0x82358738
    void Update() override;               // 0x82358620
};
// The "Party" party's "Player" class's 0x28.
void PartyPlayerObject_Create(RemoteObjectParams* params); // 0x824C04F0
// A local player's profile TrueSkill goes to its field; a remote one's field, once set, goes to its profile.
void PlayerNetObject_SyncTrueSkill(PlayerNetObject* player); // 0x82357D20
// Packs the TrueSkill into the 5-byte field: mu held to 0 to 6 and sigma to 0 to 1.
void TrueSkillField_Write(NetField* field, uint32_t games, float mu, float sigma); // 0x82357AD0
// Notes the player joining or leaving for the UI manager's notices, unless it's noted already.
void UIManager_QueuePlayerNotice(UIManager* ui, bool left, MultiplayerObject* player); // 0x824CBE28

// vtable 0x82116528 over NetDefBits_c<491>: the 62 bytes of "Car park session", which print as nothing.
class SessionBitsDesc : public NetDefBits_c<491>
{
public:
    SessionBitsDesc() : NetDefBits_c<491>(1) {}
    std::string FormatValue(int32_t unk, const NetFieldValue* value) override; // 0x8235A278
};

// vtable 0x82142144, 588 bytes on the Xbox: the "Party" party's machine field descriptions.
struct PartyMachineDescs : MachineNetFieldDescs
{
    PartyMachineDescs(); // 0x824B4AD8
    ~PartyMachineDescs() override; // 0x824B4B98 deletes
    void AddFields() override;           // 0x82362CE8

    SessionBitsDesc carparkSession;                   // 0xE4, "Car park session"
    NetDefU8_c autoMatchState;                        // 0x13C, "Auto MM State", 0 to 3
    NetDefPackedBitsOneToAll_c<1, 16> smallPartyInfo; // 0x19C, "Small Party Info", vtable 0x82142134
    NetDefBool_c isInCarpark;                         // 0x1F4, "Is in carpark"
};

// vtable 0x8214214C, 528 bytes on the Xbox: the "Party" party's machine fields.
struct PartyMachineFields : NetMachineFields
{
    explicit PartyMachineFields(MultiplayerSession* party); // 0x824B3EB8
    ~PartyMachineFields() override; // 0x824B3FC0 deletes
    void InstallFields() override;            // 0x82362E08
    void InitOwnerSides(NetMachine* host) override; // 0x82362F58

    NetBytesFieldOf<62> carparkSession; // 0x130, "Car park session"
    NetByteField autoMatchState{2};     // 0x168, "Auto MM State"
    NetBytesFieldOf<3> smallPartyInfo;  // 0x1A0, "Small Party Info"
    NetByteField inCarpark{0};          // 0x1D8, "Is in carpark"
};

// The "Party" party, vtable 0x820045C0 over 0x821421C0: its "Global" object is the session's settings.
struct PartyNetParty : MultiplayerSession
{
    PartyNetParty(int32_t id, const std::string& name); // inlined in Network_InitSessions
    ~PartyNetParty() override;                          // 0x824B4A80 deletes
    void Initialise() override;                                 // 0x824BBA68, adds its Live contexts
    MultiplayerObject* CreatePlayer(Profile* player, bool usesPrivateSlot) override; // 0x824BC4D8
    void OnMigrationEnd(bool done) override;                        // 0x824BC080
    bool AllowsHostMigration() override;                                 // 0x826B9BD0
    void OnPhaseChange(int32_t from, int32_t to) override;         // 0x8235BE50
    int32_t GetJoinResponse(int32_t players, int32_t localPlayers, int32_t totalPlayers, int32_t held, uint8_t force,
                uint8_t constantFlags, uint8_t variableFlags) override; // 0x8235BA98
    PartyMover* GetMover() override;       // 0x824B4908
    PartyMatchProbes* GetMatchProbes() override; // 0x824B4910
    int32_t GetFollowAnswer() override;           // 0x8235BE98
    void MakeMachineFieldDescs() override;              // 0x824B4918
    void MakeMachineFields(NetMachine* machine) override; // 0x824B4968
    void MakeGlobalObject() override;                   // 0x824B49B8
    void AddNetObjectClasses() override;                   // 0x824BADB8
    // These aren't in the Xbox vtable, which ends at OnPacketReceived.
    void MakeLobby() override;
    void SendToHost(PartyMessage* message) override;
    void SendToObjectOwner(PartyMessage* message, Object* object) override;
    bool HasNoPlayerInGarage() override;
    void OnPlayersForceLeave() override;
};
// vtable 0x8211669C: the "Party" party's 0x12F0 block, which takes the "Slave" party along on a move.
class PartyPartyMover : public PartyMover
{
public:
    PartyPartyMover(MultiplayerSession* party, MultiplayerSession* slave); // inlined in 0x8235BD10
    ~PartyPartyMover() override = default;                                 // 0x8235A4B8 deletes
    void PrepareToJoin(bool rankedMatch, bool socialMatch, bool* flag2, bool* flag4, bool* flag8, bool* flag10, bool* flag100,
             bool* flag200, bool* flag400) override; // 0x8235BF98
    bool CanLeaveBehind(const std::vector<NetMachine*>* missing, bool expired) override; // 0x8235C000
};
// Runs Carpark_RemovePlayersAndVehicles; a set isInLobby is cleared with the session's releasedPlayers and retiredPlayerIndices.
// Then picks the flags.
void UIManager_PrepareForPartyMove(UIManager* ui, bool rankedMatch, bool socialMatch, bool* flag2, bool* flag4, bool* flag8,
                              bool* flag10, bool* flag100, bool* flag200, bool* flag400); // 0x824C93B8
// Makes the party's 0x12F0 and 0x12F4 blocks, both with the "Slave" party.
void PartyNetParty_CreateMoverAndProbes(MultiplayerSession* party); // 0x8235BD10

// The party's phase changed: a client hears it got in, and a leave says why; leaving phase 2 ends the series.
void UIManager_OnPartyStateChange(UIManager* ui, int32_t from, int32_t to); // 0x824C98D8
// The host's answer to a joiner: 0 to let it in, 7 for no room or a locked party, 10 for other flags.
int32_t UIManager_GetJoinResponse(UIManager* ui, int32_t players, int32_t totalPlayers, int32_t held, bool force,
                                 uint8_t variableFlags); // 0x824CB090
// Puts the UI's join flags in the session's variableFlags and, hosting, opens the session to joins as they allow.
void UIManager_ApplySessionVariableFlags(UIManager* ui); // 0x824CB2B0
// Its message box's button: the UI manager's leavesMultiplayer is set.
bool UIManager_OnCreateSessionFailedOk(void* unk, Profile* owner); // 0x824CAD28
