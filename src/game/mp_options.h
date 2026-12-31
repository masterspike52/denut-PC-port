#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "game/mp_menu_lists.h"

struct Profile;
struct MultiplayerSession;

// An option of the multiplayer menus: its values live in values, copied from and to its menu (menu) and the first
// player's game state counters. Slot 0 is the deleting destructor.
class MultiplayerOption // 0x82142254
{
public:
    virtual ~MultiplayerOption() = default; // 0x824B4C98, slot 0: the deleting destructor
    virtual void SetMenu(void* source);         // 0x824E3AD0, the derived ones keep source in menu
    virtual bool CopyFromMenu();                     // 0x826B9BC8, copies the menu's values in
    virtual void CopyToMenu();                     // 0x824E3AD0, copies them back to the menu
    virtual void WriteCounters();                     // 0x824E3AD0, writes them to the first player's counters
    virtual void ReadCounters();                     // 0x824E3AD0, reads them from there and sets wasLoaded
    virtual void ResetToDefaults();                     // 0x824E3AD0, back to the defaults
    static void* operator new(size_t size) noexcept; // Mem_Alloc, null when it fails
    static void operator delete(void* block);         // Mem_Free

    uint32_t menuKind = 0;  // 0x04
    uint8_t isNotSaved = 0; // 0x08, set for the one MultiplayerOptions_WriteCounters skips
    uint8_t wasLoaded = 0;  // 0x09, set once ReadCounters has run
    uint8_t unk0A[2] = {};
    uint32_t kind = 0;         // 0x0C, which of its kind it is
    void* menu = nullptr;      // 0x10, the menu
    int32_t* values = nullptr; // 0x14, the values
};

// Each option's menuKind names its menu: 0 the specific challenge, 1 the vehicle type, 2 the team play, 4 the component
// options, 5 the private series type and 6 the matchmaking options menu.

// One value, 0 by default; kind 1 is counter 11.
class MatchmakingOption : public MultiplayerOption // 0x82142270
{
public:
    explicit MatchmakingOption(uint32_t kind); // inlined into MultiplayerOptions's constructor
    ~MatchmakingOption() override;             // 0x824B5C20
    void SetMenu(void* source) override;           // 0x824B5C78
    bool CopyFromMenu() override;                       // 0x824B5DE0
    void CopyToMenu() override;                       // 0x824B60C8
    void WriteCounters() override;                       // 0x824B5C98
    void ReadCounters() override;                       // 0x824B5CD8
    void ResetToDefaults() override;                       // 0x824B6838
};

// One value defaulting from kVehicleTypeDefaults; kinds 0 to 3 are counters 84, 88, 78 and 80.
class VehicleTypeOption : public MultiplayerOption // 0x8214228C
{
public:
    explicit VehicleTypeOption(uint32_t kind); // 0x824B5CF0
    ~VehicleTypeOption() override;             // 0x824B5D88
    void SetMenu(void* source) override;           // 0x824B5C78
    bool CopyFromMenu() override;                       // 0x824B5DE0
    void CopyToMenu() override;                       // 0x824B60C8
    void WriteCounters() override;                       // 0x824B5E08
    void ReadCounters() override;                       // 0x824B5ED0
    void ResetToDefaults() override;                       // 0x824B5F60
};

// One value defaulting from kTeamPlayDefaults; kinds 0 to 3 are counters 83, 87, 77 and 79.
class TeamPlayOption : public MultiplayerOption // 0x821422A8
{
public:
    explicit TeamPlayOption(uint32_t kind); // 0x824B5FD8
    ~TeamPlayOption() override;             // 0x824B6070
    void SetMenu(void* source) override;        // 0x824B5C78
    bool CopyFromMenu() override;                    // 0x824B5DE0
    void CopyToMenu() override;                    // 0x824B60C8
    void WriteCounters() override;                    // 0x824B60E0
    void ReadCounters() override;                    // 0x824B61A8
    void ResetToDefaults() override;                    // 0x824B6238
};

// Five values, all 1 by default, kept only in the menu.
class ComponentOption : public MultiplayerOption // 0x821422C4
{
public:
    explicit ComponentOption(uint32_t kind); // 0x824B62B0
    ~ComponentOption() override;             // 0x824B6360
    void SetMenu(void* source) override;         // 0x824B5C78
    bool CopyFromMenu() override;                     // 0x824B63B8
    void CopyToMenu() override;                     // 0x824B63F8
    void ReadCounters() override;                     // 0x824B6420
    void ResetToDefaults() override;                     // 0x824B6430
};

// The specific challenge menu's choice and category; kind 2 is counters 8 and 9.
class SpecificChallengeOption : public MultiplayerOption // 0x821422E0
{
public:
    explicit SpecificChallengeOption(uint32_t kind); // inlined into MultiplayerOptions's constructor
    ~SpecificChallengeOption() override;             // 0x824B64B0
    void SetMenu(void* source) override;                 // 0x824B5C78
    bool CopyFromMenu() override;                             // 0x824B6508
    void CopyToMenu() override;                             // 0x824B6548
    void WriteCounters() override;                             // 0x824B65F8
    void ReadCounters() override;                             // 0x824B6680
    void ResetToDefaults() override;                             // 0x824B66E0
};

// One value, 0 by default, in counter 81.
class PrivateSeriesTypeOption : public MultiplayerOption // 0x821422FC
{
public:
    explicit PrivateSeriesTypeOption(uint32_t kind); // inlined into MultiplayerOptions's constructor
    ~PrivateSeriesTypeOption() override;             // 0x824B6748
    void SetMenu(void* source) override;                 // 0x824B5C78
    bool CopyFromMenu() override;                             // 0x824B67A0
    void CopyToMenu() override;                             // 0x824B67C8
    void WriteCounters() override;                             // 0x824B67E0
    void ReadCounters() override;                             // 0x824B6810
    void ResetToDefaults() override;                             // 0x824B6838
};

// The multiplayer menus' options, at 0x82E2DC60.
struct MultiplayerOptions
{
    MultiplayerOptions(MultiplayerSession* party, MultiplayerSession* slaveParty); // 0x824B4D58
    ~MultiplayerOptions();                                          // 0x824B50E0

    MultiplayerSession* party;      // 0x00, g_partyParty
    MultiplayerSession* slaveParty; // 0x04, g_slaveParty
    struct MultiPlayerMenu_c* menu = nullptr; // 0x08, the multiplayer menu
    int32_t matchType = 1;    // 0x0C, counter 74's value; the menu's matchTypeMenu's while that party hosts
    uint8_t hasMatchType = 0; // 0x10, set once matchType has been read
    std::vector<MultiplayerOption*> options[4]; // 0x14, 24 bytes each on the Xbox
};

// The "MultiPlayerMenu_SpecificChallengeMenu_c" list (vtable 0x82153468), MultiPlayerMenu_c::challengeMenu, 184 bytes on the
// Xbox: a random pick first, then each challenge of the category shown, races (3) or sports.
struct MultiPlayerMenu_SpecificChallengeMenu_c : MultiPlayerMenuList
{
    MultiPlayerMenu_SpecificChallengeMenu_c();           // 0x8257F990
    ~MultiPlayerMenu_SpecificChallengeMenu_c() override; // 0x8257FAA0, its deleting form 0x8257FA50
    void OnInit() override;                                       // 0x82580060
    void OnUpdate() override;                                       // 0x82580100, the items scrolled into view
    int32_t FillItem(int32_t index, GameListItem* item) override;  // 0x82580180
    bool Open() override;                                      // 0x825805C8
    void Close(int32_t cue) override;                           // 0x82580640
    int32_t HandleKey(int32_t index, uint32_t key) override;        // 0x825806D0
    void ChooseItem(int32_t index) override;                         // 0x82580770
    bool Refill() override;                                      // 0x82580508
    const char* GetTipKey() override;                               // 0x82580838
    const char* GetTitleKey() override;                               // 0x82580878
    const char16_t* GetChoiceText() override;                           // 0x825808A0
    const AssetId* GetChoiceImage() override;                            // 0x82580900
    int32_t IsCurrentItemDlc() override;                                   // 0x82580938, whether the current item is DLC
    void FillButtonBarLabels(ButtonBarLabels* labels, int32_t mode) override; // 0x82580C30

    std::vector<ChallengeMenuEntry> raceChallenges;      // 0x24, category 3's list
    std::vector<ChallengeMenuEntry> sportChallenges;     // 0x3C, the other category's
    std::vector<ChallengeMenuEntry> coopRaceChallenges;  // 0x54, category 3's with showsCoop
    std::vector<ChallengeMenuEntry> coopSportChallenges; // 0x6C, the other's with showsCoop
    uint8_t showsRaces = 1;   // 0x84, set while category 3 is shown
    uint32_t chosenEntry = 0; // 0x88, the chosen entry
    uint8_t showsCoop = 0;    // 0x8C, set for the lists of challenges with a co-op level
    std::vector<ChallengeMenuEntry>* shownChallenges = nullptr; // 0x90, the list shown
    // 0x94, set for the series' own list: it takes no option and ticks the series' challenges. While it's clear
    // MultiPlayerMenu_MatchTypeMenu_c_UpdateOtherMenus has option 0 copied back to the menu.
    uint8_t isForSeries = 0; // 0x94
    uint8_t hasChosen = 0;   // 0x95, set once an item was chosen
    ChallengeMenuEntry chosenChallenge; // 0x98, a copy of the chosen entry
    AssetId randomRaceImage;  // 0xA8, "live_randomrace"
    AssetId randomSportImage; // 0xAC, "live_randomsport"
    void* categoryCaption = nullptr; // 0xB0, the text element naming the category
    int32_t lastTopItem = -1;   // 0xB4, the top item OnUpdate last saw

protected:
    explicit MultiPlayerMenu_SpecificChallengeMenu_c(bool series);
};

// The "MultiPlayerMenu_SeriesSpecificChallengeMenu_c" list (vtable 0x82153500), MultiPlayerMenu_c::seriesChallengeMenu: the
// custom series' challenge picker.
struct MultiPlayerMenu_SeriesSpecificChallengeMenu_c : MultiPlayerMenu_SpecificChallengeMenu_c
{
    MultiPlayerMenu_SeriesSpecificChallengeMenu_c();           // 0x82580CC0
    ~MultiPlayerMenu_SeriesSpecificChallengeMenu_c() override; // 0x82580D90, the deleting form
    int32_t HandleMessage(XuiMessage* message) override;       // 0x8257F928
};

int32_t MultiPlayerMenu_SpecificChallengeMenu_c_CreateInstance(void* object, void** instance);       // 0x8256AB40
int32_t MultiPlayerMenu_SeriesSpecificChallengeMenu_c_CreateInstance(void* object, void** instance); // 0x8256ABC0
// Finds the random pick images and fills the lists; the plain list also takes option 0.
void MultiPlayerMenu_SpecificChallengeMenu_c_BuildChallengeLists(MultiPlayerMenu_SpecificChallengeMenu_c* menu); // 0x8257FB18
// Shows the entry's DLC icon, and its tick: the series' list ticks the series' challenges, the rest the choice.
void MultiPlayerMenu_SpecificChallengeMenu_c_UpdateItemIcons(MultiPlayerMenu_SpecificChallengeMenu_c* menu, int32_t index); // 0x82580300
// Unless keep is set, a DLC choice becomes a random pick of its category.
void MultiPlayerMenu_SpecificChallengeMenu_c_DropDlcChoice(MultiPlayerMenu_SpecificChallengeMenu_c* menu, bool keep); // 0x825809D8

MultiplayerOptions* MultiplayerOptions_Get();                          // 0x824B4CE0, made on first use
void MultiplayerOptions_WriteCounters(MultiplayerOptions* manager);            // 0x824B57C8
void MultiplayerOptions_ReadCounters(MultiplayerOptions* manager); // 0x824B5908
// Puts every option with isNotSaved set back to its defaults.
void MultiplayerOptions_ResetUnsaved(MultiplayerOptions* manager); // 0x824B5A98
// While the party hosts, takes the menu's matchTypeMenu's matchType (unless 4) and copies that set's menu values in.
void MultiplayerOptions_CopyFromMenus(MultiplayerOptions* manager); // 0x824B5270
void MultiPlayerMenu_SpecificChallengeMenu_c_SetCategory(MultiPlayerMenu_SpecificChallengeMenu_c* menu,
                                                          int32_t category); // 0x8257FF68
// Copies the current set's option of the kind back to its menu, if that option has been read; not at set 4.
void MultiplayerOptions_RestoreMenu(MultiplayerOptions* manager, uint32_t kind); // 0x824B56C0
// Whether the current set's option of kind 0 has been read; never at set 4.
bool MultiplayerOptions_HasLoadedChallenge(const MultiplayerOptions* manager); // 0x824B55C8
// Hands the menu to every option of the kind, in every set; MultiplayerOptions_DetachMenu takes it back.
void MultiplayerOptions_AttachMenu(MultiplayerOptions* manager, void* menu, uint32_t kind); // 0x824B53C0
void MultiplayerOptions_DetachMenu(MultiplayerOptions* manager, uint32_t kind);                      // 0x824B54C8
// Switches the menu to or from its co-op lists (showsCoop) and back to their first entry.
void MultiPlayerMenu_SpecificChallengeMenu_c_SetCoop(MultiPlayerMenu_SpecificChallengeMenu_c* menu, bool flag); // 0x82580B80
// Shows the challenge: its category's list, with it chosen unless it's random or not listed.
void MultiPlayerMenu_SpecificChallengeMenu_c_SelectChallenge(MultiPlayerMenu_SpecificChallengeMenu_c* menu,
                                 const ChallengeMenuEntry* challenge); // 0x82580A90
