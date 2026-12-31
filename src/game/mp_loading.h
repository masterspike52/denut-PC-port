#pragma once

#include <cstdint>
#include <string>

#include "game/app.h"

struct MultiPlayerMenu_GameInfo_c;
struct MultiPlayerMenu_StartLobby_c;
struct MultiPlayerResults;
struct SpeechBubble;

// The tip MultiPlayerLoading_c's bubble shows, with when it came up; a tip alternates with an empty pause.
struct MultiPlayerLoading_Tip
{
    std::u16string text;    // 0x00, its text
    uint64_t shownTime = 0; // 0x20, the milliseconds it came up at
    uint8_t wasShown = 0;   // 0x28, set once one was shown
};

// The MultiPlayerLoading_c scene (scene 96, vtable 0x8214E108), 304 bytes on the Xbox: the lobby's status, the game
// info and tips while a game loads, and a series' scores on Y. Offsets are the Xbox's.
struct MultiPlayerLoading_c : UIScene
{
    MultiPlayerLoading_c();                 // 0x82568370's construction
    ~MultiPlayerLoading_c() override;       // 0x82568480, its deleting form 0x82568430
    int32_t OnInit(const void* data) override; // 0x825684D0
    void OnDestroy() override;                       // 0x82568810
    void Update(float frameTime) override;        // 0x82568880
    int32_t OnPressing(void* source, int32_t key, uint8_t user) override; // 0x82568D68

    uint8_t unkB1[0xF];
    void* startLobby = nullptr;            // 0xC0, "startLobby"
    void* startLobbyListElement = nullptr; // 0xC4, its "startLobbyList"
    void* tipsBox = nullptr;               // 0xC8, "tipsBox"
    SpeechBubble* tipsText;                // 0xCC, the tips box's "tipsText" bubble
    MultiPlayerMenu_StartLobby_c* lobbyList = nullptr; // 0xD0, startLobbyListElement's instance
    MultiPlayerMenu_GameInfo_c* gameInfo = nullptr; // 0xD4, the game info child
    MultiPlayerResults* seriesResults;  // 0xD8, the series results child, while there's a series
    uint32_t gameInfoScene = kNoScene;  // 0xDC, the game info's scene id
    uint32_t seriesResultsScene;        // 0xE0, the series results' scene id
    uint32_t buttonBarScene = kNoScene; // 0xE4, the button bar's scene id
    int32_t tipPage = 0;                // 0xE8, the tips' page: 1 options, 2 and 3 the game's texts, 4 random tips
    uint8_t unkEC[4];
    uint64_t openTime = 0;        // 0xF0, the milliseconds it opened at
    MultiPlayerLoading_Tip tip; // 0xF8, 48 bytes on the Xbox
    uint8_t showsSeriesResults = 0;       // 0x128, set while the series results are shown
    uint8_t unk129[7];
};

extern void* g_startLobbyClass;             // the MultiPlayerMenu_StartLobby_c class
extern void* g_startLobbyBaseClass;         // the XuiList class, with it
extern void* g_multiplayerResultsClass;     // the MultiPlayerResults class
extern void* g_multiplayerResultsBaseClass; // the XuiScene class, with it

int32_t MultiPlayerLoading_c_CreateInstance(void* object, void** instance); // 0x82568370
// Whether the tip has been up long enough: half a second for the pause, else half a second a word and 5 at least.
bool MultiPlayerLoading_IsMinTimeElapsed(const MultiPlayerLoading_Tip* tip); // 0x82568E80
// The next tip for the page, which is chosen on the first call from whether any component option is set.
std::u16string MultiPlayerLoading_GetTipText(MultiPlayerLoading_c* scene); // 0x82568F78
