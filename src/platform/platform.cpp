#include "platform/platform.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "core/string_util.h"
#include "platform/keyboard.h"
#include "platform/low_heap.h"
#include "platform/pads.h"
#include "platform/paths.h"
#include "platform/storage.h"

// What's the same on every system.
namespace platform
{
namespace
{
// Stores the requested size in front of each block, padded to keep 16-byte alignment.
struct alignas(16) HeapBlockHeader
{
    size_t size;
};

HeapBlockHeader* HeaderOf(const void* block)
{
    return const_cast<HeapBlockHeader*>(static_cast<const HeapBlockHeader*>(block)) - 1;
}
} // namespace

struct BlockingQueue
{
    std::mutex mutex;
    std::condition_variable ready;
    std::deque<void*> items;
};

void GetVideoMode(VideoMode* mode)
{
    mode->width = 1280;
    mode->height = 720;
    mode->interlaced = false;
    mode->wideScreen = true;
    mode->hiDef = true;
}

namespace
{
// Which of the system's controllers has each of the game's indices.
std::atomic<std::array<uint8_t, pads::kMostPads>> s_pads{{0, 1, 2, 3}};

uint32_t SystemPad(uint32_t index)
{
    return index < pads::kMostPads ? s_pads.load()[index] : index;
}

uint32_t GamePad(uint32_t systemPad)
{
    const auto pads = s_pads.load();
    const auto found = std::find(pads.begin(), pads.end(), systemPad);
    return found == pads.end() ? systemPad : static_cast<uint32_t>(found - pads.begin());
}

// These two go by the system's index.
std::atomic<bool> s_inputHeld{false};
std::atomic<bool> s_padWaits[pads::kMostPads]; // for every button to be let go, once the input isn't held any more

bool PadWithheld(uint32_t pad)
{
    return s_inputHeld || (pad < pads::kMostPads && s_padWaits[pad]);
}
} // namespace

bool PadConnected(uint32_t index)
{
    PadInput state;
    return pads::GetState(SystemPad(index), &state) == 0;
}

void SwapPads(uint32_t index, uint32_t other)
{
    auto pads = s_pads.load();
    std::swap(pads[index], pads[other]);
    s_pads = pads;
}

void HoldInput(bool hold)
{
    if (!hold)
    {
        for (std::atomic<bool>& waits : s_padWaits)
            waits = true;
    }
    s_inputHeld = hold;
    keyboard::Withhold(hold);
}

uint32_t GetPadInput(uint32_t index, PadInput* input)
{
    const uint32_t pad = SystemPad(index);
    PadInput state{};
    const uint32_t result = pads::GetState(pad, &state);
    state.buttons &= static_cast<uint16_t>(~pads::kGuide);
    *input = {};
    if (pad < pads::kMostPads && !s_inputHeld && !state.buttons)
        s_padWaits[pad] = false;
    if (result != 0)
        return result;
    input->packetNumber = state.packetNumber;
    if (!PadWithheld(pad))
        *input = state;
    return 0;
}

uint32_t SetPadVibration(uint32_t index, uint16_t left, uint16_t right)
{
    return pads::SetVibration(SystemPad(index), left, right);
}

// The PC takes no flags here; the Xbox's any-user flag is the 255 index on both.
uint32_t GetKeystroke(uint32_t index, uint32_t, Keystroke* keystroke)
{
    *keystroke = {};
    if (s_inputHeld)
        return pads::kNoKeystroke;
    Keystroke next{};
    const uint32_t result = pads::GetKeystroke(SystemPad(index), &next);
    if (result != 0)
        return result;
    if (PadWithheld(next.userIndex))
        return pads::kNoKeystroke;
    next.userIndex = static_cast<uint8_t>(GamePad(next.userIndex));
    *keystroke = next;
    return 0;
}

// Every heap shares the low arena; the handle only records that the heap was created.
struct Heap
{
    size_t initialSize;
};

Heap* CreateHeap(size_t initialSize)
{
    return new Heap{initialSize};
}

void* HeapAlloc(Heap*, size_t size)
{
    auto* header = static_cast<HeapBlockHeader*>(low_heap::Alloc(sizeof(HeapBlockHeader) + size, 16));
    if (!header)
        return nullptr;
    header->size = size;
    return header + 1;
}

void* HeapRealloc(Heap*, void* block, size_t size)
{
    auto* header = static_cast<HeapBlockHeader*>(low_heap::Realloc(HeaderOf(block), sizeof(HeapBlockHeader) + size));
    if (!header)
        return nullptr;
    header->size = size;
    return header + 1;
}

bool HeapFree(Heap*, void* block)
{
    if (!block)
        return false;
    return low_heap::Free(HeaderOf(block));
}

size_t HeapSize(Heap*, const void* block)
{
    if (!block)
        return static_cast<size_t>(-1);
    return HeaderOf(block)->size;
}

void* PhysicalAlloc(size_t size, size_t alignment, uint32_t)
{
    return low_heap::Alloc(size, alignment);
}

void PhysicalFree(void* block)
{
    low_heap::Free(block);
}

size_t PhysicalSize(const void* block)
{
    return low_heap::Size(block);
}

uint32_t GetLanguage()
{
    return 1; // English
}

uint32_t GetLocale()
{
    return 36; // United States
}

uint32_t GetGameRegion()
{
    return 0x00FF; // North America
}

uint32_t CheckPrivilege(uint32_t, uint32_t, bool* granted)
{
    *granted = true;
    return 0;
}

namespace
{
struct Mount
{
    std::string name;
    std::string folder;
};
std::mutex s_mountMutex;
std::vector<Mount> s_mounts;

std::vector<Mount>::iterator FindMount(const char* name, size_t length)
{
    return std::find_if(s_mounts.begin(), s_mounts.end(), [name, length](const Mount& mount) {
        return mount.name.size() == length && String_CompareCaseless(mount.name.c_str(), name, length) == 0;
    });
}
} // namespace

bool MountFolder(const char* name, const std::string& folder)
{
    if (!DirectoryExists(folder.c_str()))
        return false;
    std::lock_guard lock(s_mountMutex);
    if (FindMount(name, std::strlen(name)) != s_mounts.end())
        return false;
    s_mounts.push_back({name, folder});
    return true;
}

bool UnmountFolder(const char* name)
{
    std::lock_guard lock(s_mountMutex);
    const auto mount = FindMount(name, std::strlen(name));
    if (mount == s_mounts.end())
        return false;
    s_mounts.erase(mount);
    return true;
}

std::string UserFolder()
{
    const std::string folder = NativePath(GameFolder() + "\\user");
    MakeFolder(folder);
    return folder;
}

std::string HostPath(const char* path)
{
    if (const char* const colon = std::strchr(path, ':'))
    {
        std::lock_guard lock(s_mountMutex);
        const auto mount = FindMount(path, static_cast<size_t>(colon - path));
        if (mount != s_mounts.end())
            return NativePath(mount->folder + (colon[1] == '\\' ? "" : "\\") + (colon + 1));
    }

    struct Device
    {
        const char* prefix;
        const char* folder;
    };
    static const Device kDevices[] = {{"GAME:", "\\content"}, {"UPDATE:", "\\content\\update"}};

    for (const Device& device : kDevices)
    {
        const size_t length = std::strlen(device.prefix);
        if (String_CompareCaseless(path, device.prefix, length) != 0)
            continue;
        // "GAME:bundle\..." is as valid on the Xbox as "GAME:\bundle\...".
        const char* rest = path + length;
        return NativePath(GameFolder() + device.folder + (*rest == '\\' ? "" : "\\") + rest);
    }
    return NativePath(path);
}

BlockingQueue* CreateBlockingQueue()
{
    return new BlockingQueue();
}

void QueuePush(BlockingQueue* queue, void* item)
{
    {
        std::lock_guard lock(queue->mutex);
        queue->items.push_back(item);
    }
    queue->ready.notify_one();
}

void* QueuePop(BlockingQueue* queue)
{
    std::unique_lock lock(queue->mutex);
    queue->ready.wait(lock, [queue] { return !queue->items.empty(); });
    void* item = queue->items.front();
    queue->items.pop_front();
    return item;
}

bool QueueTryPop(BlockingQueue* queue, void** item)
{
    std::lock_guard lock(queue->mutex);
    if (queue->items.empty())
        return false;
    *item = queue->items.front();
    queue->items.pop_front();
    return true;
}

bool QueueIsEmpty(BlockingQueue* queue)
{
    std::lock_guard lock(queue->mutex);
    return queue->items.empty();
}

void DestroyQueue(BlockingQueue* queue)
{
    delete queue;
}
} // namespace platform
