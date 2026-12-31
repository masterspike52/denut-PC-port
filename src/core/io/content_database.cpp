#include "core/io/content_database.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <new>

#include "core/asset_id_list.h"
#include "core/asset_key.h"
#include "core/asset_names.h"
#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/io/io_command.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "core/text_reader.h"
#include "game/achievements.h"
#include "game/profiles.h"
#include "libraries/xam.h"
#include "platform/platform.h"

// Opens, creates and closes a content package for one profile. 904 bytes on the Xbox, from Mem_AllocZeroed.
struct XContentOp
{
    Profile* profile;         // 0x00, its pad index is the content calls' user
    XContentData contentData; // 0x4
    char rootName[256];       // 0x138, the root name the package mounts as
    char fileName[43];        // 0x238, the package's file name
    char16_t displayName[128]; // 0x264, its display name
    int32_t isPending;         // 0x364, set while an overlapped call runs
    XOverlapped overlapped;    // 0x368
    uint32_t result;           // 0x384, the last call's result
};

// A file inside a mounted package. 804 bytes on the Xbox, from Mem_AllocZeroed.
struct ContentFile
{
    char name[256];             // 0x000, the name as given
    char path[256];             // 0x100, "root:\name"
    char fallbackPath[256];     // 0x200, the same for the fallback name, or empty
    XContentOp* contentOp;      // 0x300
    void* handle;               // 0x304, the file handle
    int32_t isPending;          // 0x308, set while an overlapped read or write runs
    XFileOverlapped overlapped; // 0x30C
    uint32_t error;             // 0x320, the last error
};

namespace
{
constexpr uint32_t kErrorInvalidData = 13;          // ERROR_INVALID_DATA
constexpr uint32_t kErrorAlreadyExists = 183;       // ERROR_ALREADY_EXISTS
constexpr uint32_t kErrorDiskFull = 112;            // ERROR_DISK_FULL
constexpr uint32_t kErrorFunctionFailed = 1627;     // ERROR_FUNCTION_FAILED
constexpr uint32_t kErrorDeviceNotConnected = 1167; // ERROR_DEVICE_NOT_CONNECTED
constexpr uint32_t kStatusPending = 259;            // STATUS_PENDING in an OVERLAPPED
constexpr uint32_t kNoOffset = 0xFFFFFFFF;          // a synchronous read or write
constexpr uint32_t kResolvedRevision = 0xEEEEEEEE;
constexpr uint32_t kNoRevision = 0xFFFFFFFF;
constexpr uint32_t kOpenExisting = 3;
constexpr uint32_t kCreateAlways = 2;
constexpr uint32_t kContentOpenExisting = 3; // XContentCreate flags
constexpr uint32_t kContentCreate = 0x12;
constexpr uint32_t kContentTypeSaveGame = 1;
constexpr uint32_t kContentTypeMarketplace = 2;
constexpr float kHeaderTag = 1.21f; // the first word of a save package's header
constexpr const char* kCrossTitleRoot = "xtitle";
constexpr uint32_t kOwnTitleId = 0x4D5307ED;    // skipped by the cross-title scan
constexpr uint32_t kBanjoKazooieTitleId = 0x58410954;  // its savegame.dat word at 2048 is read
constexpr uint32_t kBanjoTooieTitleId = 0x58410955; // its savegame.dat word at 2576 is read

// Set while any content package is open; the loaders and tasks take turns.
int32_t g_contentPackageInUse = 0; // 0x82E1824C

void* const kInvalidHandle = reinterpret_cast<void*>(static_cast<intptr_t>(-1));

uint32_t LockTag()
{
    return platform::CurrentThreadId() + 1;
}

void FreeResult(IoResult* result)
{
    if (result)
        IoResult_Delete(result);
}

// Inlined before every overlapped call.
void ResetOverlapped(XOverlapped* overlapped)
{
    if (overlapped->event)
        CloseHandle(overlapped->event);
    std::memset(overlapped, 0, sizeof(XOverlapped));
}

void ResetOverlapped(XFileOverlapped* overlapped)
{
    if (overlapped->event)
        CloseHandle(overlapped->event);
    std::memset(overlapped, 0, sizeof(XFileOverlapped));
}

ContentDatabaseEntry MakeEntry(AssetId id, const AssetFileDesc* file)
{
    ContentDatabaseEntry entry = {};
    entry.id = id;
    WString_CopyS(entry.packageTitle, 128, file->packageTitle);
    entry.deviceId = file->deviceId;
    return entry;
}

// Inlined into Start: reads the two other titles' savegame.dat words and unlocks what their bits ask for.
void ReadOtherTitleSaves(ContentDatabase* database)
{
    const uint32_t userIndex = static_cast<uint32_t>(database->profile->padIndex);
    uint32_t bufferSize = 0;
    void* handle = nullptr;
    if (XContentCreateCrossTitleEnumerator(userIndex, 0, kContentTypeSaveGame, 0, 1, &bufferSize, &handle) || !handle)
        return;

    uint32_t flags = 0;
    uint32_t tooieFlags = 0;
    XContentCrossTitleData content;
    uint32_t items = 0;
    while (!XEnumerateCrossTitle(handle, &content, sizeof(content), &items, nullptr))
    {
        if (content.titleId == kOwnTitleId)
            continue;

        XOverlapped overlapped = {};
        void* event = CreateEventW(nullptr, 0, 0, nullptr);
        overlapped.event = event;
        if (XContentCrossTitleCreate(userIndex, kCrossTitleRoot, &content, kOpenExisting, nullptr, nullptr,
                                              0, 0))
        {
            CloseHandle(event);
            continue;
        }

        char pattern[260];
        std::snprintf(pattern, sizeof(pattern), "%s:\\*.*", kCrossTitleRoot);
        XFindData found;
        void* search = FindFirstFileA(pattern, &found);
        if (search != kInvalidHandle)
        {
            do
            {
                if (std::strcmp(found.fileName, "savegame.dat") != 0)
                    continue;
                char path[260];
                std::snprintf(path, sizeof(path), "%s:\\%s", kCrossTitleRoot, found.fileName);
                void* file = CreateFileA(path, 0x80000000, 0, nullptr, kOpenExisting, 128, nullptr);
                if (file == kInvalidHandle)
                    continue;
                // Read raw, as on the Xbox, where the file's words are big-endian.
                uint32_t read = 0;
                if (content.titleId == kBanjoKazooieTitleId)
                {
                    SetFilePointer(file, 2048, nullptr, 0);
                    if (!ReadFile(file, &flags, 4, &read, nullptr))
                        flags = 0;
                }
                else if (content.titleId == kBanjoTooieTitleId)
                {
                    SetFilePointer(file, 2576, nullptr, 0);
                    if (!ReadFile(file, &tooieFlags, 4, &read, nullptr))
                        tooieFlags = 0;
                }
                CloseHandle(file);
            } while (FindNextFileA(search, &found));
            CloseHandle(search);
        }
        XamContentClose(kCrossTitleRoot, &overlapped);
    }
    ContentDatabase_ApplyOtherTitleSaves(database, flags, tooieFlags);
    CloseHandle(handle);
}
} // namespace

bool g_dlcPackageFound = false; // 0x82E18236

// 0x822F5E10
void XContentOp_Create(XContentOp** out, Profile* profile, const char* rootName)
{
    auto* op = static_cast<XContentOp*>(Mem_AllocZeroed(sizeof(XContentOp)));
    *out = op;
    op->profile = profile;
    op->isPending = 0;
    op->result = 0;
    ResetOverlapped(&op->overlapped);
    String_CopyTruncated(op->rootName, sizeof(op->rootName), rootName);
    op->fileName[0] = '\0';
    op->displayName[0] = u'\0';
}

// 0x822F5B78
void XContentOp_SetContentData(XContentOp** op, const char* fileName, const char16_t* displayName, uint32_t device,
                               bool marketplace)
{
    XContentOp* target = *op;
    String_CopyTruncated(target->fileName, sizeof(target->fileName), fileName);
    WString_CopyS(target->displayName, 128, displayName);
    String_CopyTruncated(target->contentData.fileName, sizeof(target->contentData.fileName), target->fileName);
    WString_CopyS(target->contentData.displayName, 128, target->displayName);
    target->contentData.contentType = marketplace ? kContentTypeMarketplace : kContentTypeSaveGame;
    target->contentData.deviceId = device;
}

// 0x822F5C58. Collects the result of a finished overlapped call; 0x80141201 for an unexpected error.
uint32_t XContentOp_CheckOverlapped(XContentOp* op)
{
    if (!op->isPending || op->overlapped.state == kIoPending)
        return 0;
    op->isPending = 0;
    const uint32_t result = XGetOverlappedExtendedError(&op->overlapped);
    op->result = result;
    if (!result || result == kErrorAlreadyExists || result == kIoPending)
        return 0;
    return 0x80141201;
}

// 0x822F5CD8. The Xbox resets the overlapped twice.
void XContentOp_BeginClose(XContentOp* op)
{
    ResetOverlapped(&op->overlapped);
    op->result = XamContentClose(op->rootName, &op->overlapped);
    if (op->result == kIoPending)
        op->isPending = 1;
}

// 0x822F5D70
void XContentOp_BeginCreate(XContentOp* op, uint32_t flags)
{
    ResetOverlapped(&op->overlapped);
    if (XamContentGetDeviceState(op->contentData.deviceId, nullptr))
        op->result = kErrorDeviceNotConnected;
    else
        op->result = XContentCreate(static_cast<uint32_t>(op->profile->padIndex), op->rootName, &op->contentData, flags, nullptr,
                                    nullptr, &op->overlapped);
    if (op->result == kIoPending)
        op->isPending = 1;
}

// 0x822F60D8. Without an op the names are on GAME:.
void ContentFile_Create(ContentFile** out, XContentOp* op, const char* name, const char* altName)
{
    auto* file = static_cast<ContentFile*>(Mem_AllocZeroed(sizeof(ContentFile)));
    *out = file;
    file->contentOp = op;
    file->isPending = 0;
    String_CopyTruncated(file->name, sizeof(file->name), name);
    if (op)
    {
        String_Printf(file->path, sizeof(file->path), "%s:\\%s", op->rootName, name);
        if (altName)
        {
            String_Printf(file->fallbackPath, sizeof(file->fallbackPath), "%s:\\%s", op->rootName, altName);
            return;
        }
    }
    else
    {
        String_Printf(file->path, sizeof(file->path), "GAME:\\%s", name);
        if (altName)
        {
            String_Printf(file->fallbackPath, sizeof(file->fallbackPath), "GAME:\\%s", altName);
            return;
        }
    }
    file->fallbackPath[0] = '\0';
}

// 0x822F61E0
void ContentFile_CheckOverlapped(ContentFile* file)
{
    if (!file->isPending || file->overlapped.status == kStatusPending)
        return;
    file->isPending = 0;
    uint32_t transferred = 0;
    const int32_t ok = GetOverlappedResult(file->handle, &file->overlapped, &transferred, 1);
    file->error = ok && transferred ? 0 : 30; // ERROR_READ_FAULT
}

// 0x822F6268. Returns the bytes a synchronous read got.
uint32_t ContentFile_Read(ContentFile* file, void* buffer, uint32_t size, uint32_t offset)
{
    XFileOverlapped* overlapped = nullptr;
    if (offset != kNoOffset)
    {
        ResetOverlapped(&file->overlapped);
        file->overlapped.offset = offset;
        overlapped = &file->overlapped;
    }
    uint32_t read = 0;
    if (!ReadFile(file->handle, buffer, size, &read, overlapped))
    {
        file->error = XGetLastError();
        if (file->error == kIoPending)
            file->isPending = 1;
    }
    return read;
}

// 0x822F6300
void ContentFile_Close(ContentFile* file)
{
    ResetOverlapped(&file->overlapped);
    file->overlapped.offset = 0;
    if (file->handle != kInvalidHandle)
    {
        CloseHandle(file->handle);
        file->handle = nullptr;
    }
}

// 0x822F6370. When the name isn't found the fallback name is tried.
bool ContentFile_Open(ContentFile* file, uint32_t access, uint32_t shareMode, uint32_t disposition)
{
    constexpr uint32_t kOverlappedFlag = 0x40000000; // FILE_FLAG_OVERLAPPED
    ResetOverlapped(&file->overlapped);
    file->overlapped.offset = 0;
    file->handle = CreateFileA(file->path, access, shareMode, nullptr, disposition, kOverlappedFlag, nullptr);
    if (file->handle == kInvalidHandle)
    {
        file->error = XGetLastError();
        if (file->error == 2 && file->fallbackPath[0]) // ERROR_FILE_NOT_FOUND
        {
            file->handle = CreateFileA(file->fallbackPath, access, shareMode, nullptr, disposition, kOverlappedFlag, nullptr);
            file->error = file->handle == kInvalidHandle ? XGetLastError() : 0;
        }
    }
    return true;
}

// 0x822F6448
void ContentFile_Write(ContentFile* file, const void* buffer, uint32_t size, uint32_t offset)
{
    XFileOverlapped* overlapped = nullptr;
    if (offset != kNoOffset)
    {
        ResetOverlapped(&file->overlapped);
        file->overlapped.offset = offset;
        overlapped = &file->overlapped;
    }
    if (file->handle == kInvalidHandle)
    {
        file->error = XGetLastError();
    }
    else
    {
        uint32_t written = 0;
        if (WriteFile(file->handle, buffer, size, &written, overlapped))
            return;
        file->error = XGetLastError();
        if (file->error == kIoPending)
        {
            file->isPending = 1;
            return;
        }
    }
    file->isPending = 0;
}

// 0x82298DE0. A null or 0 id leaves assetId unset.
ContentFileDesc::ContentFileDesc(const char16_t* displayName, const AssetId* id, const char* path_, uint32_t device,
                             uint32_t revision_, Profile* profile, const char* fileName)
    : deviceId(device), profile(profile)
{
    path = path_;
    revision = revision_;
    WString_CopyS(packageTitle, 128, displayName);
    if (id && *id)
        assetId = *id;
    if (fileName)
        String_CopyTruncated(packageFileName, sizeof(packageFileName), fileName);
    else
        packageFileName[0] = '\0';
}

// 0x82298CA8
AssetFileDesc::AssetFileDesc(const ContentFileDesc& desc)
    : IoFile(desc), deviceId(desc.deviceId), profile(desc.profile), assetId(desc.assetId)
{
    WString_CopyS(packageTitle, 128, desc.packageTitle);
    String_CopyTruncated(packageFileName, sizeof(packageFileName), desc.packageFileName);
}

// 0x82298D58. The package's file name, or the id as "0x%08x" when it has none.
void AssetFileDesc_GetPackageName(const AssetFileDesc* file, char* out, uint32_t size)
{
    if (file && file->packageFileName[0])
        String_CopyTruncated(out, size, file->packageFileName);
    else
        String_Printf(out, size, "0x%08x", file->assetId);
}

// 0x822963B8
ContentDatabase::ContentDatabase(uint8_t id_, uint32_t sortKey_, int32_t priority_, Profile* profile, int32_t forSaveGames,
                             bool isMarketplace, FileManager* manager)
    : profile(profile), forSaveGames(forSaveGames), isMarketplace(isMarketplace), fileManager(manager)
{
    id = id_;
    sortKey = sortKey_;
    priority = priority_;
    unk68 = Mem_AllocZeroed(4);
}

// 0x82296538
ContentDatabase::~ContentDatabase()
{
    if (unk68)
        Mem_Free(unk68);
    RecursiveLock_Enter(&lock, 0, LockTag());
    if (platform::Event* event = lock.event.exchange(nullptr))
        platform::DestroyEvent(event);
}

// 0x822965D0. The clone starts empty.
AssetDatabase* ContentDatabase::Clone()
{
    return new ContentDatabase(id, sortKey, priority, profile, forSaveGames, isMarketplace, fileManager);
}

// 0x82296968. Lists the profile's packages; a marketplace one starts its index.txt read and makes this pending.
uint32_t ContentDatabase::Start()
{
    RecursiveLock_Enter(&lock, 1, LockTag());
    if (!isMarketplace && !(forSaveGames && Profile_IsSaveDeviceReady(profile)) && !Profile_IsContentDeviceReady(profile))
    {
        RecursiveLock_Leave(&lock);
        return kErrorDeviceNotConnected;
    }

    if (!isMarketplace && forSaveGames)
        ReadOtherTitleSaves(this);

    uint32_t device = 0;
    uint32_t contentType = kContentTypeMarketplace;
    if (!isMarketplace)
    {
        device = static_cast<uint32_t>(forSaveGames ? Profile_GetSaveDevice(profile) : Profile_GetContentDevice(profile));
        contentType = kContentTypeSaveGame;
    }

    uint32_t bufferSize = 0;
    void* handle = nullptr;
    bool pending = false;
    if (!XamContentCreateEnumerator(static_cast<uint32_t>(profile->padIndex), device, contentType, 0, 999, &bufferSize,
                                      &handle) &&
        handle)
    {
        auto* contents = static_cast<XContentData*>(Mem_Alloc(bufferSize));
        uint32_t items = 0;
        XamEnumerate(handle, contents, bufferSize, &items, nullptr);
        CloseHandle(handle);
        for (uint32_t i = 0; i < items; ++i)
            pending |= ContentDatabase_AddPackage(this, contents[i].deviceId, contents[i].fileName, contents[i].displayName);
        Mem_Free(contents);
    }

    RecursiveLock_Leave(&lock);
    return pending ? kIoPending : kIoSuccess;
}

void ContentDatabase::Stop()
{
}

// 0x82297028. Each index.txt line is "<name> <revision> <version>"; the DLC package's own line marks the profile.
uint32_t ContentDatabase::Poll(FileManager*)
{
    if (!isMarketplace)
        return kIoSuccess;

    const uint32_t status = indexLoader->Poll(fileManager, indexResult);
    if (status)
    {
        if (status != kIoPending && status != kIoIncomplete)
        {
            FreeResult(indexResult);
            indexResult = nullptr;
        }
        return status;
    }

    void* buffer = indexResult->buffer;
    TextReader reader{static_cast<const char*>(buffer), static_cast<const char*>(buffer),
                      static_cast<int32_t>(indexResult->size.load())};
    reader.line[0] = '\0';
    for (const char* line = TextReader_NextLine(&reader); line; line = TextReader_NextLine(&reader))
    {
        char name[128] = {};
        uint32_t revision = 0;
        float version = 0.0f;
        std::sscanf(line, "%127s %u %f", name, &revision, &version);
        const AssetId assetId = AssetId_FromName(name, 0);
        const AssetId packageId = AssetId_FromName("aid_misc_banjoxdlc_dlccontentpackage1", 0);
        if (Movie_SameAsset(&assetId, &packageId))
        {
            g_dlcPackageFound = true;
            Profile_SetDlcDatabase(profile, id);
            Profile_SetDlcDevice(profile, indexFile->deviceId);
            Profile_SetDlcReady(profile, 1);
            continue;
        }

        AssetNames_Register(name);
        if (version <= 1.0f || version + 0.01f >= AssetType_GetVersion(AssetId_GetType(assetId)))
            entries.insert({assetId, MakeEntry(assetId, indexFile)});
    }

    Mem_Free(buffer);
    delete indexLoader;
    indexLoader = nullptr;
    FreeResult(indexResult);
    indexResult = nullptr;
    return kIoSuccess;
}

// 0x82297370. A file already from 0x83 is kept; otherwise one of this database's packages replaces it.
void ContentDatabase::Resolve(const AssetKey* key, IoFile* currentFile, AssetDatabase* currentDatabase,
                            IoFile** outFile, AssetDatabase** outDatabase, uintptr_t)
{
    RecursiveLock_Enter(&lock, 1, LockTag());
    ContentDatabaseEntry* entry = nullptr;
    if (!currentDatabase || currentDatabase->id != kAssetDatabaseDlc)
        entry = ContentDatabase_CopyEntry(this, &key->id);
    if (!entry)
    {
        *outDatabase = currentDatabase;
        *outFile = currentFile;
        RecursiveLock_Leave(&lock);
        return;
    }

    if (currentFile && currentDatabase)
        currentDatabase->ReleaseFile(currentFile);
    *outDatabase = this;

    char name[kIoPathSize];
    String_Printf(name, sizeof(name), "%08x", key->id);
    char fileName[kIoPathSize];
    const char* packageName = nullptr;
    if (isMarketplace)
    {
        AssetFileDesc_GetPackageName(indexFile, fileName, sizeof(fileName));
        packageName = fileName;
    }
    const ContentFileDesc desc(entry->packageTitle, &key->id, name, entry->deviceId, kResolvedRevision, profile, packageName);
    *outFile = new AssetFileDesc(desc);
    Mem_Free(entry);
    RecursiveLock_Leave(&lock);
}

void ContentDatabase::vf6()
{
}

void ContentDatabase::vf7()
{
}

// 0x826B9BC8
uint32_t ContentDatabase::CollectMatching(const AssetNameFilter*, AssetIdList**)
{
    return kIoSuccess;
}

// 0x82297620
uint32_t ContentDatabase::CollectByType(uint32_t type, AssetIdList** list)
{
    RecursiveLock_Enter(&lock, 1, LockTag());
    AssetIdList* const out = *list;
    for (const auto& item : entries)
    {
        if (AssetId_GetType(item.first) == type)
            AssetIdList_Add(out, &item.first);
    }
    RecursiveLock_Leave(&lock);
    return kIoSuccess;
}

// 0x82297738
bool ContentDatabase::Contains(const AssetKey* key)
{
    RecursiveLock_Enter(&lock, 1, LockTag());
    const bool found = entries.find(key->id) != entries.end();
    RecursiveLock_Leave(&lock);
    return found;
}

// 0x822975A8
AssetLoader* ContentDatabase::CreateLoader(IoFile* file)
{
    auto* loader = new ContentAssetLoader;
    loader->database = this;
    loader->file = file;
    loader->hasNoHeader = isMarketplace;
    return loader;
}

// 0x82297AD0
void ContentDatabase::DestroyLoader(AssetLoader* loader)
{
    delete loader;
}

// 0x82297AD0
void ContentDatabase::ReleaseFile(IoFile* file)
{
    delete file;
}

// 0x822977D0. An id already listed keeps its entry.
void ContentDatabase::AddAsset(const AssetKey* key, IoFile* file, uintptr_t)
{
    RecursiveLock_Enter(&lock, 1, LockTag());
    entries.insert({key->id, MakeEntry(key->id, static_cast<AssetFileDesc*>(file))});
    RecursiveLock_Leave(&lock);
}

// 0x82297888. The Xbox erases whatever its lookup returns, even the end of a missing key.
void ContentDatabase::RemoveAsset(const AssetKey* key)
{
    RecursiveLock_Enter(&lock, 1, LockTag());
    entries.erase(key->id);
    RecursiveLock_Leave(&lock);
}

// 0x822978F8. Replaces any entry for the id.
void ContentDatabase::AddIfMissing(const AssetKey* key, IoFile* file)
{
    RecursiveLock_Enter(&lock, 1, LockTag());
    entries.erase(key->id);
    entries.insert({key->id, MakeEntry(key->id, static_cast<AssetFileDesc*>(file))});
    RecursiveLock_Leave(&lock);
}

// 0x826B9BC8
bool ContentDatabase::SupportsReaders()
{
    return false;
}

// 0x826B9BC8
AssetFileReader* ContentDatabase::CreateReader(IoFile*, void*, int32_t)
{
    return nullptr;
}

void ContentDatabase::DestroyReader(AssetFileReader*)
{
}

// 0x82297A30. Names the caller's file after the id, then writes it with a ContentWriteTask.
AssetDatabaseTask* ContentDatabase::CreateAddTask(const AssetKey* key, uintptr_t fetchContext, uint32_t, IoFile** outFile)
{
    String_Printf((*outFile)->path, sizeof((*outFile)->path), "%08x", key->id);
    auto* task = new ContentWriteTask;
    task->database = this;
    task->key = key;
    task->fetchContext = fetchContext;
    task->file = static_cast<AssetFileDesc*>(*outFile);
    return task;
}

// 0x82297AD0
void ContentDatabase::DestroyAddTask(AssetDatabaseTask* task)
{
    delete task;
}

// 0x82297AF8. A listed id gets a file for its package, and the task deletes the package.
AssetDatabaseTask* ContentDatabase::CreateRemoveTask(const AssetKey* key, IoFile** file)
{
    if (ContentDatabaseEntry* entry = ContentDatabase_CopyEntry(this, &key->id))
    {
        char name[kIoPathSize];
        String_Printf(name, sizeof(name), "%08x", key->id);
        const ContentFileDesc desc(entry->packageTitle, &key->id, name, entry->deviceId, kNoRevision, profile, nullptr);
        *file = new AssetFileDesc(desc);
        Mem_Free(entry);
    }

    auto* task = new ContentDeleteTask;
    task->database = this;
    task->key = key;
    task->file = static_cast<AssetFileDesc*>(*file);
    return task;
}

// 0x82297C20
void ContentDatabase::DestroyRemoveTask(AssetDatabaseTask* task)
{
    if (task)
        delete task;
}

// 0x82297280. A Mem_Alloc copy of the id's entry, or null.
ContentDatabaseEntry* ContentDatabase_CopyEntry(AssetDatabase* database, const uint32_t* id)
{
    auto* self = static_cast<ContentDatabase*>(database);
    RecursiveLock_Enter(&self->lock, 1, LockTag());
    const auto it = self->entries.find(*id);
    ContentDatabaseEntry* copy = nullptr;
    if (it != self->entries.end())
    {
        copy = static_cast<ContentDatabaseEntry*>(Mem_Alloc(sizeof(ContentDatabaseEntry)));
        *copy = it->second;
    }
    RecursiveLock_Leave(&self->lock);
    return copy;
}

// 0x82296630. Each set bit marks one of profile->otherTitleSaves's bytes and sets a flag in both flag sets.
void ContentDatabase_ApplyOtherTitleSaves(ContentDatabase* database, uint32_t flags, uint32_t tooieFlags)
{
    struct Unlock
    {
        uint32_t bit;
        bool second; // tested against flags2
        uint32_t flag;
        uint32_t gameFlag;
    };
    static constexpr Unlock kUnlocks[] = {
        {0x80000, false, 0x10E, 0x703},     {0x800000, false, 0x110, 0x705},   {0x40000, false, 0x10D, 0x702},
        {0x400000, false, 0x10C, 0x701},    {0x200000, false, 0x10B, 0x700},   {0x100000, false, 0x10F, 0x704},
        {0x1000000, false, 0x111, 0x706},   {0x40000000, true, 0x7D, 0x4ED},   {0x20000000, true, 0x7E, 0x4EE},
        {0x10000000, true, 0x7F, 0x4EF},    {0x8000000, true, 0x80, 0x4F0},    {0x4000000, true, 0x81, 0x4F1},
        {0x2000000, true, 0x82, 0x4F2},     {0x1000000, true, 0x83, 0x4F3},
    };

    Profile* const profile = database->profile;
    for (size_t i = 0; i < std::size(kUnlocks); ++i)
    {
        const Unlock& unlock = kUnlocks[i];
        if (!((unlock.second ? tooieFlags : flags) & unlock.bit))
            continue;
        profile->otherTitleSaves[i] = 1;
        Player_SetFlag(profile, 1, unlock.flag, true);
        Player_SetFlag(profile, 0, unlock.gameFlag, true);
    }
}

// 0x82296DF0. A marketplace package starts its index.txt read and returns true; a save is listed under the id
// its "0x%08x" file name gives.
bool ContentDatabase_AddPackage(ContentDatabase* database, uint32_t device, const char* fileName, const char16_t* displayName)
{
    if (database->isMarketplace)
    {
        const AssetId none = 0;
        const ContentFileDesc desc(displayName, &none, "index.txt", device, 0, database->profile, fileName);
        database->indexFile = new AssetFileDesc(desc);

        auto* loader = new ContentAssetLoader;
        loader->database = database;
        loader->file = database->indexFile;
        loader->hasNoHeader = true;
        database->indexLoader = loader;
        loader->Start(2, nullptr);

        auto* result = new (IoAllocBlock(sizeof(IoResult))) IoResult{};
        result->status.store(kIoIncomplete);
        database->indexResult = result;
        return true;
    }

    char name[48];
    std::memcpy(name, fileName, 43);
    name[43] = '\0';
    uint32_t assetId = 0;
    std::sscanf(name, "0x%08x", &assetId);
    ContentDatabaseEntry entry = {};
    entry.id = assetId;
    WString_CopyS(entry.packageTitle, 128, displayName);
    entry.deviceId = device;
    database->entries.insert({assetId, entry});
    return false;
}

// 0x82298EA8
uint32_t ContentAssetLoader::Start(int32_t, void*)
{
    step = 0;
    isRunning = 1;
    status = kIoPending;
    return kIoSuccess;
}

// 0x82298ED0. Mounts the package, opens the file, checks a save's header, reads the rest and closes up.
uint32_t ContentAssetLoader::Poll(FileManager*, IoResult* out)
{
    auto* source = static_cast<AssetFileDesc*>(file);
    if (isRunning)
    {
        switch (step)
        {
        case 0:
            if (g_contentPackageInUse)
                return kIoPending;
            g_contentPackageInUse = 1;
            step = 1;
            break;

        case 1:
        {
            char name[43];
            AssetFileDesc_GetPackageName(source, name, sizeof(name));
            XContentOp_Create(&contentOp, source->profile, name);
            XContentOp_SetContentData(&contentOp, name, source->packageTitle, source->deviceId, hasNoHeader);
            XContentOp_BeginCreate(contentOp, kContentOpenExisting);
            step = 2;
            break;
        }

        case 2:
            XContentOp_CheckOverlapped(contentOp);
            if (contentOp->isPending)
                return kIoPending;
            if (const uint32_t error = contentOp->result)
            {
                Mem_Free(contentOp);
                step = 7;
                isRunning = 0;
                status = error;
            }
            else
            {
                char name[260];
                char altName[260];
                std::snprintf(name, sizeof(name), "%s", source->path);
                std::snprintf(altName, sizeof(altName), "%s", source->path2);
                ContentFile_Create(&contentFile, contentOp, name, altName);
                ContentFile_Open(contentFile, 0x90000000, 1, kOpenExisting);
                step = 3;
            }
            break;

        case 3:
        {
            ContentFile_CheckOverlapped(contentFile);
            if (contentFile->isPending)
                return kIoPending;
            uint32_t error = contentFile->error;
            if (!error)
            {
                fileSize = GetFileSize(contentFile->handle, nullptr);
                if (fileSize && !contentFile->error)
                {
                    fileData = Mem_Alloc(fileSize);
                    if (!hasNoHeader)
                    {
                        ContentFile_Read(contentFile, header, sizeof(header), 0);
                        step = 4;
                    }
                    else
                    {
                        ContentFile_Read(contentFile, fileData, fileSize, 0);
                        step = 5;
                    }
                    break;
                }
                error = contentFile->error;
            }
            // The file isn't closed here, as on the Xbox.
            status = error;
            Mem_Free(contentFile);
            XContentOp_BeginClose(contentOp);
            step = 6;
            break;
        }

        case 4:
            ContentFile_CheckOverlapped(contentFile);
            if (contentFile->isPending)
                return kIoPending;
            if (contentFile->error)
            {
                status = contentFile->error;
            }
            else if (header[0] != kHeaderTag || header[1] != AssetType_GetVersion(AssetId_GetType(source->assetId)))
            {
                status = kErrorInvalidData;
            }
            else
            {
                ContentFile_Read(contentFile, fileData, fileSize, sizeof(header));
                step = 5;
                break;
            }
            ContentFile_Close(contentFile);
            Mem_Free(contentFile);
            XContentOp_BeginClose(contentOp);
            step = 6;
            break;

        case 5:
            ContentFile_CheckOverlapped(contentFile);
            if (contentFile->isPending)
                return kIoPending;
            if (contentFile->error)
            {
                status = contentFile->error;
            }
            else
            {
                uint32_t transferred = 0;
                const int32_t ok = GetOverlappedResult(contentFile->handle, &contentFile->overlapped, &transferred, 1);
                status = kIoSuccess;
                bytesRead = ok ? transferred : 0;
            }
            ContentFile_Close(contentFile);
            Mem_Free(contentFile);
            XContentOp_BeginClose(contentOp);
            step = 6;
            [[fallthrough]];

        case 6:
            XContentOp_CheckOverlapped(contentOp);
            if (contentOp->isPending)
                return kIoPending;
            Mem_Free(contentOp);
            step = 7;
            isRunning = 0;
            break;

        default:
            break;
        }
    }

    if (!isRunning)
    {
        if (status || !fileData)
        {
            out->buffer.store(nullptr, std::memory_order_release);
            out->status.store(status, std::memory_order_release);
        }
        else
        {
            if (state)
                state->caff = static_cast<Caff*>(fileData);
            out->size.store(bytesRead, std::memory_order_release);
            out->gpuSize.store(0, std::memory_order_release);
            out->buffer.store(fileData, std::memory_order_release);
            out->status.store(kIoSuccess, std::memory_order_release);
        }
    }

    if (step != 7)
        return kIoPending;
    g_contentPackageInUse = 0;
    return status;
}

// 0x822992E0
AssetState* ContentAssetLoader::CreateState(const AssetKey*, uint32_t, void* memory)
{
    if (!memory)
        return nullptr;
    return new (memory) ContentAssetState;
}

// 0x82299350
uint32_t ContentAssetLoader::StateSize()
{
    return sizeof(ContentAssetState);
}

void ContentAssetLoader::vf5()
{
}

// 0x82299310
void ContentAssetState::ReleaseData()
{
    if (caff)
        Mem_Free(caff);
}

// 0x82299350
uint32_t ContentAssetState::Size()
{
    return sizeof(ContentAssetState);
}

// 0x82299328
void ContentAssetState::CloseFile()
{
    delete file;
}

// 0x82298B78
void ContentDeleteTask::Start(int32_t, void* userData_)
{
    userData = userData_;
}

// 0x82298B88. Deletes the package and waits for it; the op isn't freed, as on the Xbox.
uint32_t ContentDeleteTask::Poll()
{
    if (g_contentPackageInUse)
        return kIoPending;
    g_contentPackageInUse = 1;
    if (!file)
        std::abort(); // the Xbox reads through the null file

    char name[43];
    AssetFileDesc_GetPackageName(file, name, sizeof(name));
    XContentOp* op = nullptr;
    XContentOp_Create(&op, file->profile, name);
    XContentOp_SetContentData(&op, name, file->packageTitle, file->deviceId, false);
    ResetOverlapped(&op->overlapped);
    if (!XamContentGetDeviceState(op->contentData.deviceId, nullptr))
        op->result = XamContentDelete(static_cast<uint32_t>(op->profile->padIndex), &op->contentData, &op->overlapped);
    if (op->result == kIoPending)
        op->isPending = 1;
    while (op->isPending)
        XContentOp_CheckOverlapped(op);

    g_contentPackageInUse = 0;
    return kIoSuccess;
}

// 0x82299358
void ContentWriteTask::Start(int32_t, void* userData_)
{
    userData = userData_;
    writeOffset = 0;
    targetDatabase = database;
    targetFile = file;
    contentFile = nullptr;
    assetId = key->id;
    step = 0;
    status = kIoPending;
}

// 0x822993A0. Fetches the data, creates the package, writes the header and the data, then lists the id.
uint32_t ContentWriteTask::Poll()
{
    if (isRunning)
    {
        switch (step)
        {
        case 0:
            if (g_contentPackageInUse)
                return kIoPending;
            g_contentPackageInUse = 1;
            step = 1;
            break;

        case 1:
            if (static_cast<AssetRequestData*>(userData)->fetch(fetchContext, &fetchedData, &dataSize))
            {
                XDeviceData device;
                XamContentGetDeviceData(file->deviceId, &device);
                if (XContentCalculateSize(dataSize, 0) <= static_cast<uint32_t>(device.freeBytes))
                {
                    char name[43];
                    AssetFileDesc_GetPackageName(targetFile, name, sizeof(name));
                    XContentOp_Create(&contentOp, targetFile->profile, name);
                    XContentOp_SetContentData(&contentOp, name, targetFile->packageTitle, targetFile->deviceId, false);
                    XContentOp_BeginCreate(contentOp, kContentCreate);
                    step = 2;
                    break;
                }
                status = kErrorDiskFull;
            }
            else
            {
                status = kErrorFunctionFailed;
            }
            isRunning = 0;
            step = 8;
            break;

        case 2:
            XContentOp_CheckOverlapped(contentOp);
            if (contentOp->isPending)
                return kIoPending;
            if (const uint32_t error = contentOp->result)
            {
                Mem_Free(contentOp);
                step = 8;
                isRunning = 0;
                status = error;
            }
            else
            {
                char name[260];
                std::snprintf(name, sizeof(name), "%s", targetFile->path);
                ContentFile_Create(&contentFile, contentOp, name, nullptr);
                ContentFile_Open(contentFile, 0x50000000, 2, kCreateAlways);
                step = 4;
            }
            break;

        case 4:
            ContentFile_CheckOverlapped(contentFile);
            if (contentFile->isPending)
                return kIoPending;
            if (contentFile->error)
            {
                // The file isn't closed here, as on the Xbox.
                status = contentFile->error;
                Mem_Free(contentFile);
                XContentOp_BeginClose(contentOp);
                step = 7;
                break;
            }
            header = static_cast<float*>(Mem_Alloc(8));
            header[0] = kHeaderTag;
            header[1] = AssetType_GetVersion(AssetId_GetType(targetFile->assetId));
            ContentFile_Write(contentFile, header, 8, writeOffset);
            writeOffset += 8;
            step = 6;
            break;

        case 5:
            ContentFile_CheckOverlapped(contentFile);
            if (contentFile->isPending)
                return kIoPending;
            if (contentFile->error)
            {
                status = contentFile->error;
            }
            else
            {
                AssetKey added(assetId);
                targetDatabase->AddIfMissing(&added, targetFile);
                status = kIoSuccess;
            }
            ContentFile_Close(contentFile);
            Mem_Free(contentFile);
            XContentOp_BeginClose(contentOp);
            step = 7;
            break;

        case 6:
            ContentFile_CheckOverlapped(contentFile);
            if (contentFile->isPending)
                return kIoPending;
            Mem_Free(header);
            if (contentFile->error)
            {
                status = contentFile->error;
                ContentFile_Close(contentFile);
                Mem_Free(contentFile);
                XContentOp_BeginClose(contentOp);
                step = 7;
                break;
            }
            ContentFile_Write(contentFile, fetchedData, dataSize, writeOffset);
            step = 5;
            writeOffset += dataSize;
            break;

        case 7:
            XContentOp_CheckOverlapped(contentOp);
            if (contentOp->isPending)
                return kIoPending;
            Mem_Free(contentOp);
            step = 8;
            isRunning = 0;
            break;

        default:
            break;
        }
    }

    if (!isRunning && fetchedData)
    {
        Mem_Free(fetchedData);
        fetchedData = nullptr;
    }
    if (step != 8)
        return kIoPending;
    g_contentPackageInUse = 0;
    return status;
}
