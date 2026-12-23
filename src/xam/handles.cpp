#include "xam/handles.h"

#include <cstdint>
#include <mutex>
#include <unordered_map>

namespace xam
{
namespace
{
std::mutex s_mutex;
std::unordered_map<uintptr_t, std::unique_ptr<HandleObject>> s_objects;
uintptr_t s_next = 0;

// Windows' own handles are multiples of 4 and stay far below this; each value is used once.
constexpr uintptr_t kFirstHandle = 0x70000001;
constexpr uintptr_t kHandleStep = 4;
} // namespace

void* MakeHandle(std::unique_ptr<HandleObject> object)
{
    std::lock_guard lock(s_mutex);
    const uintptr_t handle = kFirstHandle + kHandleStep * s_next++;
    s_objects.emplace(handle, std::move(object));
    return reinterpret_cast<void*>(handle);
}

HandleObject* ObjectOfHandle(void* handle)
{
    std::lock_guard lock(s_mutex);
    const auto found = s_objects.find(reinterpret_cast<uintptr_t>(handle));
    return found != s_objects.end() ? found->second.get() : nullptr;
}

bool CloseObjectHandle(void* handle)
{
    std::unique_ptr<HandleObject> object; // destroyed after the lock's gone, as it may close handles itself
    {
        std::lock_guard lock(s_mutex);
        const auto found = s_objects.find(reinterpret_cast<uintptr_t>(handle));
        if (found == s_objects.end())
            return false;
        object = std::move(found->second);
        s_objects.erase(found);
    }
    return true;
}
} // namespace xam
