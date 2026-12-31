#pragma once

#include <cstdint>
#include <unordered_map>

#include "core/asset_id.h"
#include "core/io/asset_database.h"
#include "core/io/asset_loader.h"
#include "core/io/io_file.h"
#include "core/recursive_lock.h"

class FileManager;
struct ContentFile;
struct IoResult;
struct Profile;
struct XContentOp;

// A content entry of the vtable 0x8210F338 database, 280 bytes on the Xbox.
struct ContentDatabaseEntry
{
    AssetId id;
    uint32_t unk04[4];
    char16_t packageTitle[128]; // 0x14, the content's display name
    uint32_t deviceId;          // 0x114, the content's device
};

// vtable 0x8210F1A4, base 0x82166EC0. Describes one asset inside a content package.
class ContentFileDesc : public IoFileDesc
{
public:
    ContentFileDesc(const char16_t* displayName, const AssetId* id, const char* path, uint32_t device,
                    uint32_t revision, Profile* profile, const char* fileName); // 0x82298DE0

    char16_t packageTitle[128] = {}; // 0x20, the package's display name
    AssetId assetId = 0;             // 0x120, left unset for a null or 0 id
    uint32_t deviceId;               // 0x124, the package's device
    Profile* profile;                // 0x128, whose content it is
    char packageFileName[43] = {};   // 0x12C, the package's file name; empty for one named after the id
};

// IoFile's vtable 0x8210F038, 884 bytes on the Xbox. What the vtable 0x8210F338 database resolves keys to.
class AssetFileDesc : public IoFile
{
public:
    explicit AssetFileDesc(const ContentFileDesc& desc); // 0x82298CA8

    char16_t packageTitle[128]; // 0x23C, the package's display name
    uint32_t deviceId;          // 0x33C, the package's device
    Profile* profile;           // 0x340, whose content it is
    AssetId assetId;            // 0x344
    char packageFileName[43];   // 0x348, the package's file name
};

// The database with vtable 0x8210F338, 152 bytes on the Xbox. A profile's save games, or with isMarketplace set the
// marketplace packages listed by their index.txt.
class ContentDatabase : public AssetDatabase
{
public:
    ContentDatabase(uint8_t id, uint32_t sortKey, int32_t priority, Profile* profile, int32_t forSaveGames, bool isMarketplace,
                  FileManager* manager); // 0x822963B8
    ~ContentDatabase() override;         // 0x822964E8, the deleting form of 0x82296538

    AssetDatabase* Clone() override;              // 0x822965D0
    uint32_t Start() override;                    // 0x82296968
    void Stop() override;                         // 0x824E3AD0
    uint32_t Poll(FileManager* manager) override; // 0x82297028
    void Resolve(const AssetKey* key, IoFile* currentFile, AssetDatabase* currentDatabase, IoFile** outFile,
                 AssetDatabase** outDatabase, uintptr_t openContext) override;               // 0x82297370
    void vf6() override;                                                                  // 0x824E3AD0
    void vf7() override;                                                                  // 0x824E3AD0
    uint32_t CollectMatching(const AssetNameFilter* filter, AssetIdList** list) override; // 0x826B9BC8
    uint32_t CollectByType(uint32_t type, AssetIdList** list) override;                   // 0x82297620
    bool Contains(const AssetKey* key) override;                                          // 0x82297738
    AssetLoader* CreateLoader(IoFile* file) override;                                     // 0x822975A8
    void DestroyLoader(AssetLoader* loader) override;                                     // 0x82297AD0
    void ReleaseFile(IoFile* file) override;                                              // 0x82297AD0
    void AddAsset(const AssetKey* key, IoFile* file, uintptr_t unk) override;             // 0x822977D0
    void RemoveAsset(const AssetKey* key) override;                                              // 0x82297888
    void AddIfMissing(const AssetKey* key, IoFile* file) override;                        // 0x822978F8
    bool SupportsReaders() override;                                                                 // 0x826B9BC8
    AssetFileReader* CreateReader(IoFile* file, void* unk, int32_t priority) override;            // 0x826B9BC8
    void DestroyReader(AssetFileReader* object) override;                                          // 0x824E3AD0
    AssetDatabaseTask* CreateAddTask(const AssetKey* key, uintptr_t fetchContext, uint32_t unk2, IoFile** outFile) override; // 0x82297A30
    void DestroyAddTask(AssetDatabaseTask* task) override;                                          // 0x82297AD0
    AssetDatabaseTask* CreateRemoveTask(const AssetKey* key, IoFile** file) override;                 // 0x82297AF8
    void DestroyRemoveTask(AssetDatabaseTask* task) override;                                          // 0x82297C20

    std::unordered_map<AssetId, ContentDatabaseEntry> entries; // 0x1C, a stdext::hash_map on the Xbox
    void* unk68;                        // 0x68, 4 zeroed bytes
    RecursiveLock lock = {};            // 0x6C
    Profile* profile;                   // 0x7C, its content calls use the profile's pad index
    int32_t forSaveGames;               // 0x80
    bool isMarketplace;                 // 0x84, marketplace content instead of save games
    FileManager* fileManager;           // 0x88
    AssetLoader* indexLoader = nullptr; // 0x8C, the index.txt read
    IoResult* indexResult = nullptr;    // 0x90, its result
    AssetFileDesc* indexFile = nullptr; // 0x94, the index.txt file
};

// vtable 0x8210F3B8; 68 bytes on the Xbox. Reads one file of a content package, step by step.
class ContentAssetLoader : public AssetLoader
{
public:
    uint32_t Start(int32_t priority, void* userData) override;                       // 0x82298EA8
    uint32_t Poll(FileManager* manager, IoResult* out) override;                      // 0x82298ED0
    AssetState* CreateState(const AssetKey* key, uint32_t unk, void* memory) override; // 0x822992E0
    uint32_t StateSize() override;                                                    // 0x82299350
    void vf5() override;                                                              // 0x824E3AD0

    void* fileData = nullptr;           // 0x10, the Mem_Alloc data
    float header[2] = {};               // 0x18, a save's header: 1.21 and its type's version
    uint32_t bytesRead = 0;             // 0x20, bytes read
    uint32_t status = 0;                // 0x28, status
    uint32_t step = 0;                  // 0x2C, step
    uint32_t isRunning = 0;             // 0x30, set while running
    XContentOp* contentOp = nullptr;    // 0x34
    ContentFile* contentFile = nullptr; // 0x38
    uint32_t fileSize = 0;              // 0x3C, the file's size
    bool hasNoHeader = false;           // 0x40, the database's isMarketplace
};

// vtable 0x8210F3D0; 12 bytes on the Xbox. Frees the data of a ContentAssetLoader read.
class ContentAssetState : public AssetState
{
public:
    void ReleaseData() override; // 0x82299310
    uint32_t Size() override;    // 0x82299350, 12 on the Xbox
    void CloseFile() override;   // 0x82299328
};

// vtable 0x8210F39C; 32 bytes on the Xbox. CreateRemoveTask's task: deletes the content package.
class ContentDeleteTask : public AssetDatabaseTask
{
public:
    void Start(int32_t priority, void* userData) override; // 0x82298B78
    uint32_t Poll() override;                              // 0x82298B88

    ContentDatabase* database = nullptr;
    AssetFileDesc* file = nullptr;
    uint32_t unk0C = 0;
    const AssetKey* key = nullptr;
    void* userData = nullptr;
};

// vtable 0x8210F3E0; 88 bytes on the Xbox. CreateAddTask's task: writes the fetched data to a content package.
class ContentWriteTask : public AssetDatabaseTask
{
public:
    void Start(int32_t priority, void* userData) override; // 0x82299358
    uint32_t Poll() override;                              // 0x822993A0
    bool OnlyFlushes() const override { return step == 7; } // where the package is closed

    ContentDatabase* database = nullptr;
    AssetFileDesc* file = nullptr;
    uint32_t unk0C = 0;
    const AssetKey* key = nullptr;
    uintptr_t fetchContext = 0;                // 0x18, passed to the fetch callback
    void* userData = nullptr;                  // 0x1C, an AssetRequestData
    XContentOp* contentOp = nullptr;           // 0x24
    AssetId assetId = 0;                       // 0x28, the key's id
    ContentFile* contentFile = nullptr;        // 0x30
    uint32_t writeOffset = 0;                  // 0x34, the write offset
    ContentDatabase* targetDatabase = nullptr; // 0x38
    AssetFileDesc* targetFile = nullptr;       // 0x3C
    void* fetchedData = nullptr;               // 0x40, the fetched data
    uint32_t dataSize = 0;                     // 0x44, its size
    uint32_t status = 0;                       // 0x48, status
    uint32_t step = 0;                         // 0x4C, step
    uint32_t isRunning = 1;                    // 0x50, set while running
    float* header = nullptr;                   // 0x54, the header being written
};

extern bool g_dlcPackageFound; // set once a marketplace index lists aid_misc_banjoxdlc_dlccontentpackage1

ContentDatabaseEntry* ContentDatabase_CopyEntry(AssetDatabase* database, const uint32_t* id); // 0x82297280
void AssetFileDesc_GetPackageName(const AssetFileDesc* file, char* out, uint32_t size);           // 0x82298D58
void ContentDatabase_ApplyOtherTitleSaves(ContentDatabase* database, uint32_t flags, uint32_t flags2);   // 0x82296630
bool ContentDatabase_AddPackage(ContentDatabase* database, uint32_t device, const char* fileName,
                       const char16_t* displayName); // 0x82296DF0
