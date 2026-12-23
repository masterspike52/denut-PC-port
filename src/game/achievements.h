#pragma once

#include <cstdint>

struct Profile;

// The XDK's XOVERLAPPED, 28 bytes; state holds 997 (ERROR_IO_PENDING) while the call runs.
struct XOverlapped
{
    uint32_t state;  // 0x00
    uint32_t result; // 0x04
    uint32_t unk08;
    void* event; // 0x0C, hEvent
    uint32_t unk10;
    uint32_t unk14;
    uint32_t extendedError; // 0x18
};

// One looked-up user, 16 bytes.
struct UserStatusEntry
{
    uint64_t key;
    int32_t status;
    uint32_t unk0C;
};

// The function-local static at 0x82E2B200; on the Xbox it starts with the base vtable 0x82124430.
struct UserStatusCache
{
    uint32_t unk04;
    int32_t storedCount;               // 0x08, lookups stored so far; entries are reused modulo 70
    uint32_t unk0C;
    UserStatusEntry entries[70]; // 0x10
    uint8_t answersUnavailable;  // 0x470, every query returns 4 while set
    uint8_t answersBanned;       // 0x471, every query returns 1 while set
};

UserStatusCache* UserStatusCache_Get();                                   // 0x8226C258
int32_t UserStatusCache_Query(UserStatusCache* cache, uint64_t key);      // 0x8226C5F8
void Player_AwardAchievement(Profile* profile, uint32_t achievement);    // 0x82278C80
void Player_PollAchievements(Profile* profile);                          // 0x82287CC8
void Achievements_Write(uint8_t pad);                                    // 0x82278E78
void AudioVolumes_util_helper(Profile* profile);                         // 0x82278D78, queues the flagged ones
void Game_UpdateUnknown78B80();                                         // 0x82278B80
void Player_SetFlag(Profile* profile, int32_t set, uint32_t flag, bool notify); // 0x82332728
void Player_ClearProgressBit(Profile* profile, int32_t set, uint32_t flag);     // 0x82332930
void Player_NoteProgressTime(Profile* profile);                                 // 0x824E8FA0
int32_t WorldChallenges_FindGameCounter(const char* name);                      // 0x824AC030
void Player_AddNotes(Profile* profile, int32_t notes, int32_t world, int32_t quiet); // 0x824AC078
void Player_SpendNotes(Profile* profile, int32_t notes);                             // 0x824AC140
void ScriptCommand_util_824AC1C0(Profile* profile, int32_t counter, int32_t amount, int32_t quiet); // 0x824AC1C0
int32_t UsesStr_first_tt_award_helper(Profile* player, uint32_t flag, int32_t count, int32_t quiet); // 0x82548320
bool Player_IsProgressFlagSet(const Profile* profile, int32_t set, uint32_t index);          // 0x824AC280
void Common_util_824AC2D8(Profile* profile, int32_t set, uint32_t index, bool notify);       // 0x824AC2D8
