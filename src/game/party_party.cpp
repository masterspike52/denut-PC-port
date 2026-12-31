#include "game/party_party.h"

#include <array>
#include <cstdlib>
#include <cstring>
#include <new>

#include "core/bit_stream.h"
#include "core/caff.h"
#include "core/memory.h"
#include "core/system_clock.h"
#include "game/entity_sight.h"
#include "game/live_challenges.h"
#include "game/live_session.h"
#include "game/localization.h"
#include "game/mp_menu.h"
#include "game/mp_menu_stack.h"
#include "game/mp_prompts.h"
#include "game/mp_series.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "game/xui_list.h"

uint8_t g_partySessionWatcher; // 0x82E101F8

namespace
{
constexpr uint16_t kGlobalClass = 0;
constexpr uint16_t kPlayerClass = 1;
constexpr int32_t kConnected = 5;
constexpr int32_t kLive = 2;            // the party's mode for a Live session
constexpr int32_t kCustomSeries = 3;    // "SeriesType_Custom"
constexpr int32_t kGameCountItem = 4;   // a main menu item that shows the custom series' game count
constexpr uint32_t kComponentKinds = 5;
constexpr int32_t kRaceCategory = 3;
constexpr int32_t kTaskCategory = 2;
constexpr int32_t kSkillWidths[4] = {1, 6, 16, 16}; // dword_821161F8
constexpr float kSkillScale = 10000.0f;

// UI_ShowMessageId's messages.
constexpr int32_t kMessageJoinedSlave = 6;     // joined while the "Slave" party is in a match
constexpr int32_t kMessageJoinedSeries = 7;    // joined while a series runs
constexpr int32_t kMessageJoined = 5;
constexpr int32_t kMessageLeft = 8;
constexpr int32_t kMessageLeftKicked = 9;
constexpr int32_t kMessageLeftFull = 16;
constexpr int32_t kMessageKicked = 19;
constexpr int32_t kMessageOptionChanged = 26;
constexpr int32_t kMessageSeriesChanged = 27;
constexpr int32_t kMessageAutoMatch = 39;

// off_82D8CFA4, the component kinds' names.
constexpr const char* kComponentNames[kComponentKinds] = {"mpmenus_Weapons", "mpmenus_Propulsion", "mpmenus_Gadgets",
                                                          "mpmenus_Wheels", "mpmenus_Wings"};
// off_82D8CFD8, per component kind: the names of its options.
constexpr const char* kWeaponOptions[3] = {"mpmenus_ComponentOptionDisabled", "mpmenus_ComponentOptionEnabled",
                                           "mpmenus_ComponentOptionAmmoFree"};
constexpr const char* kPropulsionOptions[3] = {"mpmenus_ComponentOptionDisabled", "mpmenus_ComponentOptionEnabled",
                                               "mpmenus_ComponentOptionFuelFree"};
constexpr const char* kOtherOptions[2] = {"mpmenus_ComponentOptionDisabled", "mpmenus_ComponentOptionEnabled"};
// kComponentOptions, off_82D8CFD8, follows the namespace.

// Per component kind and option: the bits UIManager_GetComponentOptionBits gathers
// (unk_82D8CF74, unk_82D8CF80, unk_82D8CF8C, unk_82D8CF94 and dword_82D8CF9C).
constexpr uint32_t kWeaponBits[3] = {1, 0, 2};
constexpr uint32_t kPropulsionBits[3] = {8, 0, 0x10};
constexpr uint32_t kGadgetBits[2] = {4, 0};
constexpr uint32_t kWheelBits[2] = {0x40, 0};
constexpr uint32_t kWingBits[2] = {0x20, 0};
constexpr const uint32_t* kOptionBits[kComponentKinds] = {kWeaponBits, kPropulsionBits, kGadgetBits, kWheelBits,
                                                          kWingBits};

bool IsHost(const MultiplayerSession* party)
{
    return party->localMachine && party->localMachine->isHost;
}

// The options the party's 0x210 field holds while it's connected, else null.
const ComponentOptionsVDT* PartyOptions(MultiplayerSession* party)
{
    if (party->state != kConnected)
        return nullptr;
    return reinterpret_cast<const ComponentOptionsVDT*>(Caff_Pointer(static_cast<uint32_t>(PartyFields(party)->componentOptions.GetLocalValue())));
}

// StdVector16_NotEqual (0x824E5E18) compares the ids only.
bool SameIds(const std::vector<ChallengeMenuEntry>& a,
             const std::vector<ChallengeMenuEntry>& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
    {
        if (a[i].challengeId != b[i].challengeId)
            return false;
    }
    return true;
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

// Inlined in Initialise: adds a value to the named Live context.
void AddLiveContextValue(MultiplayerSession* party, const std::string& context, uint32_t value, const std::string& name)
{
    LiveContextValue entry{};
    entry.id = value;
    entry.name = name;
    SlaveNetParty_FindLiveContextByName(party, context)->values.push_back(entry);
}
} // namespace

const ComponentOptions kComponentOptions[kComponentKinds] = {
    {kWeaponOptions, 3}, {kPropulsionOptions, 3}, {kOtherOptions, 2}, {kOtherOptions, 2}, {kOtherOptions, 2}};

// Nothing in the IDB writes these, so every option has an empty icon.
AssetId g_weaponOptionIcons[3];     // 0x82E101EC
AssetId g_propulsionOptionIcons[3]; // 0x82E1015C
AssetId g_gadgetOptionIcons[2];     // 0x82E101E4
AssetId g_wheelOptionIcons[2];      // 0x82E101DC
AssetId g_wingOptionIcons[2];       // 0x82E101D4

// 0x824B6AB0
const AssetId* Party_GetComponentOptionIcon(uint32_t kind)
{
    static AssetId* const kIcons[kComponentKinds] = {g_weaponOptionIcons, g_propulsionOptionIcons, g_gadgetOptionIcons, g_wheelOptionIcons,
                                                     g_wingOptionIcons};
    const ComponentOptionsVDT* const options = PartyOptions(g_partyParty);
    if (!options || kind >= kComponentKinds)
        return nullptr;
    return &kIcons[kind][options->options[kind]];
}

// 0x824CB1C0
uint32_t UIManager_GetComponentOptionBits(const UIManager* manager)
{
    const ComponentOptionsVDT* const options = PartyOptions(manager->party);
    if (!options)
        return 0;
    uint32_t bits = 0;
    for (uint32_t kind = 0; kind < kComponentKinds; ++kind)
        bits |= kOptionBits[kind][options->options[kind]];
    return bits;
}

// 0x824B7278
// 0x824B7340, the deleting destructor
PartyAutoJoinDescs::~PartyAutoJoinDescs() = default;

// 0x82362970
void PartyAutoJoinDescs::AddFields()
{
    NetDef_AddToBlock(&autoJoinVars, this, "Auto party join system vars");
}

// 0x824BAED0
PartyGlobalDescs::PartyGlobalDescs() = default;

// 0x824BB040, the deleting destructor
PartyGlobalDescs::~PartyGlobalDescs() = default;

// 0x824C1810
void PartyGlobalDescs::AddFields()
{
    PartyAutoJoinDescs::AddFields();
    NetDef_AddToBlock(&sessionVars, this, "Party session vars");
    matchType.minByte = 0;
    matchType.maxByte = 4;
    SetValueByte(&matchType.defaultValue, 1);
    matchType.minWord = NetDefBitCount(4);
    NetDef_AddToBlock(&matchType, this, "Match Type");
    SetValueByte(&privateMatchType.defaultValue, 0);
    privateMatchType.minByte = 0;
    privateMatchType.maxByte = 3;
    privateMatchType.minWord = NetDefBitCount(3);
    NetDef_AddToBlock(&privateMatchType, this, "Private Match Type");
    NetDef_AddToBlock(&gameType, this, "Game Type");
    NetDef_AddToBlock(&currentSeries, this, "Current Series");
    SetValueByte(&seriesIndex.defaultValue, 0);
    seriesIndex.minByte = 0;
    seriesIndex.maxByte = 63;
    seriesIndex.minWord = NetDefBitCount(63);
    NetDef_AddToBlock(&seriesIndex, this, "Current Series Index");
    SetValueByte(&isSeriesRunning.defaultValue, 0);
    NetDef_AddToBlock(&isSeriesRunning, this, "Series is running");
    SetValueByte(&buckets.defaultValue, 0);
    buckets.minByte = 0;
    buckets.maxByte = 8;
    buckets.minWord = NetDefBitCount(8);
    NetDef_AddToBlock(&buckets, this, "Buckets");
    SetValueByte(&teamMode.defaultValue, 0);
    teamMode.minByte = 0;
    teamMode.maxByte = 2;
    teamMode.minWord = NetDefBitCount(2);
    NetDef_AddToBlock(&teamMode, this, "Team or solo UI Mode");
    SetValueByte(&vehicleMode.defaultValue, 0);
    vehicleMode.minByte = 0;
    vehicleMode.maxByte = 2;
    vehicleMode.minWord = NetDefBitCount(2);
    NetDef_AddToBlock(&vehicleMode, this, "Vehicle UI Mode");
    NetDef_AddToBlock(&componentOptions, this, "Component options UI");
    SetValueByte(&isPartyLocked.defaultValue, 0);
    NetDef_AddToBlock(&isPartyLocked, this, "Party is locked");
    NetDef_AddToBlock(&autoMatchState, this, "Party Auto MM State");
    lastGameStartTime.defaultValue.contents = 0;
    lastGameStartTime.minByte = 0;
    lastGameStartTime.minWord = 0;
    lastGameStartTime.maxWord = 0x3FFFFFFF;
    lastGameStartTime.bitCount = NetDefBitCount(0x3FFFFFFF);
    NetDef_AddToBlock(&lastGameStartTime, this, "Last Game Start Time");
    currentSeries.unk54 = 1;
    seriesIndex.unk54 = 1;
    isSeriesRunning.unk54 = 1;
    buckets.unk54 = 1;
    autoMatchState.unk54 = 1;
}

// 0x824B9188
StatsPlayerDescs::StatsPlayerDescs() = default;

// 0x824B9220
// 0x824B92C0, the deleting destructor
StatsPlayerDescs::~StatsPlayerDescs() = default;

// 0x82357E18
void StatsPlayerDescs::AddFields()
{
    PlayerNetFieldDescs::AddFields();
    NetDef_AddToBlock(&trueSkill, this, "TrueSkill");
}

// 0x824B9420
// 0x824B9578, the deleting destructor
PartyPlayerDescs::~PartyPlayerDescs() = default;

// 0x82358628
void PartyPlayerDescs::AddFields()
{
    StatsPlayerDescs::AddFields();
    SetValueByte(&isBlueprintLocked.defaultValue, 1);
    NetDef_AddToBlock(&isBlueprintLocked, this, "Blue print is locked");
}

// 0x824BFA78
// 0x824C0FC8, from the 0x38 sub-object
PartySessionVarsField::~PartySessionVarsField() = default;

// 0x824BCA40
void PartySessionVarsField::OnRemoteChanging()
{
    if (watcher)
        PartyMover_OnMoveFieldChange(static_cast<PartyMover*>(watcher), watchedField, true);
}

// 0x824BCA20
void PartySessionVarsField::OnRemoteChanged()
{
    if (watcher)
        PartyMover_OnMoveFieldChange(static_cast<PartyMover*>(watcher), watchedField, false);
}

// 0x8269A848
void PartyMover_OnMoveFieldChange(PartyMover* block, NetField* field, bool before)
{
    if (before || field != block->moveField)
        return;
    const bool wanted = PartyMoveField_ReadValue(field, 3) && !PartyMoveField_ReadValue(field, 4);
    block->isMoveWanted = wanted ? 1 : 0;
}

// 0x824BFDB0
// 0x824C0FC0, from the 0x38 sub-object
PartyWatchedWordField::~PartyWatchedWordField() = default;

// 0x824BD1F8
void PartyWatchedWordField::OnRemoteChanging()
{
    if (watcher)
        PartyNetParty_OnFieldChange(watchedField, false, true);
}

// 0x824BD1B8
void PartyWatchedWordField::OnRemoteChanged()
{
    if (watcher)
        PartyNetParty_OnFieldChange(watchedField, false, false);
}

// 0x824BD218
void PartyWatchedWordField::OnLocalChanging()
{
    if (watcher)
        PartyNetParty_OnFieldChange(watchedField, true, true);
}

// 0x824BD1D8
void PartyWatchedWordField::OnLocalChanged()
{
    if (watcher)
        PartyNetParty_OnFieldChange(watchedField, true, false);
}

// 0x8235EC18
// 0x8235FBF8, from the 0x38 sub-object
PartyWatchedByteField::~PartyWatchedByteField() = default;

// 0x824BD1F8
void PartyWatchedByteField::OnRemoteChanging()
{
    if (watcher)
        PartyNetParty_OnFieldChange(watchedField, false, true);
}

// 0x824BD1B8
void PartyWatchedByteField::OnRemoteChanged()
{
    if (watcher)
        PartyNetParty_OnFieldChange(watchedField, false, false);
}

// 0x824BD218
void PartyWatchedByteField::OnLocalChanging()
{
    if (watcher)
        PartyNetParty_OnFieldChange(watchedField, true, true);
}

// 0x824BD1D8
void PartyWatchedByteField::OnLocalChanged()
{
    if (watcher)
        PartyNetParty_OnFieldChange(watchedField, true, false);
}

// 0x824B72D8
// 0x824B7398, the deleting destructor
PartyAutoJoinFields::~PartyAutoJoinFields() = default;

// 0x823629C8
void PartyAutoJoinFields::InstallFields()
{
    auto* const descs = static_cast<PartyAutoJoinDescs*>(this->descs);
    InstallField(this, &autoJoinVars, &descs->autoJoinVars);
}

// 0x824B73F0
PartyGlobalFields::PartyGlobalFields(MultiplayerObject* object) : PartyAutoJoinFields(object) {}

// 0x824B78E0
// 0x824B7888, the deleting destructor
PartyGlobalFields::~PartyGlobalFields() = default;

// 0x824C1C00. The scalars start at their descriptions' defaults.
void PartyGlobalFields::InstallFields()
{
    PartyAutoJoinFields::InstallFields();
    auto* const descs = static_cast<PartyGlobalDescs*>(this->descs);
    InstallField(this, &sessionVars, &descs->sessionVars);
    InstallField(this, &matchType, &descs->matchType);
    NetFieldValue_Assign(&matchType.current, &descs->matchType.defaultValue);
    InstallField(this, &privateMatchType, &descs->privateMatchType);
    NetFieldValue_Assign(&privateMatchType.current, &descs->privateMatchType.defaultValue);
    InstallField(this, &gameType, &descs->gameType);
    InstallField(this, &currentSeries, &descs->currentSeries);
    NetFieldValue_Assign(&currentSeries.current, &descs->currentSeries.defaultValue);
    InstallField(this, &seriesIndex, &descs->seriesIndex);
    NetFieldValue_Assign(&seriesIndex.current, &descs->seriesIndex.defaultValue);
    InstallField(this, &isSeriesRunning, &descs->isSeriesRunning);
    NetFieldValue_Assign(&isSeriesRunning.current, &descs->isSeriesRunning.defaultValue);
    InstallField(this, &buckets, &descs->buckets);
    NetFieldValue_Assign(&buckets.current, &descs->buckets.defaultValue);
    InstallField(this, &teamMode, &descs->teamMode);
    NetFieldValue_Assign(&teamMode.current, &descs->teamMode.defaultValue);
    InstallField(this, &vehicleMode, &descs->vehicleMode);
    NetFieldValue_Assign(&vehicleMode.current, &descs->vehicleMode.defaultValue);
    InstallField(this, &componentOptions, &descs->componentOptions);
    NetFieldValue_Assign(&componentOptions.current, &descs->componentOptions.defaultValue);
    InstallField(this, &isPartyLocked, &descs->isPartyLocked);
    NetFieldValue_Assign(&isPartyLocked.current, &descs->isPartyLocked.defaultValue);
    InstallField(this, &autoMatchState, &descs->autoMatchState);
    InstallField(this, &lastGameStartTime, &descs->lastGameStartTime);
    NetFieldValue_Assign(&lastGameStartTime.current, &descs->lastGameStartTime.defaultValue);
}

// 0x824C0400
NetFieldBlock* PartyGlobalFields_Create(MultiplayerObject* object)
{
    return new PartyGlobalFields(object);
}

// 0x824B9270
// 0x824B9318, the deleting destructor
StatsPlayerFields::~StatsPlayerFields() = default;

// 0x82357E78
void StatsPlayerFields::InstallFields()
{
    PlayerNetFields::InstallFields();
    auto* const descs = static_cast<StatsPlayerDescs*>(this->descs);
    InstallField(this, &trueSkill, &descs->trueSkill);
}

// 0x824B9470
PartyPlayerFieldBlock::PartyPlayerFieldBlock(MultiplayerObject* object) : StatsPlayerFields(object) {}

// 0x824B9528
// 0x824B95D0, the deleting destructor
PartyPlayerFieldBlock::~PartyPlayerFieldBlock() = default;

// 0x82358690
void PartyPlayerFieldBlock::InstallFields()
{
    StatsPlayerFields::InstallFields();
    auto* const descs = static_cast<PartyPlayerDescs*>(this->descs);
    InstallField(this, &isBlueprintLocked, &descs->isBlueprintLocked);
    NetFieldValue_Assign(&isBlueprintLocked.current, &descs->isBlueprintLocked.defaultValue);
}

// 0x824C04A0
NetFieldBlock* PartyPlayerFieldBlock_Create(MultiplayerObject* object)
{
    return new PartyPlayerFieldBlock(object);
}

PartySessionObject::PartySessionObject(MultiplayerSession* party) : PartyGlobalObject(party)
{
    this->party->globalObject = this;
    PartySessionVarsField* const field = &Fields()->autoJoinVars;
    field->watcher = this->party->GetMover();
    this->party->GetMover()->moveField = field;
}

PartySessionObject::PartySessionObject(const RemoteObjectParams* params) : PartyGlobalObject(params)
{
    party->globalObject = this;
    PartySessionVarsField* const field = &Fields()->autoJoinVars;
    field->watcher = party->GetMover();
    party->GetMover()->moveField = field;
}

// 0x82362A10
PartySessionObject::~PartySessionObject()
{
    party->GetMover()->moveField = nullptr;
}

// 0x824C2368
void PartySessionObject::Destroy(int32_t flags)
{
    this->~PartySessionObject();
    if (flags & 1)
        Mem_Free(this);
}

// 0x826B9BC8
uint16_t PartySessionObject::GetClassId()
{
    return 0;
}

PartyWatchedSessionObject::PartyWatchedSessionObject(MultiplayerSession* party) : PartySessionObject(party)
{
    Fields()->currentSeries.watcher = &g_partySessionWatcher;
    Fields()->isSeriesRunning.watcher = &g_partySessionWatcher;
    Fields()->componentOptions.watcher = &g_partySessionWatcher;
}

// 0x824C2290
PartyWatchedSessionObject::PartyWatchedSessionObject(const RemoteObjectParams* params) : PartySessionObject(params)
{
    PartyGlobalFields* const fields = Fields();
    fields->currentSeries.watcher = &g_partySessionWatcher;
    fields->isSeriesRunning.watcher = &g_partySessionWatcher;
    fields->componentOptions.watcher = &g_partySessionWatcher;
    PartyNetParty_OnFieldChange(&fields->currentSeries, false, false);
    PartyNetParty_OnFieldChange(&fields->isSeriesRunning, false, false);
    PartyNetParty_OnFieldChange(&fields->componentOptions, false, false);
}

// 0x824C2038. A local machine starts matchmaking once the auto state is set; a client in it is told and leaves it.
void PartyWatchedSessionObject::OnOwnerChanged(NetMachine*)
{
    if (NetObj_IsLocal(this))
    {
        uint8_t bytes[1];
        Fields()->autoMatchState.CopyLocalBytes(bytes);
        BitStream stream{0, 0, bytes, 1, bytes, 1};
        if (static_cast<uint8_t>(BitStream_ReadBits(&stream, 4)))
            MultiplayerPrompts_FailMM(UIManager_Get()->matchmaking, kMessageAutoMatch);
    }
    else if (g_partyParty->state == kConnected)
    {
        NetField* const state = UIManager_Get()->matchmaking->manager->party->localMachine->fields->stateOrInfo();
        if (static_cast<uint8_t>(state->GetLocalValue()))
        {
            UI_ShowMessageId(UIManager_Get(), kMessageAutoMatch);
            NetField_SetByteInRange(UIManager_Get()->matchmaking->manager->party->localMachine->fields->stateOrInfo(), 3);
        }
    }
    if (MultiPlayerMenu_c* const menu = UIManager_Get()->menu)
        menu->needsRebuild = NetObj_IsLocal(this) ? 1 : 0;
}

// 0x824C0450
void PartyWatchedSessionObject_Create(RemoteObjectParams* params)
{
    if (void* const block = Mem_Alloc(sizeof(PartyWatchedSessionObject)))
        new (block) PartyWatchedSessionObject(params);
}

// 0x824C2180
void PartyNetParty_OnFieldChange(NetField* field, bool local, bool before)
{
    MultiplayerSession* const party = g_partyParty;
    PartyGlobalFields* const fields = PartyFields(party);
    if (field == &fields->currentSeries || field == &fields->isSeriesRunning)
    {
        MultiplayerInfo* const info = Multiplayer_GetInfo();
        if (!before)
            MultiplayerInfo_OnSeriesFieldChange(info, field, local);
        return;
    }
    if (field != &fields->componentOptions || local || before)
        return;
    MultiPlayerMenu_c* const menu = UIManager_Get()->menu;
    if (!menu)
        return;
    const auto* const options =
        reinterpret_cast<const ComponentOptionsVDT*>(Caff_Pointer(static_cast<uint32_t>(PartyFields(party)->componentOptions.GetLocalValue())));
    if (options)
        MultiPlayerMenu_NotifyOptionChanges(menu->componentMenu, options);
}

// 0x824E4690
void MultiplayerInfo_OnSeriesFieldChange(MultiplayerInfo* info, NetField* field, bool local)
{
    PartyGlobalFields* const fields = PartyFields(info->party);
    if (field != &fields->currentSeries)
    {
        if (field == &fields->isSeriesRunning && !PartyFields(info->party)->isSeriesRunning.GetLocalValue())
            MultiplayerSeries_End(info);
        return;
    }

    const auto* const rules =
        reinterpret_cast<const GameLiveSeriesVDT*>(Caff_Pointer(static_cast<uint32_t>(fields->currentSeries.GetLocalValue())));
    const bool changed = !rules || rules->isSeries != info->isSeries || info->seriesType != rules->seriesType ||
                         !SameIds(info->seriesChallenges, rules->challenges) || info->includesDlc != rules->includesDlc;
    if (!changed)
    {
        MultiplayerInfo_CountSeriesGames(info);
        return;
    }
    if (info->isSeries && info->isSeriesRunning)
    {
        MultiplayerSeries_End(info);
        return;
    }
    if (!rules)
        return;

    const bool wasCustom = info->isSeries && info->seriesType == kCustomSeries;
    info->isSeries = rules->isSeries;
    info->seriesType = rules->seriesType;
    info->seriesChallenges = rules->challenges;
    info->includesDlc = rules->includesDlc;
    MultiplayerInfo_CountSeriesGames(info);
    if (info->seriesType == kCustomSeries && !IsHost(info->party) && wasCustom && !UIManager_Get()->isCoop)
        UI_ShowMessageId(UIManager_Get(), kMessageSeriesChanged);

    if (!info->isSeries || local || !info->menu)
        return;
    MultiPlayerMenu_PrivateCustomSeriesMenu_c* const series = info->menu->customSeriesMenu;
    series->challenges = info->seriesChallenges;
    series->Refill();
    MultiPlayerMenu_MainMenu_c* const list = info->menu->mainMenu;
    for (int32_t i = 0; i < list->itemCount; ++i)
    {
        if (g_mainMenuItemKinds[i] != kGameCountItem)
            continue;
        const char16_t* const text = list->menu->customSeriesMenu->GetChoiceText();
        ListItem_SetText(list->Item(i), 1, text);
    }
}

// 0x824E4990. The Xbox reads through a null category while its hasChallenges is clear; this reads the category itself.
void MultiplayerInfo_CountSeriesGames(MultiplayerInfo* info)
{
    uint32_t games = 0;
    switch (info->seriesType)
    {
    case 0:
        games = info->includesDlc ? g_liveChallengeCount : static_cast<uint32_t>(g_liveChallengesWithoutDlc.size());
        break;
    case 1:
    case 2:
    {
        const LiveChallengeCategory& category = g_liveChallengeCategories[info->seriesType == 1 ? kRaceCategory : kTaskCategory];
        games = static_cast<uint32_t>(info->includesDlc ? category.challenges.size() : category.challengesWithoutDlc.size());
        break;
    }
    case kCustomSeries:
        games = static_cast<uint32_t>(info->seriesChallenges.size());
        break;
    default:
        break;
    }
    info->seriesGames = static_cast<int32_t>(games);
}

// 0x82571C60
void MultiPlayerMenu_NotifyOptionChanges(MultiPlayerMenu_ComponentOptionsMenu_c* list, const ComponentOptionsVDT* options)
{
    for (uint32_t i = 0; i < kComponentKinds; ++i)
    {
        const uint32_t value = options->options[i];
        if (!IsHost(g_partyParty) && list->lastOptions[i] != value && !UIManager_Get()->isCoop)
        {
            const std::u16string kind = MultiPlayerMenu_GetLocStringByIndex(i);
            char16_t text[256] = {};
            LocTextReader_Get(&g_multiplayerText, kComponentOptions[i].textKeys[value], text, 256, 1);
            UI_ShowMessage(UIManager_Get(), kMessageOptionChanged, kind, std::u16string(text));
        }
        list->lastOptions[i] = value;
    }
}

// 0x824B6BB8
std::u16string MultiPlayerMenu_GetLocStringByIndex(uint32_t index)
{
    char16_t text[256] = {};
    LocTextReader_Get(&g_multiplayerText, kComponentNames[index], text, 256, 1);
    return text;
}

// 0x823585C0
PartyPlayerObject::~PartyPlayerObject()
{
    UIManager_QueuePlayerNotice(UIManager_Get(), true, this);
}

// 0x82358568
void PartyPlayerObject::Destroy(int32_t flags)
{
    this->~PartyPlayerObject();
    if (flags & 1)
        Mem_Free(this);
}

// 0x826B9BC8
bool PartyPlayerObject::TryFinishSetup()
{
    return false;
}

// 0x82358738
bool PartyPlayerObject::CarriesVoice()
{
    return !UIManager_Get()->wasPlayingAway;
}

// 0x82358620
void PartyPlayerObject::Update()
{
    PlayerNetObject_SyncTrueSkill(this);
}

// 0x824C04F0
void PartyPlayerObject_Create(RemoteObjectParams* params)
{
    void* const block = Mem_Alloc(sizeof(PartyPlayerObject));
    if (!block)
        return;
    auto* const player = new (block) PartyPlayerObject(params);
    UIManager_QueuePlayerNotice(UIManager_Get(), false, player);
}

// 0x82357D20
void PlayerNetObject_SyncTrueSkill(PlayerNetObject* player)
{
    Profile* const profile = player->profile;
    NetField* const field = &static_cast<StatsPlayerFields*>(player->fields)->trueSkill;
    if (NetObj_IsLocal(player))
    {
        TrueSkillField_Write(field, profile->skillGames[0], profile->skillMu[0], profile->skillSigma[0]);
        return;
    }
    bool has = false;
    uint32_t games = 0;
    float mu = 0.0f;
    float sigma = 0.0f;
    TrueSkillField_Read(field, &has, &games, &mu, &sigma);
    if (has)
    {
        profile->skillMu[0] = mu;
        profile->skillSigma[0] = sigma;
        profile->skillGames[0] = games;
    }
}

// 0x82357AD0
void TrueSkillField_Write(NetField* field, uint32_t games, float mu, float sigma)
{
    const float positiveMu = mu >= 0.0f ? mu : 0.0f;
    const float positiveSigma = sigma >= 0.0f ? sigma : 0.0f;
    const float heldMu = positiveMu - 6.0f >= 0.0f ? 6.0f : positiveMu;
    const float heldSigma = positiveSigma - 1.0f >= 0.0f ? 1.0f : positiveSigma;
    const uint32_t values[4] = {1, games, static_cast<uint32_t>(static_cast<int64_t>(heldMu * kSkillScale)),
                                static_cast<uint32_t>(static_cast<int64_t>(heldSigma * kSkillScale))};
    uint8_t bytes[5] = {};
    BitStream stream{0, 0, bytes, 5, bytes, 5};
    for (int32_t i = 0; i < 4; ++i)
        BitStream_WriteBits(&stream, values[i], kSkillWidths[i]);
    NetField_SetBytes5(field, bytes);
}

// 0x824CBE28
void UIManager_QueuePlayerNotice(UIManager* ui, bool left, MultiplayerObject* player)
{
    PartyNotice notice;
    notice.name = NetPlayer_GetName(player);
    notice.isInGame = ui->slaveParty->partyId == player->party->partyId;
    notice.isLocal = NetObj_IsLocal(player);
    notice.addTime = SystemClock_GetInstance()->GetMilliseconds();
    notice.hasLeft = left;
    notice.colour = 255;
    notice.isDone = 0;
    if (!(g_isOnline && ui->isInLobby) && notice.isInGame && player->playerValue != 8)
    {
        uint32_t colour;
        notice.colour = *NetPlayer_GetColour(&colour, player);
    }
    if (!UIManager_CanDropPartyNotice(ui, &notice))
        ui->partyNotices.push_back(notice);
}

PartyNetParty::PartyNetParty(int32_t id, const std::string& name) : MultiplayerSession(id, name)
{
    mover = nullptr;
    matchProbes = nullptr;
}

// 0x824B4A80
PartyNetParty::~PartyNetParty() = default;

// 0x824BBA68
void PartyNetParty::Initialise()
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
}

// 0x824BC4D8
MultiplayerObject* PartyNetParty::CreatePlayer(Profile* player, bool usesPrivateSlot)
{
    void* const block = Mem_Alloc(sizeof(PartyPlayerObject));
    if (!block)
        return nullptr;
    auto* const object = new (block) PartyPlayerObject(this, player, usesPrivateSlot);
    UIManager_QueuePlayerNotice(UIManager_Get(), false, object);
    return object;
}

// 0x824BC080. A migration that ended with this machine hosting a connected party opens its session as the UI
// allows; one that failed ends the series.
void PartyNetParty::OnMigrationEnd(bool done)
{
    UIManager* const ui = UIManager_Get();
    if (done && ui->isMenuOpen && ui->party->state == kConnected && IsHost(ui->party))
        UIManager_ApplySessionVariableFlags(ui);
    MultiplayerInfo* const info = Multiplayer_GetInfo();
    if (!done)
        MultiplayerSeries_End(info);
}

// 0x826B9BD0
bool PartyNetParty::AllowsHostMigration()
{
    return true;
}

// 0x8235BE50
void PartyNetParty::OnPhaseChange(int32_t from, int32_t to)
{
    UIManager_OnPartyStateChange(UIManager_Get(), from, to);
}

// 0x8235BA98
int32_t PartyNetParty::GetJoinResponse(int32_t players, int32_t, int32_t totalPlayers, int32_t held, uint8_t force, uint8_t,
                           uint8_t variableFlags)
{
    return UIManager_GetJoinResponse(UIManager_Get(), players, totalPlayers, held, force != 0, variableFlags);
}

// 0x824B4908
PartyMover* PartyNetParty::GetMover()
{
    return mover;
}

// 0x824B4910
PartyMatchProbes* PartyNetParty::GetMatchProbes()
{
    return matchProbes;
}

// 0x8235BE98
int32_t PartyNetParty::GetFollowAnswer()
{
    UIManager* const ui = UIManager_Get()->matchmaking->manager;
    MultiplayerSession* const party = ui->party;
    if (party->state != kConnected || IsHost(party))
        return 1;
    const auto state = static_cast<uint8_t>(party->localMachine->fields->stateOrInfo()->GetLocalValue());
    if (!state)
        return 2;
    if (state == 1 || state >= 3)
        return 1;
    if (!(g_isOnline && ui->isInLobby))
        return 2;
    if (MultiplayerPrompts_IsTopMenuHidden())
        return 2;
    return Garage_FindIncludedLocalPlayer(nullptr, nullptr) ? 2 : 0;
}

// 0x8235A278
std::string SessionBitsDesc::FormatValue(int32_t, const NetFieldValue*)
{
    return "";
}

// 0x824B4AD8
PartyMachineDescs::PartyMachineDescs() = default;

// 0x824B4B98
PartyMachineDescs::~PartyMachineDescs() = default;

// 0x82362CE8
void PartyMachineDescs::AddFields()
{
    MachineNetFieldDescs::AddFields();
    NetDef_AddToBlock(&carparkSession, this, "Car park session");
    SetValueByte(&autoMatchState.defaultValue, 0);
    autoMatchState.minByte = 0;
    autoMatchState.maxByte = 3;
    autoMatchState.minWord = NetDefBitCount(3);
    NetDef_AddToBlock(&autoMatchState, this, "Auto MM State");
    NetDef_AddToBlock(&smallPartyInfo, this, "Small Party Info");
    SetValueByte(&isInCarpark.defaultValue, 0);
    NetDef_AddToBlock(&isInCarpark, this, "Is in carpark");
}

// 0x824B3EB8
PartyMachineFields::PartyMachineFields(MultiplayerSession* party) : NetMachineFields(party)
{
    sessionField = &carparkSession;
    stateOrInfoField = &autoMatchState;
    seedOrTimeField = &smallPartyInfo;
    isInCarparkField = &inCarpark;
}

// 0x824B3FC0
PartyMachineFields::~PartyMachineFields() = default;

// 0x82362E08. The byte fields start at their descriptions' defaults.
void PartyMachineFields::InstallFields()
{
    auto* const descs = static_cast<PartyMachineDescs*>(this->descs);
    NetMachineFields::InstallFields();
    InstallField(this, &carparkSession, &descs->carparkSession);
    InstallField(this, &autoMatchState, &descs->autoMatchState);
    NetFieldValue_Assign(&autoMatchState.current, &descs->autoMatchState.defaultValue);
    InstallField(this, &smallPartyInfo, &descs->smallPartyInfo);
    InstallField(this, &inCarpark, &descs->isInCarpark);
    NetFieldValue_Assign(&inCarpark.current, &descs->isInCarpark.defaultValue);
}

// 0x82362F58
void PartyMachineFields::InitOwnerSides(NetMachine* host)
{
    NetMachineFields::InitOwnerSides(host);
    NetField_InitPeersSide(&carparkSession, machine->IsLocalMachine(), machine);
    NetField_InitPeersSide(&autoMatchState, machine->IsLocalMachine(), machine);
    NetField_InitPeersSide(&smallPartyInfo, machine->IsLocalMachine(), machine);
    NetField_InitPeersSide(&inCarpark, machine->IsLocalMachine(), machine);
}

// 0x824B4918
void PartyNetParty::MakeMachineFieldDescs()
{
    machineFieldDescs = new PartyMachineDescs();
}

// 0x824B4968
void PartyNetParty::MakeMachineFields(NetMachine* machine)
{
    machine->fields = new PartyMachineFields(machine->party);
}

// 0x824B49B8
void PartyNetParty::MakeGlobalObject()
{
    if (void* const block = Mem_Alloc(sizeof(PartyWatchedSessionObject)))
        new (block) PartyWatchedSessionObject(this);
}

// 0x824BADB8
void PartyNetParty::AddNetObjectClasses()
{
    MultiplayerSession_AddNetObjectClass("Global", kGlobalClass, 1, PartyGlobalFields_Create,
                                PartyWatchedSessionObject_Create, nullptr, new PartyGlobalDescs(), this, false);
    MultiplayerSession_AddNetObjectClass("Player", kPlayerClass, 4, PartyPlayerFieldBlock_Create,
                                PartyPlayerObject_Create, nullptr, new PartyPlayerDescs(), this, false);
}

// The next five aren't in the Xbox vtable; a call through them would run whatever follows it.
void PartyNetParty::MakeLobby()
{
    std::abort();
}

void PartyNetParty::SendToHost(PartyMessage*)
{
    std::abort();
}

void PartyNetParty::SendToObjectOwner(PartyMessage*, Object*)
{
    std::abort();
}

bool PartyNetParty::HasNoPlayerInGarage()
{
    std::abort();
}

void PartyNetParty::OnPlayersForceLeave()
{
    std::abort();
}

// 0x824C98D8
void UIManager_OnPartyStateChange(UIManager* ui, int32_t from, int32_t to)
{
    if (to == 2)
    {
        // A client got in: it hears why, its old sessions go, and a running auto match state is set to 3.
        ui->partyJoinTime = SystemClock_GetInstance()->GetMilliseconds();
        MultiplayerSession* const party = ui->party;
        if (!IsHost(party))
        {
            int32_t message;
            if (ui->slaveParty->state == kConnected && !(g_isOnline && ui->isInLobby))
                message = kMessageJoinedSlave;
            else
                message = PartyFields(party)->isSeriesRunning.GetLocalValue() == 1 ? kMessageJoinedSeries : kMessageJoined;
            UI_ShowMessageId(ui, message);
            MatchSearchRefs_Clear(&ui->party->searches);
            if (ui->matchmaking->manager->party->state == kConnected && MultiplayerPrompts_GetHostMachineMMState(ui->matchmaking))
                NetField_SetByteInRange(ui->matchmaking->manager->party->localMachine->fields->stateOrInfo(), 3);
        }
    }
    else if (to == 3)
    {
        // The party left: the reason picks the message, and a session that couldn't be made gets a box.
        MultiplayerSession* const party = ui->party;
        const int32_t reason = party->leaveReason;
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

        if (reason == 1)
        {
            Profile* const owner = g_session.hasFirstPlayer ? g_session.players[0] : nullptr;
            const char16_t* const text = MultiPlayerMenu_c_GetMenuText(
                ui->menu, party->mode == kLive ? u"couldntcreatesessionlive" : u"couldntcreatesessionoffline", 1);
            if (owner && text)
                MessageBox_ShowOneButton(owner, FirstWorld(), text, "couldntcreatesessionok",
                                         UIManager_OnCreateSessionFailedOk, nullptr);
            else
                UIManager_Get()->leavesMultiplayer = 1;
            ui->wasBooted = 1;
            ui->createFailed = 1;
            ui->wasLive = ui->party->mode == kLive;
        }
        else if (kind == 6)
        {
            if (reason == 39)
            {
                std::array<uint8_t, 8> id;
                std::memcpy(id.data(), &party->session->sessionInfo.sessionId, id.size());
                ui->kickedSessions.insert(id);
                UI_ShowMessageId(ui, kMessageKicked);
            }
        }
        else if (kind == 3)
        {
            UI_ShowMessageId(ui, reason == 16 && party->joinRefusal == 10 ? kMessageLeftFull : kMessageLeftKicked);
        }
        else if (kind != 5)
        {
            UI_ShowMessageId(ui, kMessageLeft);
        }
    }

    if (from != 2)
        return;
    // Leaving a connected party ends the series, and the "Slave" party leaves with it unless its lobby is going.
    MultiplayerSeries_End(Multiplayer_GetInfo());
    if (!ui->slaveParty->state || (g_isOnline && ui->isInLobby))
        return;
    const int32_t lobby = g_lobby ? LobbyNetObject_GetLoadState(g_lobby) : 0;
    if (!lobby)
        MultiplayerSession_RequestLeave(ui->slaveParty, 45);
}

// 0x824CB090
int32_t UIManager_GetJoinResponse(UIManager* ui, int32_t players, int32_t totalPlayers, int32_t held, bool force,
                                 uint8_t variableFlags)
{
    const uint32_t room = ui->isCoop ? 2 : 8;
    const bool fits = ui->isMenuOpen && static_cast<uint32_t>(players + totalPlayers + held) <= room;
    if (fits)
    {
        MultiplayerSession* const party = ui->party;
        if (force || !(party->state == kConnected && static_cast<uint8_t>(PartyFields(party)->isPartyLocked.GetLocalValue())))
            return ((variableFlags >> 1) & 1) == (Session_HasContentRestrictedPlayer() ? 1 : 0) ? 0 : 10;
    }
    return 7;
}

// 0x824CB2B0
void UIManager_ApplySessionVariableFlags(UIManager* ui)
{
    const uint8_t flags = UIManager_GetSessionVariableFlags(ui);
    ui->party->session->variableFlags = flags;
    MultiplayerSession* const party = ui->party;
    if (party->state >= 1 && party->state <= kConnected && IsHost(party))
        party->session->SetOpen(!(flags & 1));
}

// 0x824CAD28
bool UIManager_OnCreateSessionFailedOk(void*, Profile*)
{
    UIManager_Get()->leavesMultiplayer = 1;
    return true;
}

PartyPartyMover::PartyPartyMover(MultiplayerSession* party, MultiplayerSession* slave)
{
    state = 0;
    step = 0;
    stepTime = 0.0f;
    leader = party;
    follower = slave;
    joinUser = -1;
    isMoveWanted = 0;
    hasAnswer = 0;
    mayMove = 0;
    wasToldToGo = 0;
    joinTime = 0;
    moveField = nullptr;
}

// 0x8235BF98
void PartyPartyMover::PrepareToJoin(bool rankedMatch, bool socialMatch, bool* usesPresence, bool* usesStats, bool* usesMatchmaking, bool* usesArbitration, bool* disablesInvites,
                        bool* disablesPresenceJoin, bool* disablesJoinInProgress)
{
    UIManager_PrepareForPartyMove(UIManager_Get(), rankedMatch, socialMatch, usesPresence, usesStats, usesMatchmaking, usesArbitration, disablesInvites, disablesPresenceJoin, disablesJoinInProgress);
}

// 0x8235C000. A machine that hasn't answered may be left behind once the wait expired, except in a running series.
bool PartyPartyMover::CanLeaveBehind(const std::vector<NetMachine*>* missing, bool expired)
{
    for (NetMachine* const machine : *missing)
    {
        const auto state = static_cast<uint8_t>(machine->fields->stateOrInfo()->GetLocalValue());
        bool leave;
        if (state)
        {
            leave = state == 1 || state >= 3;
        }
        else
        {
            const MultiplayerInfo* const info = Multiplayer_GetInfo();
            leave = expired && !(info->isSeries && info->isSeriesRunning);
        }
        if (!leave)
            return false;
    }
    return true;
}

// 0x824C93B8. A shown menu stack on the first free world slot is closed first.
void UIManager_PrepareForPartyMove(UIManager* ui, bool rankedMatch, bool socialMatch, bool* usesPresence, bool* usesStats, bool* usesMatchmaking,
                              bool* usesArbitration, bool* disablesInvites, bool* disablesPresenceJoin, bool* disablesJoinInProgress)
{
    Carpark_RemovePlayersAndVehicles();
    if (ui->isInLobby == 1)
    {
        ui->isInLobby = 0;
        for (Profile*& player : g_session.releasedPlayers)
            player = nullptr;
        g_session.retiredPlayerIndices.clear();
    }
    MultiplayerSceneStack* const menus = &FirstWorld()->level->menuStack;
    if (menus->sceneCount)
        MultiplayerSceneStack_ShowTop(menus);
    *usesPresence = false;
    *usesMatchmaking = true;
    *usesStats = true;
    *disablesJoinInProgress = !ui->isCoop && (rankedMatch || socialMatch);
    *usesArbitration = rankedMatch;
    *disablesInvites = false;
    *disablesPresenceJoin = false;
}

// 0x8235BD10. The Xbox names the "Slave" party by its static, which g_slaveParty points at by now.
void PartyNetParty_CreateMoverAndProbes(MultiplayerSession* party)
{
    void* const block = Mem_Alloc(sizeof(PartyPartyMover));
    party->mover = block ? new (block) PartyPartyMover(party, g_slaveParty) : nullptr;
    void* const probes = Mem_Alloc(sizeof(PartyMatchProbes));
    party->matchProbes = probes ? new (probes) PartyMatchProbes(party, g_slaveParty) : nullptr;
}
