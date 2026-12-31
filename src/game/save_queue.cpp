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
constexpr uint32_t kForceSelectorFlag = 0x200;

void FinishRequest(SaveRequest& request)
{
    Profile* profile = request.profile;
    if (profile && Profile_GetContentDevice(profile))
    {
        if (request.changesSaveDevice)
        {
            Profile_SetSaveDevice(profile, Profile_GetContentDevice(profile));
            Profile_SetSaveDeviceReady(profile, 1);
        }
        Profile_SetContentDeviceReady(profile, 1);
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

// Inlined: gives the request's first free callback slot Storage_OnDeviceSelectorClosed and the argument.
void AddCallback(SaveRequest& request, void* arg)
{
    for (int i = 0; i < 64; ++i)
    {
        if (!request.callbacks[i])
        {
            request.callbacks[i] = Storage_OnDeviceSelectorClosed;
            request.callbackArgs[i] = arg;
            return;
        }
    }
}

// Inlined in SaveQueue_Update and SaveQueue_RequestSave: starts the request through system UI state 4.
void StartRequest(SaveRequest& request)
{
    request.isStarted = 1;
    g_saveJob.contentFlags = request.forceSelector ? kForceSelectorFlag : 0;
    g_saveJob.requestedBytes = 0;
    g_saveJob.contentType = 1;
    Profile* profile = request.profile;
    dword_82E187F8 = 0;
    g_isSaveRequestRunning = 1;
    g_saveJob.deviceOut = &profile->contentDevice;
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
void SaveQueue_RequestSave(Profile* profile, int32_t forceSelector, PlayerSaveRequest* request, int32_t changesSaveDevice)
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
        Profile_SetSaveDeviceReady(profile, 0);
        Profile_SetSaveDevice(profile, 0);
    }
    Profile_SetContentDeviceReady(profile, 0);
    Profile_SetContentDevice(profile, 0);
    free->profile = profile;
    free->forceSelector = forceSelector;
    free->changesSaveDevice = changesSaveDevice;
    AddCallback(*free, request);
    if (!g_isSaveRequestRunning)
        StartRequest(*free);
}
