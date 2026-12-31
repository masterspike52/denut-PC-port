#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "game/live_challenges.h"
#include "game/mp_options.h"
#include "game/multiplayer.h"

// "gameLiveSeriesVDT_c", vtable 0x82145E40, 44 bytes on the Xbox: the series the host sends in the party's 0x2C4
// field. Its base vtable is 0x8210D5B0.
class GameLiveSeriesVDT : public NetFieldCounted
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    GameLiveSeriesVDT();
    void Write(void* unk, BitStream* stream) override; // 0x824E4D00
    void Read(void* unk, BitStream* stream) override; // 0x824E4E48
    int32_t GetType() override;                          // 0x82A6AA10, 8
    std::string FormatText(int32_t html) override;          // 0x824E4FA8
    void Destroy(int32_t flags) override;                // 0x824E4C98

    uint8_t isSeries = 0;   // 0x08, set for a series
    int32_t seriesType = 4; // 0x0C, the series type, as MultiplayerInfo::seriesType
    std::vector<ChallengeMenuEntry> challenges; // 0x10, a custom series' challenges
    uint8_t includesDlc = 0; // 0x28, g_loadedDlcCount was above 0
};
GameLiveSeriesVDT* GameLiveSeriesVDT_Create(); // 0x824B7188

// The online prompt's series step: the host sends the series and its next game, everyone follows its rounds, and a
// series ends once its last game is played.
void MultiplayerSeries_Update(MultiplayerInfo* info); // 0x824E3C78
// Ends a running series; a custom one draws its random challenges again.
void MultiplayerSeries_End(MultiplayerInfo* info); // 0x824E4558
// The menu's world came back: a running series that didn't finish its rounds ends, and the transition is held.
void MultiplayerSeries_OnReturnToMenu(MultiplayerInfo* info); // 0x824E4A70
// The challenge of the game after the party's current round.
LiveChallengeChoice* MultiplayerSeries_GetCurrentChallenge(LiveChallengeChoice* out, MultiplayerInfo* info); // 0x824E45C8
// The series' challenge for the game: from category 6, 3 or 2 by the type, a custom series' own, or challenge 0.
LiveChallengeChoice* MultiplayerSeries_GetChallenge(LiveChallengeChoice* out, const MultiplayerInfo* info,
                                                 uint32_t game); // 0x824E4B48
