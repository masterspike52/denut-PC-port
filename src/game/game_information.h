#pragma once

#include <cstdint>

#include "game/app.h"
#include "game/graphics_options.h"
#include "game/xui_list.h"

struct Leaderboard;
struct LeaderboardSelectionList;
struct Profile;
struct TrophyThomas_ListChallenges;
struct GameStatsList;
struct ShowdownTownDetailedStatsList;
struct WorldToolBar;

// What a GameInformation scene is opened with.
struct GameInformationParams
{
    uint32_t buttonBarSceneId; // 0x00, the button bar scene
    const char* backLabelKey;  // 0x04, the B button's label key
    void* menuControl;         // 0x08, a control shown and enabled on the menu, hidden on the other pages
    void* boardHiddenElement;  // 0x0C, an element hidden while a leaderboard shows
    void* titleText;           // 0x10, the title text element; its text is kept and put back on the menu
    int32_t offersCredits;     // 0x14, set to offer the credits
    int32_t showsGraphics = 0; // not the Xbox's: set to list the graphics options instead of the menu
    GraphicsPage graphicsPage = GraphicsPage::Options; // and the page of them that it opens on
};

// The GameInformation scene (scene 27, vtable 0x8214D060), 848 bytes on the Xbox: a menu of the game's stats,
// leaderboards, achievements and credits, and their pages. Offsets are the Xbox's.
struct GameInformation : UIScene
{
    GameInformation(); // 0x825612E8
    int32_t ProcessMessage(XuiMessage* message) override; // 0x82561238
    int32_t OnInit(const void* data) override;            // 0x825613A8, data is the GameInformationParams
    void OnDestroy() override;                                  // 0x82561950
    void Update(float frameTime) override;                   // 0x82562C50
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x82561960

    uint8_t unkB1[0xF];
    void* leaderboardHandle = nullptr;       // 0xC0, "leaderboard"
    void* leaderboardsListHandle = nullptr;  // 0xC4, "leaderboardsList"
    void* menuListHandle = nullptr;          // 0xC8, "gameInformationList", the menu
    void* gameStatsListHandle = nullptr;     // 0xCC, "gameStatsList"
    void* detailedStatsListHandle = nullptr; // 0xD0, "detailedStatsList"
    void* townStatsListHandle = nullptr;     // 0xD4, "showdownTownDetailedStatsList"
    void* worldToolBarHandle = nullptr;      // 0xD8, "worldToolBar"
    void* menuControl = nullptr;             // 0xDC, the params'
    void* aButton = nullptr;                 // 0xE0, "aButton"
    void* backButton = nullptr;              // 0xE4, "backButton"
    void* leftButton = nullptr;              // 0xE8, "leftButton"
    void* rightButton = nullptr;             // 0xEC, "rightButton"
    void* xButton = nullptr;                 // 0xF0, "xButton"
    void* yButton = nullptr;                 // 0xF4, "yButton"
    void* leaderboardErrorText = nullptr;    // 0xF8, "leaderboardErrorText"
    void* subtitleText = nullptr;            // 0xFC, "subtitleText"
    void* subSubtitleText = nullptr;         // 0x100, "subSubtitleText"
    void* titleText = nullptr;               // 0x104, the params', the title
    void* subtitleBackdrop = nullptr;        // 0x108, "subtitleBackdrop"
    void* boardHiddenElement = nullptr;      // 0x10C, the params'
    Leaderboard* leaderboard = nullptr;                       // 0x110, leaderboardHandle's instance
    LeaderboardSelectionList* leaderboardsList = nullptr;     // 0x114, leaderboardsListHandle's
    WorldToolBar* worldToolBar = nullptr;                     // 0x118, worldToolBarHandle's
    GameStatsList* gameStatsList = nullptr;                   // 0x11C, gameStatsListHandle's
    TrophyThomas_ListChallenges* detailedStatsList = nullptr; // 0x120, detailedStatsListHandle's
    ShowdownTownDetailedStatsList* townStatsList = nullptr;   // 0x124, townStatsListHandle's
    int32_t statsPage = 0;        // 0x128, the stats page: 0 the totals, 1 Showdown Town, then the worlds
    int32_t leaderboardWorld = 2; // 0x12C, the leaderboards' world
    uint32_t buttonBarSceneId = 0xFFFFFFFFu; // 0x130, the button bar scene
    const char* backLabelKey = nullptr;      // 0x134, the B button's label key on the menu
    int32_t startedCredits = 0;    // 0x138, set once the credits are started
    int32_t showsNotConnected = 0; // 0x13C, set while the "not connected" box shows
    uint32_t currentPage = 5;      // 0x140, the page: 0 to 4 as SetState takes them, 5 the menu
    uint32_t pageBeforeBox = 0;    // 0x144, the page to go back to once the box closes
    char16_t openingTitle[256] = {}; // 0x148, the title's text as it was opened
    uint8_t unk348[8];

    // Not the Xbox's.
    int32_t showsGraphics = 0;    // the params'
    int32_t wantsBack = 0;        // set once back is pressed on the graphics options; the scene it's in leaves them
    GraphicsPage graphicsPage = GraphicsPage::Options;
    GraphicsPage wantedGraphicsPage = GraphicsPage::Options; // which Update turns to
    uint32_t lastSelectFrame = 0; // when an option was last picked, as a press can come from the list and the A button
};

// The "GameInformationMenuList" list (vtable 0x8214D0C0), 32 bytes on the Xbox: g_infoMenuEntries's entries.
struct GameInformationMenuList : XuiClassList
{
    ~GameInformationMenuList() override; // 0x82562C90, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x82562CE8
    int32_t GetItemCount() override;                                         // 0x82CC58A8

    int32_t itemCount = 0; // 0x1C, the item count
    int32_t showsGraphics = 0; // not the Xbox's: set while its items are the graphics options
    GraphicsPage graphicsPage = GraphicsPage::Options; // and which of them
};

// The "GameStatsList" list (vtable 0x8214D330), 36 bytes on the Xbox: a page of the game's stats.
struct GameStatsList : XuiClassList
{
    ~GameStatsList() override; // 0x82563000, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x825630E8
    int32_t GetItemCount() override;                                         // 0x82CC58A8

    int32_t itemCount = 0; // 0x1C, the item count
    int32_t statsPage = 0; // 0x20, the page: 0 the totals, 1 Showdown Town, else the world
};

// The "ShowdownTownDetailedStatsList" list (vtable 0x8214D390), 32 bytes on the Xbox: Showdown Town's jiggies.
struct ShowdownTownDetailedStatsList : XuiClassList
{
    ~ShowdownTownDetailedStatsList() override; // 0x82563940, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x82563998
    int32_t GetItemCount() override;                                         // 0x82CC58A8

    int32_t itemCount = 0; // 0x1C, the item count
};

// The "WorldToolBar" list (vtable 0x821588B8), 36 bytes on the Xbox: the stats' or leaderboards' world icons.
struct WorldToolBar : XuiClassList
{
    ~WorldToolBar() override; // 0x825A37A0, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x825A3800
    int32_t GetItemCount() override;                                         // 0x82CC58A8

    int32_t itemCount = 0; // 0x1C, the item count
    int32_t worldsOnly;    // 0x20, 1 for the worlds alone, 0 with the totals and Showdown Town first
};

extern int32_t g_infoMenuEntries[4];      // the menu's entries: 0 stats, 1 leaderboards, 2 achievements, 3 credits
extern int32_t g_infoMenuEntryCount;      // their count
extern uint32_t g_gameInformationSceneId; // the open GameInformation scene's id, 0xFFFFFFFF for none
extern const uint32_t kStatsPageFlags[9]; // the flag that opens each stats page's world, 0 for none

extern void* g_gameInformationClass;     // the GameInformation class
extern void* g_gameInformationBaseClass; // the XuiScene class, with it
extern void* g_infoMenuListClass;        // the GameInformationMenuList class, looked up on first use
extern void* g_infoMenuListBaseClass;    // the XuiList class, looked up with it
extern void* g_gameStatsListClass;       // the GameStatsList class, looked up on first use
extern void* g_gameStatsListBaseClass;   // the XuiList class, looked up with it
extern void* g_townStatsListClass;       // the ShowdownTownDetailedStatsList class, looked up on first use
extern void* g_townStatsListBaseClass;   // the XuiList class, looked up with it
extern void* g_worldToolBarClass;        // the WorldToolBar class, looked up on first use
extern void* g_worldToolBarBaseClass;    // the XuiList class, looked up with it

int32_t GameInformation_CreateInstance(void* object, void** instance); // 0x825611B8
int32_t GameInformationMenuList_CreateInstance(void* object, void** instance); // 0x82561268
// Leaves the page it's on and opens the one asked for.
void GameInformation_SetState(GameInformation* scene, uint32_t state); // 0x82561B98
void GameInformation_ShowNotConnectedMessage(GameInformation* scene);  // 0x82561DA8
bool GameInformation_OnNotConnectedClosed(void* scene, Profile* owner); // 0x82561EA0
void GameInformation_EnterDetailedStats(GameInformation* scene);       // 0x82561F10
void GameInformation_EnterShowdownTownStats(GameInformation* scene);   // 0x82562028
void GameInformation_EnterLeaderboardView(GameInformation* scene);     // 0x82562138
int32_t GameInformation_OnLeaderboardViewPress(GameInformation* scene, void* source); // 0x82562250
void GameInformation_EnterLeaderboardSelect(GameInformation* scene);   // 0x825623F0
int32_t GameInformation_OnLeaderboardSelectPress(GameInformation* scene, void* source); // 0x82562518
void GameInformation_SetStatsHeaderText(GameInformation* scene, int32_t page);  // 0x82562700
void GameInformation_SetLeaderboardHeaderText(GameInformation* scene, int32_t world); // 0x825627A8
void GameInformation_EnterGameStats(GameInformation* scene);           // 0x82562848
int32_t GameInformation_OnGameStatsPress(GameInformation* scene, void* source); // 0x82562958
// Notify 4 from a list of the page: a sound as its current item moves; data is the move's.
int32_t GameInformation_OnSelectionChanged(GameInformation* scene, void* source, const int32_t* data,
                                            int32_t* handled); // 0x82562AA8
// Port-only. A press while it lists the graphics options: A and right take the next value, left the one before.
int32_t GameInformation_OnGraphicsPress(GameInformation* scene, void* source);
// Port-only. Back from the graphics options: from the RTX page to the first one, and from that to where they were opened.
void GameInformation_GoBackInGraphics(GameInformation* scene);
// Port-only. Gives the scene it's in its toolbar and title back, before the graphics options close.
void GameInformation_LeaveGraphics(GameInformation* scene);
void GameInformation_RegisterClasses(); // 0x82562DD0

int32_t GameStatsList_CreateInstance(void* object, void** instance);                 // 0x82562F00
int32_t ShowdownTownDetailedStatsList_CreateInstance(void* object, void** instance); // 0x82562F80
void GameStatsList_Rebuild(GameStatsList* list); // 0x82563058
void GameStatsList_FillWorldItem(GameStatsList* list, int32_t index, GameListItem* item); // 0x82563140
void GameStatsList_FillShowdownTownItem(int32_t index, GameListItem* item);               // 0x82563390
void GameStatsList_FillOverallItem(int32_t index, GameListItem* item);                    // 0x82563648
void GameStatsList_RegisterClasses(); // 0x82563AD0

// The first player's stats, by world.
int32_t GameStatsList_CountWonTTTokens(int32_t world);   // 0x824A2060, the jiggies of challenges with trophyFlag set
int32_t GameStatsList_CountWonJiggies(int32_t world);          // 0x824A2110, the jiggies of challenges with jiggyFlag set
int32_t GameStatsList_CountCompletedJinjoGames(int32_t world); // 0x824A21C0, the type 3 entries with their flag
int32_t GameStatsList_CountTamperedJiggies();                // 0x824A2428, flags 1716 to 1721 set
int32_t GameStatsList_CountTTJiggies();                // 0x824A2478, a quarter of 824A2060 over the worlds
int32_t GameStatsList_CountJollyDodgerJiggies();                // 0x824A24E8, flags 1727 to 1731 set
int32_t GameStatsList_CountBankedJiggies(int32_t world); // 0x824A2538, the jiggies banked

int32_t WorldToolBar_CreateInstance(void* object, void** instance); // 0x825A3720
// Empties the bar and fills it for the mode: 1 the worlds alone, 0 with the totals and Showdown Town first.
void WorldToolBar_SetWorldsOnly(WorldToolBar* bar, int32_t mode); // 0x825A38D0
