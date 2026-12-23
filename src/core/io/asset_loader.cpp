#include "core/io/asset_loader.h"

#include <format>
#include <new>

#include "assets/content.h"
#include "core/asset_key.h"
#include "core/io/asset_database.h"
#include "core/io/async_core.h"
#include "core/io/async_file_system.h"
#include "core/io/file_manager.h"
#include "core/io/io_file.h"
#include "game/localization.h"

std::string AssetLoader_BundleContainer(AssetId bundleId)
{
    return std::format("{:08x}", bundleId);
}

void AssetState::FreeContent()
{
    if (content)
    {
        assets::Content_Free(content);
        content = nullptr;
    }
}

void AssetLoader::StartContent(AssetId id, std::string container)
{
    load = assets::Content_Load(id, std::move(container));
}

uint32_t AssetLoader::PollContent(IoResult* out)
{
    const uint32_t status = load->Status();
    if (status == kIoPending)
    {
        out->status.store(kIoPending, std::memory_order_release);
        return kIoPending;
    }
    if (status)
    {
        out->buffer.store(nullptr, std::memory_order_release);
        return status;
    }
    const assets::LoadedAsset& asset = load->Asset();
    out->size.store(asset.size, std::memory_order_release);
    out->gpuSize.store(asset.gpuSize, std::memory_order_release);
    state->content = load->Take();
    out->buffer.store(state->content, std::memory_order_release);
    out->status.store(kIoSuccess, std::memory_order_release);
    return kIoSuccess;
}

// 0x826CF4A8
void LooseAssetState::ReleaseData()
{
    FreeContent();
}

// 0x826C21E8
uint32_t LooseAssetState::Size()
{
    return sizeof(LooseAssetState);
}

// 0x826CF4F0
void LooseAssetState::CloseFile()
{
    if (file)
    {
        AsyncCore_CloseFile(core, file);
        file = nullptr;
    }
}

// 0x82296258
void StreamedAssetState::ReleaseData()
{
    FreeContent();
}

// 0x82299350
uint32_t StreamedAssetState::Size()
{
    return sizeof(StreamedAssetState);
}

void StreamedAssetState::CloseFile()
{
}

// Inlined into IndexedAssetDatabase_CreateLoader (0x82291EA0).
LooseAssetLoader::LooseAssetLoader(AssetDatabase* database_, IoFile* file_)
{
    database = database_;
    file = file_;
    core = database_->core;
}

// 0x82294458. Text comes from the language's folder, which english doesn't have.
uint32_t LooseAssetLoader::Start(int32_t, void*)
{
    const bool localized = AssetId_GetType(assetId) == AssetType_LocText && g_languageIndex;
    StartContent(assetId, localized ? g_languageName : "");
    return kIoPending;
}

// 0x822944B0
uint32_t LooseAssetLoader::Poll(FileManager*, IoResult* out)
{
    return PollContent(out);
}

// 0x82294690
AssetState* LooseAssetLoader::CreateState(const AssetKey* key, uint32_t, void* memory)
{
    if (!memory)
        return nullptr;
    assetId = key->id;
    return new (memory) LooseAssetState(core);
}

// 0x826C21E8
uint32_t LooseAssetLoader::StateSize()
{
    return sizeof(LooseAssetState);
}

void LooseAssetLoader::vf5()
{
}

// 0x822946D0
uint32_t StreamedAssetLoader::Start(int32_t, void*)
{
    StartContent(assetId, AssetLoader_BundleContainer(bundleId));
    return kIoPending;
}

// 0x82294738
uint32_t StreamedAssetLoader::Poll(FileManager*, IoResult* out)
{
    return PollContent(out);
}

// 0x82294828
AssetState* StreamedAssetLoader::CreateState(const AssetKey* key, uint32_t, void* memory)
{
    if (!memory)
        return nullptr;
    assetId = key->id;
    return new (memory) StreamedAssetState;
}

// 0x82299350
uint32_t StreamedAssetLoader::StateSize()
{
    return sizeof(StreamedAssetState);
}

void StreamedAssetLoader::vf5()
{
}

// 0x82292C68
void AssetFileReader::Open(IoCallback callback, void* userData)
{
    if (opened)
        return;
    AsyncCore_PostOpen(g_asyncCore, file, priority, callback, userData, nullptr);
    opened = 1;
}

// 0x82B6D870
uint32_t AssetFileReader::IsOpen()
{
    return opened;
}

// 0x82292CC8
void AssetFileReader::Read(uint32_t offset, uint32_t size, void* buffer, void** outBuffer, uint32_t* outSize,
                         IoCallback callback, void* userData)
{
    if (opened)
        AsyncCore_PostRead(g_asyncCore, file, 0, offset, size, buffer, outBuffer, outSize, priority, callback,
                           userData, nullptr);
}

// 0x82292D38
void AssetFileReader::Close(IoCallback callback, void* userData)
{
    if (!opened)
        return;
    AsyncCore_PostClose(g_asyncCore, file, priority, callback, userData, nullptr);
    opened = 0;
}

// 0x82292D98
uint32_t AssetFileReader::FileSize()
{
    return opened ? file->size.load() : 0;
}
