#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/asset_id.h"
#include "game/app.h"
#include "game/graphics_options.h"
#include "game/net_message.h"
#include "game/xui_list.h"

struct AudioSettings;
struct ControlSettings;
struct DisplaySettingsScene;
struct GameInformation;
class MultiplayerObject;
struct Profile;
struct GameWorld;
struct Pause_PlayerList;
struct Pause_ToolBarList;

// The Pause scene (scene 24, vtable 0x82155C60), 544 bytes on the Xbox, without a destructor of its own: a toolbar of
// pages over the collectables' counts. Offsets are the Xbox's.
struct Pause : UIScene
{
    Pause(); // 0x8258B948
    int32_t ProcessMessage(XuiMessage* message) override; // 0x8258B6C0
    int32_t OnInit(const void* data) override;            // 0x8258C010
    void vf5() override;                                  // 0x8258BE08
    void vf6(float frameTime) override;                   // 0x8258C7C0
    void OnTransitionIn() override;                       // 0x8258C7E8
    void OnTransitionOut(bool unk) override;              // 0x8258C8A8
    int32_t vf13(void* source, int32_t key, uint8_t user) override; // 0x8258C948

    uint8_t unkB1[0xF];
    void* toolBarListControl = nullptr;     // 0xC0, "toolBarList"
    void* titleText = nullptr;              // 0xC4, "titleText", the page's name
    void* subtitleText = nullptr;           // 0xC8, "subtitleText"
    void* subSubtitleText = nullptr;        // 0xCC, "subSubtitleText"
    void* noteText = nullptr;               // 0xD0, "noteText"
    void* jiggyText = nullptr;              // 0xD4, "jiggyText"
    void* ttText = nullptr;                 // 0xD8, "ttText"
    void* jinjoTexts[6] = {};               // 0xDC, "redJinjoText", green, blue, yellow, pink, orange
    void* pausedText = nullptr;             // 0xF4, "pausedText"
    void* aButton = nullptr;                // 0xF8, "aButton"
    void* xButton = nullptr;                // 0xFC, "xButton"
    void* backButton = nullptr;             // 0x100, "backButton"
    void* startButton = nullptr;            // 0x104, "startButton"
    void* leftButton = nullptr;             // 0x108, "leftButton"
    void* rightButton = nullptr;            // 0x10C, "rightButton"
    void* dummyButton = nullptr;            // 0x110, "dummyButton"
    void* unk114 = nullptr;                 // 0x114
    void* unk118 = nullptr;                 // 0x118
    void* gameSettingsList = nullptr;       // 0x11C, "gameSettingsList"
    void* photosAndVideosList = nullptr;    // 0x120, "photosAndVideosList"
    void* controlSettingsControl = nullptr; // 0x124, "controlSettingsList"
    void* playerListControl = nullptr;      // 0x128, "playerList"
    void* mapControl = nullptr;             // 0x12C, "map"
    void* controllerNumberIcon = nullptr;   // 0x130, "controllerNumberIcon"
    void* subtitleBackdrop = nullptr;       // 0x134, "subtitleBackdrop"
    void* toolBarBackdrop = nullptr;        // 0x138, "toolBarBackdrop"
    void* backdrop = nullptr;               // 0x13C, "backdrop"
    void* jinjoIcons[6] = {};               // 0x140, "redJinjoIcon" to "orangeJinjoIcon", as jinjoTexts
    void* noteIcon = nullptr;               // 0x158, "noteIcon"
    void* jiggyIcon = nullptr;              // 0x15C, "jiggyIcon"
    void* ttIcon = nullptr;                 // 0x160, "ttIcon"
    void* mapPlayerArrow = nullptr;         // 0x164, "mapPlayerArrow"
    void* mapNorthArrow = nullptr;          // 0x168, "mapNorthArrow"
    void* mainCogs = nullptr;               // 0x16C, "mainCogs"
    void* mapIndicatorGroup = nullptr;      // 0x170, "mapIndicatorGroup"
    Pause_PlayerList* playerList = nullptr;          // 0x174, playerListControl's instance
    DisplaySettingsScene* displaySettings = nullptr; // 0x178, the display page's scene
    AudioSettings* audioSettings = nullptr;          // 0x17C, the audio page's
    GameInformation* gameInformation = nullptr;      // 0x180, the game information page's
    ControlSettings* controlSettings = nullptr;      // 0x184, controlSettingsControl's instance
    int32_t pauseMusic = -1;                     // 0x188, the pause music pushed on the frontend world's stack
    uint32_t unk18C = kNoScene;                  // 0x18C
    uint32_t componentSelectionScene = kNoScene; // 0x190, the ComponentSelection scene
    uint32_t photoAlbumScene = kNoScene;         // 0x194, the photo album scene (30)
    uint32_t replayAlbumScene = kNoScene;        // 0x198, the replay album scene (31)
    uint32_t displaySettingsScene = kNoScene;    // 0x19C, the display settings scene
    uint32_t audioSettingsScene = kNoScene;      // 0x1A0, the audio settings scene
    uint32_t gameInformationScene = kNoScene;    // 0x1A4, the game information scene
    uint32_t savingBoxScene = kNoScene;          // 0x1A8, the "saving" box
    uint32_t buttonBarScene = kNoScene;          // 0x1AC, the button bar scene
    Pause_ToolBarList* toolBarList = nullptr; // 0x1B0, toolBarListControl's instance
    int32_t firstPage = 0;             // 0x1B4, the page it opens on
    int32_t currentPage = 0;           // 0x1B8, the page shown: g_pausePages's entries
    int32_t unk1BC = 0;                // 0x1BC
    int32_t isMovingSlider = 0;        // 0x1C0, set while a slider is moved; left and right are the slider's then
    int32_t hasComponents = 0;         // 0x1C4, set while the owner's ride has blocks for ComponentSelection
    int32_t isClosing = 0;             // 0x1C8, set once it's closing; pages don't change then
    int32_t hasGameSettingsPage = 0;   // 0x1CC, set while the game settings page is offered
    int32_t isBackBlocked = 0;         // 0x1D0, set while a slider is moved; back doesn't close then
    int32_t holdsMultiplayerTimer = 0; // 0x1D4, set while it holds the multiplayer timer
    float mapWidth = 0.0f;             // 0x1D8, the map's width
    float mapHeight = 0.0f;            // 0x1DC, and height
    float mapCentreX = 0.0f;           // 0x1E0, its centre across
    float mapCentreY = 0.0f;           // 0x1E4, and down
    void* controllerNumbersAsset = nullptr; // 0x1E8, the "controllernumbers" texture asset
    void* controllerTextures[4] = {};       // 0x1EC, what XUI knows its four controller textures by
    uint8_t holdsGamePaused = 0; // 0x1FC, set while it holds the game paused
    uint8_t holdsMapScene = 0;   // 0x1FD, set while it holds up the owner's map scene
    uint8_t unk1FE[2];
    int32_t replayToReplace = -1;    // 0x200, the replay album entry to save over, -1 for a new one
    int32_t isSavingReplay = 0;      // 0x204, set while a replay saves
    int32_t isReplaySaveDone = 0;    // 0x208, set once it's saved
    int32_t replaySaveSucceeded = 0; // 0x20C, whether it succeeded
    float savingBoxTime = 0.0f;      // 0x210, the "saving" box's time left before the result shows

    // Not the Xbox's.
    int32_t wantsGraphics = 0; // set once the display page's graphics button is pressed; the next update opens them
    int32_t showsGraphics = 0; // set while the game information page lists the graphics options
};

// The "Pause_ToolBarList" list (vtable 0x82155C00), 32 bytes on the Xbox: the pages' icons.
struct Pause_ToolBarList : XuiClassList
{
    ~Pause_ToolBarList() override; // 0x8258D348, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x8258D3A8
    int32_t vf12() override;                                         // 0x82CC58A8

    int32_t itemCount = 0; // 0x1C, the item count
};

// The "Pause_GameSettingsMenuList" list (vtable 0x82155FB8), 72 bytes on the Xbox: g_pauseGameSettings's entries.
struct Pause_GameSettingsMenuList : XuiClassList
{
    ~Pause_GameSettingsMenuList() override; // 0x8258E8A0, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x8258E8F8
    int32_t vf12() override;                                         // 0x82CC58A8

    int32_t itemCount = 0; // 0x1C, the item count
    uint8_t unk20[0x28];
};

// The "Pause_PhotosAndVideosMenuList" list (vtable 0x82156160), 72 bytes on the Xbox: g_pausePhotoEntries's entries.
struct Pause_PhotosAndVideosMenuList : XuiClassList
{
    ~Pause_PhotosAndVideosMenuList() override; // 0x8258FAD0, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x8258FB28
    int32_t vf12() override;                                         // 0x82CC58A8

    int32_t itemCount = 0; // 0x1C, the item count
    uint8_t unk20[0x28];
};

// A row of the pause player list, 64 bytes on the Xbox. Offsets are the Xbox's.
struct PausePlayerListEntry
{
    std::u16string gamertag;            // 0x00, its gamertag
    NetObjKey playerKey = kNoNetObjKey; // 0x1C, the player's
    uint8_t unk24[4];
    uint64_t xuid = 0;        // 0x28, the XUID, set as the row is filled
    uint32_t colour = 0;      // 0x30, the colour
    uint8_t hasGamercard = 0; // 0x34, set while it has a gamercard to show
    uint8_t hasColour = 0;    // 0x35, set while the player has a colour
    uint8_t unk36[2];
    int32_t voiceIcon = 0;              // 0x38, its voice icon: 0 none, 1 quiet, 2 speaking, 3 muted
    uint8_t unk3C[4];
};

// The "Pause_PlayerList" list (vtable 0x821561C0), 76 bytes on the Xbox: the game's players with their voice icons.
struct Pause_PlayerList : XuiClassList
{
    Pause_PlayerList();           // 0x8258FC10
    ~Pause_PlayerList() override; // 0x8258FCC0, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x8258FD28
    int32_t vf12() override;                                         // 0x82CC58A8
    // A press on the row: 0x5803 shows the gamercard, 0x5840 mutes or unmutes; whether it took the key.
    virtual int32_t HandleItemAction(int32_t index, int32_t key, uint8_t user); // 0x825907F8

    int32_t itemCount = 0;         // 0x1C, the item count
    AssetId voiceIcon = 0;         // 0x20, "multiplayer_voiceicon"
    AssetId voiceSpeakingIcon = 0; // 0x24, "multiplayer_voicespeakingicon"
    AssetId muteIcon = 0;          // 0x28, "multiplayer_muteicon"
    AssetId trueskillIcon = 0;     // 0x2C, "multiplayer_trueskillicon"
    uint8_t listsParty = 0;        // 0x30, set while it lists g_partyParty's party rather than g_slaveParty's
    uint8_t unk31[3];
    std::vector<PausePlayerListEntry> entries; // 0x34, the rows
};

extern int32_t g_pausePageCount;         // the pages offered
extern int32_t g_pausePages[8];          // their kToolbar entries
extern int32_t g_pauseGameSettingCount;  // the game settings offered
extern int32_t g_pauseGameSettings[11];  // their kGameSettings entries
extern int32_t g_pausePhotoEntryCount;   // the photo and video entries offered
extern int32_t g_pausePhotoEntries[4];   // their kPhotos entries
extern int32_t g_isPauseMessageOpen;     // set while one of its boxes is up; presses are ignored then
extern Profile* g_pausePhotoModePlayer;  // the player photo mode was entered for from the pause menu
extern uintptr_t g_pausePhotoModeWorld;  // the world it was paused on
extern int32_t g_isReplayAlbumOpen;      // set while the replay album scene (31) is up
extern char16_t g_enteredReplayName[64]; // the replay name the keyboard gave

extern void* g_pauseClass;                     // the Pause class
extern void* g_pauseBaseClass;                 // the XuiScene class, with it
extern void* g_pauseToolBarListClass;          // the Pause_ToolBarList class
extern void* g_pauseToolBarListBaseClass;      // the XuiList class, with it
extern void* g_pauseGameSettingsListClass;     // the Pause_GameSettingsMenuList class
extern void* g_pauseGameSettingsListBaseClass; // the XuiList class, with it
extern void* g_pausePhotosListClass;           // the Pause_PhotosAndVideosMenuList class
extern void* g_pausePhotosListBaseClass;       // the XuiList class, with it
extern void* g_pausePlayerListClass;           // the Pause_PlayerList class
extern void* g_pausePlayerListBaseClass;       // the XuiList class, with it

int32_t Pause_CreateInstance(void* object, void** instance);                         // 0x8258B640
int32_t Pause_GameSettingsMenuList_CreateInstance(void* object, void** instance);    // 0x8258B748
int32_t Pause_PhotosAndVideosMenuList_CreateInstance(void* object, void** instance); // 0x8258B7C8
int32_t Pause_ToolBarList_CreateInstance(void* object, void** instance);             // 0x8258B848
int32_t Pause_PlayerList_CreateInstance(void* object, void** instance);              // 0x8258B8C8
ControlSettings* ControlSettings_FromHandle(void* object);                           // 0x8258B5C8
void Pause_RegisterClasses();                                                        // 0x8258D418

// Shows the jiggy, note, Trophy Thomas token and Jinjo counts.
void Class82155C60_vf4_helper(Pause* scene); // 0x8258CC08
// Opens ComponentSelection as its child and navigates there.
void UsesStr_pause_confirmrestartjiggygame_helper_8258CE08(Pause* scene); // 0x8258CE08
// Notify 4: the toolbar's move turns the page; the page's lists click as they move.
int32_t Class82155C60_vf1_helper(Pause* scene, void* source, const int32_t* data); // 0x8258CEC8
void Pause_SetPage(Pause* scene, int32_t page);  // 0x8258D038, leaves the page shown and opens this one
void Pause_HideCurrentPage(Pause* scene);        // 0x8258D188
// The button bar's A, B, X and Y labels; a null one is left as it is.
void Class82155C60_util_8258D2D8(Pause* scene, const char* a, const char* b, const char* x, const char* y); // 0x8258D2D8
void Pause_ShowAudioSettings(Pause* scene);      // 0x8258D6D8
// A on the audio page starts or ends moving the focused slider.
int32_t Class82155C60_vf13_helper(Pause* scene, void* source); // 0x8258D7A8
void Pause_ShowToggleOptions(Pause* scene);      // 0x8258D898
void Pause_ShowDisplaySettings(Pause* scene);    // 0x8258D968
// A on the display page starts or ends moving the focused slider.
int32_t Class82155C60_vf13_helper_8258DA40(Pause* scene, void* source); // 0x8258DA40
// The port's own lists are pages of this scene too.
void Pause_ShowGameInformation(Pause* scene, GraphicsPage page = GraphicsPage::Options); // 0x8258DB30
void Pause_ShowGameSettingsMenu(Pause* scene);   // 0x8258DC38
// A on the game settings page: components, vehicles, or a box asking to restart or leave.
int32_t UsesStr_pause_confirmrestartjiggygame(Pause* scene, void* source, uint8_t user); // 0x8258E008
bool UsesStr_pause_confirmrestartjiggygame_callback(void* data, Profile* owner);          // 0x8258E498, restart
bool Group8258E568(void* data, Profile* owner); // 0x8258E568, a box's no: forgets the box
bool UsesStr_pause_confirmrestartjiggygame_callback_8258E580(void* data, Profile* owner); // 0x8258E580, quit
bool UsesStr_pause_confirmrestartjiggygame_callback_8258E610(void* data, Profile* owner); // 0x8258E610, to SDT
bool UsesStr_pause_confirmrestartjiggygame_callback_8258E650(void* data, Profile* owner); // 0x8258E650, to title
bool UsesStr_pause_confirmrestartjiggygame_callback_8258E680(void* data, Profile* owner); // 0x8258E680, leave
bool UsesStr_pause_confirmrestartjiggygame_callback_8258E7A0(void* data, Profile* owner); // 0x8258E7A0
// The vehicle pick's choice: the player gets the blueprint unless its avatar is busy.
int32_t UsesStr_pause_confirmrestartjiggygame_callback_8258E7D8(void* data, const uint32_t* blueprint, uint32_t,
                                                                int32_t); // 0x8258E7D8
// Leaves the map page: hides the map and drops the indicator icons it made.
void Class82155C60_shared_helper_8258E9E0(Pause* scene); // 0x8258E9E0
void Pause_ShowPhotosAndVideosMenu(Pause* scene);         // 0x8258EAB0
// A on the photos and videos page: a photo, the album, a replay save or the cinema; X picks the storage.
int32_t UsesStr_Input_Replay_Name(Pause* scene, void* source); // 0x8258EC48
void UsesStr_Input_Replay_Name_callback(void* data);           // 0x8258F368, the photo album closed
void UsesStr_Input_Replay_Name_8258F3F0(void* data);           // 0x8258F3F0, the replay album closed
void Pause_UpdateReplaySaveStatus(Pause* scene, float frameTime); // 0x8258F558
void Pause_OnReplaySaveComplete(bool succeeded, void* data);      // 0x8258F688
void UsesStr_Input_Replay_Name_callback_8258F6A0();               // 0x8258F6A0, photo mode ended: back to pausing
void Pause_OnReplayNameEntered(bool success, void* data);         // 0x8258F7C8
void Pause_ShowPhotosPrivilegeError(Pause* scene); // 0x8258F968
void Pause_ShowNoProfileMessage(Pause* scene);     // 0x8258F9E0
void Pause_ShowNoStorageMessage(Pause* scene);     // 0x8258FA58

// Rebuilds the rows; whether the list was refilled rather than updated in place.
bool Class82155C60_shared_8258FF60(Pause_PlayerList* list); // 0x8258FF60
void Pause_PlayerList_SetVoiceIcon(Pause_PlayerList* list, int32_t index, GameListItem* item); // 0x82590440
// Adds a row for a player of the UI manager's party, or of the game.
void Class82155C60_shared_helper_825904E0(std::vector<PausePlayerListEntry>* entries,
                                          MultiplayerObject* player); // 0x825904E0
void Class82155C60_shared_helper_82590608(std::vector<PausePlayerListEntry>* entries,
                                          MultiplayerObject* player); // 0x82590608
int32_t Class82155C60_shared_82590740(MultiplayerObject* player); // 0x82590740, its voice icon
void Pause_PlayerList_GetButtonPrompts(Pause_PlayerList* list, uint8_t user, const char** a, const char** b,
                                       const char** x, const char** y); // 0x825909A8

// Opens the frontend's vehicle pick for the player, its choice going to the slot's avatar.
void FrontendLoadVehicleDisplay_Open(Profile* player, uint8_t slot, const AssetId* blueprint); // 0x8255A188
// Whether the build page may be offered: the world allows it and no blueprint save holds a block.
bool Group8255B710(GameWorld* world); // 0x8255B710
