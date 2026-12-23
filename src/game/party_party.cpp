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

// Per component kind and option: the bits UsesStr_mpmenus_ComponentOptionsSummary_helper_824CB1C0 gathers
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
    return reinterpret_cast<const ComponentOptionsVDT*>(Caff_Pointer(static_cast<uint32_t>(PartyFields(party)->componentOptions.vf14())));
}

// StdVector16_NotEqual (0x824E5E18) compares the ids only.
bool SameIds(const std::vector<MultiPlayerMenu_SpecificChallengeMenu_c_24>& a,
             const std::vector<MultiPlayerMenu_SpecificChallengeMenu_c_24>& b)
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

// Inlined in vf0: adds a value to the named Live context.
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
const AssetId* MultiPlayerMenu_GameInfo_ComponentOptionsList_c_vf10_helper(uint32_t kind)
{
    static AssetId* const kIcons[kComponentKinds] = {g_weaponOptionIcons, g_propulsionOptionIcons, g_gadgetOptionIcons, g_wheelOptionIcons,
                                                     g_wingOptionIcons};
    const ComponentOptionsVDT* const options = PartyOptions(g_partyParty);
    if (!options || kind >= kComponentKinds)
        return nullptr;
    return &kIcons[kind][options->options[kind]];
}

// 0x824CB1C0
uint32_t UsesStr_mpmenus_ComponentOptionsSummary_helper_824CB1C0(const UIManager* manager)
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
void PartyAutoJoinDescs::vf1()
{
    Group8267B128(&autoJoinVars, this, "Auto party join system vars");
}

// 0x824BAED0
PartyGlobalDescs::PartyGlobalDescs() = default;

// 0x824BB040, the deleting destructor
PartyGlobalDescs::~PartyGlobalDescs() = default;

// 0x824C1810
void PartyGlobalDescs::vf1()
{
    PartyAutoJoinDescs::vf1();
    Group8267B128(&sessionVars, this, "Party session vars");
    matchType.minByte = 0;
    matchType.maxByte = 4;
    SetValueByte(&matchType.defaultValue, 1);
    matchType.minWord = NetDefBitCount(4);
    Group8267B128(&matchType, this, "Match Type");
    SetValueByte(&privateMatchType.defaultValue, 0);
    privateMatchType.minByte = 0;
    privateMatchType.maxByte = 3;
    privateMatchType.minWord = NetDefBitCount(3);
    Group8267B128(&privateMatchType, this, "Private Match Type");
    Group8267B128(&gameType, this, "Game Type");
    Group8267B128(&currentSeries, this, "Current Series");
    SetValueByte(&seriesIndex.defaultValue, 0);
    seriesIndex.minByte = 0;
    seriesIndex.maxByte = 63;
    seriesIndex.minWord = NetDefBitCount(63);
    Group8267B128(&seriesIndex, this, "Current Series Index");
    SetValueByte(&isSeriesRunning.defaultValue, 0);
    Group8267B128(&isSeriesRunning, this, "Series is running");
    SetValueByte(&buckets.defaultValue, 0);
    buckets.minByte = 0;
    buckets.maxByte = 8;
    buckets.minWord = NetDefBitCount(8);
    Group8267B128(&buckets, this, "Buckets");
    SetValueByte(&teamMode.defaultValue, 0);
    teamMode.minByte = 0;
    teamMode.maxByte = 2;
    teamMode.minWord = NetDefBitCount(2);
    Group8267B128(&teamMode, this, "Team or solo UI Mode");
    SetValueByte(&vehicleMode.defaultValue, 0);
    vehicleMode.minByte = 0;
    vehicleMode.maxByte = 2;
    vehicleMode.minWord = NetDefBitCount(2);
    Group8267B128(&vehicleMode, this, "Vehicle UI Mode");
    Group8267B128(&componentOptions, this, "Component options UI");
    SetValueByte(&isPartyLocked.defaultValue, 0);
    Group8267B128(&isPartyLocked, this, "Party is locked");
    Group8267B128(&autoMatchState, this, "Party Auto MM State");
    lastGameStartTime.defaultValue.contents = 0;
    lastGameStartTime.minByte = 0;
    lastGameStartTime.minWord = 0;
    lastGameStartTime.maxWord = 0x3FFFFFFF;
    lastGameStartTime.bitCount = NetDefBitCount(0x3FFFFFFF);
    Group8267B128(&lastGameStartTime, this, "Last Game Start Time");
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
void StatsPlayerDescs::vf1()
{
    PlayerNetFieldDescs::vf1();
    Group8267B128(&trueSkill, this, "TrueSkill");
}

// 0x824B9420
// 0x824B9578, the deleting destructor
PartyPlayerDescs::~PartyPlayerDescs() = default;

// 0x82358628
void PartyPlayerDescs::vf1()
{
    StatsPlayerDescs::vf1();
    SetValueByte(&isBlueprintLocked.defaultValue, 1);
    Group8267B128(&isBlueprintLocked, this, "Blue print is locked");
}

// 0x824BFA78
// 0x824C0FC8, from the 0x38 sub-object
PartySessionVarsField::~PartySessionVarsField() = default;

// 0x824BCA40
void PartySessionVarsField::vf1()
{
    if (watcher)
        PartySessionVarsField_shared(static_cast<PartyMover*>(watcher), watchedField, true);
}

// 0x824BCA20
void PartySessionVarsField::vf3()
{
    if (watcher)
        PartySessionVarsField_shared(static_cast<PartyMover*>(watcher), watchedField, false);
}

// 0x8269A848
void PartySessionVarsField_shared(PartyMover* block, NetField* field, bool before)
{
    if (before || field != block->moveField)
        return;
    const bool wanted = NetField64_ReadField(field, 3) && !NetField64_ReadField(field, 4);
    block->isMoveWanted = wanted ? 1 : 0;
}

// 0x824BFDB0
// 0x824C0FC0, from the 0x38 sub-object
PartyWatchedWordField::~PartyWatchedWordField() = default;

// 0x824BD1F8
void PartyWatchedWordField::vf1()
{
    if (watcher)
        PartyNetParty_util_824C2180(watchedField, false, true);
}

// 0x824BD1B8
void PartyWatchedWordField::vf3()
{
    if (watcher)
        PartyNetParty_util_824C2180(watchedField, false, false);
}

// 0x824BD218
void PartyWatchedWordField::vf9()
{
    if (watcher)
        PartyNetParty_util_824C2180(watchedField, true, true);
}

// 0x824BD1D8
void PartyWatchedWordField::vf11()
{
    if (watcher)
        PartyNetParty_util_824C2180(watchedField, true, false);
}

// 0x8235EC18
// 0x8235FBF8, from the 0x38 sub-object
PartyWatchedByteField::~PartyWatchedByteField() = default;

// 0x824BD1F8
void PartyWatchedByteField::vf1()
{
    if (watcher)
        PartyNetParty_util_824C2180(watchedField, false, true);
}

// 0x824BD1B8
void PartyWatchedByteField::vf3()
{
    if (watcher)
        PartyNetParty_util_824C2180(watchedField, false, false);
}

// 0x824BD218
void PartyWatchedByteField::vf9()
{
    if (watcher)
        PartyNetParty_util_824C2180(watchedField, true, true);
}

// 0x824BD1D8
void PartyWatchedByteField::vf11()
{
    if (watcher)
        PartyNetParty_util_824C2180(watchedField, true, false);
}

// 0x824B72D8
// 0x824B7398, the deleting destructor
PartyAutoJoinFields::~PartyAutoJoinFields() = default;

// 0x823629C8
void PartyAutoJoinFields::vf2()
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
void PartyGlobalFields::vf2()
{
    PartyAutoJoinFields::vf2();
    auto* const descs = static_cast<PartyGlobalDescs*>(this->descs);
    InstallField(this, &sessionVars, &descs->sessionVars);
    InstallField(this, &matchType, &descs->matchType);
    Common_util_8227F428(&matchType.current, &descs->matchType.defaultValue);
    InstallField(this, &privateMatchType, &descs->privateMatchType);
    Common_util_8227F428(&privateMatchType.current, &descs->privateMatchType.defaultValue);
    InstallField(this, &gameType, &descs->gameType);
    InstallField(this, &currentSeries, &descs->currentSeries);
    Common_util_8227F428(&currentSeries.current, &descs->currentSeries.defaultValue);
    InstallField(this, &seriesIndex, &descs->seriesIndex);
    Common_util_8227F428(&seriesIndex.current, &descs->seriesIndex.defaultValue);
    InstallField(this, &isSeriesRunning, &descs->isSeriesRunning);
    Common_util_8227F428(&isSeriesRunning.current, &descs->isSeriesRunning.defaultValue);
    InstallField(this, &buckets, &descs->buckets);
    Common_util_8227F428(&buckets.current, &descs->buckets.defaultValue);
    InstallField(this, &teamMode, &descs->teamMode);
    Common_util_8227F428(&teamMode.current, &descs->teamMode.defaultValue);
    InstallField(this, &vehicleMode, &descs->vehicleMode);
    Common_util_8227F428(&vehicleMode.current, &descs->vehicleMode.defaultValue);
    InstallField(this, &componentOptions, &descs->componentOptions);
    Common_util_8227F428(&componentOptions.current, &descs->componentOptions.defaultValue);
    InstallField(this, &isPartyLocked, &descs->isPartyLocked);
    Common_util_8227F428(&isPartyLocked.current, &descs->isPartyLocked.defaultValue);
    InstallField(this, &autoMatchState, &descs->autoMatchState);
    InstallField(this, &lastGameStartTime, &descs->lastGameStartTime);
    Common_util_8227F428(&lastGameStartTime.current, &descs->lastGameStartTime.defaultValue);
}

// 0x824C0400
NetFieldBlock* PartyNetParty_vf20_callback(MultiplayerObject* object)
{
    return new PartyGlobalFields(object);
}

// 0x824B9270
// 0x824B9318, the deleting destructor
StatsPlayerFields::~StatsPlayerFields() = default;

// 0x82357E78
void StatsPlayerFields::vf2()
{
    PlayerNetFields::vf2();
    auto* const descs = static_cast<StatsPlayerDescs*>(this->descs);
    InstallField(this, &trueSkill, &descs->trueSkill);
}

// 0x824B9470
PartyPlayerFieldBlock::PartyPlayerFieldBlock(MultiplayerObject* object) : StatsPlayerFields(object) {}

// 0x824B9528
// 0x824B95D0, the deleting destructor
PartyPlayerFieldBlock::~PartyPlayerFieldBlock() = default;

// 0x82358690
void PartyPlayerFieldBlock::vf2()
{
    StatsPlayerFields::vf2();
    auto* const descs = static_cast<PartyPlayerDescs*>(this->descs);
    InstallField(this, &isBlueprintLocked, &descs->isBlueprintLocked);
    Common_util_8227F428(&isBlueprintLocked.current, &descs->isBlueprintLocked.defaultValue);
}

// 0x824C04A0
NetFieldBlock* PartyNetParty_vf20_callback_824C04A0(MultiplayerObject* object)
{
    return new PartyPlayerFieldBlock(object);
}

PartySessionObject::PartySessionObject(MultiplayerSession* party) : PartyGlobalObject(party)
{
    this->party->globalObject = this;
    PartySessionVarsField* const field = &Fields()->autoJoinVars;
    field->watcher = this->party->vf10();
    this->party->vf10()->moveField = field;
}

PartySessionObject::PartySessionObject(const RemoteObjectParams* params) : PartyGlobalObject(params)
{
    party->globalObject = this;
    PartySessionVarsField* const field = &Fields()->autoJoinVars;
    field->watcher = party->vf10();
    party->vf10()->moveField = field;
}

// 0x82362A10
PartySessionObject::~PartySessionObject()
{
    party->vf10()->moveField = nullptr;
}

// 0x824C2368
void PartySessionObject::vf0(int32_t flags)
{
    this->~PartySessionObject();
    if (flags & 1)
        Mem_Free(this);
}

// 0x826B9BC8
uint16_t PartySessionObject::vf14()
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
    PartyNetParty_util_824C2180(&fields->currentSeries, false, false);
    PartyNetParty_util_824C2180(&fields->isSeriesRunning, false, false);
    PartyNetParty_util_824C2180(&fields->componentOptions, false, false);
}

// 0x824C2038. A local machine starts matchmaking once the auto state is set; a client in it is told and leaves it.
void PartyWatchedSessionObject::vf9(NetMachine*)
{
    if (NetObj_IsLocal(this))
    {
        uint8_t bytes[1];
        Fields()->autoMatchState.vf15(bytes);
        BitStream stream{0, 0, bytes, 1, bytes, 1};
        if (static_cast<uint8_t>(BitStream_ReadBits(&stream, 4)))
            MultiplayerPrompts_util_824D2C80(UIManager_Get()->matchmaking, kMessageAutoMatch);
    }
    else if (g_partyParty->state == kConnected)
    {
        NetField* const state = UIManager_Get()->matchmaking->manager->party->localMachine->fields->stateOrInfo();
        if (static_cast<uint8_t>(state->vf14()))
        {
            UI_ShowMessageId(UIManager_Get(), kMessageAutoMatch);
            NetField_SetByteInRange(UIManager_Get()->matchmaking->manager->party->localMachine->fields->stateOrInfo(), 3);
        }
    }
    if (UIManager_B4* const menu = UIManager_Get()->menu)
        menu->needsRebuild = NetObj_IsLocal(this) ? 1 : 0;
}

// 0x824C0450
void PartyNetParty_vf20_callback_824C0450(RemoteObjectParams* params)
{
    if (void* const block = Mem_Alloc(sizeof(PartyWatchedSessionObject)))
        new (block) PartyWatchedSessionObject(params);
}

// 0x824C2180
void PartyNetParty_util_824C2180(NetField* field, bool local, bool before)
{
    MultiplayerSession* const party = g_partyParty;
    PartyGlobalFields* const fields = PartyFields(party);
    if (field == &fields->currentSeries || field == &fields->isSeriesRunning)
    {
        MultiplayerInfo* const info = Multiplayer_GetInfo();
        if (!before)
            PartyNetParty_util_helper(info, field, local);
        return;
    }
    if (field != &fields->componentOptions || local || before)
        return;
    UIManager_B4* const menu = UIManager_Get()->menu;
    if (!menu)
        return;
    const auto* const options =
        reinterpret_cast<const ComponentOptionsVDT*>(Caff_Pointer(static_cast<uint32_t>(PartyFields(party)->componentOptions.vf14())));
    if (options)
        PartyNetParty_util_helper_82571C60(menu->componentMenu, options);
}

// 0x824E4690
void PartyNetParty_util_helper(MultiplayerInfo* info, NetField* field, bool local)
{
    PartyGlobalFields* const fields = PartyFields(info->party);
    if (field != &fields->currentSeries)
    {
        if (field == &fields->isSeriesRunning && !PartyFields(info->party)->isSeriesRunning.vf14())
            Common_util_824E4558(info);
        return;
    }

    const auto* const rules =
        reinterpret_cast<const GameLiveSeriesVDT*>(Caff_Pointer(static_cast<uint32_t>(fields->currentSeries.vf14())));
    const bool changed = !rules || rules->isSeries != info->isSeries || info->seriesType != rules->seriesType ||
                         !SameIds(info->seriesChallenges, rules->challenges) || info->includesDlc != rules->includesDlc;
    if (!changed)
    {
        PartyNetParty_util_helper_824E4990(info);
        return;
    }
    if (info->isSeries && info->isSeriesRunning)
    {
        Common_util_824E4558(info);
        return;
    }
    if (!rules)
        return;

    const bool wasCustom = info->isSeries && info->seriesType == kCustomSeries;
    info->isSeries = rules->isSeries;
    info->seriesType = rules->seriesType;
    info->seriesChallenges = rules->challenges;
    info->includesDlc = rules->includesDlc;
    PartyNetParty_util_helper_824E4990(info);
    if (info->seriesType == kCustomSeries && !IsHost(info->party) && wasCustom && !UIManager_Get()->isCoop)
        UI_ShowMessageId(UIManager_Get(), kMessageSeriesChanged);

    if (!info->isSeries || local || !info->menu)
        return;
    UIManager_B4_318* const series = info->menu->customSeriesMenu;
    series->challenges = info->seriesChallenges;
    series->vf28();
    MultiPlayerMenu_MainMenu_c* const list = info->menu->mainMenu;
    for (int32_t i = 0; i < list->itemCount; ++i)
    {
        if (g_mainMenuItemKinds[i] != kGameCountItem)
            continue;
        const char16_t* const text = list->menu->customSeriesMenu->vf31();
        ListItem_SetText(list->Item(i), 1, text);
    }
}

// 0x824E4990. The Xbox reads through a null category while its hasChallenges is clear; this reads the category itself.
void PartyNetParty_util_helper_824E4990(MultiplayerInfo* info)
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
void PartyNetParty_util_helper_82571C60(UIManager_B4_324* list, const ComponentOptionsVDT* options)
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
    Common_util_824CBE28(UIManager_Get(), true, this);
}

// 0x82358568
void PartyPlayerObject::vf0(int32_t flags)
{
    this->~PartyPlayerObject();
    if (flags & 1)
        Mem_Free(this);
}

// 0x826B9BC8
bool PartyPlayerObject::vf3()
{
    return false;
}

// 0x82358738
bool PartyPlayerObject::vf15()
{
    return !UIManager_Get()->wasPlayingAway;
}

// 0x82358620. The Xbox returns what FnTable8211623C_util leaves in r3; nothing reads it.
bool PartyPlayerObject::vf16()
{
    FnTable8211623C_util(this);
    return false;
}

// 0x824C04F0
void PartyNetParty_vf20_callback_824C04F0(RemoteObjectParams* params)
{
    void* const block = Mem_Alloc(sizeof(PartyPlayerObject));
    if (!block)
        return;
    auto* const player = new (block) PartyPlayerObject(params);
    Common_util_824CBE28(UIManager_Get(), false, player);
}

// 0x82357D20
void FnTable8211623C_util(PlayerNetObject* player)
{
    Profile* const profile = player->profile;
    NetField* const field = &static_cast<StatsPlayerFields*>(player->fields)->trueSkill;
    if (NetObj_IsLocal(player))
    {
        FnTable8211623C_util_helper(field, profile->skillGames[0], profile->skillMu[0], profile->skillSigma[0]);
        return;
    }
    bool has = false;
    uint32_t games = 0;
    float mu = 0.0f;
    float sigma = 0.0f;
    Class82152810_util(field, &has, &games, &mu, &sigma);
    if (has)
    {
        profile->skillMu[0] = mu;
        profile->skillSigma[0] = sigma;
        profile->skillGames[0] = games;
    }
}

// 0x82357AD0
void FnTable8211623C_util_helper(NetField* field, uint32_t games, float mu, float sigma)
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
void Common_util_824CBE28(UIManager* ui, bool left, MultiplayerObject* player)
{
    UIManager_00 notice;
    notice.name = Common_util_82693270(player);
    notice.isInGame = ui->slaveParty->partyId == player->party->partyId;
    notice.isLocal = NetObj_IsLocal(player);
    notice.addTime = SystemClock_GetInstance()->GetMilliseconds();
    notice.hasLeft = left;
    notice.colour = 255;
    notice.isDone = 0;
    if (!(g_isOnline && ui->isInLobby) && notice.isInGame && player->playerValue != 8)
    {
        uint32_t colour;
        notice.colour = *Common_util_824B2B48(&colour, player);
    }
    if (!MultiplayerPrompts_util_824CC498(ui, &notice))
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
void PartyNetParty::vf0()
{
    MultiplayerSession::vf0();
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
MultiplayerObject* PartyNetParty::vf2(Profile* player, bool usesPrivateSlot)
{
    void* const block = Mem_Alloc(sizeof(PartyPlayerObject));
    if (!block)
        return nullptr;
    auto* const object = new (block) PartyPlayerObject(this, player, usesPrivateSlot);
    Common_util_824CBE28(UIManager_Get(), false, object);
    return object;
}

// 0x824BC080. A migration that ended with this machine hosting a connected party opens its session as the UI
// allows; one that failed ends the series.
void PartyNetParty::vf4(bool done)
{
    UIManager* const ui = UIManager_Get();
    if (done && ui->isMenuOpen && ui->party->state == kConnected && IsHost(ui->party))
        PartyNetParty_util_824CB2B0(ui);
    MultiplayerInfo* const info = Multiplayer_GetInfo();
    if (!done)
        Common_util_824E4558(info);
}

// 0x826B9BD0
bool PartyNetParty::vf5()
{
    return true;
}

// 0x8235BE50
void PartyNetParty::vf7(int32_t from, int32_t to)
{
    UsesStr_couldntcreatesessionlive(UIManager_Get(), from, to);
}

// 0x8235BA98
int32_t PartyNetParty::vf9(int32_t players, int32_t, int32_t totalPlayers, int32_t held, uint8_t force, uint8_t,
                           uint8_t variableFlags)
{
    return PartyNetParty_vf9_helper(UIManager_Get(), players, totalPlayers, held, force != 0, variableFlags);
}

// 0x824B4908
PartyMover* PartyNetParty::vf10()
{
    return mover;
}

// 0x824B4910
PartyMatchProbes* PartyNetParty::vf12()
{
    return matchProbes;
}

// 0x8235BE98
int32_t PartyNetParty::vf13()
{
    UIManager* const ui = UIManager_Get()->matchmaking->manager;
    MultiplayerSession* const party = ui->party;
    if (party->state != kConnected || IsHost(party))
        return 1;
    const auto state = static_cast<uint8_t>(party->localMachine->fields->stateOrInfo()->vf14());
    if (!state)
        return 2;
    if (state == 1 || state >= 3)
        return 1;
    if (!(g_isOnline && ui->isInLobby))
        return 2;
    if (Common_util_824D0BC0())
        return 2;
    return Common_util_824D0E80(nullptr, nullptr) ? 2 : 0;
}

// 0x8235A278
std::string SessionBitsDesc::vf3(int32_t, const NetFieldValue*)
{
    return "";
}

// 0x824B4AD8
PartyMachineDescs::PartyMachineDescs() = default;

// 0x824B4B98
PartyMachineDescs::~PartyMachineDescs() = default;

// 0x82362CE8
void PartyMachineDescs::vf1()
{
    MachineNetFieldDescs::vf1();
    Group8267B128(&carparkSession, this, "Car park session");
    SetValueByte(&autoMatchState.defaultValue, 0);
    autoMatchState.minByte = 0;
    autoMatchState.maxByte = 3;
    autoMatchState.minWord = NetDefBitCount(3);
    Group8267B128(&autoMatchState, this, "Auto MM State");
    Group8267B128(&smallPartyInfo, this, "Small Party Info");
    SetValueByte(&isInCarpark.defaultValue, 0);
    Group8267B128(&isInCarpark, this, "Is in carpark");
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
void PartyMachineFields::vf2()
{
    auto* const descs = static_cast<PartyMachineDescs*>(this->descs);
    NetMachineFields::vf2();
    InstallField(this, &carparkSession, &descs->carparkSession);
    InstallField(this, &autoMatchState, &descs->autoMatchState);
    Common_util_8227F428(&autoMatchState.current, &descs->autoMatchState.defaultValue);
    InstallField(this, &smallPartyInfo, &descs->smallPartyInfo);
    InstallField(this, &inCarpark, &descs->isInCarpark);
    Common_util_8227F428(&inCarpark.current, &descs->isInCarpark.defaultValue);
}

// 0x82362F58
void PartyMachineFields::vf3(NetMachine* host)
{
    NetMachineFields::vf3(host);
    Common_util_82678268(&carparkSession, machine->vf4(), machine);
    Common_util_82678268(&autoMatchState, machine->vf4(), machine);
    Common_util_82678268(&smallPartyInfo, machine->vf4(), machine);
    Common_util_82678268(&inCarpark, machine->vf4(), machine);
}

// 0x824B4918
void PartyNetParty::vf16()
{
    machineFieldDescs = new PartyMachineDescs();
}

// 0x824B4968
void PartyNetParty::vf18(NetMachine* machine)
{
    machine->fields = new PartyMachineFields(machine->party);
}

// 0x824B49B8
void PartyNetParty::vf19()
{
    if (void* const block = Mem_Alloc(sizeof(PartyWatchedSessionObject)))
        new (block) PartyWatchedSessionObject(this);
}

// 0x824BADB8
void PartyNetParty::vf20()
{
    SlaveNetParty_util_8267C018("Global", kGlobalClass, 1, PartyNetParty_vf20_callback,
                                PartyNetParty_vf20_callback_824C0450, nullptr, new PartyGlobalDescs(), this, false);
    SlaveNetParty_util_8267C018("Player", kPlayerClass, 4, PartyNetParty_vf20_callback_824C04A0,
                                PartyNetParty_vf20_callback_824C04F0, nullptr, new PartyPlayerDescs(), this, false);
}

// Slots 23 to 27 aren't in the Xbox vtable; a call through them would run whatever follows it.
void PartyNetParty::vf23()
{
    std::abort();
}

void PartyNetParty::vf24(PartyMessage*)
{
    std::abort();
}

void PartyNetParty::vf25(PartyMessage*, Object*)
{
    std::abort();
}

bool PartyNetParty::vf26()
{
    std::abort();
}

void PartyNetParty::vf27()
{
    std::abort();
}

// 0x824C98D8
void UsesStr_couldntcreatesessionlive(UIManager* ui, int32_t from, int32_t to)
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
                message = PartyFields(party)->isSeriesRunning.vf14() == 1 ? kMessageJoinedSeries : kMessageJoined;
            UI_ShowMessageId(ui, message);
            Class82150178_util_824D57B8(&ui->party->searches);
            if (ui->matchmaking->manager->party->state == kConnected && Common_util_824D1E18(ui->matchmaking))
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
                                         UIManager_Get_wrapper_824CAD28, nullptr);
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
    Common_util_824E4558(Multiplayer_GetInfo());
    if (!ui->slaveParty->state || (g_isOnline && ui->isInLobby))
        return;
    const int32_t lobby = g_lobby ? Common_util_82357230(g_lobby) : 0;
    if (!lobby)
        Class82150178_util_82691D98(ui->slaveParty, 45);
}

// 0x824CB090
int32_t PartyNetParty_vf9_helper(UIManager* ui, int32_t players, int32_t totalPlayers, int32_t held, bool force,
                                 uint8_t variableFlags)
{
    const uint32_t room = ui->isCoop ? 2 : 8;
    const bool fits = ui->isMenuOpen && static_cast<uint32_t>(players + totalPlayers + held) <= room;
    if (fits)
    {
        MultiplayerSession* const party = ui->party;
        if (force || !(party->state == kConnected && static_cast<uint8_t>(PartyFields(party)->isPartyLocked.vf14())))
            return ((variableFlags >> 1) & 1) == (Common_util_824CB450() ? 1 : 0) ? 0 : 10;
    }
    return 7;
}

// 0x824CB2B0
void PartyNetParty_util_824CB2B0(UIManager* ui)
{
    const uint8_t flags = MultiplayerPrompts_util_824C66A8(ui);
    ui->party->session->variableFlags = flags;
    MultiplayerSession* const party = ui->party;
    if (party->state >= 1 && party->state <= kConnected && IsHost(party))
        party->session->vf7(!(flags & 1));
}

// 0x824CAD28
bool UIManager_Get_wrapper_824CAD28(void*, Profile*)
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
void PartyPartyMover::vf1(bool rankedMatch, bool socialMatch, bool* flag2, bool* flag4, bool* flag8, bool* flag10, bool* flag100,
                        bool* flag200, bool* flag400)
{
    PartyPartyMover_vf1_helper(UIManager_Get(), rankedMatch, socialMatch, flag2, flag4, flag8, flag10, flag100, flag200, flag400);
}

// 0x8235C000. A machine that hasn't answered may be left behind once the wait expired, except in a running series.
bool PartyPartyMover::vf2(const std::vector<NetMachine*>* missing, bool expired)
{
    for (NetMachine* const machine : *missing)
    {
        const auto state = static_cast<uint8_t>(machine->fields->stateOrInfo()->vf14());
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
void PartyPartyMover_vf1_helper(UIManager* ui, bool rankedMatch, bool socialMatch, bool* flag2, bool* flag4, bool* flag8,
                              bool* flag10, bool* flag100, bool* flag200, bool* flag400)
{
    PartyPartyMover_util();
    if (ui->isInLobby == 1)
    {
        ui->isInLobby = 0;
        for (Profile*& player : g_session.releasedPlayers)
            player = nullptr;
        g_session.retiredPlayerIndices.clear();
    }
    MultiplayerSceneStack* const menus = &FirstWorld()->level->menuStack;
    if (menus->sceneCount)
        Common_util_824FC460(menus);
    *flag2 = false;
    *flag8 = true;
    *flag4 = true;
    *flag400 = !ui->isCoop && (rankedMatch || socialMatch);
    *flag10 = rankedMatch;
    *flag100 = false;
    *flag200 = false;
}

// 0x8235BD10. The Xbox names the "Slave" party by its static, which g_slaveParty points at by now.
void UsesStr_live_networkenum_helper_8235BD10(MultiplayerSession* party)
{
    void* const block = Mem_Alloc(sizeof(PartyPartyMover));
    party->mover = block ? new (block) PartyPartyMover(party, g_slaveParty) : nullptr;
    void* const probes = Mem_Alloc(sizeof(PartyMatchProbes));
    party->matchProbes = probes ? new (probes) PartyMatchProbes(party, g_slaveParty) : nullptr;
}
