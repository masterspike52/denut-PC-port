#pragma once

#include <cstdint>

#include "game/app.h"

// The IngameLoading_c scene (vtable 0x8215D680), 208 bytes on the Xbox: the loading text.
struct IngameLoading : UIScene
{
    IngameLoading() : UIScene(100) {}
    int32_t OnInit(const void* data) override; // 0x825C2AA0

    uint8_t unkB1[0xF];
    void* extraText = nullptr;   // 0xC0, the loadingExtraText element
    void* loadingText = nullptr; // 0xC4, the LoadingText element
};

// The RewindDial_c scene (vtable 0x8215F0B8), 208 bytes on the Xbox.
struct RewindDial : UIScene
{
    RewindDial() : UIScene(91) {}
    int32_t OnInit(const void* data) override; // 0x825CB980
    void* SaveState() override;                     // UIScene_SaveSceneIndex

    uint8_t unkB1[0xF];
    void* rewindDial = nullptr; // 0xC0, the rewindDial element
};

// What the PortalInfo_c scene is opened with: which act's portal, and two values it keeps.
struct PortalInfoParams
{
    uint32_t actAsset; // 0x00, matched against each act's first challenge's levelAsset
    int32_t playerAddress;     // 0x04
    float unk08;       // 0x08
};

// The PortalInfo_c scene (vtable 0x8215EF60), 256 bytes on the Xbox: an act's collectables and time.
struct PortalInfo : UIScene
{
    PortalInfo() : UIScene(51) {}
    int32_t OnInit(const void* data) override; // 0x825CB1A0, data is a PortalInfoParams

    uint8_t unkB1[0xF];
    void* infoBox = nullptr;            // 0xC0, PortalInfoBox
    void* worldName = nullptr;          // 0xC4, WorldName
    void* jiggiesWonIcon = nullptr;     // 0xC8, jiggiesWonIcon
    void* trophiesWonIcon = nullptr;    // 0xCC, ttWonIcon
    void* jinjosWonIcon = nullptr;      // 0xD0, jinjoWonIcon
    void* notesCollectedIcon = nullptr; // 0xD4, notesCollectedIcon
    void* timeInLevelIcon = nullptr;    // 0xD8, timeInLevelIcon
    void* jiggiesWonText = nullptr;     // 0xDC, jiggiesWonText
    void* trophiesWonText = nullptr;    // 0xE0, ttWonText
    void* jinjosWonText = nullptr;      // 0xE4, jinjoWonText
    void* notesCollectedText = nullptr; // 0xE8, notesCollectedText
    void* timeInLevelText = nullptr;    // 0xEC, timeInLevelText
    int32_t playerAddress;       // 0xF0, the params'
    float unkF4;         // 0xF4, the params' unk08
    float boxHalfWidth;  // 0xF8, half the box's width
    float boxHalfHeight; // 0xFC, half its height
};

struct Profile;

// The MPTimer_c scene (vtable 0x8215E760), 224 bytes on the Xbox: a countdown on a clock dial.
struct MPTimer : UIScene
{
    MPTimer() : UIScene(89) {}
    int32_t OnInit(const void* data) override; // 0x825C9808, data is a MPTimerParams
    void Update(float frameTime) override;        // 0x825C9908
    void* SaveState() override;                     // UIScene_SaveSceneIndex

    uint8_t unkB1[0xF];
    void* labelText = nullptr; // 0xC0, the text element
    void* clockDial = nullptr; // 0xC4, the clockDial element
    float timeLeft;            // 0xC8, the time left
    void (*onTimeUp)(Profile* player, void* data); // 0xCC, called once the time runs out
    void* callbackData; // 0xD0, its data
    int32_t isRunning;  // 0xD4, set while it counts down
};

// What the MultiPlayerCollectPoints_c scene is opened with, 32 bytes on the Xbox.
struct MultiPlayerCollectPointsParams
{
    Vec4 position;    // 0x00, the world point it floats over
    int32_t points;   // 0x10, the points
    int32_t viewport; // 0x14, the viewport whose camera projects it
    uint8_t unk18[8];
};

// The MultiPlayerCollectPoints_c scene (vtable 0x8215E9F8), 256 bytes on the Xbox: a point over a world spot,
// scaled by its distance and kept in the safe area, for two seconds.
struct MultiPlayerCollectPoints : UIScene
{
    MultiPlayerCollectPoints() : UIScene(92) {}
    int32_t OnInit(const void* data) override; // 0x825CA888, data is a MultiPlayerCollectPointsParams
    void Update(float frameTime) override;        // 0x825CA958

    uint8_t unkB1[0xF];
    MultiPlayerCollectPointsParams params; // 0xC0
    void* pointImage = nullptr; // 0xE0, the image_onePoint element
    uint8_t unkE4[4];
    uint64_t openedTime; // 0xE8, the clock's milliseconds when it opened
    float halfWidth;     // 0xF0, half the image's scaled width
    float halfHeight;    // 0xF4, half its scaled height
};

// The TextDisplay_c scene (vtable 0x82160780), 208 bytes on the Xbox: one line of text, such as the saving notice.
struct TextDisplay : UIScene
{
    TextDisplay() : UIScene(104) {}
    int32_t OnInit(const void* data) override;  // 0x825D7330
    void* SaveState() override;                      // 0x825D7388
    void RestoreState(const void* state) override;      // 0x825D73F8

    uint8_t unkB1[0xF];
    void* text = nullptr; // 0xC0, the Text element
};

// What TextDisplay's SaveState saves, 36 bytes on the Xbox.
struct TextDisplayState
{
    int32_t sceneIndex; // 0x00, the scene index
    char16_t text[16];  // 0x04, the text, cut to 15 characters
};

void* UIScene_SaveSceneIndex(const UIScene* scene); // 0x825C9488, the scene index alone

// The IngameAll classes' CreateInstance functions.
int32_t IngameAll_CreateInstance(void* object, void** instance);      // 0x825A3970
int32_t IngameLoading_c_CreateInstance(void* object, void** instance); // 0x825C29C8
int32_t ReturnUI_c_CreateInstance(void* object, void** instance);      // 0x825CB6E8
int32_t FaceButtonMenu_c_CreateInstance(void* object, void** instance); // 0x825B42F8
int32_t RewindDial_c_CreateInstance(void* object, void** instance);    // 0x825CB8A8
int32_t PortalInfo_c_CreateInstance(void* object, void** instance);    // 0x825CB0A0
int32_t MPTimer_c_CreateInstance(void* object, void** instance);       // 0x825C9730
int32_t MultiPlayerCollectPoints_c_CreateInstance(void* object, void** instance); // 0x825CA7B0
int32_t TextDisplay_c_CreateInstance(void* object, void** instance);   // 0x825D7258
// Shows the points at the position in the MultiPlayerCollectPoints_c scene, for each local player.
void MultiPlayerCollectPoints_Show(int32_t points, const Vec4& position); // 0x82553B78
// Registers the in-game XUI classes, each scene's with the others' RegisterClasses.
int32_t IngameAll_RegisterClasses(); // 0x825A3A00

// The in-game XUI classes IngameAll_RegisterClasses keeps, each with the XuiScene class.
extern void* g_ingameAllClass; // IngameAll
extern void* g_ingameAllBaseClass;
extern void* g_faceButtonMenuClass; // FaceButtonMenu_c
extern void* g_faceButtonMenuBaseClass;
extern void* g_rewindDialClass; // RewindDial_c
extern void* g_rewindDialBaseClass;
extern void* g_ingameLoadingClass; // IngameLoading_c
extern void* g_ingameLoadingBaseClass;
extern void* g_mapClass; // Map_c
extern void* g_mapBaseClass;
extern void* g_mpPlayerTextClass; // MPPlayerText_c
extern void* g_mpPlayerTextBaseClass;
extern void* g_editorDisplayClass; // EditorDisplay_c
extern void* g_editorDisplayBaseClass;
extern void* g_healthIndicatorClass; // HealthIndicator_c
extern void* g_healthIndicatorBaseClass;
extern void* g_banjoHealthIndicatorClass; // BanjoHealthIndicator_c
extern void* g_banjoHealthIndicatorBaseClass;
extern void* g_infoPointDisplayClass; // InfoPointDisplay_c
extern void* g_infoPointDisplayBaseClass;
extern void* g_mpTimerClass; // MPTimer_c
extern void* g_mpTimerBaseClass;
extern void* g_comboLockClass; // ComboLock_c
extern void* g_comboLockBaseClass;
extern void* g_notesDisplayClass; // NotesDisplay_c
extern void* g_notesDisplayBaseClass;
extern void* g_finishPositionsClass; // FinishPositions_c
extern void* g_finishPositionsBaseClass;
extern void* g_portalInfoClass; // PortalInfo_c
extern void* g_portalInfoBaseClass;
extern void* g_returnUIClass; // ReturnUI_c
extern void* g_returnUIBaseClass;
extern void* g_boggysGymClass; // BoggysGym_c
extern void* g_boggysGymBaseClass;
extern void* g_humbaShopClass; // HumbaShop_c
extern void* g_humbaShopBaseClass;
extern void* g_arcadeSplashScreenClass; // KlungosArcadeSplashScreen_c
extern void* g_arcadeSplashScreenBaseClass;
extern void* g_arcadeMainMenuClass; // KlungosArcadeMainMenu_c
extern void* g_arcadeMainMenuBaseClass;
extern void* g_arcadeLevelMenuClass; // KlungosArcadeLevelMenu_c
extern void* g_arcadeLevelMenuBaseClass;
extern void* g_arcadeCreditsClass; // KlungosArcadeCredits_c
extern void* g_arcadeCreditsBaseClass;
extern void* g_arcadeLevelWonClass; // KlungosArcadeLevelWon_c
extern void* g_arcadeLevelWonBaseClass;
extern void* g_arcadeGamePausedClass; // KlungosArcadeGamePaused_c
extern void* g_arcadeGamePausedBaseClass;
extern void* g_klungosDlcSplashScreenClass; // KlungosDLCSplashScreen_c
extern void* g_klungosDlcSplashScreenBaseClass;
extern void* g_klungosDlcMainMenuClass; // KlungosDLCMainMenu_c
extern void* g_klungosDlcMainMenuBaseClass;
extern void* g_klungosDlcLevelMenuClass; // KlungosDLCLevelMenu_c
extern void* g_klungosDlcLevelMenuBaseClass;
extern void* g_klungosDlcCreditsClass; // KlungosDLCCredits_c
extern void* g_klungosDlcCreditsBaseClass;
extern void* g_klungosDlcLevelWonClass; // KlungosDLCLevelWon_c
extern void* g_klungosDlcLevelWonBaseClass;
extern void* g_klungosDlcGamePausedClass; // KlungosDLCGamePaused_c
extern void* g_klungosDlcGamePausedBaseClass;
extern void* g_challengeInfoClass; // ChallengeInfo_c
extern void* g_challengeInfoBaseClass;
extern void* g_challengeInfoDlcClass; // ChallengeInfoDLC_c
extern void* g_challengeInfoDlcBaseClass;
extern void* g_challengeStartDisplayClass; // ChallengeStartDisplay_c
extern void* g_challengeStartDisplayBaseClass;
extern void* g_chalScoreTimeClass; // ChalScoreTime_c
extern void* g_chalScoreTimeBaseClass;
extern void* g_scoreTimeAwardClass; // ScoreTimeAward_c
extern void* g_scoreTimeAwardBaseClass;
extern void* g_challengeCountdownClass; // ChallengeCountdown_c
extern void* g_challengeCountdownBaseClass;
extern void* g_mpCollectPointsClass; // MultiPlayerCollectPoints_c
extern void* g_mpCollectPointsBaseClass;
extern void* g_garagePreviewerClass; // GaragePreviewer_c
extern void* g_garagePreviewerBaseClass;
extern void* g_garageBlueprintsClass; // GarageBlueprintsDisplay_c
extern void* g_garageBlueprintsBaseClass;
extern void* g_garageGuidesClass; // GarageGuidesDisplay_c
extern void* g_garageGuidesBaseClass;
extern void* g_garageModeDisplayClass; // GarageModeDisplay_c
extern void* g_garageModeDisplayBaseClass;
extern void* g_ingameContainerClass; // Xui_IngameContainer_c
extern void* g_ingameContainerBaseClass;
extern void* g_ingameContainerSpClass; // Xui_IngameContainer_SP
extern void* g_ingameContainerSpBaseClass;
extern void* g_ingameContainerMpHorzClass; // Xui_IngameContainer_MPHorz
extern void* g_ingameContainerMpHorzBaseClass;
extern void* g_ingameContainerMpVertClass; // Xui_IngameContainer_MPVert
extern void* g_ingameContainerMpVertBaseClass;
