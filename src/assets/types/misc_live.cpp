#include "assets/types/misc.h"

// The live game's misc assets: the structs of game/live_challenges.h and others, named by each visitor.
namespace assets
{
namespace
{
constexpr uint32_t kLiveKey = 0x20;
constexpr uint32_t kLiveName = 0x40;
constexpr uint32_t kGameTypeHeader = 0x52C;
constexpr uint32_t kGameTypeCategory = 0x28;

// LivePartyParam of game/multiplayer.cpp
void VisitPartyParam(Codec& c, uint32_t at)
{
    c.Text("name", at, kLiveName);
    c.Aid("dialog", at + 0x40);
}

// LiveGameTypeColour
void VisitLiveColour(Codec& c, uint32_t at)
{
    c.Text("paintName", at, kLiveKey);
    c.Text("gameFlagName", at + 0x20, kLiveName);
    c.Text("fontTagName", at + 0x60, kLiveKey);
    c.F32("tintScale", at + 0x80);
}

// LiveGameTypeTeam
void VisitRankedSide(Codec& c, uint32_t at)
{
    c.I32("colourPlayerValue", at);
    c.Text("gameFlagName", at + 4, kLiveName);
}

// LiveChallengeCategoryRecord
void VisitLiveCategory(Codec& c, uint32_t at)
{
    c.I32("index", at);
    c.Text("nameKey", at + 4, kLiveKey);
    c.Aid("challengeList", at + 0x24);
}

// LiveChallengeRecord
void VisitLiveChallenge(Codec& c, uint32_t at)
{
    c.Text("worldNameKey", at, kLiveKey);
    c.Text("gameNameKey", at + 0x20, kLiveKey);
    c.U32("maxPlayers", at + 0x40);
    c.F32("vehicleDamageScale", at + 0x44);
    c.Aid("level", at + 0x48);
    c.Aid("teamLevel", at + 0x4C);
    c.Aid("coopLevel", at + 0x50);
    c.Aid("aiPlayerList", at + 0x54);
    c.Aid("image", at + 0x58);
    c.Aid("fastestFinisherDialog", at + 0x5C);
    c.Text("descriptionKey", at + 0x60, kLiveKey);
    c.Text("coopLoadingTextKey", at + 0x80, kLiveKey);
    c.Text("teamLoadingTextKey", at + 0xA0, kLiveKey);
    c.Text("noTeamsLoadingTextKey", at + 0xC0, kLiveKey);
    c.I32("allowsRewind", at + 0xE0);
    c.I32("allowsVehicleOwnerChange", at + 0xE4);
    c.I32s("skillGroups", at + 0xEC, 8);
    c.U32("advisedVehicles", at + 0x10C);
}

void VisitLiveKey(Codec& c, uint32_t at)
{
    c.Text("key", at, kLiveKey);
}

// NetworkEnumRecord of game/network_enum.h
void VisitNetworkRecord(Codec& c, uint32_t at)
{
    c.Aid("assetId", at);
    c.U32("weight", at + 4);
    c.U32("hasNetObj", at + 8);
    c.U32("isSpecialBlock", at + 0xC);
    c.U32("hasControls", at + 0x10);
}
} // namespace

void VisitPartyParams(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x44, VisitPartyParam);
}

// LiveGameTypeListHeader, then its categories to the end.
void VisitGameTypeList(Codec& c, uint32_t at)
{
    if (c.Size() < kGameTypeHeader || (c.Size() - kGameTypeHeader) % kGameTypeCategory != 0)
    {
        c.Fail("not a header and whole categories");
        return;
    }
    c.Text("vehicleTypeOneKey", at, kLiveKey);
    c.Text("vehicleTypeZeroKey", at + 0x20, kLiveKey);
    c.U32("timerSeconds", at + 0x60);
    c.U32("unk64", at + 0x64);
    c.U32("autoContinueSeconds", at + 0x68);
    c.U32("nextGameSeconds", at + 0x6C);
    c.F32("vehicleDamageScale", at + 0x70);
    c.Aid("loadingTextKeys", at + 0x74);
    c.List("colours", at + 0x78, 8, 0x84, VisitLiveColour);
    c.List("teams", at + 0x498, 2, 0x44, VisitRankedSide);
    c.U32("menuMusicCue", at + 0x520);
    c.F32("menuMusicVolume", at + 0x524);
    c.U32("menuMusicDucks", at + 0x528);
    c.List("records", at + kGameTypeHeader, (c.Size() - kGameTypeHeader) / kGameTypeCategory, kGameTypeCategory,
           VisitLiveCategory);
}

void VisitLiveChallenges(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x110, VisitLiveChallenge);
}

void VisitLiveKeys(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, kLiveKey, VisitLiveKey);
}

void VisitNetworkEnum(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x14, VisitNetworkRecord);
}
} // namespace assets
