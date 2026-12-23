#include <algorithm>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

#include "platform/platform.h"
#include "platform/system_ui.h"
#include "xam/handles.h"
#include "xam/overlapped.h"
#include "xam/xam.h"

namespace
{
constexpr uint32_t kAreaShift = 25; // an id holds its area's number above this

class Listener;
std::mutex s_mutex; // of the listeners and what waits in them
std::vector<Listener*> s_listeners;
std::atomic<bool> s_systemUI{false};

class Listener : public xam::HandleObject
{
public:
    explicit Listener(uint64_t areas_) : areas(areas_)
    {
        std::lock_guard lock(s_mutex);
        s_listeners.push_back(this);
    }
    ~Listener() override
    {
        std::lock_guard lock(s_mutex);
        std::erase(s_listeners, this);
    }

    const uint64_t areas;
    std::map<uint32_t, uint32_t> waiting; // the param by id: a later one replaces it
};
} // namespace

namespace platform
{
void* CreateNotificationListener(uint64_t areas)
{
    return xam::MakeHandle(std::make_unique<Listener>(areas));
}

bool NotifyGetNext(void* listener, uint32_t filter, uint32_t* id, uintptr_t* param)
{
    auto* const object = xam::FromHandle<Listener>(listener);
    if (!object)
        return false;
    std::lock_guard lock(s_mutex);
    const auto found = filter ? object->waiting.find(filter) : object->waiting.begin();
    if (found == object->waiting.end())
        return false;
    *id = found->first;
    *param = found->second;
    object->waiting.erase(found);
    return true;
}

void NotifyPositionUI(uint32_t position)
{
    SetToastPosition(position);
}
} // namespace platform

namespace xam
{
void PostNotification(uint32_t id, uint32_t param)
{
    const uint64_t area = uint64_t{1} << (id >> kAreaShift & 63);
    std::lock_guard lock(s_mutex);
    for (Listener* const listener : s_listeners)
    {
        if (listener->areas & area)
            listener->waiting[id] = param;
    }
}

bool BeginSystemUI()
{
    if (s_systemUI.exchange(true))
        return false;
    platform::HoldInput(true);
    PostNotification(kNotifySystemUI, 1);
    return true;
}

void EndSystemUI()
{
    platform::HoldInput(false);
    PostNotification(kNotifySystemUI, 0);
    s_systemUI = false;
}

uint32_t PassSystemUI()
{
    if (s_systemUI)
        return kErrorAccessDenied;
    PostNotification(kNotifySystemUI, 0);
    return kSuccess;
}
} // namespace xam
