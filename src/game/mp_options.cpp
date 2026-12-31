#include "game/mp_options.h"

#include <cstring>

#include "core/memory.h"
#include "game/achievements.h"
#include "game/live_challenges.h"
#include "game/localization.h"
#include "game/multiplayer.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/xui_list.h"
#include "libraries/xui.h"

namespace
{
constexpr uint32_t kKinds = 4;
constexpr uint32_t kMatchTypeCounter = 74;       // MultiplayerOptions's matchType
constexpr uint32_t kSocialMatchmakingCounter = 11;       // MatchmakingOption kind 1
constexpr uint32_t kSeriesTypeCounter = 81;       // PrivateSeriesTypeOption
constexpr uint32_t kChallengeCounter = 8; // SpecificChallengeOption kind 2: the entry, then the category
constexpr uint32_t kCategoryCounter = 9;
constexpr int32_t kSportCategory = 2;
constexpr int32_t kRaceCategory = 3;
constexpr uint32_t kComponentValues = 5;
constexpr uint32_t kTextLength = 256;

const int32_t kVehicleTypeDefaults[kKinds] = {0, 0, 1, 1};                  // 0x82D8B870
const int32_t kTeamPlayDefaults[kKinds] = {0, 0, 1, 1};                     // 0x82D8B8B8
const int32_t kComponentOptionDefaults[kComponentValues] = {1, 1, 1, 1, 1}; // 0x82101A64
const uint32_t kVehicleTypeCounters[kKinds] = {84, 88, 78, 80};
const uint32_t kTeamPlayCounters[kKinds] = {83, 87, 77, 79};

// The first player's counter; a change notes the progress time.
void SetCounter(uint32_t counter, int32_t value)
{
    Profile* const player = g_session.players[0];
    if (player->counters[counter] != value)
    {
        player->counters[counter] = value;
        Player_NoteProgressTime(player);
    }
}

int32_t Counter(uint32_t counter)
{
    return g_session.players[0]->counters[counter];
}

// Inlined: a new block holding the values, null when it can't be had.
int32_t* NewValues(const int32_t* values, uint32_t count)
{
    auto* const block = static_cast<int32_t*>(Mem_Alloc(count * sizeof(int32_t)));
    if (block)
        std::memcpy(block, values, count * sizeof(int32_t));
    return block;
}

// Inlined into each destructor.
void FreeValues(MultiplayerOption* option)
{
    option->menu = nullptr;
    if (option->values)
        Mem_Free(option->values);
}

// Inlined into each ResetToDefaults.
void ResetValues(MultiplayerOption* option, const int32_t* values, uint32_t count)
{
    if (option->values)
        Mem_Free(option->values);
    option->values = NewValues(values, count);
}

// The menu the option copies to and from; the port casts to the list's own class, whose layout differs from the Xbox's.
template <typename Menu>
Menu* Source(MultiplayerOption* option)
{
    return static_cast<Menu*>(option->menu);
}

// Each of the manager's options.
template <typename Visit>
void ForEachOption(MultiplayerOptions* manager, Visit visit)
{
    for (std::vector<MultiplayerOption*>& options : manager->options)
    {
        for (MultiplayerOption* option : options)
            visit(option);
    }
}
} // namespace

void* MultiplayerOption::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void MultiplayerOption::operator delete(void* block)
{
    if (block)
        Mem_Free(block);
}

// 0x824E3AD0
void MultiplayerOption::SetMenu(void*)
{
}

// 0x826B9BC8
bool MultiplayerOption::CopyFromMenu()
{
    return false;
}

// 0x824E3AD0
void MultiplayerOption::CopyToMenu()
{
}

// 0x824E3AD0
void MultiplayerOption::WriteCounters()
{
}

// 0x824E3AD0
void MultiplayerOption::ReadCounters()
{
}

// 0x824E3AD0
void MultiplayerOption::ResetToDefaults()
{
}

// 0x824B4C98 MultiplayerOption's deleting destructor
// 0x824B68A0 MatchmakingOption's deleting destructor
// 0x824B68F8 VehicleTypeOption's deleting destructor
// 0x824B6950 TeamPlayOption's deleting destructor
// 0x824B69A8 ComponentOption's deleting destructor
// 0x824B6A00 SpecificChallengeOption's deleting destructor
// 0x824B6A58 PrivateSeriesTypeOption's deleting destructor

MatchmakingOption::MatchmakingOption(uint32_t kind)
{
    menuKind = 6;
    this->kind = kind;
    const int32_t value = 0;
    values = NewValues(&value, 1);
}

// 0x824B5C20
MatchmakingOption::~MatchmakingOption()
{
    FreeValues(this);
}

// 0x824B5C78
void MatchmakingOption::SetMenu(void* source)
{
    menu = source;
}

// 0x824B5DE0
bool MatchmakingOption::CopyFromMenu()
{
    if (!menu)
        return false;
    *values = Source<MultiPlayerMenu_MatchMakingOptionsMenu_c>(this)->choice;
    return true;
}

// 0x824B60C8
void MatchmakingOption::CopyToMenu()
{
    Source<MultiPlayerMenu_MatchMakingOptionsMenu_c>(this)->choice = *values;
}

// 0x824B5C98
void MatchmakingOption::WriteCounters()
{
    if (kind == 1)
        SetCounter(kSocialMatchmakingCounter, *values);
}

// 0x824B5CD8
void MatchmakingOption::ReadCounters()
{
    *values = 0;
    wasLoaded = 1;
}

// 0x824B6838
void MatchmakingOption::ResetToDefaults()
{
    const int32_t value = 0;
    ResetValues(this, &value, 1);
}

// 0x824B5CF0
VehicleTypeOption::VehicleTypeOption(uint32_t kind)
{
    menuKind = 1;
    this->kind = kind;
    values = NewValues(&kVehicleTypeDefaults[kind], 1);
}

// 0x824B5D88
VehicleTypeOption::~VehicleTypeOption()
{
    FreeValues(this);
}

// 0x824B5C78
void VehicleTypeOption::SetMenu(void* source)
{
    menu = source;
}

// 0x824B5DE0
bool VehicleTypeOption::CopyFromMenu()
{
    if (!menu)
        return false;
    *values = Source<MultiPlayerMenu_VehicleTypeMenu_c>(this)->choice;
    return true;
}

// 0x824B60C8
void VehicleTypeOption::CopyToMenu()
{
    Source<MultiPlayerMenu_VehicleTypeMenu_c>(this)->choice = *values;
}

// 0x824B5E08
void VehicleTypeOption::WriteCounters()
{
    if (kind < kKinds)
        SetCounter(kVehicleTypeCounters[kind], *values);
}

// 0x824B5ED0
void VehicleTypeOption::ReadCounters()
{
    if (kind < kKinds)
        *values = Counter(kVehicleTypeCounters[kind]);
    wasLoaded = 1;
}

// 0x824B5F60
void VehicleTypeOption::ResetToDefaults()
{
    ResetValues(this, &kVehicleTypeDefaults[kind], 1);
}

// 0x824B5FD8
TeamPlayOption::TeamPlayOption(uint32_t kind)
{
    menuKind = 2;
    this->kind = kind;
    values = NewValues(&kTeamPlayDefaults[kind], 1);
}

// 0x824B6070
TeamPlayOption::~TeamPlayOption()
{
    FreeValues(this);
}

// 0x824B5C78
void TeamPlayOption::SetMenu(void* source)
{
    menu = source;
}

// 0x824B5DE0
bool TeamPlayOption::CopyFromMenu()
{
    if (!menu)
        return false;
    *values = Source<MultiPlayerMenu_TeamPlayMenu_c>(this)->choice;
    return true;
}

// 0x824B60C8
void TeamPlayOption::CopyToMenu()
{
    Source<MultiPlayerMenu_TeamPlayMenu_c>(this)->choice = *values;
}

// 0x824B60E0
void TeamPlayOption::WriteCounters()
{
    if (kind < kKinds)
        SetCounter(kTeamPlayCounters[kind], *values);
}

// 0x824B61A8
void TeamPlayOption::ReadCounters()
{
    if (kind < kKinds)
        *values = Counter(kTeamPlayCounters[kind]);
    wasLoaded = 1;
}

// 0x824B6238
void TeamPlayOption::ResetToDefaults()
{
    ResetValues(this, &kTeamPlayDefaults[kind], 1);
}

// 0x824B62B0
ComponentOption::ComponentOption(uint32_t kind)
{
    menuKind = 4;
    isNotSaved = 1;
    this->kind = kind;
    values = NewValues(kComponentOptionDefaults, kComponentValues);
}

// 0x824B6360
ComponentOption::~ComponentOption()
{
    FreeValues(this);
}

// 0x824B5C78
void ComponentOption::SetMenu(void* source)
{
    menu = source;
}

// 0x824B63B8
bool ComponentOption::CopyFromMenu()
{
    if (!menu)
        return false;
    std::memcpy(values, Source<MultiPlayerMenu_ComponentOptionsMenu_c>(this)->lastOptions, kComponentValues * sizeof(int32_t));
    return true;
}

// 0x824B63F8
void ComponentOption::CopyToMenu()
{
    std::memcpy(Source<MultiPlayerMenu_ComponentOptionsMenu_c>(this)->lastOptions, values, kComponentValues * sizeof(int32_t));
}

// 0x824B6420
void ComponentOption::ReadCounters()
{
    wasLoaded = 1;
}

// 0x824B6430
void ComponentOption::ResetToDefaults()
{
    ResetValues(this, kComponentOptionDefaults, kComponentValues);
}

SpecificChallengeOption::SpecificChallengeOption(uint32_t kind)
{
    this->kind = kind;
    const int32_t values[] = {0, kRaceCategory};
    this->values = NewValues(values, 2);
}

// 0x824B64B0
SpecificChallengeOption::~SpecificChallengeOption()
{
    FreeValues(this);
}

// 0x824B5C78
void SpecificChallengeOption::SetMenu(void* source)
{
    menu = source;
}

// 0x824B6508
bool SpecificChallengeOption::CopyFromMenu()
{
    auto* const menu = static_cast<MultiPlayerMenu_SpecificChallengeMenu_c*>(this->menu);
    if (!menu)
        return false;
    values[0] = static_cast<int32_t>(menu->chosenEntry);
    values[1] = menu->showsRaces ? kRaceCategory : kSportCategory;
    return true;
}

// 0x824B6548. An entry past the list's end becomes the first; the first has SpecificChallengeMenu_FillRandomEntries refill the
// lists' first entries.
void SpecificChallengeOption::CopyToMenu()
{
    auto* const menu = static_cast<MultiPlayerMenu_SpecificChallengeMenu_c*>(this->menu);
    MultiPlayerMenu_SpecificChallengeMenu_c_SetCategory(menu, values[1]);
    uint32_t entry = static_cast<uint32_t>(values[0]);
    if (entry >= menu->shownChallenges->size())
        entry = 0;
    menu->chosenEntry = entry;
    if (!entry)
        SpecificChallengeMenu_FillRandomEntries(menu);
    menu->chosenChallenge = menu->shownChallenges->at(menu->chosenEntry);
}

// 0x824B65F8
void SpecificChallengeOption::WriteCounters()
{
    if (kind != 2)
        return;
    SetCounter(kChallengeCounter, values[0]);
    SetCounter(kCategoryCounter, values[1]);
}

// 0x824B6680. A category that isn't 2 or 3 becomes 3.
void SpecificChallengeOption::ReadCounters()
{
    if (kind == 2)
    {
        values[0] = Counter(kChallengeCounter);
        values[1] = Counter(kCategoryCounter);
        if (values[1] != kRaceCategory && values[1] != kSportCategory)
            values[1] = kRaceCategory;
    }
    wasLoaded = 1;
}

// 0x824B66E0
void SpecificChallengeOption::ResetToDefaults()
{
    const int32_t values[] = {0, kRaceCategory};
    ResetValues(this, values, 2);
}

PrivateSeriesTypeOption::PrivateSeriesTypeOption(uint32_t kind)
{
    menuKind = 5;
    this->kind = kind;
    const int32_t value = 0;
    values = NewValues(&value, 1);
}

// 0x824B6748
PrivateSeriesTypeOption::~PrivateSeriesTypeOption()
{
    FreeValues(this);
}

// 0x824B5C78
void PrivateSeriesTypeOption::SetMenu(void* source)
{
    menu = source;
}

// 0x824B67A0
bool PrivateSeriesTypeOption::CopyFromMenu()
{
    if (!menu)
        return false;
    *values = Source<MultiPlayerMenu_PrivateSeriesTypeMenu_c>(this)->seriesType;
    return true;
}

// 0x824B67C8
void PrivateSeriesTypeOption::CopyToMenu()
{
    Source<MultiPlayerMenu_PrivateSeriesTypeMenu_c>(this)->seriesType = *values;
}

// 0x824B67E0
void PrivateSeriesTypeOption::WriteCounters()
{
    SetCounter(kSeriesTypeCounter, *values);
}

// 0x824B6810
void PrivateSeriesTypeOption::ReadCounters()
{
    *values = Counter(kSeriesTypeCounter);
    wasLoaded = 1;
}

// 0x824B6838
void PrivateSeriesTypeOption::ResetToDefaults()
{
    const int32_t value = 0;
    ResetValues(this, &value, 1);
}

// 0x824B4D58
MultiplayerOptions::MultiplayerOptions(MultiplayerSession* party, MultiplayerSession* slaveParty) : party(party), slaveParty(slaveParty)
{
    options[0].push_back(new MatchmakingOption(0));
    options[1].push_back(new MatchmakingOption(1));
    options[2].push_back(new VehicleTypeOption(2));
    options[2].push_back(new TeamPlayOption(2));
    options[2].push_back(new ComponentOption(2));
    options[2].push_back(new SpecificChallengeOption(2));
    options[3].push_back(new PrivateSeriesTypeOption(3));
    options[3].push_back(new VehicleTypeOption(3));
    options[3].push_back(new TeamPlayOption(3));
    options[3].push_back(new ComponentOption(3));
}

// 0x824B50E0. Run at exit through the 0x82D00F78 thunk.
MultiplayerOptions::~MultiplayerOptions()
{
    for (std::vector<MultiplayerOption*>& options : this->options)
    {
        for (MultiplayerOption* option : options)
            delete option;
        options.clear();
    }
}

// 0x82D00F78 the atexit thunk of MultiplayerOptions's destructor

// 0x824B4CE0
MultiplayerOptions* MultiplayerOptions_Get()
{
    static MultiplayerOptions g_multiplayerOptions(g_partyParty, g_slaveParty); // 0x82E2DC60
    return &g_multiplayerOptions;
}

// 0x824B57C8. Writes counter 74 once it has been read, then each read option that writes.
void MultiplayerOptions_WriteCounters(MultiplayerOptions* manager)
{
    if (manager->hasMatchType)
        SetCounter(kMatchTypeCounter, manager->matchType);
    ForEachOption(manager, [](MultiplayerOption* option) {
        if (option->wasLoaded && !option->isNotSaved)
            option->WriteCounters();
    });
}

// 0x824B5908. Reads counter 74, which becomes 1 or 2 when the UI manager's allowsLive rules it out, then each option.
void MultiplayerOptions_ReadCounters(MultiplayerOptions* manager)
{
    manager->hasMatchType = 1;
    manager->matchType = Counter(kMatchTypeCounter);
    const bool allowsLive = UIManager_Get()->allowsLive != 0;
    const int32_t value = manager->matchType;
    if (value == 4 || (!allowsLive && (value == 0 || value == 1)))
        manager->matchType = UIManager_Get()->allowsLive ? 1 : 2;
    ForEachOption(manager, [](MultiplayerOption* option) { option->ReadCounters(); });
}

// 0x824B5A98
void MultiplayerOptions_ResetUnsaved(MultiplayerOptions* manager)
{
    ForEachOption(manager, [](MultiplayerOption* option) {
        if (option->isNotSaved)
            option->ResetToDefaults();
    });
}

// 0x824B5270
void MultiplayerOptions_CopyFromMenus(MultiplayerOptions* manager)
{
    const MultiPlayerMenu_c* const menu = manager->menu;
    if (!menu)
        return;
    const NetMachine* const local = manager->party->localMachine;
    if (!local || !local->isHost || !menu->matchTypeMenu)
        return;
    const int32_t set = menu->matchTypeMenu->matchType;
    if (set == 4)
        return;
    manager->matchType = set;
    manager->hasMatchType = 1;
    for (MultiplayerOption* option : manager->options[set])
    {
        if (option->CopyFromMenu())
            option->wasLoaded = 1;
    }
}

// 0x824B56C0
void MultiplayerOptions_RestoreMenu(MultiplayerOptions* manager, uint32_t kind)
{
    const MultiPlayerMenu_c* const menu = manager->menu;
    if (!menu)
        return;
    int32_t set;
    if (menu->matchTypeMenu)
    {
        set = menu->matchTypeMenu->matchType;
        if (set == 4)
            return;
    }
    else
    {
        if (!manager->hasMatchType)
            return;
        set = manager->matchType;
    }
    for (MultiplayerOption* option : manager->options[set])
    {
        if (option->menuKind == kind && option->wasLoaded)
        {
            option->CopyToMenu();
            return;
        }
    }
}

// 0x824B55C8
bool MultiplayerOptions_HasLoadedChallenge(const MultiplayerOptions* manager)
{
    const MultiPlayerMenu_c* const menu = manager->menu;
    if (!menu)
        return false;
    int32_t set;
    if (menu->matchTypeMenu)
    {
        set = menu->matchTypeMenu->matchType;
        if (set == 4)
            return false;
    }
    else
    {
        if (!manager->hasMatchType)
            return false;
        set = manager->matchType;
    }
    for (const MultiplayerOption* option : manager->options[set])
    {
        if (!option->menuKind)
            return option->wasLoaded != 0;
    }
    return false;
}

// 0x824B53C0
void MultiplayerOptions_AttachMenu(MultiplayerOptions* manager, void* menu, uint32_t kind)
{
    ForEachOption(manager, [&](MultiplayerOption* option) {
        if (option->menuKind == kind)
            option->SetMenu(menu);
    });
}

// 0x824B54C8
void MultiplayerOptions_DetachMenu(MultiplayerOptions* manager, uint32_t kind)
{
    ForEachOption(manager, [&](MultiplayerOption* option) {
        if (option->menuKind == kind)
            option->SetMenu(nullptr);
    });
}

// 0x82580B80
void MultiPlayerMenu_SpecificChallengeMenu_c_SetCoop(MultiPlayerMenu_SpecificChallengeMenu_c* menu, bool flag)
{
    if (flag == (menu->showsCoop != 0))
        return;
    menu->showsCoop = flag;
    if (flag)
        menu->shownChallenges = menu->showsRaces ? &menu->coopRaceChallenges : &menu->coopSportChallenges;
    else
        menu->shownChallenges = menu->showsRaces ? &menu->raceChallenges : &menu->sportChallenges;
    menu->chosenEntry = 0;
    SpecificChallengeMenu_FillRandomEntries(menu);
    menu->chosenChallenge = menu->shownChallenges->at(menu->chosenEntry);
}

// 0x82580A90
void MultiPlayerMenu_SpecificChallengeMenu_c_SelectChallenge(MultiPlayerMenu_SpecificChallengeMenu_c* menu,
                                 const ChallengeMenuEntry* challenge)
{
    menu->chosenChallenge = *challenge;
    MultiPlayerMenu_SpecificChallengeMenu_c_SetCategory(menu, static_cast<int32_t>(challenge->category));
    menu->chosenEntry = 0;
    if (!challenge->isRandom)
    {
        const std::vector<ChallengeMenuEntry>& list = *menu->shownChallenges;
        for (uint32_t i = 0; i < list.size(); ++i)
        {
            if (list.at(i).challengeId == challenge->challengeId)
            {
                menu->chosenEntry = i;
                break;
            }
        }
    }
    XuiList_SetCurrentItem(menu->object, static_cast<int32_t>(menu->chosenEntry));
    menu->Refill();
}

// 0x82578450
void MultiPlayerMenu_MatchTypeMenu_c_UpdateOtherMenus(MultiPlayerMenu_MatchTypeMenu_c* menu, int32_t type)
{
    MultiPlayerMenu_c* const owner = menu->menu;
    if (owner->challengeMenu)
        MultiPlayerMenu_SpecificChallengeMenu_c_SetCoop(owner->challengeMenu, menu->matchType == 4);
    if (owner->vehicleTypeMenu)
    {
        owner->vehicleTypeMenu->allowsFirstItem = 1;
        MultiplayerOptions_RestoreMenu(MultiplayerOptions_Get(), 1);
    }
    if (owner->teamPlayMenu)
    {
        owner->teamPlayMenu->allowsFirstItem = 1;
        MultiplayerOptions_RestoreMenu(MultiplayerOptions_Get(), 2);
    }
    if (owner->componentMenu)
        MultiplayerOptions_RestoreMenu(MultiplayerOptions_Get(), 4);
    if (MultiPlayerMenu_SpecificChallengeMenu_c* const challenges = owner->challengeMenu)
    {
        MultiPlayerMenu_SpecificChallengeMenu_c_SetCoop(challenges, menu->matchType == 4);
        if (!challenges->isForSeries)
            MultiplayerOptions_RestoreMenu(MultiplayerOptions_Get(), 0);
    }
    if (owner->matchmakingMenu)
        MultiplayerOptions_RestoreMenu(MultiplayerOptions_Get(), 6);
    if (type == 3)
        owner->mainMenu->Refill();
}

// 0x8257FF68. Shows category 3's list or the other one, keeps the chosen entry inside it and names the category.
void MultiPlayerMenu_SpecificChallengeMenu_c_SetCategory(MultiPlayerMenu_SpecificChallengeMenu_c* menu,
                                                          int32_t category)
{
    const bool third = category == kRaceCategory;
    menu->showsRaces = third;
    if (menu->showsCoop)
        menu->shownChallenges = third ? &menu->coopRaceChallenges : &menu->coopSportChallenges;
    else
        menu->shownChallenges = third ? &menu->raceChallenges : &menu->sportChallenges;
    const auto count = static_cast<uint32_t>(menu->shownChallenges->size());
    if (menu->chosenEntry >= count)
        menu->chosenEntry = count - 1;
    char16_t text[kTextLength] = {};
    LocTextReader_Get(&g_multiplayerText, third ? "mpmenus_ShowSports" : "mpmenus_ShowRaces", text, kTextLength, 1);
    XuiTextElement_SetText(menu->categoryCaption, text);
}
