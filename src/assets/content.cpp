#include "assets/content.h"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <new>
#include <span>
#include <thread>

#include "assets/asset_data.h"
#include "assets/pack.h"
#include "assets/read_ahead.h"
#include "core/io/async_file_system.h"
#include "core/packed_bytes.h"
#include "platform/low_heap.h"
#include "platform/platform.h"

namespace assets
{
namespace
{
constexpr unsigned kFewestWorkers = 2;
constexpr unsigned kMostWorkers = 6;
constexpr uint32_t kErrorFileNotFound = 2; // ERROR_FILE_NOT_FOUND
constexpr uint32_t kErrorBadFormat = 11;   // ERROR_BAD_FORMAT
constexpr uint32_t kErrorOutOfMemory = 14; // ERROR_OUTOFMEMORY

// Never destroyed: the workers run until the process ends.
struct Content
{
    std::filesystem::path folder;
    ContentIndex index; // only read once it's open
    PackTable packs;    // so is this

    std::mutex lock;
    std::condition_variable wake;
    std::deque<std::shared_ptr<ContentLoad>> queue;
    bool started = false;
};

Content& TheContent()
{
    static Content& content = *new Content;
    return content;
}

class PackReader
{
public:
    // The entry's pack where its parts start, which are to be read in turn. Null when it isn't there.
    std::ifstream* PackOf(const PackEntry& entry)
    {
        const PackTable& table = TheContent().packs;
        packs.resize(table.Files().size());
        std::ifstream& pack = packs[entry.file];
        if (!pack.is_open() && !table.Open(entry.file, &pack))
            return nullptr;
        pack.clear();
        pack.seekg(static_cast<std::streamoff>(entry.at));
        return &pack;
    }

    bool ReadPart(std::ifstream& pack, uint32_t storedBytes, std::span<uint8_t> out)
    {
        if (storedBytes == out.size())
            return bool(pack.read(reinterpret_cast<char*>(out.data()), storedBytes));
        if (storedBytes > storedSize)
        {
            stored = std::make_unique_for_overwrite<uint8_t[]>(storedBytes);
            storedSize = storedBytes;
        }
        return pack.read(reinterpret_cast<char*>(stored.get()), storedBytes) &&
               UnpackBytes({stored.get(), storedBytes}, out);
    }

    void DropBuffer()
    {
        stored.reset();
        storedSize = 0;
    }

private:
    std::vector<std::ifstream> packs; // each opened once something in it is read
    std::unique_ptr<uint8_t[]> stored; // kept for its memory
    size_t storedSize = 0;
};
} // namespace

class ContentWorker
{
public:
    void Work()
    {
        platform::SetCurrentThreadPriority(platform::kGamePriority);
        Content& content = TheContent();
        for (;;)
        {
            std::shared_ptr<ContentLoad> load;
            {
                std::unique_lock guard(content.lock);
                if (content.queue.empty())
                    DropBuffers();
                content.wake.wait(guard, [&] { return !content.queue.empty(); });
                load = std::move(content.queue.front());
                content.queue.pop_front();
            }
            if (load.use_count() > 1) // else whoever asked is gone
            {
                load->status.store(Load(*load), std::memory_order_release);
                IoThread_Kick();
            }
        }
    }

private:
    uint32_t Load(ContentLoad& load)
    {
        const Loader* const loader = load.row ? FindLoader(load.row->type) : nullptr;
        if (!loader)
            return kErrorFileNotFound;
        try
        {
            if (load.packed && LoadPacked(*load.packed, &load.asset))
                return kIoSuccess;
            BuiltAsset built;
            if (!loader->build(InstalledFile(TheContent().folder, *load.row), &built))
                return kErrorBadFormat;
            return Place(built, &load.asset) ? kIoSuccess : kErrorOutOfMemory;
        }
        catch (const std::bad_alloc&)
        {
            return kErrorOutOfMemory;
        }
    }

    bool LoadPacked(const PackEntry& entry, LoadedAsset* out)
    {
        std::ifstream* const pack = reader.PackOf(entry);
        if (!pack)
            return false;
        auto* const block =
            static_cast<uint8_t*>(platform::low_heap::Alloc(std::max<size_t>(entry.bytes, 1), entry.alignment));
        if (!block)
            return false;
        extra.resize(static_cast<size_t>(entry.ExtraBytes()));
        PackExtra parts;
        if (!reader.ReadPart(*pack, entry.storedBytes, {block, entry.bytes}) ||
            !reader.ReadPart(*pack, entry.storedExtraBytes, extra) || !ReadExtra(entry, extra, &parts) ||
            !Settle(block, parts.pointers, parts.revisions, parts.shaders))
        {
            platform::low_heap::Free(block);
            return false;
        }
        *out = {block, entry.size, entry.gpuSize};
        // What Settle changes is never given up, so the pack has the rest as it is.
        AssetData_Add(block, entry.bytes,
                      [&entry](std::span<uint8_t> bytes)
                      {
                          PackReader again;
                          std::ifstream* const from = again.PackOf(entry);
                          return from && again.ReadPart(*from, entry.storedBytes, bytes);
                      });
        return true;
    }

    void DropBuffers()
    {
        extra = {};
        reader.DropBuffer();
    }

    PackReader reader;
    std::vector<uint8_t> extra; // kept for its memory until the queue is empty
};

namespace
{
void Queue(std::shared_ptr<ContentLoad> load)
{
    Content& content = TheContent();
    {
        std::lock_guard guard(content.lock);
        content.queue.push_back(std::move(load));
        if (!content.started)
        {
            content.started = true;
            // Two processors are left for the game's thread and the renderer's.
            const unsigned count = std::clamp(std::max(std::thread::hardware_concurrency(), 2u) - 2, kFewestWorkers,
                                              kMostWorkers);
            for (unsigned i = 0; i < count; ++i)
                std::thread([] { ContentWorker().Work(); }).detach();
        }
    }
    content.wake.notify_one();
}
} // namespace

ContentLoad::~ContentLoad()
{
    if (!taken)
        Content_Free(asset.address);
}

void* ContentLoad::Take()
{
    taken = true;
    return asset.address;
}

bool Content_Open()
{
    Content& content = TheContent();
    content.folder = platform::HostPath("GAME:\\");
    content.packs.Load(content.folder);
    return content.index.Load(content.folder / kIndexFile);
}

void Content_ReadAhead(std::initializer_list<uint32_t> movies)
{
    const Content& content = TheContent();
    std::vector<std::filesystem::path> files;
    for (const uint32_t id : movies)
        files.push_back(platform::HostPath(Content_GamePath(id).c_str()));
    if (!content.packs.Entries().empty())
        ReadAhead_Start(std::move(files), content.packs);
}

bool Content_Has(uint32_t id)
{
    return TheContent().index.Find(id, {}) != nullptr;
}

bool Content_IsType(uint32_t id, std::string_view type)
{
    const ContentRow* const row = TheContent().index.Find(id, {});
    return row && row->type == type;
}

std::shared_ptr<ContentLoad> Content_Load(uint32_t id, std::string container)
{
    const Content& content = TheContent();
    auto load = std::make_shared<ContentLoad>(id, std::move(container));
    load->row = content.index.Find(id, load->container);
    load->packed = load->row ? content.packs.Find(*load->row) : nullptr;
    if (const PackEntry* const packed = load->packed)
        ReadAhead_WhenRead(packed->file, packed->at, packed->StoredBytes(), [load] { Queue(load); });
    else
        Queue(load);
    return load;
}

void Content_Free(void* address)
{
    AssetData_Remove(address);
    platform::low_heap::Free(address);
}

bool Content_ReadFile(uint32_t id, std::vector<uint8_t>* out)
{
    const Content& content = TheContent();
    const ContentRow* const row = content.index.Find(id, {});
    return row && InstalledFile(content.folder, *row).Read(out);
}

bool Content_FindPacked(uint32_t id, std::string_view part, PackedPlace* out)
{
    const Content& content = TheContent();
    const ContentRow* const row = content.index.Find(id, {});
    if (!row)
        return false;
    ContentRow wanted = *row;
    wanted.container = part;
    const PackEntry* const entry = content.packs.Find(wanted);
    if (!entry || entry->storedBytes != entry->bytes) // only what isn't packed can be read bit by bit
        return false;
    *out = {entry->file, entry->at, entry->bytes};
    return true;
}

bool Content_OpenPack(size_t file, std::ifstream* out)
{
    return TheContent().packs.Open(file, out);
}

std::string Content_GamePath(uint32_t id)
{
    const ContentRow* const row = TheContent().index.Find(id, {});
    if (!row)
        return {};
    std::string path = "GAME:\\" + row->file;
    std::replace(path.begin(), path.end(), '/', '\\');
    return path;
}
} // namespace assets
