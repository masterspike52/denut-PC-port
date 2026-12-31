#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/asset_id.h"
#include "game/app.h"
#include "game/xui_list.h"

struct MultiPlayerMenu_GameInfo_ComponentOptionsList_c;
struct LiveChallenge;

// The MultiPlayerMenu_GameInfo_c scene (scene 98, vtable 0x82151840), 448 bytes on the Xbox: the game, playlist or
// series being set up, a page at a time. Offsets are the Xbox's.
struct MultiPlayerMenu_GameInfo_c : UIScene
{
    MultiPlayerMenu_GameInfo_c();                // 0x82573868
    ~MultiPlayerMenu_GameInfo_c() override;      // 0x82573940, its deleting form
    int32_t OnInit(const void* data) override;   // 0x82573998
    void OnDestroy() override;                         // 0x82573EA8
    void Update(float frameTime) override;          // 0x82573EB0

    uint8_t unkB1[0x13];
    void* seriesTypeTitle = nullptr;         // 0xC4, "seriesTypeTitle"
    void* seriesType = nullptr;              // 0xC8, "seriesType"
    void* seriesImage = nullptr;             // 0xCC, "seriesImage"
    void* numSeriesGamesTitle = nullptr;     // 0xD0, "numSeriesGamesTitle"
    void* numSeriesGames = nullptr;          // 0xD4, "numSeriesGames"
    void* playListNameTitle = nullptr;       // 0xD8, "playListNameTitle"
    void* playListName = nullptr;            // 0xDC, "playListName"
    void* playListDescription = nullptr;     // 0xE0, "playListDescription"
    void* playListImage = nullptr;           // 0xE4, "playListImage"
    void* gameImage = nullptr;               // 0xE8, "gameImage"
    void* randomGameImage = nullptr;         // 0xEC, "randomGameImage"
    void* worldNameTitle = nullptr;          // 0xF0, "worldNameTitle"
    void* worldName = nullptr;               // 0xF4, "worldName"
    void* gameNameTitle = nullptr;           // 0xF8, "gameNameTitle"
    void* gameName = nullptr;                // 0xFC, "gameName"
    void* vehicleAdviseTitle = nullptr;      // 0x100, "vehicleAdviseTitle"
    void* vehicleAdvice = nullptr;           // 0x104, "vehicleAdvice"
    void* vehicleTypeTitle = nullptr;        // 0x108, "vehicleTypeTitle"
    void* vehicleType = nullptr;             // 0x10C, "vehicleType"
    void* teamTypeTitle = nullptr;           // 0x110, "teamTypeTitle"
    void* teamType = nullptr;                // 0x114, "teamType"
    void* componentOptionsTitle = nullptr;   // 0x118, "componentOptionsTitle", hidden
    void* componentOptionsElement = nullptr; // 0x11C, "componentOptionsMenuList"
    void* imageAsset = nullptr;              // 0x120, the shown image's asset, released with the images
    AssetId placeholderImage;                // 0x124, "live_unknowngameimage"
    AssetId randomRaceImage;                 // 0x128, "live_randomrace"
    AssetId randomSportImage;                // 0x12C, "live_randomsport"
    void* imageTexture = nullptr;            // 0x130, the shown image's XUI texture, released with the images
    MultiPlayerMenu_GameInfo_ComponentOptionsList_c* componentOptionsList; // 0x134, componentOptionsElement's instance
    uint8_t isCurrentGame = 0;   // 0x138, its data's first byte: the game is the one being played
    uint8_t isSlaveGame = 0;     // 0x139, its second: the game is the party slave's
    uint8_t isAlwaysShown;       // 0x13A, its third: it's always shown
    uint8_t awaitsSlaveGame = 0; // 0x13B, set while the vehicle and team texts wait for the slave's game
    int32_t shownPage = 0;       // 0x13C, the page shown, 5 while one is going
    int32_t wantedPage = 0;      // 0x140, the page wanted: 0 none, 1 playlist, 2 and 4 game, 3 series
    uint8_t isPageFilled = 0;    // 0x144, set once the page is filled
    uint8_t isVisible = 1;       // 0x145, cleared to hide it
    uint8_t unk146[2];
    int32_t frames[25];    // 0x148, kGameInfoFrames's frames in its timeline
    uint8_t hasFrames = 0; // 0x1AC, set once every frame was found
    uint8_t unk1AD[3];
    int32_t nextPage = 0;   // 0x1B0, the page shown once the going one is done
    int32_t startFrame = 0; // 0x1B4, the frame it plays from
    int32_t endFrame = 0;   // 0x1B8, and to
    int32_t doneFrame = 0;  // 0x1BC, the frame that marks it done
};

// The "MultiPlayerMenu_GameInfo_ComponentOptionsList_c" list (vtable 0x821518A0), 56 bytes on the Xbox: an icon per
// component kind it's given. Offsets are the Xbox's.
struct MultiPlayerMenu_GameInfo_ComponentOptionsList_c : XuiClassList
{
    ~MultiPlayerMenu_GameInfo_ComponentOptionsList_c() override; // 0x825751A0, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x82575218
    int32_t GetItemCount() override;                                         // 0x82CC58A8

    int32_t itemCount = 0;          // 0x1C, the item count
    std::vector<uint32_t> componentKinds; // 0x20, the component kinds
};

extern void* g_gameInfoClass;                // the MultiPlayerMenu_GameInfo_c class
extern void* g_gameInfoBaseClass;            // the XuiScene class, with it
extern void* g_gameInfoOptionsListClass;     // the MultiPlayerMenu_GameInfo_ComponentOptionsList_c class
extern void* g_gameInfoOptionsListBaseClass; // the XuiList class, with it
// The timeline's named frames: "DoNothing", then each match type's six transition frames.
extern const std::u16string kGameInfoFrames[25];

int32_t MultiPlayerMenu_GameInfo_c_CreateInstance(void* object, void** instance); // 0x82573738
int32_t MultiPlayerMenu_GameInfo_ComponentOptionsList_c_CreateInstance(void* object, void** instance); // 0x825737B8
void MultiPlayerMenu_GameInfo_c_RegisterClasses(); // 0x82575280
MultiPlayerMenu_GameInfo_c* MultiPlayerMenu_GameInfo_c_FromHandle(void* object); // 0x825681F0
// Frees the image elements and empties their paths, then lets the texture and asset go.
void MultiPlayerMenu_GameInfo_c_ReleaseImages(MultiPlayerMenu_GameInfo_c* info); // 0x82574100
// The named frame was reached: ends the transition it closes, or starts the one to the wanted page.
void MultiPlayerMenu_GameInfo_c_UpdatePageTransition(MultiPlayerMenu_GameInfo_c* info,
                                                     const std::u16string& frame); // 0x825741C8
void MultiPlayerMenu_GameInfo_c_ShowCurrentPage(MultiPlayerMenu_GameInfo_c* info); // 0x82574300
bool MultiPlayerMenu_GameInfo_c_ShowPlaylistInfo(MultiPlayerMenu_GameInfo_c* info); // 0x825743B0
// The game page: the challenge being played, the slave's or the menu's choice; false while it's unknown.
bool MultiPlayerMenu_GameInfo_c_ShowGameInfo(MultiPlayerMenu_GameInfo_c* info); // 0x82574650
void MultiPlayerMenu_GameInfo_c_UpdateVehicleAndTeamTexts(MultiPlayerMenu_GameInfo_c* info); // 0x82574C28
bool MultiPlayerMenu_GameInfo_c_ShowSeriesInfo(MultiPlayerMenu_GameInfo_c* info); // 0x82574E70
// The series' current game while one runs and has games left, else the current game.
LiveChallenge* Multiplayer_GetUpcomingChallenge(); // 0x82574058
