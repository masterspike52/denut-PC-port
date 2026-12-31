#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/app.h"
#include "game/localization.h"
#include "game/xui_list.h"

struct TrophyThomas_ListChallenges;
struct TrophyThomas_ListToolBar;

// The TrophyThomas_c scene (scene 34, vtable 0x82160518), 688 bytes on the Xbox: a summary of the jiggies won, or a
// world's challenges to pick from. Offsets in comments are the Xbox's.
struct TrophyThomas : UIScene
{
    TrophyThomas();                                                 // 0x825D52F0
    ~TrophyThomas() override;                                       // 0x825D5400; 0x825D53B0 is the deleting form
    int32_t ProcessMessage(XuiMessage* message) override;           // 0x825D5160
    int32_t OnInit(const void* data) override;                      // 0x825D5468
    void Update(float frameTime) override;                             // 0x825D5A38
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x825D5700

    uint8_t unkB1[0xC0 - 0xB1];
    void* titleText = nullptr;         // 0xC0, "titleText"
    void* challengeList = nullptr;     // 0xC4, "challengeList"
    void* toolBarList = nullptr;       // 0xC8, "toolBarList"
    void* backButton = nullptr;        // 0xCC, "backButton"
    void* leftButton = nullptr;        // 0xD0, "leftButton"
    void* rightButton = nullptr;       // 0xD4, "rightButton"
    void* challengeScore = nullptr;    // 0xD8, "ttChallengeScore"
    void* jiggyCounterScore = nullptr; // 0xDC, "jiggyCounterScore"
    void* jiggyIcons[4] = {};          // 0xE0, "jiggyIcon0" to "jiggyIcon3"
    void* headIcon = nullptr;          // 0xF0, "ttHeadIcon"
    LocTextReader texts{};             // 0xF4, "showdowntown_loctext"'s "showdowntown" section
    uint8_t unk118[0x1F0 - 0x118];
    int32_t unk1F0;      // 0x1F0, set to 1 by OnInit
    int32_t buttonMenus; // 0x1F4, the button menus it shows
    TrophyThomas_ListChallenges* challengeListControl; // 0x1F8, challengeList's list
    TrophyThomas_ListToolBar* toolBarListControl;      // 0x1FC, toolBarList's list
    int32_t view;                    // 0x200, the view: 0 the summary, 1 a world's challenges, 2 leaving, 3 left
    char16_t summaryTitle[80];       // 0x204, "trophythomas_summarytitle"'s text
    int32_t refocusesChallenges = 0; // 0x2A4, set once the world changed, for Update to focus the challenges again
    void* settings;                  // 0x2A8, the "showdowntownsettings_trophythomas" asset, or null
    uint8_t unk2AC[4];
};

// The "TrophyThomas_ListToolBar" list (vtable 0x821605D8), 32 bytes on the Xbox: the summary, then each world.
struct TrophyThomas_ListToolBar : XuiClassList
{
    ~TrophyThomas_ListToolBar() override;                     // 0x825D68D8, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;      // 0x825CD220
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x825D6938
    int32_t GetItemCount() override;                                  // 0x82CC58A8

    int32_t itemCount = 0; // 0x1C, the item count
};

// A row of TrophyThomas_ListChallenges, 24 bytes: an act's header or one of its challenges.
struct TrophyThomasRow
{
    int32_t isHeader;   // 0x00, set for an act's header
    int32_t isPlayable; // 0x04, cleared once a header is filled; a challenge's is set once its jiggy is won
    uint8_t unk08[4];
    int32_t act;       // 0x0C, the act
    int32_t challenge; // 0x10, the challenge, -1 for a header
    uint8_t unk14[4];
};

// The "TrophyThomas_ListChallenges" list (vtable 0x82160578), 2240 bytes on the Xbox: a world's acts, their
// jinjo icons, and their challenges with what's been won. Offsets in comments are the Xbox's.
struct TrophyThomas_ListChallenges : XuiClassList
{
    TrophyThomas_ListChallenges(); // 0x825D5F48
    ~TrophyThomas_ListChallenges() override; // 0x825D60D8, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x825D6270
    int32_t GetItemCount() override;                                         // 0x825D68D0

    int32_t world;            // 0x1C, the world, 2 at first
    TrophyThomasRow rows[80]; // 0x20
    int32_t rowCount;         // 0x7A0, the row count
    AssetId blueJinjoIcon;    // 0x7A4, "bluejinjoicon"
    AssetId greenJinjoIcon;   // 0x7A8, "greenjinjoicon"
    AssetId orangeJinjoIcon;  // 0x7AC, "orangejinjoicon"
    AssetId pinkJinjoIcon;    // 0x7B0, "pinkjinjoicon"
    AssetId redJinjoIcon;     // 0x7B4, "redjinjoicon"
    AssetId whiteJinjoIcon;   // 0x7B8, "whitejinjoicon"
    AssetId yellowJinjoIcon;  // 0x7BC, "yellowjinjoicon"
    AssetId noteIcon;         // 0x7C0, "noteicon"
    AssetId jiggyIcon;        // 0x7C4, "jiggyicon"
    AssetId ttIcon;           // 0x7C8, "tticon"
    AssetId replayIcon;       // 0x7CC, "leaderboards_replayicon"
    char16_t actNames[6][20]; // 0x7D0, "act1" to "act6"'s text
};

extern void* g_ttChallengeListClass;    // the TrophyThomas_ListChallenges class, looked up on first use
extern void* g_ttChallengeXuiListClass; // the XuiList class, looked up with it
extern void* g_ttToolBarListClass;      // the TrophyThomas_ListToolBar class, looked up on first use
extern void* g_ttToolBarXuiListClass;   // the XuiList class, looked up with it
extern void* g_trophyThomasClass;       // the TrophyThomas_c class
extern void* g_trophyThomasSceneClass;  // the XuiScene class, with it

int32_t TrophyThomas_c_CreateInstance(void* object, void** instance);               // 0x825D50E0
int32_t TrophyThomas_ListToolBar_CreateInstance(void* object, void** instance);     // 0x825D5270
// Takes a list's focus move: the challenges' refreshes their icons, the toolbar's switches the world.
int32_t TrophyThomas_c_OnSelectionChanged(TrophyThomas* scene, void* source, const int32_t* move,
                                 int32_t* handled); // 0x825D5870
void TrophyThomas_c_SetView(TrophyThomas* scene, int32_t view); // 0x825D5B08
// Starts the row's challenge: in this world through its entity, else through a level load.
void TrophyThomas_c_StartChallenge(TrophyThomas* scene, const TrophyThomasRow* row); // 0x825D5D88
struct GameWorld;
// Makes the challenge the pending level load: started at once in the current world, else loaded with its world.
int32_t Level_StartOrLoadChallenge(const AssetId* challenge, const uint32_t* world,
                                           GameWorld* current, uint8_t ignoreHandles); // 0x82543350
// Queues the scene's dialog when its asset is there; nonzero once queued.
int32_t UIScene_QueueDialog(UIScene* scene, const AssetId* dialog); // 0x825D5E70
void TrophyThomas_c_RegisterClasses(); // 0x825D69C8

int32_t TrophyThomas_ListChallenges_CreateInstance(void* object, void** instance); // 0x825D51F0
// Each act's header, then its challenges; the Xbox doesn't check them against the 80 rows.
void TrophyThomas_ListChallenges_BuildRows(TrophyThomas_ListChallenges* list);        // 0x825D6138
void TrophyThomas_ListChallenges_RefreshAllIcons(TrophyThomas_ListChallenges* list);  // 0x825D6740
// Dims the header row's jinjo icon until its type 3 entry's flag is set.
void TrophyThomas_ListChallenges_RefreshIcon(TrophyThomas_ListChallenges* list, int32_t index,
                                             int32_t extra); // 0x825D67E0
