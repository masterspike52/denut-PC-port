#pragma once

#include <cstdint>

#include "game/achievements.h"

struct Profile;

using SaveCallback = void (*)(void* arg, Profile* profile);

// A queued save, 532 bytes on the Xbox.
struct SaveRequest
{
    int32_t isQueued;           // 0x00, queued
    int32_t isStarted;          // 0x04, started; SaveQueue_Update finishes it once the system UI leaves state 4
    Profile* profile;           // 0x08, whose storage it saves to
    int32_t forceSelector;      // 0x0C, starts the save with flag 0x200
    SaveCallback callbacks[64]; // 0x10, called with the matching callbackArgs once it's finished
    void* callbackArgs[64];     // 0x110
    int32_t changesSaveDevice;  // 0x210
};

constexpr int kSaveRequestCount = 8;

// What a started save hands the system UI's device selector (state 4); the overlapped is cleared for each one.
struct SaveJob
{
    XOverlapped overlapped;  // 0x00, 0x82DE8988
    Profile* profile;        // 0x1C, 0x82DE89A4, whose pad index the selector is shown to
    int32_t contentType;     // 0x20, 0x82DE89A8, content type
    uint32_t contentFlags;   // 0x24, 0x82DE89AC, 0x200 or 0
    uint64_t requestedBytes; // 0x28, 0x82DE89B0
    void* deviceOut;         // 0x30, 0x82DE89B8, 0xE8 into the profile; gets the device id
};

extern SaveJob g_saveJob;
extern int32_t dword_82E187F8;
extern SaveRequest g_saveRequests[kSaveRequestCount];
extern int32_t g_isSaveRequestRunning; // set while a save is under way

struct PlayerSaveRequest;

void SaveQueue_Update(); // 0x8226DD48
void SaveQueue_RequestSave(Profile* profile, int32_t forceSelector, PlayerSaveRequest* request, int32_t changesSaveDevice); // 0x822F5EC0
