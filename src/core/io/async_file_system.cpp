#include "core/io/async_file_system.h"

#include "core/async_load.h"
#include "core/game_callbacks.h"
#include "core/io/async_core.h"
#include "core/io/bundle_reader.h"
#include "core/io/file_manager.h"
#include "core/io/io_device.h"
#include "core/io/io_file.h"
#include "core/io/io_queue.h"
#include "core/jobs.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "core/thread_context.h"
#include "core/thread_registry.h"
#include "platform/platform.h"

char g_gameRootPath[kGameRootPathSize];
platform::Event* g_ioJobTakenEvent; // 0x82DF0B1C

namespace
{
constexpr int kIoThreadSlot = 1;
constexpr uint32_t kIoThreadProcessor = 4;
constexpr int kCaffBufferOwner = 1;
constexpr uint32_t kDvdDeviceUnk0C = 16;
constexpr int32_t kReadAllPriority = 2;

// Inlined into IoThread_Loop: one pass over the file manager and the async core.
// Returns non-zero while anything is still in flight.
uint32_t PumpFileManager()
{
    FileManager* manager = g_fileManager;
    uint32_t busy = 0;
    if (manager->mounting)
    {
        busy = 1;
        manager->requestsHeldBack = 1;
    }
    else
    {
        manager->requestsHeldBack = 0;
        void* item = nullptr;
        manager->requests->Pop(&item);
        while (item)
        {
            ++busy;
            auto* request = static_cast<FileRequest*>(item);
            request->Begin(manager);
            manager->active.push_back(request);
            if (manager->mounting == 1)
                break;
            manager->requests->Pop(&item);
        }
    }
    busy += FileManager_ProcessPending(manager);
    busy += FileStreamer_Pump(&manager->streamer, manager);
    busy += FileManager_ProcessRetired(manager);

    AsyncCore* core = g_asyncCore;
    uint32_t transfers = AsyncCore_ProcessCommands(core);
    transfers |= AsyncCore_StartTransfers(core);
    transfers |= AsyncCore_PollTransfers(core);
    AsyncCore_Cleanup(core);
    platform::YieldThread();
    return transfers + busy;
}

void IoThreadStartCallback(intptr_t)
{
    IoThread_Start();
}

void IoThreadLoopCallback(intptr_t arg)
{
    IoThread_Loop(arg);
}
} // namespace

// 0x822F64F8
void AsyncFileSystem_Init()
{
    String_CopyTruncated(g_gameRootPath, sizeof(g_gameRootPath), "GAME:\\");

    LockFreeIoQueue queuePrototype(0);

    g_ioFileFactory = new IoFileFactory;

    // The Xbox build calls XFileCacheInit here; the PC has no title file cache to set up.

    g_asyncCore = new AsyncCore(&queuePrototype);
    AsyncCore_PostCreateChannel();

    BundleReader readerPrototype;
    g_asyncCore->bufferOwners[kCaffBufferOwner] = readerPrototype.Clone();

    DvdDevice devicePrototype("", kDvdDeviceUnk0C);
    AsyncCore_PostMountDevice(&devicePrototype);

    g_gameCallbacks[kCallbackThreadStart + kIoThreadSlot] = IoThreadStartCallback;
    g_gameCallbacks[kCallbackThreadLoop + kIoThreadSlot] = IoThreadLoopCallback;

    g_ioJobTakenEvent = platform::CreateAutoResetEvent(true);
}

// 0x822F6928. Clears the same per-thread fields as ThreadContext_Reset, then moves to core 4.
void IoThread_Start()
{
    ThreadContext_Reset();
    platform::SetThreadProcessor(g_threadRegistry.records[kIoThreadSlot].handle, kIoThreadProcessor);
}

// 0x822F6988. The I/O thread's job loop; a pump job runs the file manager until it goes idle.
void IoThread_Loop(intptr_t)
{
    JobMessage* message = nullptr;
    ThreadRegistry_GetSlot(platform::CurrentThreadId());

    bool empty;
    do
    {
        if (message)
            Mem_Free(message);

        message = Job_PopForCurrentThread();
        platform::SetEvent(g_ioJobTakenEvent);
        if (message)
        {
            if (message->type == kJobCompressReplayChunk || message->type == kJobAsyncLoad2)
                ReplayChunk_HandleJob(message);
            else if (message->type == kJobPumpFileManager)
                while (PumpFileManager())
                {
                }
            else
                Job_Execute(message);
        }

        platform::BlockingQueue* queue = g_jobQueues[ThreadRegistry_GetSlot(platform::CurrentThreadId())];
        empty = queue ? platform::QueueIsEmpty(queue) : true;
    } while (!empty);

    if (message)
        Mem_Free(message);
}

// 0x8222D4B0. The event is set again each time the I/O thread takes a job, so at most one pump job is queued.
void IoThread_Kick()
{
    if (!platform::TryWaitEvent(g_ioJobTakenEvent))
        return;
    Job_Post(kJobPumpFileManager, kIoThreadSlot);
}

// 0x822F5AE0. The Xbox also formats unlisted codes into a 16-byte buffer; nothing in the port reads it.
uint32_t IoError_Report(uint32_t status)
{
    return status;
}

// 0x822F6B70
uint32_t File_ReadAll(IoFile* file, void** outBuffer, uint32_t* outSize, IoCallback callback, void* userData,
                      IoResult** outOpen, IoResult** outRead, IoResult** outClose)
{
    uint32_t status = AsyncCore_PostOpen(g_asyncCore, file, kReadAllPriority, nullptr, userData, outOpen);
    if (!status)
    {
        status = AsyncCore_PostRead(g_asyncCore, file, file->bufferOwner, 0, 0, nullptr, outBuffer, outSize,
                                    kReadAllPriority, callback, userData, outRead);
        if (!status)
            status = AsyncCore_PostClose(g_asyncCore, file, kReadAllPriority, nullptr, userData, outClose);
    }
    IoThread_Kick();
    return IoError_Report(status);
}
