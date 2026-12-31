#pragma once

#include <cstdint>

#include "core/asset_id.h"

struct ChallengeGameRecord;

// One challenge of a world, 208 bytes; its numbers come from the challenge asset's type 1 record.
struct WorldChallenge
{
    uint32_t actId;           // 0x00, the act's id
    char16_t name[80];        // 0x04, the name
    AssetId challengeAsset;   // 0xA4, the challenge asset
    uint32_t levelAsset;      // 0xA8, the id's second word
    int32_t noteFlag;         // 0xAC, the flag named at the record's 0x158, 0 for none
    int32_t jiggyFlag;        // 0xB0, likewise at 0x198
    int32_t trophyFlag;       // 0xB4, likewise at 0x1D8
    uint32_t unkB8;           // 0xB8, not set here
    int32_t bestCounter;      // 0xBC, the game counter named at the record's 0x25C
    int32_t scoreKind;        // 0xC0, the record's 0x2A8
    int32_t lowerIsBetter;    // 0xC4, the record's 0x2AC
    int32_t leaderboardOrder; // 0xC8, ChallengeId_Order of the record's id
    int32_t jiggyCount;       // 0xCC, the record's 0x258
};

// An act's type 3 entry, 188 bytes.
struct WorldChallengeExtra
{
    uint32_t actId;         // 0x00, the act's id
    char16_t name[80];      // 0x04, the name
    AssetId challengeAsset; // 0xA4, the asset
    uint32_t levelAsset;    // 0xA8, the id's second word
    int32_t wonFlag;        // 0xAC, the flag named at the record's 0x198, 0 for none
    uint32_t unkB0;         // 0xB0, not set here
    int32_t jinjoCounter;   // 0xB4, the game counter named at the record's 0x218
    int32_t scoreKind;      // 0xB8, the record's 0x2A8
};

// One act of a world, 24 bytes on the Xbox.
struct WorldChallengesAct
{
    uint32_t actId;              // 0x00, the act's id
    int32_t challengeCount;      // 0x04, its challenge count
    int32_t extraCount;          // 0x08, its type 3 entry count
    WorldChallenge* challenges;  // 0x0C, its first challenge
    WorldChallengeExtra* extras; // 0x10, its first type 3 entry
    int32_t jiggyTotal;          // 0x14, the sum of its challenges' jiggyCount
};

// A world's acts and challenges in one allocation: acts, then challenges, then type 3 entries.
struct WorldChallenges
{
    WorldChallengesAct* acts; // 0x00, the acts, right after this header
    char16_t worldName[80];   // 0x04, the world's name
    int32_t actCount;         // 0xA4, the act count
    int32_t challengeCount;   // 0xA8, the challenge count
    int32_t extraCount;       // 0xAC, the type 3 entry count
    int32_t jiggyTotal;       // 0xB0, the sum of the challenges' jiggyCount
};

WorldChallenges* WorldChallenges_Create(int32_t index);                     // 0x824A18C8
int32_t ChallengeId_Order(uint32_t id);                                     // 0x824B3838
int32_t WorldChallenges_FindNotesFlag(const ChallengeGameRecord* records); // 0x823E9320
int32_t WorldChallenges_FindJiggyFlag(const ChallengeGameRecord* records);           // 0x823E93A0
int32_t WorldChallenges_FindTrophyFlag(const ChallengeGameRecord* records);           // 0x823E9420
int32_t WorldChallenges_FindSkipIntroFlag(const ChallengeGameRecord* records); // 0x823E94A0
int32_t WorldChallenges_FindVehicleDialogFlag(const ChallengeGameRecord* records);              // 0x823E9520
bool WorldChallenges_FindChallenge(const AssetId* id, int32_t* world, int32_t* act, int32_t* challenge); // 0x824A2338
