#include "game/save_queue.h"

#include "game/profiles.h"
#include "game/system_ui.h"

SaveJob g_saveJob; // 0x82DE8988
int32_t dword_82E187F8;
SaveRequest g_saveRequests[kSaveRequestCount]; // 0x82E187FC
int32_t g_isSaveRequestRunning;                // 0x82E1989C

namespace
{
constexpr int32_t kSystemUiSaving = 4;
constexpr int32_t kSavingBit = 4; // set in g_systemUIBlockers by system UI state 4
constexpr uint32_t kSaveFlag200 = 0x200;

void FinishRequest(SaveRequest& request)
{
    Profile* profile = request.profile;
    if (profile && Player_Owner(profile))
    {
        if (request.changesSaveDevice)
        {
            SaveQueue_util_822877E8(profile, Player_Owner(profile));
            SaveQueue_util_822878B8(profile, 1);
        }
        SaveQueue_util(profile, 1);
    }
    for (int i = 0; i < 64; ++i)
    {
        if (request.callbacks[i])
        {
            request.callbacks[i](request.callbackArgs[i], request.profile);
            request.callbacks[i] = nullptr;
            request.callbackArgs[i] = nullptr;
        }
    }
    request.profile = nullptr;
    request.isQueued = 0;
    request.isStarted = 0;
    g_isSaveRequestRunning = 0;
}

// Inlined: gives the request's first free callback slot UsesStr_storage_cancelsavedevice and the argument.
void AddCallback(SaveRequest& request, void* arg)
{
    for (int i = 0; i < 64; ++i)
    {
        if (!request.callbacks[i])
        {
            request.callbacks[i] = UsesStr_storage_cancelsavedevice;
            request.callbackArgs[i] = arg;
            return;
        }
    }
}

// Inlined in SaveQueue_Update and Player_util_822F5EC0: starts the request through system UI state 4.
void StartRequest(SaveRequest& request)
{
    request.isStarted = 1;
    g_saveJob.contentFlags = request.forceSelector ? kSaveFlag200 : 0;
    g_saveJob.requestedBytes = 0;
    g_saveJob.contentType = 1;
    Profile* profile = request.profile;
    dword_82E187F8 = 0;
    g_isSaveRequestRunning = 1;
    g_saveJob.deviceOut = &profile->unkE1[7]; // 0xE8 into the profile
    g_saveJob.profile = profile;
    g_saveJob.overlapped = {};
    if (g_systemUIState != kSystemUiSaving)
        SystemUI_SetState(kSystemUiSaving);
}
} // namespace

// 0x8226DD48. Once the system UI's saving bit clears, finishes the started saves and starts the next.
void SaveQueue_Update()
{
    if (!g_isSaveRequestRunning || (g_systemUIBlockers & kSavingBit))
        return;

    for (SaveRequest& request : g_saveRequests)
    {
        if (request.isStarted)
            FinishRequest(request);
    }

    SaveRequest* next = nullptr;
    for (SaveRequest& request : g_saveRequests)
    {
        if (request.isQueued)
        {
            next = &request;
            break;
        }
    }
    if (!next)
    {
        g_isSaveRequestRunning = 0;
        return;
    }
    StartRequest(*next);
}

// 0x822F5EC0. Adds the request's callback to the profile's queued save, or queues one and starts it when
// nothing is under way.
void Player_util_822F5EC0(Profile* profile, int32_t forceSelector, PlayerSaveRequest* request, int32_t changesSaveDevice)
{
    for (SaveRequest& queued : g_saveRequests)
    {
        if (queued.profile == profile)
        {
            AddCallback(queued, request);
            return;
        }
    }

    SaveRequest* free = nullptr;
    for (SaveRequest& queued : g_saveRequests)
    {
        if (!queued.isQueued)
        {
            free = &queued;
            break;
        }
    }
    if (!free)
        return;
    free->isQueued = 1;
    if (changesSaveDevice)
    {
        SaveQueue_util_822878B8(profile, 0);
        SaveQueue_util_822877E8(profile, 0);
    }
    SaveQueue_util(profile, 0);
    Player_SetStorageDeviceId(profile, 0);
    free->profile = profile;
    free->forceSelector = forceSelector;
    free->changesSaveDevice = changesSaveDevice;
    AddCallback(*free, request);
    if (!g_isSaveRequestRunning)
        StartRequest(*free);
}
