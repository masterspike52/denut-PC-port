#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include "core/asset_id.h"
#include "core/recursive_lock.h"
#include "game/mp_options.h"

struct AssetIdList;
struct BitStream;
struct IoResult;
struct Profile;
struct UIScene;
struct MultiPlayerMenu_c;

namespace platform
{
struct Event;
}

// The menu text "mpmenus_<key>" from the menu's texts, else "frontend__mpmenus_<key>" from the live challenges'.
const char16_t* MultiPlayerMenu_c_GetMenuText(MultiPlayerMenu_c* menu, const char16_t* key, uint8_t unk); // 0x8256CBF8
// Asks the player to get the DLC with the text, or only tells a guest; nothing while a box is already up.
void MultiPlayerMenu_c_AskToBuyDlc(MultiPlayerMenu_c* menu, Profile* player, const std::u16string& text); // 0x8256DB38
bool MultiPlayerMenu_c_OnBuyDlcConfirmed(void* menu, Profile* player); // 0x8256DD10, yes: opens the marketplace
bool MultiPlayerMenu_c_OnBuyDlcDismissed(void* menu, Profile* player); // 0x8256DD90, no or closed
// Shows the friends list (0), the party list (1) or neither (2); the focus moves off a list that's hidden.
void MultiPlayerMenu_c_SetPartyListMode(MultiPlayerMenu_c* menu, uint32_t mode); // 0x8256FDE8
// Names the party list's caption after the party's lock when that changed, or when forced.
void MultiPlayerMenu_c_UpdateMyPartyCaption(MultiPlayerMenu_c* menu, bool force); // 0x82570B90

// One of the custom series save slots, 100 bytes on the Xbox.
struct SeriesSlot
{
    AssetId unversionedAsset; // 0x00, "aid_multiplayerseries_<n>"
    AssetId versionedAsset;   // 0x04, "aid_versionedmultiplayerseries_<n>"
    AssetId storedAsset;      // 0x08, whichever of the two the storage holds, the versioned first; 0 for neither
    std::string versionedName; // 0x0C, the versioned name
    std::u16string name;       // 0x28, the series' name, or the corrupt save text
    std::vector<ChallengeMenuEntry> challenges; // 0x44, its challenges
    uint32_t format;         // 0x5C, how the challenges were written: 0 by category and index, 1 by id; 2 at first
    uint8_t hasDlcChallenge; // 0x60, set when a chosen challenge has its isDlc set
    uint8_t isSettled;       // 0x61, set once it's been read or found corrupt
    uint8_t wasRead;         // 0x62, set once it's been read
};

// A save slot's loaded data, 8 bytes on the Xbox.
struct SeriesSlotData
{
    void* buffer;    // 0x00, the buffer Storage_LoadAssetAsync fills
    uint8_t wasRead; // 0x04, set once it's been read
};

constexpr int kSeriesSlots = 10;

// The "MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c" list (vtable 0x82153068), 228 bytes on the Xbox: the series
// save slots, to load from or save to. Offsets are the Xbox's.
class MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c : public XuiClassList
{
public:
    MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c();           // 0x8257C2B0
    ~MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c() override; // 0x8257C578, the deleting form
    void OnUpdate() override;                                      // 0x8257C760, lets the read slots' data go
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x8257C670
    int32_t GetItemCount() override;                                  // 0x82CC58A8

    int32_t itemCount = 0;               // 0x1C, the item count
    std::vector<SeriesSlot> slots;       // 0x20
    MultiPlayerMenu_c* menu = nullptr;        // 0x38, the multiplayer menu, whose player the slots belong to
    AssetIdList* storedAssets = nullptr; // 0x3C, the series assets the player's storage holds
    uint8_t loadsSeries = 0;    // 0x40, set to load a series, clear to save one
    int32_t messageBox = -1;    // 0x44, the message box it put up
    uint8_t hasChosenSlot = 0;  // 0x48, set once a slot was chosen to load, until the panel goes
    uint8_t isSaving = 0;       // 0x49, while it's set and the panel's isFilled too, the UI manager's prompts wait
    uint8_t hasFinished = 0;    // 0x4A, set once a load or save finished
    int32_t resultMessage = 65; // 0x4C, the message to show once it finished, 65 for none
    char16_t typedName[32] = {}; // 0x50, the name the keyboard gives
    int32_t chosenSlot = 0;      // 0x90, the slot chosen
    SeriesSlotData slotData[kSeriesSlots] = {}; // 0x94
};

int32_t MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_CreateInstance(void* object, void** instance); // 0x8256A998
// Lets go of the read slots' data, once every load finished when wait is set.
void MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_ReleaseSlotAssets(MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c* list,
                                                                        bool wait); // 0x8257CBB8
// The current slot was chosen: loads it into the series, or saves the series to it, asking first when either loses one.
void MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_ChooseSlot(MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c* list); // 0x8257D0E8
bool MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_ShowSaveNameKeyboard(void* list, Profile* player); // 0x8257D428
bool MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_OnSaveConfirmNo(void* list, Profile* player);      // 0x8257D578
void MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_OnSaveNameEntered(bool success, void* list);       // 0x8257D598
void MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_OnSaveComplete(IoResult* result, void* list);      // 0x8257D680
bool MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_GetSaveData(uintptr_t list, void** data,
                                                                    uint32_t* size); // 0x8257D718
// A header of 31 in 5 bits, then version 1, the game count and the id width in 8 bits each; then per game a random
// bit, followed by whether it's a race or by its id.
void MultiPlayerMenu_SerializeSeries(const MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c* list,
                                     BitStream* stream); // 0x8257D7F0
bool MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_LoadSelectedSeries(void* list, Profile* player); // 0x8257D900
bool MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_OnLoadConfirmNo(void* list, Profile* player);    // 0x8257D9B0

// The "MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c" list (vtable 0x821530C8), 52 bytes on the Xbox: the
// games of the load/save list's current slot.
class MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c : public XuiClassList
{
public:
    MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c();           // inlined into its CreateInstance
    ~MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c() override; // 0x8257D9D0, the deleting form
    void OnUpdate() override;                                      // 0x8257DA28, follows the current slot
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x8257DAE8
    int32_t GetItemCount() override;                                  // 0x82CC58A8
    // The button bar's labels: Y for the current game's info, and back.
    virtual void FillButtonBarLabels(ButtonBarLabels* labels, int32_t mode); // 0x8257DCA0

    int32_t itemCount = 0;        // 0x1C, the item count
    MultiPlayerMenu_c* menu = nullptr; // 0x20, the multiplayer menu
    int32_t shownSlot = -1;       // 0x24, the slot its items were made for
    AssetId randomRaceImage = 0;  // 0x28, "live_randomrace"
    AssetId randomSportImage = 0; // 0x2C, "live_randomsport"
    MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c* slotList = nullptr; // 0x30, the load/save list
};

int32_t MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c_CreateInstance(void* object,
                                                                                void** instance); // 0x8256AA18

// The custom series load/save panel (vtable 0x82153128), MultiPlayerMenu_c::loadSave, 76 bytes on the Xbox: the slot list
// and its preview, brought in and taken out by its timeline.
class SeriesLoadSavePanel
{
public:
    SeriesLoadSavePanel(void* const* element, MultiPlayerMenu_c* menu); // 0x8257DD70
    virtual ~SeriesLoadSavePanel();                                 // 0x8257DF08, the deleting form
    // A press: on the slot list it chooses the slot; B closes the panel, Y shows the game's info, X the storage devices.
    virtual int32_t HandleKey(void* source, uint32_t key, uint8_t user); // 0x8257E130
    virtual const char* GetTipKey();                                     // 0x8257E2D0, the tip key
    virtual void FillButtonBarLabels(ButtonBarLabels* labels, int32_t mode);       // 0x8257E2F8, the button bar's labels

    int32_t state = 3;                  // 0x04, its state: 0 coming in, 1 shown, 2 going out, 3 hidden
    uint8_t hasFrames = 0;              // 0x08, set once its named frames were found
    int32_t frames[7] = {};             // 0x0C, the named frames, as off_82D8B960 lists them
    MultiPlayerMenu_c* menu;                 // 0x28, the multiplayer menu
    void* element;                      // 0x2C, its XUI element
    void* slotListElement = nullptr;    // 0x30, "seriesLoadSaveList"
    void* previewListElement = nullptr; // 0x34, "seriesLoadSavePreviewList"
    void* title = nullptr;              // 0x38, "seriesLoadSaveTitle"
    int32_t focusedList = 1;            // 0x3C, the list with the focus: 0 the preview, 1 the slots
    MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c* slotList = nullptr;           // 0x40
    MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c* previewList = nullptr; // 0x44
    uint8_t isWanted = 0;    // 0x48, set while it's wanted up; cleared when the first player has no storage
    uint8_t loadsSeries = 1; // 0x49, set to load a series, clear to save one
    uint8_t isFilled = 0;    // 0x4A, set once the slot list is filled for this showing; FrontEnd_RebuildMenus clears it
};

// Each frame: fills the slot list once the loads are done, shows how a load or save went, and follows the timeline.
void SeriesLoadSavePanel_Update(SeriesLoadSavePanel* panel); // 0x8257DF50
// Notes which list has the focus, giving it to the first slot when neither has.
void SeriesLoadSavePanel_UpdateFocus(SeriesLoadSavePanel* panel); // 0x8257E430
// Moves the state on at the frame reached, playing the next transition.
void SeriesLoadSavePanel_HandleTimelineEvent(SeriesLoadSavePanel* panel, const char16_t* frame); // 0x8257E508
// Enters the state: reloading the slots to come in, closing the box to go out, emptying the lists once hidden.
void SeriesLoadSavePanel_EnterState(SeriesLoadSavePanel* panel, int32_t state); // 0x8257E650

// The "MultiPlayerMenu_PrivateCustomSeriesMenu_c" list (vtable 0x82152BF0), MultiPlayerMenu_c::customSeriesMenu, 104 bytes
// on the Xbox: a custom series' games.
class MultiPlayerMenu_PrivateCustomSeriesMenu_c : public MultiPlayerMenuList
{
public:
    MultiPlayerMenu_PrivateCustomSeriesMenu_c();           // 0x8257A2D0
    ~MultiPlayerMenu_PrivateCustomSeriesMenu_c() override; // 0x8257A378, the deleting form
    int32_t FillItem(int32_t index, GameListItem* item) override;  // 0x8257A3F0
    int32_t HandleKey(int32_t index, uint32_t key) override;        // 0x8257AB18
    void ChooseItem(int32_t index) override;                         // 0x8257AFF8
    bool Refill() override;                                      // 0x8257A598, fills the list again from challenges
    const char* GetTipKey() override;                               // 0x8257B060
    const char* GetTitleKey() override;                               // 0x8257B070
    const char16_t* GetChoiceText() override;                           // 0x8257B080, the game count, kept in gameCountText
    void FillButtonBarLabels(ButtonBarLabels* labels, int32_t mode) override; // 0x8257B128

    std::vector<ChallengeMenuEntry> challenges; // 0x24, the series'; random ones have isRandom
    int32_t editedEntry = -1;  // 0x3C, the entry the series' challenge list chooses for; its challenge stays listed
    uint8_t wasEntryAdded = 0; // 0x40, set when the options menu just added an entry
    std::u16string gameCountText; // 0x44, the game count text GetChoiceText last made
    AssetId randomRaceImage;      // 0x60, "live_randomrace"
    AssetId randomSportImage;     // 0x64, "live_randomsport"
};

int32_t MultiPlayerMenu_PrivateCustomSeriesMenu_c_CreateInstance(void* object, void** instance); // 0x8256A848
// Back from the series' challenge list: an entry just added and left unchosen goes again.
void MultiPlayerMenu_PrivateCustomSeriesMenu_c_DropUnchosenEntry(MultiPlayerMenu_PrivateCustomSeriesMenu_c* menu); // 0x8257A948
// Adds a random game of the category, unless the category has no more to give, and opens the challenge list on it.
void MultiPlayerMenu_PrivateCustomSeriesMenu_c_AddRandomGame(MultiPlayerMenu_PrivateCustomSeriesMenu_c* menu,
                                                                  int32_t category); // 0x8257ACF0
// Asks the player whether to clear the series' games.
void MultiPlayerMenu_ShowSeriesClearConfirm(MultiPlayerMenu_PrivateCustomSeriesMenu_c* menu); // 0x8257AEE0
bool MultiPlayerMenu_OnSeriesClearConfirmed(void* menu, Profile* player); // 0x8257AF98
// A challenge id of the category no entry of the series holds; the Xbox traps when there's none.
uint32_t MultiPlayerMenu_PrivateCustomSeriesMenu_c_PickRandomChallenge(const MultiPlayerMenu_PrivateCustomSeriesMenu_c* menu,
                                                                     int32_t category); // 0x8257B910

// Draws each random challenge of the series again: category 3's from category 3, the others from category 2.
void MultiPlayerMenu_PrivateCustomSeriesMenu_c_RepickRandomGames(MultiPlayerMenu_PrivateCustomSeriesMenu_c* menu); // 0x8257B1D8
// Every challenge id, in random order, with those of other categories and those the series holds put to the end id;
// with keepRandom set the series' random entries and editedEntry keep theirs.
void MultiPlayerMenu_PrivateCustomSeriesMenu_c_ShuffleFreeChallenges(const MultiPlayerMenu_PrivateCustomSeriesMenu_c* menu, int32_t category, bool keepRandom,
                                 std::vector<uint32_t>* ids); // 0x8257B578
// The first id that names a challenge, skipping those with isDlc set unless g_loadedDlcCount is above 0.
const uint32_t* LiveChallenges_FindFirstPlayable(const uint32_t* first, const uint32_t* last); // 0x8257C1E8

extern RecursiveLock g_seriesSlotsLock; // guards the save slots
extern MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c* g_seriesLoadSaveList; // the list, while it exists
extern std::atomic<int32_t> g_seriesLoadsLeft;  // the slot loads still running
extern platform::Event* g_seriesLoadsDoneEvent; // set when the last of them finishes

// Marks the load-vehicle displays, the local players' and the frontend's.
void FrontEnd_Get(); // 0x82559F08
// Online, marks the menu, and has the series list reload its slots when the first player has storage.
void FrontEnd_RebuildMenus(); // 0x8256DC20
// Looks for each slot's series on the player's storage and starts loading those it finds.
void MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_ReloadSlots(MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c* list); // 0x8257C768
void MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_OnSlotLoaded(IoResult* result, void* userData); // 0x8257CC70
void MultiPlayerMenu_DeserializeSeriesSlot(Profile* profile, BitStream* stream, SeriesSlot* slot); // 0x8257CDF8
