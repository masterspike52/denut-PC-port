#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <list>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "core/asset_id.h"
#include "core/block_pool.h"
#include "game/achievements.h"
#include "game/camera.h"
#include "game/app.h"
#include "game/localization.h"
#include "game/match_slots.h"
#include "game/mp_menu_lists.h"
#include "game/multiplayer.h"
#include "game/network.h"

struct Profile;
struct MultiplayerSession;
struct GameWorld;
struct UIManager;
class UIManager_B4_318; // in game/mp_menu.h
class UIManager_B4_350; // in game/mp_menu.h

// The frontend callbacks FrontendUi_Init sets; they take g_frontendContext, which g_frontendCreateContext makes.
extern void* (*g_frontendCreateContext)();
extern void* dword_82E19A40;
extern void (*g_frontendOnUpdate)(void* unk, int32_t unk2); // FrontendUi_Init leaves it null
extern void (*g_frontendOnDraw)(void* unk); // nothing sets it; Game_shared_821D6F28 calls it
extern void* g_frontendContext;
extern bool (*g_frontendFilterMessage)(void* unk, void* message); // nothing sets it; true keeps the message from scenes
extern void (*g_frontendOnWorldInit)(void* unk);                  // EntitySceneControlFrontend_Init calls it
extern void (*g_frontendOnWorldDestroy)(void* unk);               // EntitySceneControlFrontend_Destroy calls it
extern void* dword_82E19A58;
extern void (*g_frontendCreateApp)(void* unk, App** app); // makes the app
constexpr int kFrontendSoundCount = 16;
extern uint32_t g_frontendSounds[kFrontendSoundCount]; // the frontend sound cues, from the "frontend_sfx" asset
void FrontendUi_Init(); // 0x823AE570
extern GameWorld* g_uiWorld; // the frontend world
extern int32_t g_uiPauseHolds;         // raised and lowered by the game; its first raise pushes state 3 on the worlds
extern int32_t g_previousUiPauseHolds; // g_uiPauseHolds as UI_Update last saw it
void Common_util_823AE8A0(); // 0x823AE8A0

using MessageBoxCallback = bool (*)(void* unk, Profile* owner);
// MessageBox_util_825CA040 keeps it at +0xE0 and calls it as (data, nullptr) when the box is replaced.
using MessageBoxNotify = MessageBoxCallback;
// The box's game tick calls it with its data and puts the string it fills in the text element.
using MessageBoxTextSource = void (*)(void* data, std::u16string* text);

// The Ingame_MsgBox_c (scene 6) and Frontend_MsgBox_c (scene 102) scenes, vtable 0x8215E940, 352 bytes on the
// Xbox; offsets in comments are the Xbox's.
struct MessageBoxScene : UIScene
{
    explicit MessageBoxScene(int32_t sceneIndex); // 0x825C9BB0
    ~MessageBoxScene() override = default;        // 0x825C9C60, the deleting form
    int32_t OnInit(const void* data) override;    // 0x825C9CB8
    void vf5() override;                          // 0x825C9ED8
    void vf6(float frameTime) override;           // 0x825CA120
    int32_t vf13(void* source, int32_t unk, uint8_t user) override; // 0x825CA310
    void OnPackageGone(uintptr_t) override {}     // 0x824E3AD0
    void vf19(uintptr_t world) override;          // 0x825C9F58

    uint8_t unkB1[0xF];
    int32_t showsButtons;        // 0xC0, MessageBox_util_825CA040 sets it
    void* firstData;             // 0xC4, the first button's data
    MessageBoxCallback onFirst;  // 0xC8, the first button's callback
    void* secondData;            // 0xCC
    MessageBoxCallback onSecond; // 0xD0, the second button's
    void* thirdData;             // 0xD4
    MessageBoxCallback onThird;  // 0xD8, the third button's
    void* notifyData;                  // 0xDC, notify's data
    MessageBoxNotify notify = nullptr; // 0xE0
    void* textSourceData = nullptr;    // 0xE4, textSource's data
    MessageBoxTextSource textSource = nullptr; // 0xE8, refills the text every game tick while set
    void* titleText = nullptr;    // 0xEC, the text element, "titleText"
    void* okButton = nullptr;     // 0xF0, "buttonOK"
    void* cancelButton = nullptr; // 0xF4, "buttonCancel"
    void* xButton = nullptr;      // 0xF8, "buttonX", the third button
    void* yButton = nullptr;      // 0xFC, "buttonY"
    void* otherButtons[12] = {};  // 0x100, the other pad buttons' elements, which do nothing
    int32_t closesNextTick = 0;   // 0x130, set to close the box on its next game tick
    uint32_t buttonBarScene = ~0u; // 0x134, the button bar scene Common_util_825553C8 opened
    int32_t isRaised = 0;          // 0x138, set while the box is raised
    int32_t hadFocus = 0;          // 0x13C, set when it had the focus as it was raised
    uint8_t focusUser = 0;         // 0x140, the user who had the focus
    uint8_t unk141[3];
    int32_t raisedButtonBar = 0; // 0x144, set when raising it raised the button bar's hideCount
    int32_t staysOpen = 0;       // 0x148, set when the show call's last argument is nonzero; vf19 leaves the box open
    int32_t isCovered = 0;       // 0x14C, set while another message box is on top; it raised hideCount
    int32_t enablesCancel;       // 0x150, MessageBox_util_825CA040 enables cancelButton while it's set
    uint8_t unk154[0xC];
};

int32_t Ingame_MsgBox_c_CreateInstance(void* object, void** instance);   // 0x825C9A90
int32_t Frontend_MsgBox_c_CreateInstance(void* object, void** instance); // 0x825C9B20
void Ingame_MsgBox_c_RegisterClasses();                                  // 0x825CA688

// The open data of scene 94, "frontend_multiplayer_matchstarting": a title, two choices, then each button's callback
// and its data. MultiplayerPrompts_ShowHostStartingMatchDialog fills it.
struct MatchStartingParams // 0x824D2300
{
    int32_t kind = 0;            // 0x00, 5 there
    std::u16string title;        // 0x04, the title
    std::u16string firstChoice;  // 0x20, the first choice
    std::u16string secondChoice; // 0x3C, the second
    struct
    {
        MessageBoxCallback callback = nullptr; // 0x00
        void* context = nullptr;               // 0x04
    } buttons[3];                              // 0x58
};

// What UI_QueueMessage queues; 48 bytes on the Xbox.
struct UIMessage
{
    int32_t id;
    std::string suffix;               // 0x04, UI_ShowMessage leaves it empty
    std::vector<std::u16string> args; // 0x20
};

// Per item of the multiplayer main menu: whether it's enabled. MultiPlayerMenu_MainMenu_c_FillItem reads them.
extern uint8_t g_mainMenuItemsEnabled[8];
// Per item of it: what it is; 4 shows the custom series' game count. MultiPlayerMenu_MainMenu_c_RebuildItems sets them.
extern int32_t g_mainMenuItemKinds[8];

// The busy screen, UIManager_B4::busyScreen, 56 bytes on the Xbox, Mem_Alloc'd by the menu's OnInit.
struct UIManager_B4_338
{
    // Its state: 0 coming in, 1 shown, 2 going out, 3 hidden; the series load/save panel takes presses only at 3
    // with isWanted clear.
    int32_t state = 3;       // 0x00
    int32_t isWanted = 0;    // 0x04, set while it's wanted up, as while UIManager's isBusy holds the menu
    int32_t framesFound = 0; // 0x08, set once its named frames were found
    int32_t frames[9] = {};  // 0x0C, the named frames, as off_82D8BB88 lists them
    void* busyScreen;        // 0x30, its "busyScreen" element, which takes the focus while it's up
    struct UIScene* menu;    // 0x34, the menu, whose player gets it
};
// Finds its frames once, then hands it the timeline's frame reached.
void BusyScreen_Update(UIManager_B4_338* busy); // 0x82571218
// Moves the state on at the frame reached: it loops while wanted and goes out once not.
void BusyScreen_HandleTimelineEvent(UIManager_B4_338* busy, const char16_t* frame); // 0x825712E8

// The tips box, UIManager_B4::tipsBox, 48 bytes on the Xbox, Mem_Alloc'd by the menu's OnInit.
struct UIManager_B4_33C
{
    int32_t state = 3;           // 0x00, its state: 0 coming in, 1 shown, 2 going out, 3 hidden
    int32_t isWanted = 0;        // 0x04, set while it's wanted up
    int32_t framesFound = 0;     // 0x08, set once its named frames were found
    int32_t frames[7] = {};      // 0x0C, the named frames, as off_82D8B884 lists them
    void* tipsBox;               // 0x28, its "tipsBox" element
    void* tipsBoxText = nullptr; // 0x2C, that one's "tipsBoxText"
};
// Finds its frames once, then hands it the timeline's frame reached.
void Class82150178_vf6_helper_825849F0(UIManager_B4_33C* tips); // 0x825849F0
// Moves the state on at the frame reached, playing the next transition.
void UsesStr_TipsBoxTransOutDone(UIManager_B4_33C* tips, const char16_t* frame); // 0x82584AC0

// The button bar's labels a scene gathers for Common_util_82555650, 224 bytes on the Xbox.
struct ButtonBarLabels
{
    ButtonBarLabels();  // 0x82568268
    ~ButtonBarLabels(); // 0x82568CC0

    std::string a;           // 0x00, A
    std::string b;           // 0x1C
    std::string x;           // 0x38
    std::string y;           // 0x54, Y
    std::string rightBumper; // 0x70
    std::string back;        // 0x8C
    std::string start;       // 0xA8
    std::u16string aText; // 0xC4
};
void Common_util_82568308(ButtonBarLabels* labels); // 0x82568308, empties them all

struct MultiPlayerMenu_GameInfo_c;   // game/mp_game_info.h
struct MultiPlayerMenu_StartLobby_c; // game/start_lobby.h

// A menu on the multiplayer menu's stack, 24 bytes on the Xbox: its list and the transitions it plays.
struct MultiPlayerMenuStackEntry
{
    int32_t state;           // 0x00, 0 from OnInit
    UIManager_B4_List* list; // 0x04, the list
    int32_t startFrame;      // 0x08, with endFrame and doneFrame the transitions: the push's, then the pop's
    int32_t endFrame;        // 0x0C, OnInit sets it and startFrame to 55
    int32_t doneFrame;       // 0x10
    int32_t isPopped;        // 0x14, set once it was popped
};
// Pushes the list with its three transitions and plays cue 6.
void MultiPlayerMenu_c_PushMenu(UIManager_B4* menu, UIManager_B4_List* list, int32_t startFrame, int32_t endFrame,
                                int32_t doneFrame); // 0x8256F100
// "mpfrontend_back" under another menu, else "mpfrontend_exit" while connected without links or
// "mpfrontend_leaveparty".
const char* MultiPlayerMenu_c_GetBackButtonKey(const UIManager_B4* menu); // 0x8256CCD8

struct SpeechBubble;
struct MultiplayerSceneStack;

constexpr int kMultiPlayerMenuStackSize = 5;
constexpr int kMultiPlayerMenuFrames = 55;

// The MultiPlayerMenu_c scene (vtable 0x82150178, scene 93), what UIManager::menu points to, 1520 bytes on the Xbox;
// offsets in comments are the Xbox's.
struct UIManager_B4 : UIScene
{
    UIManager_B4();           // 0x8256AD40
    ~UIManager_B4() override; // 0x8256B030, its deleting form 0x8256AFE0
    int32_t ProcessMessage(XuiMessage* message) override; // MultiPlayerResults::ProcessMessage's body
    int32_t OnInit(const void* data) override;            // 0x8256B150
    void vf5() override;                                  // 0x8256BEA8
    void vf6(float frameTime) override;                   // 0x8256CD40
    int32_t vf13(void* source, int32_t keyCode, uint8_t user) override; // 0x8256E7C0
    void* vf16(void* target, void* from) override;        // 0x8256F170
    void OnPackageGone(uintptr_t world) override;         // 0x8256C080, its world came: it sets itself up
    void vf19(uintptr_t world) override;                  // 0x8256C1E8, its world went

    uint8_t unkB1[0xF];
    void* backButton = nullptr;          // 0xC0, "backButton"
    void* bButton = nullptr;             // 0xC4, "bButton"
    void* xButton = nullptr;             // 0xC8, "xButton"
    void* yButton = nullptr;             // 0xCC, "yButton"
    void* rightShoulderButton = nullptr; // 0xD0, "rShoulderButton"
    void* startButton = nullptr;         // 0xD4, "startButton": enabled while startBlockers is clear
    void* upButton = nullptr;            // 0xD8, "upButton"
    void* downButton = nullptr;          // 0xDC, "downButton"
    void* dpadUpButton = nullptr;        // 0xE0, "dpadUpButton"
    void* dpadDownButton = nullptr;      // 0xE4, "dpadDownButton"
    void* mainMenuList = nullptr;        // 0xE8, "mainMenuList"; its NavRight goes to the list shown
    void* unkEC = nullptr;
    void* networkMenuList = nullptr;         // 0xF0, "networkMenuList"
    void* matchTypeMenuList = nullptr;       // 0xF4, "matchTypeMenuList"
    void* seriesTypeMenuList = nullptr;      // 0xF8, "privateSeriesTypeMenuList"
    void* matchmakingMenuList = nullptr;     // 0xFC, "matchMakingOptionMenuList"
    void* challengeMenuList = nullptr;       // 0x100, "specificChallengeMenuList"
    void* vehicleTypeMenuList = nullptr;     // 0x104, "vehicleTypeMenuList"
    void* teamPlayMenuList = nullptr;        // 0x108, "teamPlayMenuList"
    void* componentMenuList = nullptr;       // 0x10C, "componentOptionsMenuList"
    void* customSeriesMenuList = nullptr;    // 0x110, "privateCustomSeriesMenuList"
    void* customSeriesOptionsList = nullptr; // 0x114, "privateCustomSeriesOptionsMenuList"
    void* seriesChallengeMenuList = nullptr; // 0x118, "privateCustomSeriesChallengeMenuList"
    void* partyList = nullptr;               // 0x11C, "partyList"
    void* friendsList = nullptr;             // 0x120, "friendsList"
    void* unk124 = nullptr;
    void* startLobbyList = nullptr;               // 0x128, "startLobbyList"
    void* busyScreenElement = nullptr;            // 0x12C, "busyScreen"
    void* tipsBoxElement = nullptr;               // 0x130, "tipsBox"; the main menu list clears it as it goes
    void* entryInfoGroup = nullptr;               // 0x134, "gameEntryInfoGroup"
    void* subMenuCaption = nullptr;               // 0x138, "subMenuCaption"
    void* teamPlayCaption = nullptr;              // 0x13C, "teamPlayChoiceCaption"
    void* vehicleCaption = nullptr;               // 0x140, "vehicleChoiceCaption"
    void* componentCaption = nullptr;             // 0x144, "componentOptionsCaption"
    void* partyCaption = nullptr;                 // 0x148, "partyCaption", shown with the party list
    void* friendsCaption = nullptr;               // 0x14C, "friendsCaption", shown with the friends list
    void* networkCaption = nullptr;               // 0x150, "networkCaption"
    void* multiplayerTypeText = nullptr;          // 0x154, "multiplayerType"
    void* teamAndVehicleNavButton = nullptr;      // 0x158, "teamAndVehicleListNavigationButton"
    void* vehicleAndComponentNavButton = nullptr; // 0x15C, "vehicleAndComponentListNavigationButton"
    void* extraButtonInfoGroup = nullptr;         // 0x160, "extraButtonInfoGroup"
    SpeechBubble* joinBubble;                     // 0x164, the bubble of extraButtonInfoGroup's "join2PCaption"
    void* partyStatusTitle = nullptr;             // 0x168, "partyStatusTitle"
    void* partyStatusDetail = nullptr;            // 0x16C, "partyStatusDetail"
    void* partyStatusTime = nullptr;              // 0x170, "partyStatusTime"
    LocTextReader texts; // 0x174, its menu texts
    MultiPlayerMenuStackEntry menus[kMultiPlayerMenuStackSize]; // 0x198, the menus shown, the first at the bottom
    uint32_t menuCount = 0;                     // 0x210, how many
    int32_t unk214 = 0;
    int32_t framesFound = 0; // 0x218, set once its named frames were found
    int32_t frames[kMultiPlayerMenuFrames] = {}; // 0x21C, the named frames, as off_82D8BC08 lists them
    MultiPlayerMenu_MainMenu_c* mainMenu = nullptr; // 0x2F8, the main menu list; nothing runs without it
    UIManager_B4_2FC* networkMenu = nullptr;    // 0x2FC
    UIManager_B4_300* matchTypeMenu = nullptr;  // 0x300
    UIManager_B4_304* seriesTypeMenu = nullptr; // 0x304
    struct MultiPlayerMenu_SpecificChallengeMenu_c* challengeMenu = nullptr; // 0x308
    UIManager_B4_30C* matchmakingMenu = nullptr;  // 0x30C
    UIManager_B4_310* vehicleTypeMenu = nullptr;  // 0x310
    UIManager_B4_314* teamPlayMenu = nullptr;     // 0x314
    UIManager_B4_318* customSeriesMenu = nullptr; // 0x318
    MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c* customSeriesOptionsMenu = nullptr; // 0x31C
    struct MultiPlayerMenu_SpecificChallengeMenu_c* seriesChallengeMenu = nullptr;       // 0x320, the series' own
    UIManager_B4_324* componentMenu = nullptr; // 0x324
    UIManager_B4_List* previousRulesMenu = nullptr; // 0x328
    UIManager_B4_32C* party = nullptr;   // 0x32C
    UIManager_B4_330* friends = nullptr; // 0x330
    uint32_t partyListMode = 2; // 0x334, the party list mode: 0 friends, 1 party, 2 neither
    UIManager_B4_338* busyScreen = nullptr; // 0x338
    UIManager_B4_33C* tipsBox = nullptr;    // 0x33C
    MultiPlayerMenu_StartLobby_c* startLobby = nullptr; // 0x340
    MultiPlayerMenu_GameInfo_c* gameInfo = nullptr; // 0x344
    void* unk348 = nullptr;
    UIManager_B4_34C* entryInfo = nullptr; // 0x34C, the game entry info panel
    UIManager_B4_350* loadSave = nullptr;  // 0x350
    uint32_t gameInfoScene = 0xFFFFFFFFu; // 0x354, the "gameInfoScene" child's scene id
    uint8_t hasLeft = 0;        // 0x358, set, or isLeaving, the prompts make both parties leave with reason 35
    uint8_t isLeaving = 0;      // 0x359
    int32_t lobbyState = 3;     // 0x35C
    uint8_t wantsExit = 0;      // 0x360
    uint8_t hasExited = 0;      // 0x361
    uint8_t popsToMainMenu = 0; // 0x362, set when a series type is picked
    uint32_t leavePartyBox = 0xFFFFFFFFu;       // 0x364, a scene id 0x8256C670 closes
    uint32_t leaveMultiplayerBox = 0xFFFFFFFFu; // 0x368, likewise
    uint8_t isConfirmingLeave = 0; // 0x36C, Session_CanJoin returns false while set
    uint8_t offersStart = 0;       // 0x36D, set while the button bar offers start
    uint32_t buttonBarScene = 0xFFFFFFFFu; // 0x370, the button bar's scene id
    int32_t buttonBarKind = 0;             // 0x374, the bar's kind, 0 while closed
    void* mainMenuHighlight = nullptr;     // 0x378, "mainMenuBackdropHighlight"
    void* partyFriendsHighlight = nullptr; // 0x37C, "partyFriendsBackdropHighlight"
    void* focusedElement = nullptr;        // 0x380, the list the party list mode last moved the focus to
    int32_t buttonBarMode = 0;     // 0x384, the button bar's mode, 0 to 9
    uint8_t isFocusRegistered = 1; // 0x388, set while it's registered for the focus
    uint8_t showsMatchRules = 0;   // 0x389, set when the main menu pushes vehicleTypeMenu
    uint8_t showsCustomSeries = 0; // 0x38A, set when it pushes customSeriesMenu or customSeriesOptionsMenu
    uint8_t unk38B;
    char16_t menuText[0x100]; // 0x38C, the text MultiPlayerMenu_c_GetMenuText last looked up
    std::string tipKey;       // 0x58C, the tip key shown
    uint8_t tipPending = 0;   // 0x5A8, set while a tip waits to be shown
    uint64_t tipTime = 0xFFFFFFFF00000000ull; // 0x5B0, SystemClock milliseconds when the tip key changed
    int32_t partyPlayerCount = 0; // 0x5B8, the party's player count when last looked
    MultiplayerSceneStack* levelMenus; // 0x5BC, the frontend level's menu stack it's on
    uint8_t unk5C0 = 0;
    uint8_t unk5C1 = 0;
    uint8_t hasWorld = 1;    // 0x5C2, set while its world is there
    uint8_t welcomeDone = 0; // 0x5C3, UI_QueueMessage only queues messages 0 and 1 while it's clear
    int32_t welcomeKind = 65;   // 0x5C4, the welcome shown: 0 contest, 1 coop
    int32_t previousMusic = -1; // 0x5C8, the music entry on top of the active world's stack at OnInit, -1 for none
    uint8_t playsMusic = 0;     // 0x5CC
    int32_t dlcMessageBox = -1; // 0x5D0, the DLC message box Group8256DB38 shows, -1 for none
    uint8_t needsRebuild = 1; // 0x5D4, set by FrontEnd_RebuildMenus and UsesStr_playertwoareyousureguest_helper_8256E1B0
    uint8_t showsLobby = 0;   // 0x5D5, set while startLobby shows the challenge waiting for players
    uint8_t infoPageSet = 0;  // 0x5D6, set once gameInfo's page was set from the challenge size
    uint8_t unk5D7 = 0;
    uint8_t partyListChanged = 0; // 0x5D8, set once party's or friends' list changed
    uint32_t startBlockers = 0; // 0x5DC, why starting isn't allowed: flags 1 to 0x40, 0 when it is
    uint8_t partyWasLocked = 0; // 0x5E0, whether the party was locked when its caption was last set
};

int32_t MultiPlayerMenu_c_CreateInstance(void* object, void** instance); // 0x8256A308
void MultiPlayerMenu_RegisterClasses();                                  // 0x8256FF78
// Closes the scenes leavePartyBox, leaveMultiplayerBox and dlcMessageBox left open.
void Class82150178_shared_8256C670(UIManager_B4* menu); // 0x8256C670
void MultiPlayerMenu_c_CloseButtonMenu(UIManager_B4* menu); // 0x8256C700
// Gathers the button bar's labels for buttonBarMode, opening or closing the bar to suit.
void UsesStr_mpfrontend_gototesttrack(UIManager_B4* menu); // 0x8256C2C8
// Gives the list the user's focus on its current item, the first when it has none; false when it can't.
bool MultiPlayerMenu_c_FocusListSelection(UIManager_B4* menu, void* const* list); // 0x8256F820
// Looks the team play, vehicle and component option captions' texts up as keys in the menu's texts.
void MultiPlayerMenu_c_LocalizeTexts(UIManager_B4* menu); // 0x8256F5D0
// The user's focus moved: follows it with the button bar, the tip and the backdrop highlights.
void Class82150178_vf6_helper_8256C760(UIManager_B4* menu); // 0x8256C760
// Moves the top menu's transitions, and the start lobby's, on at the frame reached.
void MultiPlayerMenu_c_HandleTransitionEvent(UIManager_B4* menu, const char16_t* frame); // 0x8256F1E0
// Shows what the party is doing and for how long, for a party list shown to a connected host.
void MultiPlayerMenu_c_UpdatePartyStatusText(UIManager_B4* menu); // 0x8256E348
// A on a DLC item offers the DLC; the menus are refilled once the DLC count is known.
void UsesStr_PurchaseDLCQuery(UIManager_B4* menu); // 0x8256DDA8
// The leave party box's yes and no; the leave multiplayer box's yes and no.
bool Class82150178_vf13_callback(void* menu, Profile* owner);          // 0x8256F6F0
bool Class82150178_vf13_callback_8256F750(void* menu, Profile* owner); // 0x8256F750
bool Class82150178_vf13_callback_8256F768(void* menu, Profile* owner); // 0x8256F768
bool Class82150178_vf13_callback_8256F800(void* menu, Profile* owner); // 0x8256F800

// What UIManager::partyNotices holds, 48 bytes on the Xbox: a player who joined or left, for a notice. Its copy
// assignment is 0x824CEBC8.
struct UIManager_00
{
    std::string name;     // 0x00, the player's name
    uint8_t isLocal = 0;  // 0x1C, set for a local player
    uint8_t hasLeft = 0;  // 0x1D, set when the player left
    uint8_t isInGame = 0; // 0x1E, set for a player of the manager's slaveParty, the game's
    uint64_t addTime = 0; // 0x20, SystemClock milliseconds when it was added
    uint8_t isDone = 0;   // 0x28, set once its notice is done
    uint32_t colour = 0;  // 0x2C, the player's colour as 0xRRGGBBAA, 255 for none
};

// A friend's session the friends list shows, kept in UIManager::friendSessions, 128 bytes on the Xbox with its links;
// offsets in comments are the Xbox's.
struct UIManager_18
{
    XSessionInfo session;    // 0x00, its id first; a Live look-up fills in the host and key
    int32_t lookupState = 0; // 0x3C, the look-up: 0 to start, 1 running, 2 found, 3 not found
    MatchSearchRef lookup;       // 0x40, the look-up
    uint64_t probeTime = 0;      // 0x48, SystemClock milliseconds when probeState last settled
    int32_t probeState = 0;      // 0x50, the QoS probe: 0 to start, 1 running, 2 answered, 3 not
    int32_t lastProbeResult = 0; // 0x54, probeState as it last settled
    std::shared_ptr<LiveQosProbe> probe; // 0x58, the probe
    MatchSlots slots;      // 0x60, the slots the probe reported
    uint8_t gameFlags = 0; // 0x78, its constantFlags
    uint8_t partyBits = 0; // 0x79, its MultiplayerPrompts_util_824C66A8 bits
    int16_t version = 0;   // 0x7A, its protocol version
};

// UIManager::join, 100 bytes the constructor clears; offsets in comments are the Xbox's.
struct UIManager_D0
{
    UIManager* manager = nullptr; // 0x00, the manager
    uint8_t isWanted = 0;         // 0x04, set while a join is wanted
    uint8_t isLive = 0;           // 0x05, set for a Live session
    uint8_t updatesMenus = 0;     // 0x06, set to have UsesStr_FriendsCaption point the menus at the session
    uint8_t session[0x3C] = {};   // 0x07, the session's XSessionInfo, byte for byte
    int32_t slotId = 0;           // 0x44
    MatchSlots slots;             // 0x48, the party's slots, the slots asked for
    uint8_t gameFlags = 0;        // 0x60, the session's constantFlags
    uint8_t isForced = 0;         // 0x61, set when asked even for a session that kicked us
};

// XONLINE_FRIEND, 196 bytes, as XamEnumerate fills a friends enumerator's buffer.
#pragma pack(push, 4)
struct XOnlineFriend
{
    uint64_t xuid;
    char gamertag[16];      // 0x08
    uint32_t state;         // 0x18
    XnKid session;          // 0x1C
    uint32_t titleId;       // 0x24
    uint64_t userTime;      // 0x28
    XnKid invite;           // 0x30
    uint64_t inviteTime;    // 0x38
    uint32_t presenceLength; // 0x40
    char16_t presence[64];  // 0x44
};
#pragma pack(pop)
static_assert(sizeof(XOnlineFriend) == 196);

// A user's friends list, vtable 0x821447F8; 36 bytes on the Xbox. UIManager keeps one at +0x134.
class FriendList
{
public:
    explicit FriendList(MultiplayerSession* unk); // 0x824CFA98
    // Inlined by FriendsEnumerator's constructor.
    FriendList(MultiplayerSession* party, uint32_t user) : user(user), party(party) {}
    FriendList(const FriendList&) = default;
    virtual ~FriendList(); // 0x824CF928, slot 0: the deleting destructor

    uint32_t user = 0;                  // 0x04, the user
    MultiplayerSession* party;          // 0x08, the party
    std::vector<XOnlineFriend> friends; // 0x0C, the friends
};

// Enumerates a user's friends, vtable 0x821654E8; 100 bytes on the Xbox. A party keeps one per user.
class FriendsEnumerator
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    FriendsEnumerator(MultiplayerSession* party, uint32_t user); // 0x826A4688
    virtual ~FriendsEnumerator(); // 0x826A4778, the deleting destructor; the body is 0x826A47D0

    uint32_t user;             // 0x04, the user
    uint32_t firstFriend = 0;  // 0x08, the first friend to enumerate
    uint32_t maxFriends = 100; // 0x0C, the most friends to enumerate
    MultiplayerSession* party; // 0x10, the party
    uint32_t bufferSize = 0;   // 0x14, the buffer's size
    void* buffer = nullptr;    // 0x18, the buffer XamEnumerate fills
    XOverlapped overlapped{};  // 0x1C
    void* handle;              // 0x38, the enumerator's handle, -1 for none
    uint8_t isDone = 0;        // 0x3C, set once done
    FriendList friends;        // 0x40, the friends found
};
// Once the enumeration ends, fills friends and frees the buffer and handle.
void FriendsEnumerator_Poll(FriendsEnumerator* enumerator);    // 0x826A4858
void FriendsEnumerator_Release(FriendsEnumerator* enumerator); // 0x826A4948, once done

// Erases the friends whose state shares bits with mask when keep is clear, or shares none when it's set.
void FriendList_FilterByState(FriendList* list, uint32_t mask, bool keep); // 0x826A49B0
void FriendList_RemoveBySessionId(FriendList* list, const XnKid* id);      // 0x826A4AE8
void FriendList_RemoveByXuid(FriendList* list, const uint64_t* xuid);      // 0x826A4C38
void FriendList_RemoveOtherTitles(FriendList* list);                       // 0x826A4F78, keeps this title's
// Erases the list's friends whose XUID other has too.
void MatchSearch_vf23_helper_826A4D70(FriendList* list, const FriendList* other); // 0x826A4D70

// The friends in one session, 112 bytes on the Xbox; offsets in comments are the Xbox's.
struct FriendSessionGroup
{
    uint8_t isJoinable = 0;    // 0x00, set once the session was found with our protocol version
    XnAddr host{};             // 0x01, its host
    XnKey key{};               // 0x25, its key
    MatchSlots slots;          // 0x38, its slots
    uint8_t gameFlags = 0;     // 0x50, its constantFlags; the Xbox leaves it and partyBits unset in a new group
    uint8_t partyBits = 0;     // 0x51, its MultiplayerPrompts_util_824C66A8 bits
    uint8_t isUnreachable = 0; // 0x52, set when it couldn't be reached
    uint16_t version = 0;      // 0x54, its protocol version
    uint8_t hasVersion = 0;    // 0x56, set once version is known
    uint8_t wasInvited = 0;    // 0x57, set when one of its friends was sent an invite
    std::vector<XOnlineFriend> friends; // 0x58, the friends in it
};

// Friends grouped by the session they're in, vtable 0x821654EC, 28 bytes on the Xbox.
class FriendSessionList
{
public:
    virtual ~FriendSessionList(); // 0x826A50B0, the deleting form

    std::vector<FriendSessionGroup> groups; // 0x04
};
// Groups again the list's friends that are in a session.
void MatchSearch_vf23_helper_826A5110(FriendSessionList* groups, const FriendList* list); // 0x826A5110
FriendSessionGroup& MatchSearch_vf23_helper_826A5448(FriendSessionList* groups, uint32_t index); // 0x826A5448

// What UIManager::matchmaking points to, 72 bytes on the Xbox.
struct UIManager_168
{
    uint8_t startDialogShown = 0; // 0x00
    uint8_t wasStopped = 0;       // 0x01
    UIManager* manager;           // 0x04, the manager
    uint32_t searchesLeft = 0;  // 0x08, the searches left: 4 at MM STARTING, none left gives up
    uint64_t stateTime = 0;     // 0x10, SystemClock milliseconds when the match state last changed
    uint64_t waitDuration = 0;  // 0x18, how long to wait for others, in milliseconds
    uint32_t playersWanted = 0; // 0x20, the players still wanted when last looked
    uint8_t wasRanked = 0;      // 0x24, set when the last query made was ranked
    std::set<std::array<uint8_t, 8>> joinedMatches; // 0x28, their sessionIds; Group824D1940 empties it
};

// What UIManager::partyMove points to, 40 bytes on the Xbox.
struct UIManager_16C
{
    UIManager* manager;             // 0x00, the manager
    MultiplayerSession* party;      // 0x04, the manager's
    MultiplayerSession* slaveParty; // 0x08, likewise
    uint8_t wantsPartyUp = 0;       // 0x0C
    uint8_t offersPartyUp = 0;      // 0x0D, set when the results were stamped while WorldHook4_util_824D8C00 held
    uint64_t offerTime = 0;         // 0x10, SystemClock milliseconds when offersPartyUp was set
    uint8_t isMoving = 0;           // 0x18, set while the party is being taken to the match in targetSession
    uint8_t targetSession[8] = {};  // 0x19, that match's session id
    uint8_t moveSucceeded = 0;      // 0x21, set once the party's session turned out to be that match
    uint8_t moveEnded = 0;          // 0x22, set once the move ended
};

// UIManager_Get's manager, 0x82E2AF20 on the Xbox; offsets in comments are the Xbox's.
struct UIManager
{
    UIManager(MultiplayerSession* party, MultiplayerSession* slaveParty); // 0x824C4670
    ~UIManager();                                          // 0x824C4550

    std::vector<UIManager_00> partyNotices;          // 0x00
    std::list<UIManager_18> friendSessions;          // 0x18
    std::set<std::array<uint8_t, 8>> kickedSessions; // 0x34, the session ids of parties that kicked us
    uint64_t hostWaitStart = 0;                      // 0x58
    uint64_t joinWaitStart = 0;                      // 0x60
    uint64_t leaveDeclineTime = 0; // 0x68, SystemClock milliseconds when the leave box was last turned down
    uint8_t leaveBoxOpen = 0;      // 0x70, set while the leave box is up
    uint64_t leaveAcceptTime = 0;  // 0x78, SystemClock milliseconds when it was last agreed to
    uint32_t leaveBoxScene;        // 0x80, its scene id, -1 once it's closed; the constructor leaves it
    uint8_t isBusy = 0;            // 0x84
    uint8_t blocksMatch = 0;       // 0x85
    uint64_t unk88 = 0;
    uint8_t canStart = 1;  // 0x90
    uint8_t showsBusy = 0; // 0x91
    uint8_t isInLobby = 1; // 0x92
    uint8_t isCoop = 0;    // 0x93, set when the match type menu was at 4, the co-op one, as a match was made
    std::set<std::array<uint8_t, 8>> kickedMatches; // 0x94, likewise; 824CFF48 won't join a match listed here
    UIManager_B4* menu = nullptr;                   // 0xB4
    uint8_t leavesMultiplayer = 0;                  // 0xB8
    uint8_t isMenuOpen = 0;                         // 0xB9
    uint8_t createFailed = 0;                       // 0xBA
    uint8_t wasBooted = 0;     // 0xBB, set when the online step stops for UsesStr_playertwoareyousureguest
    uint8_t wasLive = 0;       // 0xBC, whether the "Party" party was on Live then
    uint8_t allowsLive = 1;    // 0xBD, GameCallback51 sets it before heading for the multiplayer frontend
    uint8_t isJoiningLive = 0; // 0xBE, set when a Live match was made from a join, until the session is up or lost
    MultiplayerSession* party;      // 0xC0, g_partyParty when it was made
    MultiplayerSession* slaveParty; // 0xC4, g_slaveParty likewise
    uint64_t partyJoinTime = 0; // 0xC8, a SystemClock millisecond time; messages 25 to 27 are dropped for 5 s after
    UIManager_D0 join; // 0xD0
    FriendList friends; // 0x134
    uint8_t isEnumeratingFriends = 0; // 0x158, set while the "Party" party enumerates friendsUser's friends
    int32_t friendsUser = 0;          // 0x15C, the user
    uint64_t friendsTime = 0;         // 0x160, SystemClock milliseconds when the last enumeration ended
    UIManager_168* matchmaking; // 0x168
    UIManager_16C* partyMove;   // 0x16C
    std::list<UIMessage> messages; // 0x170, the queued messages
    uint64_t rejoinTime = 0;    // 0x190, likewise, dropping messages 5, 6, 8, 9 and 49 to 60 for 8.25 seconds
    int32_t welcomeDialog = -1; // 0x198
    Camera fallbackCamera{}; // 0x1A0, the "CarparkFallbackCamera" the multiplayer menu looks through
    uint8_t wasPlayingAway = 0; // 0x270, the condition UsesStr_playertwoareyousureguest_helper_824CB370 last saw
    // 0x274: set while the "take your party with you" box is up, with the match it asked about after it.
    uint8_t takePartyBoxOpen = 0; // 0x274
    uint8_t askedSession[8] = {}; // 0x275, its session id
    uint8_t askedHost[0x24] = {}; // 0x27D, its host's addresses
    uint8_t askedKey[0x10] = {};  // 0x2A1, its key
    MatchSlots askedSlots;        // 0x2B4, its slots
    uint8_t askedIsLive = 0;      // 0x2CC, set for a Live match
    uint8_t askedGameFlags = 0;   // 0x2CD, its constantFlags
    uint8_t askedPartyBits = 0;   // 0x2CE, its MultiplayerPrompts_util_824C66A8 bits
    uint16_t askedVersion = 0;    // 0x2D0, its protocol version
    uint8_t askedIsForced = 0;    // 0x2D2, set to join it even if it kicked us
};

extern UIManager* g_uiManager; // set once UIManager_Get has made the manager
UIManager* UIManager_Get();    // 0x824C44D8, made on first use
// Puts fallbackCamera at the level's element of type 0x33, facing back along it, and adds it as viewport 0's camera.
void Class82150178_SetupCarparkFallbackCamera(UIManager* manager); // 0x824C9D20
// Takes the camera away and forgets the notices, the queued messages, the sessions and the session's other players.
void Class82150178_vf5_helper(UIManager* manager); // 0x824C9E40
bool Common_util_824CB450(); // 0x824CB450, whether a session player has userContentPrivilege or isBanned set
// Both parties online in state 5 and mode 2, the first hosted here with its matchType at most 1, and no session
// player with Common_util_824CB450's flags.
bool WorldHook4_util_824D8C00(const UIManager_16C* ui); // 0x824D8C00
void Class82154FB0_util(UIManager_16C* ui);              // 0x824D8CE8, the results scene's party up

// The Ingame_FullButtonMenu_c (scene 16) and Frontend_FullButtonMenu_c (scene 103) scenes, vtable 0x8215B840,
// 336 bytes on the Xbox; offsets in comments are the Xbox's.
struct FullButtonMenu : UIScene
{
    explicit FullButtonMenu(int32_t sceneIndex);  // 0x825B4C18
    ~FullButtonMenu() override = default;          // 0x825B4BC0, its deleting form
    int32_t OnInit(const void* data) override;    // 0x825B4CC8
    void vf6(float frameTime) override;           // 0x825B5020
    void RefreshLabels();                         // 0x825B50E8

    uint8_t unkB1[0xF];
    void* buttons[11] = {};  // 0xC0, the button elements
    void* labels[16] = {};   // 0xEC, their text elements
    uint8_t labelHidden[11]; // 0x12C, set while the button has no text
    uint8_t unk137;
    float emptyOpacity;    // 0x138, a button's opacity while it has no text
    uint8_t isCovered = 0; // 0x13C, set while a message box above it raised hideCount
    uint8_t unk13D[3];
    int32_t buttonSet;       // 0x140, the open params' buttons
    int32_t labelsRefreshed; // 0x144, set once the labels were refreshed
    uint8_t unk148[8];
};

int32_t Ingame_FullButtonMenu_c_CreateInstance(void* object, void** instance);   // 0x825B4AA0
int32_t Frontend_FullButtonMenu_c_CreateInstance(void* object, void** instance); // 0x825B4B30
void Ingame_FullButtonMenu_c_RegisterClasses();                                  // 0x825B5368

// The "XuiClass_FaceButtonMenu_c" control on "XuiControl" (vtable 0x82001418), 92 bytes on the Xbox; per button,
// 0x1000, 0x2000 and 0x4000 in order.
struct FaceButtonMenuControl
{
    static void* operator new(size_t size) noexcept { return Mem_Alloc(static_cast<uint32_t>(size)); }
    static void operator delete(void* block) { Mem_Free(block); }

    FaceButtonMenuControl();                            // 0x823B1240
    virtual int32_t ObjectProc(XuiMessage* message);    // UIScene's 0x823AF840, HandleMessage
    virtual int32_t HandleMessage(XuiMessage* message); // 0x823B1180
    virtual ~FaceButtonMenuControl() = default;         // 0x823B1360, the deleting form

    void* object = nullptr; // 0x04, its XUI object
    uint32_t unk08[3] = {};
    void* textures[3] = {};      // 0x14, the texture asset each button shows
    void* brushes[3] = {};       // 0x20, its XUI brush
    void* empOverlay;            // 0x2C, the "empbuttonoverlay" asset
    void* noAmmoOverlay;         // 0x30, "outofammobuttonoverlay"
    void* frozenOverlay;         // 0x34, "frozenbuttonoverlay"
    void* empBrush = nullptr;    // 0x38, their brushes, in that order
    void* noAmmoBrush = nullptr; // 0x3C
    void* frozenBrush = nullptr; // 0x40
    uint32_t unk44[3] = {};
    int32_t overlays[3] = {3, 3, 3}; // 0x50, each button's overlay: 0 out of ammo, 1 frozen, 2 EMP, 3 none
};
int32_t XuiClass_FaceButtonMenu_c_CreateInstance(void* object, void** instance); // 0x823AEFD8
int32_t Class82001418_ReleaseAssets(FaceButtonMenuControl* control);             // 0x823B13A8
extern void* g_faceButtonControlClass;     // the XuiClass_FaceButtonMenu_c class
extern void* g_faceButtonControlBaseClass; // the XuiControl class, with it

// The face button menu scene, FaceButtonMenu_c (vtable 0x82003FB8), 208 bytes on the Xbox.
struct FaceButtonMenu : UIScene
{
    FaceButtonMenu() : UIScene(15) {}
    int32_t OnInit(const void* data) override; // 0x825B43D0
    void* vf21() override;                     // Mem_Alloc_wrapper_825C9488

    uint8_t unkB1[0xF];
    void* buttonAssignments = nullptr; // 0xC0, its FaceButtonMenuControl's handle, the buttonAssignments element
};

void UI_Update(); // 0x823AE6C0
void Display_ApplyPendingMode(); // 0x823AE800
void UI_ShowMessage(UIManager* manager, int32_t id, const std::u16string& firstArg,
                    const std::u16string& secondArg); // 0x824C96D8
void UI_QueueMessage(UIManager* manager, UIMessage message); // 0x824C9760
void UI_ShowMessageId(UIManager* manager, int32_t id);       // 0x824C94F0
void UI_ShowMessageWithArg(UIManager* manager, int32_t id, const std::u16string& arg); // 0x824C9660
int32_t MessageBox_ShowYesNo(Profile* owner, void* world, const char16_t* text, const char* yes,
                             MessageBoxCallback onYes, void* yesData, const char* no, MessageBoxCallback onNo,
                             void* noData, MessageBoxNotify notify, void* notifyData, int32_t staysOpen); // 0x8255AFE8
int32_t MessageBox_ShowWithContext(Profile* owner, void* world, const char16_t* text, const char* first,
                                   MessageBoxCallback onFirst, void* firstData, const char* second,
                                   MessageBoxCallback onSecond, void* secondData, const char* third,
                                   MessageBoxCallback onThird, void* thirdData, int32_t staysOpen); // 0x8255B118
uint32_t Common_util_8255AE48(Profile* owner, void* world, const char16_t* text); // 0x8255AE48, a scene id
int32_t MessageBox_ShowOneButton(Profile* owner, void* world, const char16_t* text, const char* label,
                                 MessageBoxCallback onPress, void* data); // 0x8255AEE0
void MessageBoxes_Prune();                                       // 0x8255A850
void MessageBox_Register(uint32_t sceneId, Profile* owner);      // 0x8255B368
MessageBoxScene* GameApp_XuiObjectFromHandle(void* object);       // 0x8255A7D8
FullButtonMenu* Frontend_FullButtonMenu_c_FromHandle(void* object); // 0x82555350
uint32_t Common_util_825553C8(Profile* owner, int32_t buttons, uint8_t isMultiplayer); // 0x825553C8
void FullButtonMenu_SetLabel(FullButtonMenu* menu, const char* label, void** element, void** textElement,
                             uint8_t* hidden); // 0x825B5028
void ComponentSelection_util_82555430(uint32_t sceneId, int32_t show); // 0x82555430, shows or hides the button bar
// Label the button bar scene's A, B, X and Y buttons.
void Class8214D060_util_82555490(uint32_t sceneId, const char* label); // 0x82555490
void Class8214D060_util_82555500(uint32_t sceneId, const char* label); // 0x82555500
void Class8214D060_util_82555570(uint32_t sceneId, const char* label); // 0x82555570
void Class8214D060_util_825555E0(uint32_t sceneId, const char* label); // 0x825555E0
void Common_util_82555650(uint32_t sceneId, const char* a, const char* b, const char* x, const char* y,
                          const char* rightBumper, const char* start, const char* back); // 0x82555650
void MessageBox_util_825CA040(MessageBoxScene* box, MessageBoxCallback onFirst, void* firstData,
                              MessageBoxCallback onSecond, void* secondData, MessageBoxCallback onThird,
                              void* thirdData, MessageBoxNotify notify, void* notifyData); // 0x825CA040
void Common_shared_825C9F70(MessageBoxScene* box, MessageBoxCallback onFirst, void* firstData, int32_t enablesCancel,
                            MessageBoxNotify notify, void* notifyData); // 0x825C9F70
void Class8215E940_util_825CA518(MessageBoxScene* box);         // 0x825CA518
bool Dialog_StopCurrent(RingQueueHolder* queue, int32_t dialog); // 0x823F1030
struct Dialog* Dialog_FindById(RingQueueHolder* queue, int32_t id); // 0x823F0D48
void Dialog_ClearAll(RingQueueHolder* queue);                    // 0x823F0DE0
bool Common_util_823F0CC0(RingQueueHolder* queue, Profile* player); // 0x823F0CC0, messages the player's front dialog
void Dialog_PopFront(RingQueueHolder* queue);                    // 0x823F11D0
void Dialog_Release(RingQueueHolder* queue, struct Dialog* dialog); // 0x823EAE78
void Dialog_EndCutscene(struct Dialog* dialog);                  // 0x823EBA60
void WorldHook4_util_helper_823EBF50(struct Dialog* dialog);     // 0x823EBF50, lets go of its actors
struct DialogManager;
void WorldHook4_helper(DialogManager* dialogs);        // 0x821BA310, steps the dialog queue
struct GameWorld;
struct WorldMessage;
struct Entity;
DialogManager* Dialog_CreateManager(GameWorld* world);                      // 0x823F05B0
void Dialog_HandleMessage(DialogManager* dialogs, const WorldMessage* message);       // 0x823F06D8
void WorldHook1_callback_helper_823EBDD0(RingQueueHolder* queue, struct Dialog* dialog,
                                         const WorldMessage* message);                         // 0x823EBDD0
void WorldHook1_callback_helper_823EBB20(struct Dialog* dialog, Entity* entity);                // 0x823EBB20
bool Dialog_Update(RingQueueHolder* queue, struct Dialog* dialog, float frameTime); // 0x823EB4D8, true while one plays
void Dialog_Start(RingQueueHolder* queue, struct Dialog* dialog); // 0x823EB138
void Dialog_UpdateCurrentLine(struct Dialog* dialog, float frameTime); // 0x823EC060
void Dialog_Close(RingQueueHolder* queue, struct Dialog* dialog); // 0x823EC270
void Dialog_UpdateLine(struct DialogLine* line, struct Dialog* dialog, float frameTime); // 0x823ED208
int32_t Dialog_StartCutscene(struct DialogLine* line, struct Dialog* dialog);            // 0x823EF628, the line's state
int32_t WorldHook4_helper_823EF9B0(struct DialogLine* line, float frameTime);           // 0x823EF9B0, the line's state
int32_t WorldHook4_helper_823EFF98(struct DialogLine* line, float frameTime);           // 0x823EFF98, the line's state
void WorldHook4_helper_823EC378(struct Dialog* dialog, struct DialogLine* line); // 0x823EC378, the skip
void WorldHook4_helper_823ECF48(struct Dialog* dialog, struct DialogBoxMotion* motion, float frameTime); // 0x823ECF48
bool Dialog_GetSideOnCamLocatorPos(struct Dialog* dialog, struct ModelInstance* model, int32_t index,
                                   struct DialogSceneView* view, Vec4* out, float scale); // 0x823ECE18
void WorldHook4_shared_823EBC80(struct Dialog* dialog, bool first, struct Dialog_100_00* actor,
                                struct ModelInstance* model); // 0x823EBC80
void WorldHook4_shared_helper_823ECC98(struct Dialog* dialog, bool first, struct Dialog_100_00* actor,
                                       struct ModelInstance* model); // 0x823ECC98
bool WorldHook4_helper_823E9708(const struct Dialog_100_00* actor, int32_t set, const uint32_t** talk,
                                const uint32_t** after);                                // 0x823E9708
void WorldHook4_shared_823ECBC8(struct Dialog* dialog);                                 // 0x823ECBC8
void WorldHook4_helper_823EC4C8(struct DialogLine* line, struct Dialog* dialog);        // 0x823EC4C8
void WorldHook4_helper_823EC858(struct DialogLine* line, struct Dialog* dialog, float frameTime); // 0x823EC858
int32_t Dialog_UpdateSpeechLine(struct DialogLine* line, struct Dialog* dialog, float frameTime); // 0x823EE400
int32_t WorldHook4_helper_823EE4E8(struct DialogLine* line, struct Dialog* dialog); // 0x823EE4E8, state 0
int32_t WorldHook4_helper_823EE6A0(struct DialogLine* line, struct Dialog* dialog); // 0x823EE6A0, state 1
int32_t WorldHook4_helper_823EE760(struct DialogLine* line, struct Dialog* dialog); // 0x823EE760, state 2
int32_t WorldHook4_helper_823EF2B8(struct DialogLine* line, struct Dialog* dialog); // 0x823EF2B8, state 4
int32_t WorldHook4_helper_823EF460(struct DialogLine* line, struct Dialog* dialog); // 0x823EF460, state 5
int32_t WorldHook4_helper_823EF530(struct DialogLine* line, struct Dialog* dialog); // 0x823EF530, state 8
void WorldHook4_callback(struct Dialog* dialog, struct DialogLine* line);          // 0x823EF5F8
int32_t WorldHook4_helper_823EE820(struct DialogLine* line, struct Dialog* dialog, float frameTime); // 0x823EE820
int32_t WorldHook4_helper_823EEB68(struct DialogLine* line, struct Dialog* dialog, float frameTime); // 0x823EEB68
void Dialog_SkipToNextPage(struct DialogLine* line, struct Dialog* dialog);                    // 0x823EEC58
void Dialog_AdvanceText(struct DialogLine* line, struct Dialog* dialog, float frameTime);      // 0x823EECF8
float Dialog_GetCharDelay(const struct Dialog* dialog, char16_t c);                           // 0x823EF1B8
int32_t Dialog_CountPageChars(const struct DialogLine* line);                                 // 0x823EFA98
void Dialog_RefreshRevealedText(struct Dialog* dialog, const struct DialogLine* line);        // 0x823EFBF8
void Dialog_ShowPage(struct Dialog* dialog, struct DialogLine* line);                         // 0x823EFCA0
uint32_t Dialog_GetPressedChoiceButton(const struct DialogLine* line, const struct Dialog* dialog); // 0x823EFEB8
int32_t WorldHook4_helper_823F0030(struct Dialog* dialog, struct DialogLine* line, bool sameSpeaker,
                                   struct DialogLine* next, bool typeAll);                    // 0x823F0030
float Dialog_GetPageHoldTime(const struct DialogLine* line);                                  // 0x823F0100

// Queues a dialog asset by priority; -1 when it can't be. Text fills the %s of its lines, parts split by '|';
// skipIfQueued set, a dialog already queued only takes the next id.
using DialogCallback = void (*)(void* dialog);
int32_t Common_util_823F0890(RingQueueHolder* queue, const uint32_t* dialogId, class SceneListObject* object,
                             Profile* profile, const char* suffix, int32_t popsWhenClosed, DialogCallback callback, int32_t ownScene,
                             const char16_t* text, int32_t holdsWorld, int32_t skipIfQueued, int32_t scene,
                             int32_t scene2); // 0x823F0890
bool Dialog_IsAssetQueued(RingQueueHolder* queue, const uint32_t* id); // 0x823F1268
bool Common_util_821B4678(const RingQueueHolder* queue);               // 0x821B4678, the front dialog plays a line
// Clears the timers of dialogs of no lower priority and drops those dialogs.
void Class82150178_util(RingQueueHolder* queue, uint32_t priority); // 0x823F0E98
// Whether the asset's lines may replace the dialog's remaining ones: both allow it, online its priority is no
// lower, and every line has the playing line's speaker.
bool Group823EB758(const struct Dialog* dialog, const struct DialogHeaderRecord* asset); // 0x823EB758
void Dialog_ReplaceRemainingLines(RingQueueHolder* queue, struct Dialog* dialog, const struct DialogHeaderRecord* asset,
                                  const char* suffix, const char16_t* text); // 0x823EB820
void Dialog_Init(RingQueueHolder* queue, struct Dialog* dialog, const uint32_t* id, class SceneListObject* object,
                 uint32_t slot, const char* suffix, int32_t popsWhenClosed, DialogCallback callback, uint8_t ownScene,
                 const char16_t* text, int32_t dialogId, int32_t holdsWorld, uint32_t scene,
                 uint32_t scene2); // 0x823EAB38
void Dialog_InitLine(struct DialogLine* line, struct Dialog* dialog, RingQueueHolder* queue,
                     const struct DialogRecord* record); // 0x823ED128
void Dialog_InitSpeechLine(struct DialogLine* line, struct Dialog* dialog, RingQueueHolder* queue,
                           const struct DialogSpeechRecord* record); // 0x823ED588
void Group823EAB38_823EF748(struct DialogLine* line, struct Dialog* dialog, RingQueueHolder* queue,
                            const struct DialogPairRecord* record); // 0x823EF748
struct Entity* UsesStr_dialog_helper(struct Dialog* dialog, uint32_t slot); // 0x823EBBC8
void UsesStr_dialog_helper_823EC6D0(struct Dialog* dialog, uint32_t slot); // 0x823EC6D0

// The pause scene, scene 24; offsets in comments are the Xbox's.
struct PauseScene : UIScene // 0x8255B598
{
    uint8_t unkB1[0xDF];
    uint32_t childScene; // 0x190, a child scene PauseMenu_Close closes first, instead of the pause scene
};

extern uint32_t g_pauseScene;          // the pause scene's id, -1 while it's closed
extern int32_t g_pauseMenuClosing;     // PauseMenu_Open clears it, PauseMenu_Close sets it
extern uint32_t g_pauseMenuCloseFrame; // g_frameCount when PauseMenu_Close last ran
extern void* g_pauseMenuTarget;        // what PauseMenu_Open last opened the pause scene on

void* Audio_PlayCueFromTable(const uint32_t* table, int32_t index); // 0x8255BED0
int32_t Common_util_8255BF18(const uint32_t* table, GameWorld* world); // 0x8255BF18
void PauseMenu_Open(void* target, Profile* player);     // 0x8255B428
void PauseMenu_Close(Profile* player, int32_t destroy); // 0x8255B598
Profile* WorldHook4_util_8255B7E8();                    // 0x8255B7E8
void XuiElement_SetTextColor(void* const* element, uint32_t colour); // 0x8254AFD0, an RGBA colour

// Message 2016's data, a control's text: 40 bytes on the Xbox.
struct XuiSetTextData
{
    uint32_t itemIndex; // 0x00
    uint32_t unk04;
    uint32_t isItem;      // 0x08
    const char16_t* text; // 0x0C, the text
    uint8_t unk10[0x18];
};

// Message 2018's data, a control's image: 28 bytes on the Xbox.
struct XuiSetImageData
{
    uint32_t itemIndex;   // 0x00
    uint32_t association; // 0x04
    uint32_t isItem;      // 0x08
    uint8_t unk0C[4];
    const char16_t* path; // 0x10, the image's path
    uint32_t unk14;
    uint32_t unk18;
};

void AudioSettings_util_helper(XuiMessage* message, XuiSetImageData* data, const char16_t* path); // 0x8254B208, XM 2018
// Gives a volume slider its kind's text and icon: 0 music, 1 sfx, 2 speech. The icon loads with its first user.
void AudioSettings_util(void* const* slider, int32_t kind); // 0x8254B270
void AudioSettings_util_8254B348(int32_t kind);             // 0x8254B348, lets the icon go with its last user
