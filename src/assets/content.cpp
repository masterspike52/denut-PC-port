#include "assets/content.h"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <mutex>
#include <new>
#include <thread>

#include "core/io/async_file_system.h"
#include "platform/low_heap.h"
#include "platform/platform.h"

namespace assets
{
namespace
{
constexpr int kWorkerCount = 2;
constexpr uint32_t kErrorFileNotFound = 2; // ERROR_FILE_NOT_FOUND
constexpr uint32_t kErrorBadFormat = 11;   // ERROR_BAD_FORMAT
constexpr uint32_t kErrorOutOfMemory = 14; // ERROR_OUTOFMEMORY

// Never destroyed: the workers run until the process ends.
struct Content
{
    std::filesystem::path folder;
    ContentIndex index; // only read once it's open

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

uint32_t LoadAsset(const ContentLoad& load, LoadedAsset* out)
{
    const Content& content = TheContent();
    const ContentRow* const row = content.index.Find(load.id, load.container);
    const Loader* const loader = row ? FindLoader(row->type) : nullptr;
    if (!loader)
        return kErrorFileNotFound;
    try
    {
        return loader->load(InstalledFile(content.folder, *row), out) ? kIoSuccess : kErrorBadFormat;
    }
    catch (const std::bad_alloc&)
    {
        return kErrorOutOfMemory;
    }
}
} // namespace

void RunLoad(ContentLoad& load)
{
    const uint32_t status = LoadAsset(load, &load.asset);
    load.status.store(status, std::memory_order_release);
}

namespace
{
void Work()
{
    Content& content = TheContent();
    for (;;)
    {
        std::shared_ptr<ContentLoad> load;
        {
            std::unique_lock guard(content.lock);
            content.wake.wait(guard, [&] { return !content.queue.empty(); });
            load = std::move(content.queue.front());
            content.queue.pop_front();
        }
        if (load.use_count() > 1) // else whoever asked is gone
        {
            RunLoad(*load);
            IoThread_Kick();
        }
    }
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
    return content.index.Load(content.folder / kIndexFile);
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
    auto load = std::make_shared<ContentLoad>(id, std::move(container));
    Content& content = TheContent();
    {
        std::lock_guard guard(content.lock);
        content.queue.push_back(load);
        if (!content.started)
        {
            content.started = true;
            for (int i = 0; i < kWorkerCount; ++i)
                std::thread(Work).detach();
        }
    }
    content.wake.notify_one();
    return load;
}

void Content_Free(void* address)
{
    platform::low_heap::Free(address);
}

bool Content_ReadFile(uint32_t id, std::vector<uint8_t>* out)
{
    const Content& content = TheContent();
    const ContentRow* const row = content.index.Find(id, {});
    return row && InstalledFile(content.folder, *row).Read(out);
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
