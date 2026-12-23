#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "core/asset_id.h"
#include "core/io/io_alloc.h"
#include "core/io/io_command.h"

class AssetDatabase;
class AssetKey;
class AsyncCore;
class FileManager;
class IoFile;
struct Caff;

namespace assets
{
class ContentLoad;
}

// Base vtable 0x8210F04C. Keeps a loaded asset's data alive until the asset is released.
class AssetState : public IoBlockAllocated
{
public:
    virtual ~AssetState() = default; // 0x82296210
    virtual void ReleaseData() = 0;
    virtual uint32_t Size() = 0;
    virtual void CloseFile() = 0;

    void FreeContent();

    IoFile* file = nullptr;
    Caff* caff = nullptr;
    void* content = nullptr; // port only: the asset, when it came from the content folder
};

// vtable 0x82166F50; 20 bytes on the Xbox.
class LooseAssetState : public AssetState
{
public:
    explicit LooseAssetState(AsyncCore* core_) : core(core_) {}

    void ReleaseData() override; // 0x826CF4A8
    uint32_t Size() override;    // 0x826C21E8, 20 on the Xbox
    void CloseFile() override;   // 0x826CF4F0

    AsyncCore* core;
};

// vtable 0x8210F2BC; 12 bytes on the Xbox.
class StreamedAssetState : public AssetState
{
public:
    void ReleaseData() override; // 0x82296258
    uint32_t Size() override;    // 0x82299350, 12 on the Xbox
    void CloseFile() override;   // 0x824E3AD0, does nothing
};

// Base vtable 0x8210F174. Loads one asset for a database. The Xbox's loaders read Caffs from the game's files;
// the port's load what denut_install made of them.
class AssetLoader : public IoAllocated
{
public:
    virtual ~AssetLoader() = default; // 0x82293F58
    virtual uint32_t Start(int32_t priority, void* userData) = 0;
    virtual uint32_t Poll(FileManager* manager, IoResult* out) = 0;
    virtual AssetState* CreateState(const AssetKey* key, uint32_t unk, void* memory) = 0;
    virtual uint32_t StateSize() = 0;
    virtual void vf5() = 0;

    AssetDatabase* database = nullptr;
    IoFile* file = nullptr;
    AssetState* state = nullptr;
    AsyncCore* core = nullptr;

protected:
    // Port only. The container is the bundle or language folder asking, "" for none.
    void StartContent(AssetId id, std::string container);
    uint32_t PollContent(IoResult* out); // hands the loaded asset to the state

    std::shared_ptr<assets::ContentLoad> load;
};

// vtable 0x8210F214; 44 bytes on the Xbox. An asset with a file of its own.
class LooseAssetLoader : public AssetLoader
{
public:
    LooseAssetLoader(AssetDatabase* database_, IoFile* file_);

    uint32_t Start(int32_t priority, void* userData) override;                       // 0x82294458
    uint32_t Poll(FileManager* manager, IoResult* out) override;                      // 0x822944B0
    AssetState* CreateState(const AssetKey* key, uint32_t unk, void* memory) override; // 0x82294690
    uint32_t StateSize() override;                                                    // 0x826C21E8
    void vf5() override;                                                              // 0x824E3AD0

    AssetId assetId = 0; // from CreateState, which comes before Start
};

// vtable 0x8210F22C. An asset of a stream bundle.
class StreamedAssetLoader : public AssetLoader
{
public:
    uint32_t Start(int32_t priority, void* userData) override;                       // 0x822946D0
    uint32_t Poll(FileManager* manager, IoResult* out) override;                      // 0x82294738
    AssetState* CreateState(const AssetKey* key, uint32_t unk, void* memory) override; // 0x82294828
    uint32_t StateSize() override;                                                    // 0x82299350
    void vf5() override;                                                              // 0x824E3AD0

    AssetId assetId = 0;
    AssetId bundleId = 0;
};

std::string AssetLoader_BundleContainer(AssetId bundleId); // port only: a bundle's name in the content index

// vtable 0x8210F0F4, base 0x8210F0DC; 20 bytes on the Xbox. Direct reads of one database file.
class AssetFileReader : public IoBlockAllocated
{
public:
    AssetFileReader(AssetDatabase* database_, IoFile* file_, int32_t priority_)
        : database(database_), file(file_), priority(priority_)
    {
    }
    virtual ~AssetFileReader() = default;                   // 0x82292BE0
    virtual void Open(IoCallback callback, void* userData); // 0x82292C68
    virtual uint32_t IsOpen();                              // 0x82B6D870
    virtual void Read(uint32_t offset, uint32_t size, void* buffer, void** outBuffer, uint32_t* outSize,
                      IoCallback callback, void* userData);     // 0x82292CC8
    virtual void Close(IoCallback callback, void* userData);    // 0x82292D38
    virtual uint32_t FileSize();                                // 0x82292D98

    AssetDatabase* database;
    IoFile* file;
    int32_t priority;
    uint32_t opened = 0;
};
