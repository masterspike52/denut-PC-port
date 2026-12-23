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
constexpr uint32_t kCounter74 = 74;       // MultiplayerOptions's matchType
constexpr uint32_t kCounter11 = 11;       // MatchmakingOption kind 1
constexpr uint32_t kCounter81 = 81;       // PrivateSeriesTypeOption
constexpr uint32_t kChallengeCounter = 8; // SpecificChallengeOption kind 2: the entry, then the category
constexpr uint32_t kCategoryCounter = 9;
constexpr int32_t kCategory2 = 2;
constexpr int32_t kCategory3 = 3;
constexpr uint32_t kComponentValues = 5;
constexpr uint32_t kTextLength = 256;

const int32_t kVehicleTypeDefaults[kKinds] = {0, 0, 1, 1};                  // 0x82D8B870
const int32_t kTeamPlayDefaults[kKinds] = {0, 0, 1, 1};                     // 0x82D8B8B8
const int32_t kComponentOptionDefaults[kComponentValues] = {1, 1, 1, 1, 1}; // 0x82101A64
const uint32_t kClass8214228CCounters[kKinds] = {84, 88, 78, 80};
const uint32_t kClass821422A8Counters[kKinds] = {83, 87, 77, 79};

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

// Inlined into each vf6.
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
void MultiplayerOption::vf1(void*)
{
}

// 0x826B9BC8
bool MultiplayerOption::vf2()
{
    return false;
}

// 0x824E3AD0
void MultiplayerOption::vf3()
{
}

// 0x824E3AD0
void MultiplayerOption::vf4()
{
}

// 0x824E3AD0
void MultiplayerOption::vf5()
{
}

// 0x824E3AD0
void MultiplayerOption::vf6()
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
void MatchmakingOption::vf1(void* source)
{
    menu = source;
}

// 0x824B5DE0
bool MatchmakingOption::vf2()
{
    if (!menu)
        return false;
    *values = Source<UIManager_B4_30C>(this)->choice;
    return true;
}

// 0x824B60C8
void MatchmakingOption::vf3()
{
    Source<UIManager_B4_30C>(this)->choice = *values;
}

// 0x824B5C98
void MatchmakingOption::vf4()
{
    if (kind == 1)
        SetCounter(kCounter11, *values);
}

// 0x824B5CD8
void MatchmakingOption::vf5()
{
    *values = 0;
    wasLoaded = 1;
}

// 0x824B6838
void MatchmakingOption::vf6()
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
void VehicleTypeOption::vf1(void* source)
{
    menu = source;
}

// 0x824B5DE0
bool VehicleTypeOption::vf2()
{
    if (!menu)
        return false;
    *values = Source<UIManager_B4_310>(this)->choice;
    return true;
}

// 0x824B60C8
void VehicleTypeOption::vf3()
{
    Source<UIManager_B4_310>(this)->choice = *values;
}

// 0x824B5E08
void VehicleTypeOption::vf4()
{
    if (kind < kKinds)
        SetCounter(kClass8214228CCounters[kind], *values);
}

// 0x824B5ED0
void VehicleTypeOption::vf5()
{
    if (kind < kKinds)
        *values = Counter(kClass8214228CCounters[kind]);
    wasLoaded = 1;
}

// 0x824B5F60
void VehicleTypeOption::vf6()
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
void TeamPlayOption::vf1(void* source)
{
    menu = source;
}

// 0x824B5DE0
bool TeamPlayOption::vf2()
{
    if (!menu)
        return false;
    *values = Source<UIManager_B4_314>(this)->choice;
    return true;
}

// 0x824B60C8
void TeamPlayOption::vf3()
{
    Source<UIManager_B4_314>(this)->choice = *values;
}

// 0x824B60E0
void TeamPlayOption::vf4()
{
    if (kind < kKinds)
        SetCounter(kClass821422A8Counters[kind], *values);
}

// 0x824B61A8
void TeamPlayOption::vf5()
{
    if (kind < kKinds)
        *values = Counter(kClass821422A8Counters[kind]);
    wasLoaded = 1;
}

// 0x824B6238
void TeamPlayOption::vf6()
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
void ComponentOption::vf1(void* source)
{
    menu = source;
}

// 0x824B63B8
bool ComponentOption::vf2()
{
    if (!menu)
        return false;
    std::memcpy(values, Source<UIManager_B4_324>(this)->lastOptions, kComponentValues * sizeof(int32_t));
    return true;
}

// 0x824B63F8
void ComponentOption::vf3()
{
    std::memcpy(Source<UIManager_B4_324>(this)->lastOptions, values, kComponentValues * sizeof(int32_t));
}

// 0x824B6420
void ComponentOption::vf5()
{
    wasLoaded = 1;
}

// 0x824B6430
void ComponentOption::vf6()
{
    ResetValues(this, kComponentOptionDefaults, kComponentValues);
}

SpecificChallengeOption::SpecificChallengeOption(uint32_t kind)
{
    this->kind = kind;
    const int32_t values[] = {0, kCategory3};
    this->values = NewValues(values, 2);
}

// 0x824B64B0
SpecificChallengeOption::~SpecificChallengeOption()
{
    FreeValues(this);
}

// 0x824B5C78
void SpecificChallengeOption::vf1(void* source)
{
    menu = source;
}

// 0x824B6508
bool SpecificChallengeOption::vf2()
{
    auto* const menu = static_cast<MultiPlayerMenu_SpecificChallengeMenu_c*>(this->menu);
    if (!menu)
        return false;
    values[0] = static_cast<int32_t>(menu->chosenEntry);
    values[1] = menu->showsRaces ? kCategory3 : kCategory2;
    return true;
}

// 0x824B6548. An entry past the list's end becomes the first; the first has Common_util_8257FD90 refill the
// lists' first entries.
void SpecificChallengeOption::vf3()
{
    auto* const menu = static_cast<MultiPlayerMenu_SpecificChallengeMenu_c*>(this->menu);
    MultiPlayerMenu_SpecificChallengeMenu_c_SetCategory(menu, values[1]);
    uint32_t entry = static_cast<uint32_t>(values[0]);
    if (entry >= menu->shownChallenges->size())
        entry = 0;
    menu->chosenEntry = entry;
    if (!entry)
        Common_util_8257FD90(menu);
    menu->chosenChallenge = menu->shownChallenges->at(menu->chosenEntry);
}

// 0x824B65F8
void SpecificChallengeOption::vf4()
{
    if (kind != 2)
        return;
    SetCounter(kChallengeCounter, values[0]);
    SetCounter(kCategoryCounter, values[1]);
}

// 0x824B6680. A category that isn't 2 or 3 becomes 3.
void SpecificChallengeOption::vf5()
{
    if (kind == 2)
    {
        values[0] = Counter(kChallengeCounter);
        values[1] = Counter(kCategoryCounter);
        if (values[1] != kCategory3 && values[1] != kCategory2)
            values[1] = kCategory3;
    }
    wasLoaded = 1;
}

// 0x824B66E0
void SpecificChallengeOption::vf6()
{
    const int32_t values[] = {0, kCategory3};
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
void PrivateSeriesTypeOption::vf1(void* source)
{
    menu = source;
}

// 0x824B67A0
bool PrivateSeriesTypeOption::vf2()
{
    if (!menu)
        return false;
    *values = Source<UIManager_B4_304>(this)->seriesType;
    return true;
}

// 0x824B67C8
void PrivateSeriesTypeOption::vf3()
{
    Source<UIManager_B4_304>(this)->seriesType = *values;
}

// 0x824B67E0
void PrivateSeriesTypeOption::vf4()
{
    SetCounter(kCounter81, *values);
}

// 0x824B6810
void PrivateSeriesTypeOption::vf5()
{
    *values = Counter(kCounter81);
    wasLoaded = 1;
}

// 0x824B6838
void PrivateSeriesTypeOption::vf6()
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
MultiplayerOptions* Common_util_824B4CE0()
{
    static MultiplayerOptions g_multiplayerOptions(g_partyParty, g_slaveParty); // 0x82E2DC60
    return &g_multiplayerOptions;
}

// 0x824B57C8. Writes counter 74 once it has been read, then each read option that writes.
void Player_SaveGame_helper(MultiplayerOptions* manager)
{
    if (manager->hasMatchType)
        SetCounter(kCounter74, manager->matchType);
    ForEachOption(manager, [](MultiplayerOption* option) {
        if (option->wasLoaded && !option->isNotSaved)
            option->vf4();
    });
}

// 0x824B5908. Reads counter 74, which becomes 1 or 2 when the UI manager's allowsLive rules it out, then each option.
void AudioVolumes_util_helper_824B5908(MultiplayerOptions* manager)
{
    manager->hasMatchType = 1;
    manager->matchType = Counter(kCounter74);
    const bool allowsLive = UIManager_Get()->allowsLive != 0;
    const int32_t value = manager->matchType;
    if (value == 4 || (!allowsLive && (value == 0 || value == 1)))
        manager->matchType = UIManager_Get()->allowsLive ? 1 : 2;
    ForEachOption(manager, [](MultiplayerOption* option) { option->vf5(); });
}

// 0x824B5A98
void Class82150178_vf6_helper(MultiplayerOptions* manager)
{
    ForEachOption(manager, [](MultiplayerOption* option) {
        if (option->isNotSaved)
            option->vf6();
    });
}

// 0x824B5270
void MultiplayerPrompts_Update_helper_824B5270(MultiplayerOptions* manager)
{
    const UIManager_B4* const menu = manager->menu;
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
        if (option->vf2())
            option->wasLoaded = 1;
    }
}

// 0x824B56C0
void MultiPlayerMenu_util_824B56C0(MultiplayerOptions* manager, uint32_t kind)
{
    const UIManager_B4* const menu = manager->menu;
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
            option->vf3();
            return;
        }
    }
}

// 0x824B55C8
bool UsesStr_live_randomrace_helper(const MultiplayerOptions* manager)
{
    const UIManager_B4* const menu = manager->menu;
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
void MultiPlayerMenu_util_824B53C0(MultiplayerOptions* manager, void* menu, uint32_t kind)
{
    ForEachOption(manager, [&](MultiplayerOption* option) {
        if (option->menuKind == kind)
            option->vf1(menu);
    });
}

// 0x824B54C8
void Common_util_824B54C8(MultiplayerOptions* manager, uint32_t kind)
{
    ForEachOption(manager, [&](MultiplayerOption* option) {
        if (option->menuKind == kind)
            option->vf1(nullptr);
    });
}

// 0x82580B80
void Class82150178_util_82580B80(MultiPlayerMenu_SpecificChallengeMenu_c* menu, bool flag)
{
    if (flag == (menu->showsCoop != 0))
        return;
    menu->showsCoop = flag;
    if (flag)
        menu->shownChallenges = menu->showsRaces ? &menu->coopRaceChallenges : &menu->coopSportChallenges;
    else
        menu->shownChallenges = menu->showsRaces ? &menu->raceChallenges : &menu->sportChallenges;
    menu->chosenEntry = 0;
    Common_util_8257FD90(menu);
    menu->chosenChallenge = menu->shownChallenges->at(menu->chosenEntry);
}

// 0x82580A90
void Class82152BF0_util_82580A90(MultiPlayerMenu_SpecificChallengeMenu_c* menu,
                                 const MultiPlayerMenu_SpecificChallengeMenu_c_24* challenge)
{
    menu->chosenChallenge = *challenge;
    MultiPlayerMenu_SpecificChallengeMenu_c_SetCategory(menu, static_cast<int32_t>(challenge->category));
    menu->chosenEntry = 0;
    if (!challenge->isRandom)
    {
        const std::vector<MultiPlayerMenu_SpecificChallengeMenu_c_24>& list = *menu->shownChallenges;
        for (uint32_t i = 0; i < list.size(); ++i)
        {
            if (list.at(i).challengeId == challenge->challengeId)
            {
                menu->chosenEntry = i;
                break;
            }
        }
    }
    Common_util_82570CA0(menu->object, static_cast<int32_t>(menu->chosenEntry));
    menu->vf28();
}

// 0x82578450
void Class82152468_util(UIManager_B4_300* menu, int32_t type)
{
    UIManager_B4* const owner = menu->menu;
    if (owner->challengeMenu)
        Class82150178_util_82580B80(owner->challengeMenu, menu->matchType == 4);
    if (owner->vehicleTypeMenu)
    {
        owner->vehicleTypeMenu->allowsFirstItem = 1;
        MultiPlayerMenu_util_824B56C0(Common_util_824B4CE0(), 1);
    }
    if (owner->teamPlayMenu)
    {
        owner->teamPlayMenu->allowsFirstItem = 1;
        MultiPlayerMenu_util_824B56C0(Common_util_824B4CE0(), 2);
    }
    if (owner->componentMenu)
        MultiPlayerMenu_util_824B56C0(Common_util_824B4CE0(), 4);
    if (MultiPlayerMenu_SpecificChallengeMenu_c* const challenges = owner->challengeMenu)
    {
        Class82150178_util_82580B80(challenges, menu->matchType == 4);
        if (!challenges->isForSeries)
            MultiPlayerMenu_util_824B56C0(Common_util_824B4CE0(), 0);
    }
    if (owner->matchmakingMenu)
        MultiPlayerMenu_util_824B56C0(Common_util_824B4CE0(), 6);
    if (type == 3)
        owner->mainMenu->vf28();
}

// 0x8257FF68. Shows category 3's list or the other one, keeps the chosen entry inside it and names the category.
void MultiPlayerMenu_SpecificChallengeMenu_c_SetCategory(MultiPlayerMenu_SpecificChallengeMenu_c* menu,
                                                          int32_t category)
{
    const bool third = category == kCategory3;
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
    Common_util_82A25780(menu->categoryCaption, text);
}
