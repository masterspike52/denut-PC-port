#include "game/content_service.h"

#include <new>

#include "core/array.h"
#include "core/frame_timer.h"
#include "core/memory.h"
#include "game/content_albums.h"
#include "game/profiles.h"
#include "game/session.h"
#include "libraries/xam.h"
#include "libraries/xnet.h"

ContentService* g_contentService; // 0x82E19BE8
uint8_t g_contentServiceCreated;  // 0x82E19AED

namespace
{
constexpr uint32_t kTitleId = 0x4D5307ED;
constexpr uint16_t kWinsockVersion = 0x0202;
constexpr int32_t kTaskRunning = 2;
constexpr int32_t kStatusUnset = static_cast<int32_t>(0x80B00050);
constexpr int32_t kAbortResult = static_cast<int32_t>(0x80004005); // E_FAIL
} // namespace

// 0x821BCE18
ContentService* ContentService_Get()
{
    if (g_contentServiceCreated)
        return g_contentService;
    g_contentServiceCreated = 1;
    void* memory = Mem_Alloc(sizeof(ContentService));
    g_contentService = memory ? new (memory) ContentService() : nullptr;
    return g_contentService;
}

// 0x824A28C8
ContentService::ContentService()
{
    managerTask = 0;
    listeners = Array_Create(sizeof(ContentTaskListener*), 4);
    isRunning = 0;
    lastRunningTime = Time_SinceStartup();
}

// 0x824E3AD0
void ContentService::vf0()
{
}

// 0x824E3AD0
void ContentService::vf1()
{
}

// 0x824A25E0
void ContentService::vf2(uint32_t unk, uint32_t unk2)
{
    vf9(0, 0, unk, unk2);
}

// 0x821B4DB8
void ContentService::vf3(uint32_t unk, uint32_t unk2)
{
    vf9(0, 1, unk, unk2);
}

// 0x824A2600
void ContentService::vf4(uint32_t unk, uint32_t unk2)
{
    vf9(0, 2, unk, unk2);
}

// 0x824A2620
void ContentService::vf5(uint32_t unk, uint32_t unk2)
{
    vf9(1, 2, unk, unk2);
}

// 0x824A2640
void ContentService::vf6(uint32_t unk, uint32_t unk2)
{
    vf9(0, 3, unk, unk2);
}

// 0x824A2660
void ContentService::vf7(uint32_t unk, uint32_t unk2)
{
    vf9(0, 4, unk, unk2);
}

// 0x824A2680
void ContentService::vf8(uint32_t unk, uint32_t unk2)
{
    vf9(0, 5, unk, unk2);
}

// 0x824E3AD0
void ContentService::vf9(int32_t, int32_t, uint32_t, uint32_t)
{
}

// 0x824E3AD0
void ContentService::vf10()
{
}

// 0x824A29F8. Frees the listener array; the map and the lock go with the object.
ContentService::~ContentService()
{
    Mem_Free(listeners);
}

void ContentService::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x824A2A80. Starts XNet and Winsock 2.2, then the content manager with the two callbacks below.
bool ContentService_Start(ContentService* service)
{
    XNetStartupParams params = {};
    params.cfgSizeOfStruct = sizeof(XNetStartupParams);
    params.cfgFlags = 7;
    params.cfgSockMaxDgramSockets = 0xFF;
    params.cfgSockMaxStreamSockets = 0xFF;
    params.cfgSockDefaultRecvBufsizeInK = 0xFF;
    params.cfgSockDefaultSendBufsizeInK = 0xFF;
    params.cfgKeyRegMax = 0xFF;
    if (XNetStartup(&params) || ContentService_util_82A05190() < 0)
        return false;

    WsaData data;
    const int32_t error = WSAStartup(kWinsockVersion, &data);
    if (error || data.version[1] != 2 || data.version[0] != 2)
    {
        NetDll_XNetCleanup_thunk();
        if (!error)
            NetDll_WSACleanup_thunk();
        return false;
    }

    if (ContentManager_Initialize(kTitleId, GetModuleHandleA(nullptr), "XNACon", service, &service->managerTask) < 0 ||
        ContentManager_SetCallbacks(ContentService_OnTaskComplete, ContentService_NotifyListeners, nullptr) < 0)
    {
        return false;
    }
    service->isRunning = 1;
    return true;
}

// 0x824A2F40. Every listener hears of it; the task is closed unless one of them keeps it.
int32_t ContentService_OnTaskComplete(uint32_t* task, int32_t result, uint32_t unk)
{
    Array* listeners = ContentService_Get()->listeners;
    bool kept = false;
    for (auto** it = reinterpret_cast<ContentTaskListener**>(listeners->begin);
         it < reinterpret_cast<ContentTaskListener**>(listeners->end); ++it)
    {
        const bool keeps = (*it)->vf0(task, result, unk);
        kept = kept || keeps;
    }
    if (!kept)
        ContentManager_CloseTask(*task);
    return 1;
}

// 0x824A2FD8
int32_t ContentService_NotifyListeners(uint32_t* task, int32_t result, uint32_t unk)
{
    Array* listeners = ContentService_Get()->listeners;
    for (auto** it = reinterpret_cast<ContentTaskListener**>(listeners->begin);
         it < reinterpret_cast<ContentTaskListener**>(listeners->end); ++it)
    {
        (*it)->vf1(task, result, unk);
    }
    return 1;
}

// 0x824A2BB0. A task already in the map keeps its first handler.
bool ContentService_RegisterTask(ContentService* service, uint32_t task, ContentTaskHandler* handler, void* userData)
{
    auto* entry = static_cast<ContentTaskEntry*>(Mem_Alloc(sizeof(ContentTaskEntry)));
    if (entry)
    {
        entry->handler = handler;
        entry->userData = userData;
        entry->isCancelled = 0;
    }
    service->runningTasks.insert({task, entry});
    return true;
}

// 0x824A2C20. The task runs on, but its handler is no longer told.
bool ContentService_CancelTask(ContentService* service, uint32_t task)
{
    const auto it = service->runningTasks.find(task);
    if (it == service->runningTasks.end())
        return false;
    it->second->isCancelled = 1;
    return true;
}

// 0x824A2D18
void ContentService_AbortPendingTasks(ContentService* service)
{
    for (auto& [task, entry] : service->runningTasks)
    {
        if (entry->isCancelled)
            continue;
        if (entry->handler)
            entry->handler->vf0(kAbortResult, entry->userData);
        entry->isCancelled = 1;
    }
}

// 0x824A2DF8. Retires the first task that has stopped running.
void ContentService_Update_helper_824A2DF8(ContentService* service)
{
    for (auto it = service->runningTasks.begin(); it != service->runningTasks.end(); ++it)
    {
        const int32_t status = Common_util_8225D578(it->first);
        if (status == kTaskRunning)
            continue;
        XTS_TaskClose(it->first);
        ContentTaskEntry* entry = it->second;
        if (!entry->isCancelled && entry->handler)
            entry->handler->vf0(status, entry->userData);
        Mem_Free(entry);
        service->runningTasks.erase(it);
        return;
    }
}

// 0x821C8850. Polls the service, for up to 0.15 seconds while an upload or a fetch runs.
void ContentService_Update(ContentService* service)
{
    int32_t status = kStatusUnset;
    bool running = false;
    if (service->managerTask)
    {
        if (PhotoAlbum_Get()->ContentUpload::isUploading || ReplayAlbum_Get()->ContentUpload::isUploading ||
            ReplayShare_Get()->isFetching || ContentShare_Get()->isFetching)
        {
            const float start = Time_SinceStartup();
            for (uint32_t i = 0; i < 12; ++i)
            {
                status = Common_util_8225D578(service->managerTask);
                if (Time_SinceStartup() - start >= 0.15f)
                    break;
            }
        }
        else
        {
            status = Common_util_8225D578(service->managerTask);
        }
        running = status == kTaskRunning || status == 0;
    }
    service->isRunning = running;
    if (status != kStatusUnset)
        ContentService_Update_helper_824A2DF8(service);

    if (g_session.hasFirstPlayer)
    {
        const Profile* player = g_session.players[0];
        if (!player || (player->multiplayerPrivilege != 2 && player->multiplayerPrivilege != 1))
            ContentService_AbortPendingTasks(service);
    }
    if (service->isRunning)
        service->lastRunningTime = Time_SinceStartup();
    else if (Time_SinceStartup() - service->lastRunningTime > 5.0f)
        ContentService_AbortPendingTasks(service);
}
