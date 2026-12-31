#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <list>
#include <mutex>
#include <vector>

#include "core/io/file_streamer.h"
#include "core/io/io_alloc.h"
#include "core/io/io_command.h"

class AssetDatabase;
class AssetKey;
class IoFile;
class IoQueue;
struct AssetIdList;

namespace platform
{
struct Event;
}

class FileManager;

// Base vtable 0x8210F04C. Posted to the FileManager's queue; the I/O thread begins it, then polls it.
class FileRequest : public IoBlockAllocated
{
public:
    FileRequest(IoCallback callback_, void* userData_, IoResult* result_, uint32_t ownsResult_)
        : callback(callback_), userData(userData_), result(result_), ownsResult(ownsResult_)
    {
    }
    virtual ~FileRequest() = default; // 0x82296210
    virtual void Begin(FileManager* manager) = 0;
    virtual uint32_t Poll(FileManager* manager) = 0;
    virtual void Cancel() = 0;
    virtual bool OnlyFlushes() const { return false; } // port only: all is written and the disk just has to say so

    IoCallback callback;
    void* userData;
    IoResult* result;
    uint32_t ownsResult;
    bool isFlushing = false; // port only: counted in FileManager::flushing
};

// vtable 0x82166F40; 28 bytes on the Xbox.
class AddDatabaseRequest : public FileRequest
{
public:
    using FileRequest::FileRequest;
    ~AddDatabaseRequest() override = default; // 0x826CF2D0

    void Begin(FileManager* manager) override;    // 0x826CF318
    uint32_t Poll(FileManager* manager) override; // 0x826CF370
    void Cancel() override {}                     // 0x824E3AD0

    AssetDatabase* database = nullptr;
    uint32_t started = 0;
};

class LoadAssetRequest;

// Per asset type callbacks the streamer runs as loads finish and assets are released.
// onLoaded can post child loads with the request as their group; onFinished runs once they are done.
struct AssetTypeHandler
{
    void (*onLoaded)(IoResult* result, void* userData, LoadAssetRequest* request);
    void (*onFinished)(IoResult* result, void* userData);
    void (*onReleased)(void* data, AssetKey* key);
};

constexpr uint32_t kAssetTypeHandlerCount = 88;

// 416 bytes on the Xbox. Owns the asset databases and the streamer, and runs requests on the I/O thread.
class FileManager : public IoAllocated
{
public:
    explicit FileManager(IoQueue* queuePrototype); // 0x826CBB50

    IoQueue* requests;
    std::list<FileRequest*> active;
    std::atomic<size_t> flushing = 0; // port only: how many of those just wait for the disk to flush a save
    std::vector<AssetDatabase*> databases; // ascending by sortKey
    std::recursive_mutex lock;
    std::vector<AssetDatabase*> retired; // deleted a few frames after their last loader is done
    FileStreamer streamer;
    int32_t mountsInFlight = 0;
    uint32_t mounting = 0; // the I/O thread takes no new requests while a database is mounting
    void (*errorHook)() = nullptr;
    AssetTypeHandler* handlers;
    uint32_t handlerCount = kAssetTypeHandlerCount;
    uint32_t requestsHeldBack = 0; // 0x198, set while mounting holds back new requests
    void (*waitCallback)();
};

// Inlined at every use: an asset type's handlers, or null past the end of the table.
inline AssetTypeHandler* FileManager_Handler(FileManager* manager, uint32_t type)
{
    const int32_t index = static_cast<int32_t>(type);
    if (index < 0 || index >= static_cast<int32_t>(manager->handlerCount))
        return nullptr;
    return &manager->handlers[index];
}

extern FileManager* g_fileManager;              // 0x82DE9328
extern platform::Event* g_syncLoadEvents[2];
extern uint8_t g_fileSystemInitialized;

IoResult* IoResult_CreateAutoFree(uint32_t* ownsResult);                              // 0x826CC090
uint32_t IoResult_Free(FileRequest* request, IoResult** callerResult, IoResult* result); // 0x826CC158

void FileManager_void(); // 0x8228FB08
uint32_t FileManager_AddDatabase(AssetDatabase* database, IoCallback callback, void* userData); // 0x826CBCD0
// Port only, in the place of asking whether any request runs: those that are flushing don't count, as a hard disk can
// take half a second for that.
bool FileManager_IsBusy(const FileManager* manager);
uint32_t FileManager_ProcessPending(FileManager* manager);                                    // 0x826CBE88
void FileManager_InsertDatabase(FileManager* manager, AssetDatabase* database);               // 0x826CC2E8
void FileManager_RemoveDatabase(FileManager* manager, uint8_t id);                            // 0x826CC3F8
void FileManager_UnmountDatabase(uint8_t id);                                                        // 0x826CBDE0
void FileManager_Resolve(FileManager* manager, const AssetKey* key, uint8_t database, AssetDatabase** outDatabase,
                         IoFile** outFile, uintptr_t openContext, bool filtered);          // 0x826CC6A8
AssetDatabase* FileManager_FindDatabase(FileManager* manager, uint8_t id);                    // 0x826CC830
uint32_t FileManager_ProcessRetired(FileManager* manager);                                    // 0x826CCB88
bool FileManager_Contains(const AssetKey* key, uint8_t database);                             // 0x821DDBF0
void FileManager_WaitUntilIdle();                                                             // 0x8228A2B8
void FileSystem_Init();                                                                       // 0x8228EAB8
