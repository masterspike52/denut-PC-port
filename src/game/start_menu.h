#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/inline_array.h"
#include "game/app.h"
#include "game/graphics_options.h"
#include "game/localization.h"
#include "game/scene_control_showdown.h"
#include "game/xui_list.h"

struct AudioSettings;
struct ControlSettings;
struct DisplaySettingsScene;
struct Profile;
struct MultiplayerSession;
struct GameWorld;

// The start menu scene (scene 78, vtable 0x82158240), 448 bytes on the Xbox; offsets in comments are the Xbox's.
struct StartMenu : UIScene
{
    StartMenu(); // 0x8259F418
    int32_t ProcessMessage(XuiMessage* message) override; // 0x8259F170
    int32_t OnInit(const void* data) override;            // 0x8259F6C8, data is the EntitySceneControlBanjoXHouseInterior
    void OnDestroy() override;                                  // 0x8259F550
    void Update(float frameTime) override;                   // 0x8259FDA8
    void OnTransitionIn() override;                       // 0x825A03F0
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x825A0458

    uint8_t unkB1[0xF];
    void* toolBarListControl = nullptr;     // 0xC0, "toolBarList"
    void* singlePlayerList = nullptr;       // 0xC4, "singlePlayerList", state 0's element
    void* multiPlayerList = nullptr;        // 0xC8, "multiPlayerList", state 1's
    void* controlSettingsControl = nullptr; // 0xCC, "controlSettingsList", state 4's
    void* photosAndVideosList = nullptr;    // 0xD0, "photosAndVideosList", state 3's
    void* titleText = nullptr;              // 0xD4, "titleText"
    void* subtitleText = nullptr;           // 0xD8, "subtitleText"
    void* aButton = nullptr;                // 0xDC, "aButton"
    void* yButton = nullptr;                // 0xE0, "yButton"
    void* backButton = nullptr;             // 0xE4, "backButton"
    void* rightShoulderButton = nullptr;    // 0xE8, "rightShoulderButton"
    void* leftButton = nullptr;             // 0xEC, "leftButton"
    void* rightButton = nullptr;            // 0xF0, "rightButton"
    void* menuBackdrop = nullptr;           // 0xF4, "menuBackdrop"
    void* cogs = nullptr;                   // 0xF8, "cogs"
    void* toolBarBackdrop = nullptr;        // 0xFC, "toolBarBackdrop"
    LocTextReader frontendText;             // 0x100, "frontend_loctext"'s "frontend" section
    int32_t menuMusic;                      // 0x124, the music pushed on the frontend world's stack, -1 for none
    int32_t isPagePending = 0;              // 0x128, set from a state change's camera cutscene till the page is shown
    int32_t isClosing = 0;                  // 0x12C, set once it's closing; StartMenu_SetState does nothing then
    int32_t isMovingSlider;                 // 0x130, set while a slider is moved
    int32_t haveSettingsChanged;            // 0x134, the settings changed: leaving them saves the player's game
    int32_t isPhotosBoxOpen = 0;            // 0x138, set while a photos page box or album is up
    uint32_t photoAlbumScene = kNoScene;       // 0x13C, the photo album scene (30)
    uint32_t replayAlbumScene = kNoScene;      // 0x140, the replay album scene (31)
    uint32_t audioSettingsScene = kNoScene;    // 0x144, the audio settings scene
    uint32_t displaySettingsScene = kNoScene;  // 0x148, the display settings scene
    uint32_t gameInformationScene;             // 0x14C, the game information scene
    uint32_t buttonBarScene = kNoScene;        // 0x150, the button bar scene
    uint32_t confirmOverwriteScene = kNoScene; // 0x154, the overwrite confirmation scene
    int32_t isIntroMovieListOpen;              // 0x158, set while the intro movie list is up
    AudioSettings* audioSettings;          // 0x15C, the audio settings scene
    DisplaySettingsScene* displaySettings; // 0x160, the display settings scene
    UIScene* gameInformation;              // 0x164, state 2's scene
    ControlSettings* controlSettings;      // 0x168, controlSettingsControl's instance
    float idleTimeLeft = 120.0f;   // 0x16C, the idle seconds left before the start screen comes back
    uint8_t choseOnline = 0;       // 0x170, the multiplayer choice was the online one
    uint8_t blocksStoragePicker = 0;            // 0x171
    uint8_t isBootedBoxOpen = 0;   // 0x172, set while the booted box is up
    uint8_t holdsBarForInvite = 0; // 0x173, set while it holds the button bar up for a pending invite
    InlineArray introMovies;       // 0x174, the intro movies offered: indices into the table at 0x82DA23C8
    uint8_t hasSave = 0;           // 0x188, the owner has a save on the storage
    uint8_t canContinue = 0;       // 0x189, and it started a game: continue is offered
    uint8_t unk18A[2];
    int32_t hasStartedSaveCheck = 0;  // 0x18C, set while the save check runs
    int32_t isSaveCheckDone = 0;      // 0x190, set once it's done
    int32_t didSaveLoad = 0;          // 0x194, the save loaded
    uint8_t hasShownJoinPartyBox = 0; // 0x198, set once the join-party box was shown
    uint8_t unk199[3];
    uint32_t joinPartyBox = kNoScene; // 0x19C, the join-party box
    XuiClassList* toolBarList;        // 0x1A0, toolBarListControl's instance
    int32_t currentState = 0;         // 0x1A4, the state: -1 the root, 0 to 6 its pages
    EntitySceneControlBanjoXHouseInterior* houseInterior = nullptr; // 0x1A8
    int32_t musicDelayFrames = 0;       // 0x1AC, frames before the music may be pushed again
    uint32_t storageWaitBox = kNoScene; // 0x1B0, the "wait for storage" box
    float storageWaitStartTime;         // 0x1B4, Time_SinceStartup when the wait began
    uint8_t isWaitingForStorage = 0;    // 0x1B8, set while the wait runs
    uint8_t unk1B9[7];

    // Not the Xbox's.
    int32_t wantsGraphics = 0;    // set once a button of the display settings is pressed, for the next update
    int32_t showsGraphics = 0;    // set while the game information scene lists the port's options
    int32_t startsOnGraphics = 0; // set to open the display settings on that button, when they come back
    GraphicsPage optionsPage = GraphicsPage::Options; // the page that button opens
};

// The "StartMenu_ToolBarList" list (vtable 0x821581E0), 32 bytes on the Xbox: the pages' icons.
struct StartMenu_ToolBarList : XuiClassList
{
    ~StartMenu_ToolBarList() override; // 0x825A0A10, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x825A0A70
    int32_t GetItemCount() override;                                         // 0x82CC58A8

    int32_t itemCount = 0; // 0x1C, the item count
};

// The "StartMenu_SinglePlayer" list (vtable 0x821585C8), 68 bytes on the Xbox: new game and continue.
struct StartMenu_SinglePlayer : XuiClassList
{
    StartMenu_SinglePlayer(); // 0x8259F258's construction
    ~StartMenu_SinglePlayer() override; // 0x825A2D38, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x82266690
    int32_t GetItemCount() override;                                         // 0x82CC58A8

    int32_t itemCount = 0;    // 0x1C, the item count
    LocTextReader frontendText; // 0x20, "frontend_loctext"'s "frontend" section
};

// The "StartMenu_MultiPlayer" list (vtable 0x82158320), 68 bytes on the Xbox: the online and offline contests.
struct StartMenu_MultiPlayer : XuiClassList
{
    StartMenu_MultiPlayer(); // 0x8259F2F8's construction
    ~StartMenu_MultiPlayer() override; // 0x825A1980, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x825A19F8
    int32_t GetItemCount() override;                                         // 0x82CC58A8

    int32_t itemCount = 0;    // 0x1C, the item count
    LocTextReader frontendText; // 0x20, "frontend_loctext"'s "frontend" section
};

// The "StartMenu_PhotosAndVideos_c" list (vtable 0x821584D8), 32 bytes on the Xbox.
struct StartMenu_PhotosAndVideos_c : XuiClassList
{
    ~StartMenu_PhotosAndVideos_c() override; // 0x825A2350, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x825A23A8
    int32_t GetItemCount() override;                                         // 0x82CC58A8

    int32_t itemCount = 0; // 0x1C, the item count
};

// The start screen (scene 79, vtable 0x82004560), 288 bytes on the Xbox: the logo and "press start".
struct StartScreen : UIScene
{
    StartScreen();           // 0x825A3300
    ~StartScreen() override; // 0x825A33E0, its deleting form
    int32_t OnInit(const void* data) override; // 0x825A3488
    void OnDestroy() override;                       // 0x825A3448
    void Update(float frameTime) override;        // 0x82272588

    uint8_t unkB1[0xF];
    void* logo = nullptr;                // 0xC0, "logo"
    void* aButtonIcon = nullptr;         // 0xC4, "aButtonIcon"
    void* aButtonText = nullptr;         // 0xC8, "aButtonText"
    void* copyrightText = nullptr;       // 0xCC, "copyrightText"
    void* developedByRareText = nullptr; // 0xD0, "developedByRareText"
    void* onlineWarningText = nullptr;   // 0xD4, "onlineWarningText"
    void* logoAsset;                     // 0xD8, the logo's texture asset
    void* logoTexture;                   // 0xDC, what XUI knows it by: "tex://logoTexture"
    int32_t hasNamedFrames = 0;          // 0xE0, set once every named frame was found
    int32_t targetFrame;                 // 0xE4, the named frame the timeline is playing to
    int32_t namedFrames[10];             // 0xE8, the named frames, as the kFrames table
    int32_t screenState = 3;             // 0x110, the state the entity steps; reaching targetFrame moves 0, 1 and 5 on
    uint8_t unk114[0xC];
};

extern uint32_t g_startMenuScene;        // the start menu's scene id, 0 while there's none
extern uint8_t g_isOnlineAwaitingSignIn; // set while the online multiplayer choice waits for the sign-in UI
extern int32_t g_hasStartMenuPageMoved;  // set once a toolbar page was moved to
extern StartScreen* g_startScreen; // the start screen while it's up
extern void* g_startMenuClass;                // the StartMenu class
extern void* g_startMenuBaseClass;            // the XuiScene class, with it
extern void* g_startMenuToolBarListClass;     // the StartMenu_ToolBarList class
extern void* g_startMenuToolBarListBaseClass; // the XuiList class, with it
extern void* g_singlePlayerListClass;         // the StartMenu_SinglePlayer class
extern void* g_singlePlayerListBaseClass;     // the XuiList class, with it
extern void* g_multiplayerListClass;          // the StartMenu_MultiPlayer class
extern void* g_multiplayerListBaseClass;      // the XuiList class, with it
extern void* g_startMenuPhotosListClass;      // the StartMenu_PhotosAndVideos_c class
extern void* g_startMenuPhotosListBaseClass;  // the XuiList class, with it

void StartMenu_SetState(StartMenu* menu, int32_t state); // 0x8259F940
void StartMenu_CloseConfirmOverwrite(StartMenu* menu);   // 0x825A27C8
void StartMenu_CloseDisplaySettings(StartMenu* menu);    // 0x825A0EB0
void StartMenu_CloseAudioSettings(StartMenu* menu);      // 0x825A0AD0
// Back to the root state, and the overwrite confirmation closed, unless the start menu is at state 0 or 1.
void FrontEnd_OnMenusRebuilt(); // 0x8255BA30

int32_t StartMenu_CreateInstance(void* object, void** instance);                   // 0x8259F0F0
int32_t StartMenu_ToolBarList_CreateInstance(void* object, void** instance);       // 0x8259F1D8
int32_t StartMenu_SinglePlayer_CreateInstance(void* object, void** instance);      // 0x8259F258
int32_t StartMenu_MultiPlayer_CreateInstance(void* object, void** instance);       // 0x8259F2F8
int32_t StartMenu_PhotosAndVideos_c_CreateInstance(void* object, void** instance); // 0x8259F398
int32_t StartScreen_CreateInstance(void* object, void** instance);                 // 0x825A3280
void StartMenu_RegisterClasses();                                                  // 0x822663D0

int32_t StartMenu_OnSelectionChanged(StartMenu* menu, void* source, const int32_t* data); // 0x825A0578
int32_t StartMenu_HandleToolbarPress(StartMenu* menu, void* source, uint8_t user);       // 0x825A06C0
void StartMenu_UpdateRoot(StartMenu* menu);                                          // 0x825A07F8
bool StartMenu_OnBootedMessageClosed(void* menu, Profile* player);                       // 0x825A0948
bool StartMenu_OnJoinPartyConfirmed(void* data, Profile* player);                        // 0x8259FCE0
int32_t StartMenu_HandleAudioSettingsPress(StartMenu* menu, void* source);               // 0x825A0BB8
void StartMenu_OpenAudioSettings(StartMenu* menu);                                       // 0x825A0CE0
void StartMenu_ShowControlSettings(StartMenu* menu);                                     // 0x825A0DD0
int32_t StartMenu_HandleDisplaySettingsPress(StartMenu* menu, void* source);             // 0x825A0F98
void StartMenu_OpenDisplaySettings(StartMenu* menu);                                     // 0x825A10C8
void StartMenu_OpenGameInformation(StartMenu* menu);                                     // 0x825A11C0
int32_t StartMenu_HandleMultiPlayerPress(StartMenu* menu, void* source);                 // 0x825A12D0
void StartMenu_UpdateMultiPlayer(StartMenu* menu);                                       // 0x825A13D8
void StartMenu_CheckMultiPlayerSave(StartMenu* menu, bool online);                       // 0x825A15E0
void StartMenu_OnMultiPlayerSaveLoaded(Profile* profile, uintptr_t menu, bool ok);       // 0x825A1738
bool StartMenu_ConfirmMultiPlayerSave(void* menu, Profile* player);                      // 0x825A1808
bool StartMenu_LaunchMultiPlayerFrontend(void* menu, Profile* player);                   // 0x825A18F0
bool StartMenu_OnNewGameAccepted(void* menu, Profile* player);                                // 0x825A1958
int32_t StartMenu_HandlePhotosAndVideosPress(StartMenu* menu, void* source);             // 0x825A1AB0
void StartMenu_OnPhotosClosed(void* menu);                                               // 0x825A1E58
void StartMenu_OnReplaysClosed(void* menu);                                              // 0x825A1EE8
int32_t StartMenu_OnIntroMoviePicked(void* menu, int32_t button, int32_t index, Profile* player); // 0x825A1F78
int32_t StartMenu_GetIntroMovieTitle(void* menu, int32_t index, Profile* player, char16_t* out,
                                     int32_t capacity);                                  // 0x825A2098
void StartMenu_ShowPhotosAndVideosMenu(StartMenu* menu);                                 // 0x825A20F0
void StartMenu_ShowPhotosPrivilegeError(StartMenu* menu);                                // 0x825A2200
void StartMenu_ShowNoProfileMessage(StartMenu* menu);                                    // 0x825A2270
bool StartMenu_OnErrorMessageClosed(void* menu, Profile* player);                        // 0x825A22E0
int32_t StartMenu_HandleSinglePlayerPress(StartMenu* menu, void* source);                // 0x825A2460
void StartMenu_OnContinueSaveLoaded(Profile* profile, uintptr_t menu, bool ok);          // 0x825A25D0
bool StartMenu_StartUnsavedGame(void* menu, Profile* player);                            // 0x825A2768
bool StartMenu_RestoreButtonBar(void* menu, Profile* player);                            // 0x825A2790
bool StartMenu_StartNewGame(bool save);                                             // 0x825A2880
void StartMenu_UpdateSinglePlayer(StartMenu* menu);                                      // 0x825A2980
void StartMenu_OnSinglePlayerSaveLoaded(Profile* profile, uintptr_t menu, bool ok);      // 0x825A2D28
void StartMenu_RequestNewGame(StartMenu* menu);                                      // 0x825A2DB0
bool StartMenu_StartNewGameIfSpace(StartMenu* menu, Profile* player);                     // 0x825A3020
bool StartMenu_EnterGame(void* menu, Profile* player);                    // 0x825A31E0

// The overwrite box's answer: confirming the first item checks the storage's space for a new game.
int32_t StartMenu_OnOverwriteChoicePicked(void* menu, int32_t button, int32_t index, Profile* player); // 0x825A3100
int32_t StartMenu_GetOverwriteChoiceText(void* context, int32_t index, Profile* player, char16_t* out,
                              int32_t capacity); // 0x825A3190

// Asks the first player, or the others, to sign in to Live with multiplayer allowed.
void Multiplayer_RequireOnlineSignIn(); // 0x82285BA0
// Whether the house's camera cutscene is done, or held.
bool StartMenu_IsHouseCameraDone(const EntitySceneControlBanjoXHouseInterior* house); // 0x824470C8
void EntitySceneControlBanjoXHouseInterior_PlayAttachmentAnim(EntitySceneControlBanjoXHouseInterior* house, int32_t index, int32_t on,
                                                              int32_t blend); // 0x82447130
// Whether a user in the party plays this title in a session.
bool MultiplayerSession_HasPartyUserInGame(const MultiplayerSession* party); // 0x826ADB40
// Sets the party up to join that user's session from the pad.
void MultiplayerSession_RequestJoinToPartyUser(MultiplayerSession* party, int32_t pad); // 0x826ADBD0
// Plays the start screen's timeline from one named frame to another, waiting for the state's.
int32_t EntitySceneControlBanjoXStartScreen_PlayTimeline(StartScreen* screen, int32_t start, int32_t end,
                                                         int32_t frame); // 0x825A36A0
void StartScreen_OnFrameReached(StartScreen* screen, const char16_t* frame); // 0x821B10D0
