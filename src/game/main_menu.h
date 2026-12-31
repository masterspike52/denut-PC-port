#pragma once

#include <cstdint>

#include "game/app.h"
#include "game/localization.h"

// The MainMenu scene (scene 76, vtable 0x8214D970), 288 bytes on the Xbox: the frontend's main menu. Offsets are
// the Xbox's.
struct MainMenu : UIScene
{
    MainMenu(); // 0x82566180
    ~MainMenu() override; // 0x82566238, its deleting form
    int32_t ProcessMessage(XuiMessage* message) override; // 0x825660F8
    int32_t OnInit(const void* data) override;            // 0x825662D8
    void OnDestroy() override;                                  // 0x82566298
    void Update(float frameTime) override;                   // 0x82566410
    int32_t OnPress(void* source, int32_t unk, uint8_t user) override; // 0x82566538
    void OnWorldLeft(uintptr_t world) override;                  // UIScene_UnregisterFocusOnWorldLeft

    uint8_t unkB1[0xF];
    void* yButton = nullptr;                 // 0xC0, "yButton"
    void* rightShoulderButton = nullptr;     // 0xC4, "rightShoulderButton"
    void* garageButton = nullptr;            // 0xC8, "garageButton"
    void* newGameButton = nullptr;           // 0xCC, "newGameButton"
    void* resumeGameButton = nullptr;        // 0xD0, "resumeGameButton"
    void* multiplayerButton = nullptr;       // 0xD4, "multiplayerButton"
    void* demoLevelButton = nullptr;         // 0xD8, "demoLevelButton"
    void* demoMessingButton = nullptr;       // 0xDC, "demoMessingButton"
    void* unlockAllCheckbox = nullptr;       // 0xE0, "unlockAllCheckbox"
    void* autoProgressionCheckbox = nullptr; // 0xE4, "autoProgressionCheckbox"
    void* titleText = nullptr;               // 0xE8, "mainMenuTitleText"
    int32_t unkEC = -1;                      // 0xEC
    LocTextReader frontendText{};            // 0xF0, "frontend_loctext"'s "frontend" section
    uint8_t hasCheckedForSave = 0;           // 0x114, set once the resume button was enabled and focused
    uint8_t isMultiplayerStarting = 0;       // 0x115, the multiplayer scene's data: the menu ignores presses while set
    uint8_t hasStartedInvite = 0;            // 0x116, set once an invite started the multiplayer frontend
    uint8_t unk117;
    uint8_t unk118[8];
};

// The MainMenuMultiPlayer_c scene (scene 83, vtable 0x8214DA50), 272 bytes on the Xbox: picks contest or co-op
// before the multiplayer frontend. Offsets are the Xbox's.
struct MainMenuMultiPlayer_c : UIScene
{
    MainMenuMultiPlayer_c(); // 0x82566AB8's construction
    ~MainMenuMultiPlayer_c() override; // 0x82566B80, its deleting form
    int32_t ProcessMessage(XuiMessage* message) override; // 0x825660F8
    int32_t OnInit(const void* data) override;            // 0x82566C48
    void OnDestroy() override;                                  // 0x82566BD8
    void Update(float frameTime) override;                   // 0x82566DE8
    int32_t OnPress(void* source, int32_t unk, uint8_t user) override; // 0x82566E50
    void OnWorldLeft(uintptr_t world) override;                  // UIScene_UnregisterFocusOnWorldLeft

    uint8_t unkB1[0xF];
    void* contestButton = nullptr;   // 0xC0, "contestButton"
    void* coopButton = nullptr;      // 0xC4, "coopButton"
    void* xButton = nullptr;         // 0xC8, "xButton"
    void* bButton = nullptr;         // 0xCC, "bButton"
    void* networkTypeText = nullptr; // 0xD0, "networkTypeText"
    LocTextReader frontendText{};    // 0xD4, "frontend_loctext"'s "frontend" section
    uint32_t buttonBarScene = 0xFFFFFFFFu; // 0xF8, the button bar scene it opened
    uint8_t hasMultiplayerPrivilege = 0;         // 0xFC, set when the first player's multiplayer privilege was granted
    uint8_t unkFD[3];
    uint8_t* multiplayerStarting = nullptr; // 0x100, MainMenu's isMultiplayerStarting, set once it starts the frontend
    uint8_t unk104[0xC];
};

int32_t MainMenu_CreateInstance(void* object, void** instance); // 0x82566078
// Captions the title and buttons from the "mainmenu_" keys their XUI texts name.
void MainMenu_LocaliseTexts(MainMenu* menu); // 0x825667F0
int32_t MainMenuMultiPlayer_c_CreateInstance(void* object, void** instance); // 0x82566AB8
// Both menus' OnWorldLeft: their world going leaves them uninitialised before UIScene_UnregisterFocus.
void UIScene_UnregisterFocusOnWorldLeft(UIScene* scene, uintptr_t world); // 0x82566EF8
// Loads the save and heads for the multiplayer frontend, closing the scene.
void MainMenuMultiPlayer_StartMultiplayerFrontend(MainMenuMultiPlayer_c* scene); // 0x82566F10
// Registers the frontend's XUI classes, each list or scene's with the others' RegisterClasses.
int32_t MainMenu_RegisterClasses(); // 0x8255D240

extern void* g_mainMenuSceneClass;           // the MainMenu class
extern void* g_mainMenuSceneBaseClass;       // the XuiScene class, with it
extern void* g_mainMenuMultiplayerClass;     // the MainMenuMultiPlayer_c class
extern void* g_mainMenuMultiplayerBaseClass; // the XuiScene class, with it
extern void* g_multiplayerPauseClass;        // the MultiPlayerPause class
extern void* g_multiplayerPauseBaseClass;    // the XuiScene class, with it
extern void* g_duringChallengeClass;         // the MultiPlayerDuringChallenge class
extern void* g_duringChallengeBaseClass;     // the XuiScene class, with it
extern void* g_postGameResultsClass;         // the MultiPlayerPostGameResults class
extern void* g_postGameResultsBaseClass;     // the XuiScene class, with it
extern void* g_multiplayerLoadingClass;      // the MultiPlayerLoading_c class
extern void* g_multiplayerLoadingBaseClass;  // the XuiScene class, with it
extern void* g_matchStartingClass;           // the MultiPlayerMenu_MatchStarting_c class
extern void* g_matchStartingBaseClass;       // the XuiScene class, with it
extern void* g_startScreenClass;             // the StartScreen class
extern void* g_startScreenBaseClass;         // the XuiScene class, with it
