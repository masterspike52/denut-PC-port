#include "core/io/file_manager.h"

#include <cstring>
#include <new>

#include "core/io/asset_database.h"
#include "core/io/async_file_system.h"
#include "core/io/io_queue.h"
#include "game/loading_screen.h"
#include "platform/platform.h"

FileManager* g_fileManager;
platform::Event* g_syncLoadEvents[2]; // 0x82DE9320
uint8_t g_fileSystemInitialized; // 0x82E18239

namespace
{
constexpr uint32_t kErrorCancelled = 1223; // ERROR_CANCELLED, not reported to the error hook
constexpr int32_t kRetiredFrameCount = 5;
} // namespace

// 0x826CC090
IoResult* IoResult_CreateAutoFree(uint32_t* ownsResult)
{
    auto* result = new (IoAllocBlock(sizeof(IoResult))) IoResult{};
    result->status.store(kIoIncomplete);
    result->state.store(0, std::memory_order_release);
    if (ownsResult)
        *ownsResult = 1;
    return result;
}

// 0x826CC158
uint32_t IoResult_Free(FileRequest* request, IoResult** callerResult, IoResult* result)
{
    if (callerResult)
        result->status.store(kIoShutdown, std::memory_order_release);
    else if (result)
        IoResult_Delete(result);
    delete request;
    return kIoShutdown;
}

// 0x826CF318
void AddDatabaseRequest::Begin(FileManager* manager)
{
    if (!manager->mountsInFlight)
        manager->mounting = 1;
    ++manager->mountsInFlight;
    FileManager_InsertDatabase(manager, database);
    started = 0;
}

// 0x826CF370. A database that fails to start or load is removed again.
uint32_t AddDatabaseRequest::Poll(FileManager* manager)
{
    uint32_t status;
    if (!started)
    {
        status = database->Start();
        if (status == kIoPending || status == kIoIncomplete)
        {
            started = 1;
            return status;
        }
        if (status)
        {
            database->status.store(status);
            FileManager_RemoveDatabase(manager, database->id);
        }
    }
    else
    {
        status = database->Poll(manager);
        database->status.store(status);
        if (status == kIoPending || status == kIoIncomplete)
            return status;
        if (status)
            FileManager_RemoveDatabase(manager, database->id);
    }

    if (!--manager->mountsInFlight)
        manager->mounting = 0;
    return status;
}

// 0x826CBB50
FileManager::FileManager(IoQueue* queuePrototype) : requests(queuePrototype->Clone()), waitCallback(FileManager_void)
{
    handlers = static_cast<AssetTypeHandler*>(IoAlloc(kAssetTypeHandlerCount * sizeof(AssetTypeHandler)));
    std::memset(handlers, 0, kAssetTypeHandlerCount * sizeof(AssetTypeHandler));
}

// 0x8228FB08
void FileManager_void()
{
    IoThread_Kick();
    LoadingScreen_KeepAlive();
}

// 0x826CBCD0. The manager keeps a clone, so the caller's database can live on the stack.
uint32_t FileManager_AddDatabase(AssetDatabase* database, IoCallback callback, void* userData)
{
    FileManager* manager = g_fileManager;
    AssetDatabase* clone = database->Clone();

    uint32_t ownsResult = 0;
    IoResult* result = IoResult_CreateAutoFree(&ownsResult);
    auto* request = new AddDatabaseRequest(callback, userData, result, ownsResult);
    if (request)
        request->database = clone;

    if (manager->requests->Push(request, false))
        return IoResult_Free(request, nullptr, result);
    return 0;
}

bool FileManager_IsBusy(const FileManager* manager)
{
    // The I/O thread changes both meanwhile. One that comes in between the two shows in the second look at the size.
    const size_t running = manager->active.size();
    return running != manager->flushing || running != manager->active.size();
}

// 0x826CBE88
uint32_t FileManager_ProcessPending(FileManager* manager)
{
    uint32_t count = 0;
    for (auto it = manager->active.begin(); it != manager->active.end();)
    {
        FileRequest* request = *it;
        const uint32_t status = request->Poll(manager);
        request->result->status.store(status, std::memory_order_release);
        if (status == kIoPending && !request->isFlushing && request->OnlyFlushes())
        {
            request->isFlushing = true;
            ++manager->flushing;
        }
        // Whoever flushes kicks the I/O thread at the end, which can see to its other jobs until then.
        if (status != kIoPending || !request->isFlushing)
            ++count;
        if (status == kIoPending || status == kIoIncomplete || request->result->state == 1)
        {
            ++it;
            continue;
        }

        if (request->isFlushing) // before it's taken out, so that the others never look like fewer than they are
            --manager->flushing;
        it = manager->active.erase(it);
        const uint32_t resultStatus = request->result->status;
        if (resultStatus && resultStatus != kErrorCancelled && manager->errorHook)
            manager->errorHook();
        if (request->callback)
            request->callback(request->result, request->userData);
        request->result->state.store(kIoResultComplete, std::memory_order_release);
        if (static_cast<int32_t>(request->ownsResult) > 0 && request->result)
            IoResult_Delete(request->result);
        delete request;
    }
    return count;
}

// 0x826CC2E8. Goes after any databases with the same sort key.
void FileManager_InsertDatabase(FileManager* manager, AssetDatabase* database)
{
    std::lock_guard guard(manager->lock);
    auto it = manager->databases.begin();
    while (it != manager->databases.end() && database->sortKey >= (*it)->sortKey)
        ++it;
    manager->databases.insert(it, database);
}

// 0x826CC3F8. The database is stopped outside the lock, then retired.
void FileManager_RemoveDatabase(FileManager* manager, uint8_t id)
{
    AssetDatabase* found = nullptr;
    {
        std::lock_guard guard(manager->lock);
        for (AssetDatabase* database : manager->databases)
        {
            if (database->id == id)
            {
                found = database;
                break;
            }
        }
    }
    if (!found)
        return;

    found->Stop();

    std::lock_guard guard(manager->lock);
    for (auto it = manager->databases.begin(); it != manager->databases.end(); ++it)
    {
        AssetDatabase* database = *it;
        if (database->id == id)
        {
            manager->databases.erase(it);
            manager->retired.push_back(database);
            break;
        }
    }
}

// 0x826CBDE0. Holds back new requests and waits for the I/O thread to see it before removing the database.
void FileManager_UnmountDatabase(uint8_t id)
{
    FileManager* manager = g_fileManager;
    const int32_t inFlight = manager->mountsInFlight;
    if (!inFlight)
        manager->mounting = 1;
    const uint32_t held = manager->requestsHeldBack;
    manager->mountsInFlight = inFlight + 1;
    if (!held)
    {
        do
        {
            if (manager->waitCallback)
                manager->waitCallback();
            platform::YieldThread();
        } while (!manager->requestsHeldBack);
    }
    FileManager_RemoveDatabase(manager, id);
    if (--manager->mountsInFlight == 0)
        manager->mounting = 0;
}

// 0x826CC6A8. With 0xFF every database gets a say, in order; otherwise only the one with that id.
void FileManager_Resolve(FileManager* manager, const AssetKey* key, uint8_t database, AssetDatabase** outDatabase,
                         IoFile** outFile, uintptr_t openContext, bool filtered)
{
    std::lock_guard guard(manager->lock);
    for (AssetDatabase* candidate : manager->databases)
    {
        if (filtered && !candidate->SupportsReaders())
            continue;
        if (database == kAssetDatabaseAny)
        {
            candidate->Resolve(key, *outFile, *outDatabase, outFile, outDatabase, openContext);
        }
        else if (candidate->id == database)
        {
            candidate->Resolve(key, nullptr, nullptr, outFile, outDatabase, openContext);
            break;
        }
    }
}

// 0x826CC830
AssetDatabase* FileManager_FindDatabase(FileManager* manager, uint8_t id)
{
    std::lock_guard guard(manager->lock);
    for (AssetDatabase* database : manager->databases)
    {
        if (database->id == id)
            return database;
    }
    return nullptr;
}

// 0x826CCB88. Returns how many retired databases still have loaders.
uint32_t FileManager_ProcessRetired(FileManager* manager)
{
    std::lock_guard guard(manager->lock);
    uint32_t busy = 0;
    for (auto it = manager->retired.begin(); it != manager->retired.end();)
    {
        AssetDatabase* database = *it;
        if (database->useCount)
        {
            ++busy;
            ++it;
        }
        else if (database->retiredFrames != kRetiredFrameCount)
        {
            ++database->retiredFrames;
            ++it;
        }
        else
        {
            it = manager->retired.erase(it);
            delete database;
        }
    }
    return busy;
}

// 0x821DDBF0
bool FileManager_Contains(const AssetKey* key, uint8_t database)
{
    FileManager* manager = g_fileManager;
    std::lock_guard guard(manager->lock);
    for (AssetDatabase* candidate : manager->databases)
    {
        if ((database == kAssetDatabaseAny || database == candidate->id) && candidate->Contains(key))
            return true;
    }
    return false;
}

// 0x8228A2B8. Waits for every request, queued or running, and every retired database.
void FileManager_WaitUntilIdle()
{
    for (;;)
    {
        bool idle;
        {
            std::lock_guard guard(g_fileManager->lock);
            idle = !FileManager_IsBusy(g_fileManager);
        }
        if (idle && g_fileManager->requests->IsEmpty())
        {
            std::lock_guard guard(g_fileManager->lock);
            if (g_fileManager->retired.empty())
                break;
        }
        IoThread_Kick();
        LoadingScreen_KeepAlive();
    }
}

// 0x8228EAB8
void FileSystem_Init()
{
    for (platform::Event*& event : g_syncLoadEvents)
        event = platform::CreateAutoResetEvent();
    g_fileSystemInitialized = 1;

    LockFreeIoQueue queuePrototype(0);
    g_fileManager = new FileManager(&queuePrototype);
    IoThread_Kick();
}
