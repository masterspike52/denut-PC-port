#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <unordered_map>

#include "core/asset_id.h"
#include <vector>

struct MultiPlayerMenu_SpecificChallengeMenu_c;

// An AI player a local team test game adds, 92 bytes on the Xbox.
struct LiveChallengeAiPlayer
{
    char textKey[0x40]; // 0x00, its text key, from the challenge's aiPlayerList
    std::string name;   // 0x40, the name its remote profile gets: the key's text, narrowed
};

// A challenge as its list asset holds it, 0x110 bytes; the loader copies it to the start of a LiveChallenge.
struct LiveChallengeRecord
{
    char worldNameKey[0x20];          // 0x00, the text key of worldName
    char gameNameKey[0x20];           // 0x20, of gameName
    uint32_t maxPlayers;              // 0x40, the most players a match takes
    float vehicleDamageScale;         // 0x44, the game's vehicle damage scale online
    AssetId level;                    // 0x48, its level
    AssetId teamLevel;                // 0x4C, its team level; while it's clear, a set level serves teams too
    AssetId coopLevel;                // 0x50, its co-op level; the second lists also take the challenges with it set
    AssetId aiPlayerList;             // 0x54, its AI players: a list of 64-byte text keys
    AssetId image;                    // 0x58, its image in the game info
    uint32_t fastestFinisherDialog;   // 0x5C, the dialog state 18 queues naming the fastest finisher, 0 for none
    char descriptionKey[0x20];        // 0x60, the text key of description
    char coopLoadingTextKey[0x20];    // 0x80, of coopLoadingText
    char teamLoadingTextKey[0x20];    // 0xA0, of teamLoadingText
    char noTeamsLoadingTextKey[0x20]; // 0xC0, of noTeamsLoadingText
    int32_t unkE0;                    // 0xE0, Common_util_821B4CD0 needs it set
    int32_t allowsVehicleOwnerChange; // 0xE4, while clear, a vehicle's net object can't change owner
    uint8_t unkE8[4];
    // 0xEC: the g_liveChallengeSkillGroups entries it's filed under, two per kind (10, 6, 9 then 5); the second may be
    // 0 for none.
    int32_t skillGroups[8];   // 0xEC
    uint32_t advisedVehicles; // 0x10C, the vehicles it advises: 1 land, 2 air, 4 water, 8 carrying
};
static_assert(sizeof(LiveChallengeRecord) == 0x110);

// A live challenge, 480 bytes on the Xbox: g_liveChallengesById maps its id to it, the category lists hold it, and
// Multiplayer_Get gives the current game's (as CurrentLiveChallenge).
struct LiveChallenge : LiveChallengeRecord
{
    std::u16string gameName;  // 0x110, online the challenge start shows it second
    std::u16string worldName; // 0x12C, shown first
    int32_t category;       // 0x148, its category; at 3, state 11 hands the score and time scene a clear showsScore
    uint32_t id;            // 0x14C, its id, in the loader's order; Session_UpdatePresence's value for presence 5
    uint32_t categoryIndex; // 0x150, its index in its category's challenges
    uint8_t unk154[8];
    std::vector<LiveChallengeAiPlayer> aiPlayers; // 0x15C, the AI players a local team test game adds
    std::u16string description;        // 0x16C
    std::u16string coopLoadingText;    // 0x188
    std::u16string teamLoadingText;    // 0x1A4
    std::u16string noTeamsLoadingText; // 0x1C0
    // 0x1DC, set for a DLC challenge: a custom series that picks it sets its hasDlcChallenge, and a win sets flag 1407
    // plus id.
    uint8_t isDlc; // 0x1DC
};
extern LiveChallenge g_loadedLiveChallenges[100]; // the loaded challenges, by load order

// A category as the game type list holds it, 40 bytes.
struct LiveChallengeCategoryRecord
{
    int32_t index;         // 0x00, its index
    char nameKey[0x20];    // 0x04, the text key of name
    AssetId challengeList; // 0x24, its challenge list
};
static_assert(sizeof(LiveChallengeCategoryRecord) == 0x28);

// One of the six live challenge categories, 120 bytes on the Xbox.
struct LiveChallengeCategory : LiveChallengeCategoryRecord // 0x82E1C404
{
    uint8_t hasChallenges = 0; // 0x28, set while it has challenges
    std::vector<LiveChallenge*> challenges;           // 0x2C
    std::vector<LiveChallenge*> challengesWithoutDlc; // 0x44, what picks take while g_loadedDlcCount isn't above 0
    std::u16string name;                              // 0x5C, its name
};

extern LiveChallengeCategory g_liveChallengeCategories[6];

// One of the live game type list's eight colours, 0x84 bytes.
struct LiveGameTypeColour
{
    char paintName[0x20];    // 0x00, its "paint_colours" entry
    char gameFlagName[0x40]; // 0x20, a game flag's name
    char fontTagName[0x20];  // 0x60, its name for a font tag
    float tintScale;         // 0x80, the tint's scale at its start
};

// One of the game type list's two teams, 0x44 bytes.
struct LiveGameTypeTeam
{
    int32_t colourPlayerValue; // 0x00, the player value whose colour the side takes
    char gameFlagName[0x40];   // 0x04, a game flag's name
};

// The live game type list's 0x52C-byte header, which UsesStr_livechallenges_loctext copies from the asset.
struct LiveGameTypeListHeader // 0x82E1BED8
{
    char vehicleTypeOneKey[0x20];  // 0x00, the challenge text key while Class82159308_util_824B2008 gives 1
    char vehicleTypeZeroKey[0x20]; // 0x20, and while it gives 0
    uint8_t unk40[0x20];
    uint32_t timerSeconds; // 0x60, the multiplayer timer's seconds while the game info's leavesAutomatically is clear
    uint8_t unk64[4];
    uint32_t autoContinueSeconds; // 0x68, the results' seconds before continue shows on its own
    uint32_t nextGameSeconds;     // 0x6C, the results' seconds till the next series game
    float vehicleDamageScale;     // 0x70, online, the vehicle damage scale before the game's own
    AssetId loadingTextKeys;      // 0x74, a list of 32-byte text keys
    LiveGameTypeColour colours[8]; // 0x78
    LiveGameTypeTeam teams[2];     // 0x498
    uint32_t menuMusicCue;   // 0x520, the multiplayer menu's music cue
    float menuMusicVolume;   // 0x524, its volume
    uint32_t menuMusicDucks; // 0x528, its duck flag, as ScriptCommand_util takes it
};
static_assert(sizeof(LiveGameTypeListHeader) == 0x52C);
extern LiveGameTypeListHeader g_liveGameTypes;
// The frontend world's sound entry the multiplayer menu's music plays in, -1 before it first plays.
extern int32_t g_multiplayerMenuMusic;
struct GameWorld;
// The menu's music leaves the world's stack when it's on top, else it's paused.
void Class82150178_shared(GameWorld* world); // 0x824AD070

struct LocTextReader;
extern LocTextReader g_liveChallengesLocText;    // "livechallenges_loctext", section "game"
extern LocTextReader g_dlcLiveChallengesLocText; // "dlc_livechallenges_loctext", section "game"
extern void* g_paintColours;                     // the "paint_colours" asset, kept loaded
extern uint32_t g_unfilledLiveCategoryCount;     // the categories the loader found unfilled
extern AssetId g_lobbyTeamZeroIcon;              // "mplobbyteamzeroicon"
extern AssetId g_lobbyTeamOneIcon;               // "mplobbyteamoneicon"
extern AssetId g_lobbyAnyTeamIcon;               // "mplobbyanyteamicon"
extern std::vector<std::u16string> g_liveLoadingTexts; // the texts of the header's loadingTextKeys that have one

// Opens the loctexts and loads the game type list: its header, categories and challenges, then the colours and sides.
void UsesStr_livechallenges_loctext(); // 0x824ACBC0
// Fills the record's category once, then loads its challenges; dlc marks them.
void UsesStr_livechallenges_loctext_helper(const LiveChallengeCategoryRecord* record, bool dlc); // 0x824AD750
// Gives the challenges their ids a category at a time, the fullest first, filing each as it goes.
void UsesStr_livechallenges_loctext_helper_824ADC68(); // 0x824ADC68
void UsesStr_livechallenges_loctext_helper_824AE1C8(LiveChallenge* challenge); // 0x824AE1C8, files it by kind
// The key's text from the live challenge loctext, else the DLC one's; empty for neither.
std::u16string LocText_LookupUIString(const std::string& key); // 0x824AEA60
extern std::unordered_map<uint32_t, LiveChallenge*> g_liveChallengesById; // the live challenges by id

// The challenges UsesStr_livechallenges_loctext_helper lists for category 6.
extern std::vector<LiveChallenge*> g_liveChallengesWithoutDlc;
// The challenges loaded; a series of all challenges counts this many games while MultiplayerInfo's includesDlc is set.
extern uint32_t g_liveChallengeCount;

LiveChallenge* MultiPlayerMenu_util(uint32_t id); // 0x824AD1A0, the challenge with the id; traps without one
// A random text of g_liveLoadingTexts, the clock seeding rand.
const char16_t* UsesStr_mpmenus_ComponentOptionsSummary_helper(); // 0x824ACFC0
// The vehicles the challenge advises, as its "mpmenus_GameEntryInfoVehicleAdvise<count>" text puts them.
std::u16string MultiPlayerMenu_FormatVehicleAdvise(const LiveChallenge* challenge); // 0x824AD2D8

// A challenge as a net field packs it.
struct LiveChallengeChoice // 0x824C1728
{
    uint32_t id;              // 0x00, the id
    int32_t category;         // 0x04, the challenge's category
    bool isRandom;            // 0x08, the flag sent with it
    LiveChallenge* challenge; // 0x0C, the challenge
};
class NetField;
// Reads a 6-bit challenge id and a flag bit from the field; the id must name a challenge.
LiveChallengeChoice* Group824AD130_824C1728(LiveChallengeChoice* out, NetField* field); // 0x824C1728
// Writes the challenge's id and flag to the field the same way.
void MultiplayerPrompts_util_824C1690(NetField* field, const LiveChallengeChoice* challenge); // 0x824C1690
extern uint32_t g_liveChallengeIdBits; // the bits a challenge id takes in a series; the challenge loader sets it
// Category 6 takes the id with first set, else the index into g_liveChallengesWithoutDlc; others index their lists.
LiveChallenge* MultiplayerPrompts_util_824AD210(int32_t category, uint32_t index, bool first); // 0x824AD210
// The category's first challenge from challenges, or with first clear from challengesWithoutDlc; null for none.
LiveChallenge* Group824AD130(int32_t category, bool first); // 0x824AD130
// 96 bytes on the Xbox: the challenges the loader files under one of the 9 values, with the kinds they come in.
struct LiveChallengeSkillGroup // 0x82E284A0
{
    std::map<uint32_t, std::vector<uint32_t>> kindsById;           // 0x00, by challenge id: kinds 9, 5, 10 or 6
    std::map<uint32_t, std::vector<uint32_t>> kindsByIdWithoutDlc; // 0x20, likewise without the DLC challenges
    std::deque<uint32_t> recentPicks;                              // 0x40, the last 3 ids Group824AD130_824AE630 picked
};
extern LiveChallengeSkillGroup g_liveChallengeSkillGroups[9];
// A random challenge filed under the value, passing over the last picks on the first lap; null while none is.
// Of a random kind it comes in, teamGame is set without bit 1 and vehicleType without bit 4.
LiveChallenge* Group824AD130_824AE630(int32_t value, bool* teamGame, bool* vehicleType, bool all); // 0x824AE630
// A random challenge of the category (3 for 0 and 1); with flagged set it walks on to one with a coopLevel.
LiveChallenge* Group824AD130_824AE4E0(uint32_t category, bool flagged, bool first); // 0x824AE4E0
// Fills the first entry of each of the menu's four lists with a random challenge.
void Common_util_8257FD90(MultiPlayerMenu_SpecificChallengeMenu_c* menu); // 0x8257FD90
