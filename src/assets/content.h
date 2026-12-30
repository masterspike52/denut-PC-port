#pragma once

#include <atomic>
#include <cstdint>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "assets/placement.h"
#include "core/io/io_command.h"

namespace assets
{
struct ContentRow;
struct Mod;
struct PackEntry;

// One asset being loaded from the content folder by a worker thread.
class ContentLoad
{
public:
    ContentLoad(uint32_t id_, std::string container_)
        : id(id_), container(std::move(container_)), status(kIoPending)
    {
    }
    ~ContentLoad(); // frees the asset unless it was taken

    // kIoPending until it's done, then 0 or a Win32 error; the asset is there once it's 0.
    uint32_t Status() const { return status.load(std::memory_order_acquire); }
    const LoadedAsset& Asset() const { return asset; }
    void* Take(); // the caller then frees the address with Content_Free

    const uint32_t id;
    const std::string container;

private:
    friend class ContentWorker;
    friend std::shared_ptr<ContentLoad> Content_Load(uint32_t id, std::string container);

    const ContentRow* row = nullptr;   // null when it isn't installed
    const PackEntry* packed = nullptr; // null when no pack has it
    std::atomic<uint32_t> status;
    LoadedAsset asset;
    bool taken = false;
};

// Reads the content folder's index, the packs' and the mods folder, before any other call.
bool Content_Open();
const std::vector<Mod>& Content_Mods(); // as they were then
void Content_KeepModsOff(const std::vector<std::string>& names); // from the next start on
// Then reads the packs that the title and the town need before anything asks for them, or all of them.
void Content_ReadAhead(std::initializer_list<uint32_t> movies); // those first
bool Content_Has(uint32_t id);
bool Content_IsType(uint32_t id, std::string_view type); // the game's name for the asset type
// An asset's name without the "banjox_" most start with, or its id in hex when the name isn't known.
std::string Content_NameOf(uint32_t id);
uint32_t Content_Find(std::string_view type, std::string_view name); // the other way round; 0 when it isn't installed
std::vector<std::string> Content_Names(std::string_view type); // of all that are installed, sorted
// Starts a load, and wakes the I/O thread when it ends. The container is the bundle or language asking.
std::shared_ptr<ContentLoad> Content_Load(uint32_t id, std::string container);
void Content_Free(void* address);
// For assets the game reads itself, like movies and wave banks: the installed file, and its "GAME:\" path.
bool Content_ReadFile(uint32_t id, std::vector<uint8_t>* out);
std::string Content_GamePath(uint32_t id); // empty when it isn't installed

struct PackedPlace
{
    size_t file; // which of the packs
    uint64_t at;
    uint32_t bytes;
};
// Where the packs have such an asset, or the part of it that they keep under another container's name.
bool Content_FindPacked(uint32_t id, std::string_view part, PackedPlace* out);
bool Content_OpenPack(size_t file, std::ifstream* out);
} // namespace assets
