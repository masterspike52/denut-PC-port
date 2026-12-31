#pragma once

#include <atomic>
#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/achievements.h"
#include "game/app.h"
#include "game/xui_list.h"

struct PitStopGarage;
struct XuiClassList; // 0x821209F0
struct DialogSceneView;
struct PhotosVerifyResponse;
struct Profile;

constexpr int kGarageModeNameCount = 11;

// The GarageModeDisplay_c scene (vtable 0x8215BFA0), 320 bytes on the Xbox; offsets in comments are the Xbox's.
struct GarageModeDisplay : UIScene
{
    GarageModeDisplay() : UIScene(66) {}
    ~GarageModeDisplay() override;              // 0x825B9838, its deleting form 0x825B97E8
    int32_t OnInit(const void* data) override;  // 0x825B98A0
    void* SaveState() override;                      // 0x825B9A18
    void RestoreState(const void* state) override;      // 0x825B9A68

    uint8_t unkB1[0xC0 - 0xB1];
    void* modeText = nullptr;                // 0xC0, the mode's name text
    void* leftIcon = nullptr;                // 0xC4, the first icon
    void* rightIcon = nullptr;               // 0xC8, the second icon
    void* leftArrow = nullptr;               // 0xCC, shown with the icons
    void* rightArrow = nullptr;              // 0xD0, likewise
    void* disconnectedWarningIcon = nullptr; // 0xD4, hidden once it's set up
    int32_t mode;       // 0xD8, the mode
    PitStopGarage* garage; // 0xDC, the garage
    void* iconAssets[kGarageModeNameCount];   // 0xE0, each mode's first icon texture asset
    void* iconTextures[kGarageModeNameCount]; // 0x10C, the XUI texture made from it
};

// What GarageModeDisplay's SaveState saves, 12 bytes on the Xbox.
struct GarageModeDisplayState
{
    int32_t sceneIndex; // 0x00, the scene index
    int32_t mode;       // 0x04, the mode
    PitStopGarage* garage; // 0x08, the garage
};

// The GaragePreviewer_c scene (vtable 0x8215C980), Container_Previewer, 272 bytes on the Xbox; offsets in comments
// are the Xbox's.
struct GaragePreviewer : UIScene
{
    GaragePreviewer() : UIScene(65) {}
    ~GaragePreviewer() override;              // 0x825BD860, its deleting form 0x825BD810
    int32_t OnInit(const void* data) override; // 0x825BD8B0
    void Update(float frameTime) override;       // 0x825BDA10

    uint8_t unkB1[0xC0 - 0xB1];
    void* partNameText = nullptr;      // 0xC0, "partName", the block's name text
    void* partSizeText = nullptr;      // 0xC4, "partSize", the block size text
    void* partSettingText = nullptr;   // 0xC8, "partSetting"
    void* numLeftText = nullptr;       // 0xCC, "numLeftText", the count text
    void* paintColourName = nullptr;   // 0xD0, "paintColourName", the colour's text
    void* preview = nullptr;           // 0xD4, "preview", the dynamic texture the model shows in
    void* assignIcon = nullptr;        // 0xD8, "assignIcon", shown when the block's firstButton or secondButton is
    void* noneRemainingIcon = nullptr; // 0xDC, "noneRemainingIcon", shown when none are left and SetBlock was asked to
    void* paintColourBack = nullptr;   // 0xE0, "paintColourBack", the colour swatch
    float modelAngles[3]; // 0xE4, the model's angles; the second spins
    Vec4 modelCentre;     // 0xF0, the model's centre
    DialogSceneView* modelView = nullptr; // 0x100, the view the block's model shows in
    AssetId block;      // 0x104, the block
    int32_t blockIndex; // 0x108, its g_garageBlocks index, or -1
};

constexpr int kGaragePartsFrameCount = 37;

// The GaragePartsDisplay_c scene (scene 61, vtable 0x8215C748), Container_Garage, 608 bytes on the Xbox; offsets in
// comments are the Xbox's. It opens with a GarageDisplayParams. Each of its four parts has a state (0 hidden,
// 1 coming in, 2 shown, 3 going out), the named frames to play from and to next (37 for none) and an out flag.
struct GaragePartsDisplay : UIScene
{
    GaragePartsDisplay() : UIScene(61) {}
    ~GaragePartsDisplay() override = default;                       // 0x825BABC8, its deleting form
    int32_t ProcessMessage(XuiMessage* message) override;           // 0x825BA9A8
    int32_t OnInit(const void* data) override;                      // 0x825BAC20
    void Update(float frameTime) override;                             // 0x825BAE80
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x825BB0A8

    uint8_t unkB1[0xC0 - 0xB1];
    void* classListTitle = nullptr;  // 0xC0, "PartsClassListTitle"
    void* sub1ListTitle = nullptr;   // 0xC4, "PartsSub1ListTitle"
    void* sub2ListTitle = nullptr;   // 0xC8, "PartsSub2ListTitle"
    void* classList = nullptr;       // 0xCC, "PartsClassList", the classes list
    void* sub1List = nullptr;        // 0xD0, "PartsSub1List", the entries list
    void* sub2List = nullptr;        // 0xD4, "PartsSub2List", the second entries list
    void* backButton = nullptr;      // 0xD8, "backButton"
    void* infoButton = nullptr;      // 0xDC, "infoButton"
    void* leftButton = nullptr;      // 0xE0, "leftButton"
    void* rightButton = nullptr;     // 0xE4, "rightButton"
    void* leftButtonDPad = nullptr;  // 0xE8, "leftButtonDPad"
    void* rightButtonDPad = nullptr; // 0xEC, "rightButtonDPad"
    int32_t mainState;      // 0xF0, the main part's state
    int32_t mainStartFrame; // 0xF4
    int32_t mainEndFrame;   // 0xF8
    int32_t mainGoesOut;    // 0xFC
    int32_t sub1State;      // 0x100, the entries list's part
    int32_t sub1StartFrame; // 0x104
    int32_t sub1EndFrame;   // 0x108
    int32_t sub1GoesOut;    // 0x10C
    int32_t sub2State;      // 0x110, the second entries list's part
    int32_t sub2StartFrame; // 0x114
    int32_t sub2EndFrame;   // 0x118
    int32_t sub2GoesOut;    // 0x11C
    int32_t pageHideState;      // 0x120, the page's hiding: 1 as it hides, 2 hidden, 3 as it comes back, 0 while it's there
    int32_t pageStartFrame; // 0x124
    int32_t pageEndFrame;   // 0x128
    int32_t pageComesBack;    // 0x12C
    uint32_t page = ~0u;     // 0x130, the page: 0, 1 or 2, or -1 before the first
    float buttonDelay;       // 0x134, counts down; the buttons wait for it
    PitStopGarage* garage;      // 0x138, the garage
    Profile* player;         // 0x13C, the player
    AssetId pickedBlock;     // 0x140, the block picked
    int32_t foundFrames = 0; // 0x144, set once every named frame was found
    int32_t frames[kGaragePartsFrameCount]; // 0x148, the named frames
    char className[0x40];     // 0x1DC, the open class's name
    char sub1Name[0x40];      // 0x21C, the open grouping's name
    int32_t previewerFollows; // 0x25C, set while the previewer follows the lists
};

// The GaragePartsDisplay_ListClasses_c list (vtable 0x8215C808), 48 bytes on the Xbox; offsets in comments are the
// Xbox's.
struct GaragePartsDisplay_ListClasses : XuiClassList
{
    ~GaragePartsDisplay_ListClasses() override;               // 0x825BCCE0, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;      // XuiClassList_HandleMessageAndCount
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x825BCD40
    int32_t GetItemCount() override;                                  // the shared 0x824B11A0: itemCount

    PitStopGarage* garage;    // 0x1C, the garage
    Profile* player;       // 0x20, the player
    int32_t itemCount = 0; // 0x24, the item count
    char* className;       // 0x28, the display's
    char* sub1Name;        // 0x2C, likewise
};

// The GaragePartsDisplay_ListEntries_c list (vtable 0x8215C7A8), 52 bytes on the Xbox; offsets in comments are the
// Xbox's.
struct GaragePartsDisplay_ListEntries : XuiClassList
{
    ~GaragePartsDisplay_ListEntries() override;               // 0x825BD078, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;      // XuiClassList_HandleMessageAndCount
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x825BD160
    int32_t GetItemCount() override;                                  // the shared 0x824B11A0: itemCount

    PitStopGarage* garage;    // 0x1C, the garage
    Profile* player;       // 0x20, the player
    int32_t itemCount = 0; // 0x24, the item count
    int32_t level;         // 0x28, its level: 1 lists g_garageSub1Groups, 2 g_garageSub2Groups
    char* className;       // 0x2C, the display's
    char* sub1Name;        // 0x30, likewise
};

// The EditorDisplay_c scene (vtable 0x8215B328), 256 bytes on the Xbox; offsets in comments are the Xbox's.
struct EditorDisplay : UIScene
{
    EditorDisplay() : UIScene(59) {}
    int32_t OnInit(const void* data) override; // 0x825B3D80
    void* SaveState() override;                     // UIScene_SaveSceneIndex

    uint8_t unkB1[0xC0 - 0xB1];
    void* vehicleNameText = nullptr; // 0xC0, the "vehicleNameText"
    void* dialTitles[6] = {};        // 0xC4, the dials' title texts: power, ammo, fuel, weight, parts, strength
    void* dials[6] = {};             // 0xDC, the status dials: power, fuel, ammo, weight, parts, strength
    uint8_t unkF4[0xC];
};

// What the garage's guides and blueprints displays are opened with, 8 bytes on the Xbox.
struct GarageDisplayParams
{
    PitStopGarage* garage; // 0x00, the garage
    Profile* player;    // 0x04, the player
};

// The GarageGuidesDisplay_c scene (scene 64, vtable 0x8215BE90), 240 bytes on the Xbox; offsets in comments are the
// Xbox's.
struct GarageGuidesDisplay : UIScene
{
    GarageGuidesDisplay() : UIScene(64) {}
    ~GarageGuidesDisplay() override = default;                      // 0x825B9268, the deleting form
    int32_t OnInit(const void* data) override;                      // 0x825B92C0, data is a GarageDisplayParams
    void Update(float frameTime) override;                             // 0x825B93E0
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x825B9400
    void* OnNavigate(void* target, void* from) override;                  // 0x825B94A0

    uint8_t unkB1[0xC0 - 0xB1];
    void* backButton = nullptr;   // 0xC0, "backButton"
    void* guideButtons[5] = {};   // 0xC4, the guide buttons: building, further editing, painting, settings, game worlds
    void* optionsTitle = nullptr; // 0xD8, "GuidesOptionsTitle"
    float buttonDelay;            // 0xDC, counts down from 0.5; the back button waits for it
    PitStopGarage* garage;           // 0xE0, the garage
    Profile* player;              // 0xE4, the player
    uint8_t unkE8[8];
};

// The GarageBlueprintsDisplay_c scene (scene 63, vtable 0x8215BD30), 720 bytes on the Xbox; offsets in comments are
// the Xbox's.
struct GarageBlueprintsDisplay : UIScene
{
    GarageBlueprintsDisplay();                                      // 0x825B5510
    ~GarageBlueprintsDisplay() override;                            // 0x825B5648; 0x825B55F8 is the deleting form
    int32_t OnInit(const void* data) override;                      // 0x825B57D8, data is a GarageDisplayParams
    void Update(float frameTime) override;                             // 0x825B5AC0
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x825B5D00
    void* OnNavigate(void* target, void* from) override;                  // 0x825B7688

    uint8_t unkB1[0xC0 - 0xB1];
    void* optionsTitle = nullptr;   // 0xC0, "BlueprintsOptionsTitle"
    void* optionButtons[5] = {};    // 0xC4, the load, save, delete, new and templates buttons
    void* guidesTitle = nullptr;    // 0xD8, "GuidesTitleText"
    void* guideButtons[6] = {};     // 0xDC, the guide buttons: build parts 1 and 2, tips, settings, info, maintenance
    void* sharingTitle = nullptr;   // 0xF4, "SharingTitleText"
    void* outboxButton = nullptr;   // 0xF8, "OutboxButton"
    void* inboxButton = nullptr;    // 0xFC, "InboxButton"
    void* backButton = nullptr;     // 0x100, "backButton"
    void* workshopButton = nullptr; // 0x104, "workshopButton"
    float buttonDelay;              // 0x108, counts down from 0.5; the buttons wait for it
    PitStopGarage* garage;             // 0x10C, the garage
    Profile* player;                // 0x110, the player
    AssetId pickedBlueprint;        // 0x114, the blueprint the load vehicle display picked
    int32_t pickMode = 7;           // 0x118, what that display was opened for; 7 for nothing
    int32_t canSkipToWorkshop;      // 0x11C, set once the workshop can be skipped to
    int32_t guidesEnabled;          // 0x120, whether the guide buttons work
    uint8_t isSearchingInbox;       // 0x124, set while the inbox is searched
    char16_t saveName[64];          // 0x126, the name typed for a save
    char (*friendNames)[16] = nullptr;    // 0x1CC, the friends' names
    uint64_t* friendXuids = nullptr;      // 0x1D0, and XUIDs
    uint32_t friendCount = 0;             // 0x1D4, and count
    uint8_t outboxCounted;                // 0x1D8, set once the outbox is counted
    uint8_t outboxCountSucceeded;         // 0x1D9, and whether that worked
    int32_t pickedFriend;                 // 0x1DC, the friend picked
    uint8_t isSending;                    // 0x1E0
    int32_t replacedOutboxEntry;          // 0x1E4, the outbox entry picked to send over
    int32_t pickedInboxEntry;             // 0x1E8, the inbox entry picked
    int32_t firstInboxEntry = 0;          // 0x1EC, the first inbox entry listed
    uint16_t sendNameLength;              // 0x1F0, STRING_DATA: the length of sendName
    const char16_t* sendNameText;         // 0x1F2, and sendName
    PhotosVerifyResponse* verifyResponse; // 0x1F8, the profanity check's results
    uint32_t verifyResponseSize;          // 0x1FC, their size
    XOverlapped verifyOverlapped = {};    // 0x200, the profanity check's
    int32_t isVerifying = 0;              // 0x21C, set while it runs
    char16_t sendName[64];                // 0x220, the name being sent
    int32_t namePassed = 0;               // 0x2A0, set once the check passed
    void* sentBlueprint = nullptr;        // 0x2A4, the blueprint being sent
    int32_t sendState = 0;                // 0x2A8, the send's state
    uint32_t sponsorWaitSceneId = ~0u;    // 0x2AC, the wait-for-sponsor box's scene id
    uint32_t sponsorPromptSceneId = ~0u;  // 0x2B0, the sponsor's yes/no box's
    GarageBlueprintsDisplay** saveCallbackDisplay = nullptr; // 0x2B4, what the save's callback reports through
    std::atomic<int32_t> saveFinished = 0;                   // 0x2B8, set once the save is done
    int32_t saveSucceeded = 0;          // 0x2BC, and whether it worked
    uint32_t saveProgressSceneId = ~0u; // 0x2C0, the save's progress box's scene id
};

extern GarageBlueprintsDisplay* g_openBlueprintsDisplay; // the open blueprints display

// One mode's entry in the table at 0x820FF6F0, 88 bytes on the Xbox.
struct GarageModeName
{
    char textKey[40];   // 0x00, the text key
    char leftIcon[24];  // 0x28, the first icon's texture
    char rightIcon[24]; // 0x40, the second's
};

int32_t GarageModeDisplay_c_CreateInstance(void* object, void** instance); // 0x825B9758
int32_t GaragePreviewer_c_CreateInstance(void* object, void** instance);   // 0x825BD770
void GarageModeDisplay_c_SetMode(GarageModeDisplay* scene, PitStopGarage* garage, int32_t mode, int32_t lit,
                                 int32_t icons); // 0x825B9A90
// Shows the block and its count; with show set, a count of none shows noneRemainingIcon too.
void GaragePreviewer_c_SetBlock(GaragePreviewer* scene, const AssetId* block, bool show); // 0x825BDA70
// With show set and a block shown, shows its count, and noneRemainingIcon when that's none; otherwise hides both.
void GaragePreviewer_c_ShowCount(GaragePreviewer* scene, int32_t show); // 0x825BDD78
// The parts display's list classes, looked up on first use, each with the XuiList class.
extern void* g_garagePartsListEntriesBaseClass;
extern void* g_garagePartsListEntriesClass; // GaragePartsDisplay_ListEntries_c
extern void* g_garagePartsListClassesBaseClass;
extern void* g_garagePartsListClassesClass; // GaragePartsDisplay_ListClasses_c
XuiClassList* GaragePartsDisplay_ListEntries_c_FromHandle(void* object); // 0x825BAAD0
XuiClassList* GaragePartsDisplay_ListClasses_c_FromHandle(void* object); // 0x825BA9D8
// The entry's g_garageBlocks block, put in block when it's given, and the player's count of it.
int32_t GaragePartsDisplay_GetEntryBlockAndCount(int32_t index, Profile* player, AssetId* block); // 0x825BD0D8
void GaragePartsDisplay_c_ShowPage(GaragePartsDisplay* scene); // 0x825BBF80

// A list's focus notify data: the item moved to and the one moved from.
struct ListMoveData
{
    int32_t to;   // 0x00
    int32_t from; // 0x04
};

int32_t GaragePartsDisplay_c_CreateInstance(void* object, void** instance);             // 0x825BA8F0
int32_t GaragePartsDisplay_ListClasses_c_CreateInstance(void* object, void** instance); // 0x825BAA50
int32_t GaragePartsDisplay_ListEntries_c_CreateInstance(void* object, void** instance); // 0x825BAB48
void GaragePartsDisplay_UpdateListItemArrows(void* list, int32_t index, int32_t left, int32_t right); // 0x825BB440
// Takes a focus move: moving onto an item picks its grouping and shows its hint and block.
int32_t GaragePartsDisplay_c_OnFocusMoved(GaragePartsDisplay* scene, void* source, const ListMoveData* move,
                                         int32_t* handled); // 0x825BB4D0
void GaragePartsDisplay_c_OpenSelectedClass(GaragePartsDisplay* scene); // 0x825BB978
void GaragePartsDisplay_c_SelectSavedClass(GaragePartsDisplay* scene);  // 0x825BBA78
void GaragePartsDisplay_c_BackToClassList(GaragePartsDisplay* scene);   // 0x825BBBB8
void GaragePartsDisplay_c_OpenSelectedEntry(GaragePartsDisplay* scene); // 0x825BBCB0
void GaragePartsDisplay_c_BackToEntryList(GaragePartsDisplay* scene);   // 0x825BBDB0
// Hides the page; with pick set, the picked block goes to the garage and its mode 6.
void GaragePartsDisplay_c_HidePage(GaragePartsDisplay* scene, int32_t pick); // 0x825BBEA0
// Enables the items the player's tutorial allows, in the lists from the page given on.
void GaragePartsDisplay_c_UpdateEnabledItems(GaragePartsDisplay* scene, int32_t page); // 0x825BC120
// Moves the list's current item on to the nearest enabled one in the move's direction; whether there was one.
int32_t GaragePartsDisplay_c_SkipDisabledItems(GaragePartsDisplay* scene, void* const* list, int32_t* index,
                                                const ListMoveData* move); // 0x825BC610
void GaragePartsDisplay_c_SetListsBlockInput(GaragePartsDisplay* scene, int32_t take); // 0x825BC710
int32_t GaragePartsDisplay_c_PlayTimeline(GaragePartsDisplay* scene, int32_t from, int32_t to); // 0x825BC7F8
void GaragePartsDisplay_c_UpdateTransitions(GaragePartsDisplay* scene, const char16_t* frame); // 0x825BC860
void GaragePartsDisplay_c_PickSelectedBlock(GaragePartsDisplay* scene, void* list, AssetId* block); // 0x825BCC40
void GaragePartsDisplay_FillClassList(GaragePartsDisplay_ListClasses* list, PitStopGarage* garage, Profile* player,
                                      char* className, char* sub1); // 0x825BCF60
void GaragePartsDisplay_FillEntryList(GaragePartsDisplay_ListEntries* list, PitStopGarage* garage, Profile* player,
                                      int32_t level, char* className, char* sub1); // 0x825BD398
struct ComponentInfoEntry;
int32_t GaragePartsDisplay_c_OnComponentInfoClosed(void* data, int32_t setting, ComponentInfoEntry* component,
                                           int32_t closed); // 0x825BD698
void GaragePartsDisplay_SetListItemHighlight(XuiClassList* list, int32_t index, int32_t show); // 0x825BD710
void GaragePartsDisplay_c_RegisterClasses(); // 0x825BD4E0
int32_t EditorDisplay_c_CreateInstance(void* object, void** instance); // 0x825B3C78
// Swaps each title's text, a key, for its "editordisplay_" ingame text.
void EditorDisplay_c_LocalizeTexts(EditorDisplay* scene); // 0x825B3F10
void EditorDisplay_c_SetVehicleName(EditorDisplay* scene, const AssetId* blueprint); // 0x825B40E8
void EditorDisplay_c_SetStatusDials(EditorDisplay* scene, float power, float fuel, float ammo, float weight,
                                    int32_t blockCount, float strength); // 0x825B4198
int32_t GarageGuidesDisplay_c_CreateInstance(void* object, void** instance); // 0x825B91D0
void GarageGuidesDisplay_c_LocalizeTexts(GarageGuidesDisplay* scene);       // 0x825B9550
int32_t GarageBlueprintsDisplay_c_CreateInstance(void* object, void** instance); // 0x825B5490
void GarageBlueprintsDisplay_ShowNoProfileMessage(); // 0x825B6970, to the first player
