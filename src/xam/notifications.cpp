#include <algorithm>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

#include "guide.h"
#include "platform/platform.h"
#include "xam/handles.h"
#include "xam/overlapped.h"
#include "xam/xam.h"

namespace
{
constexpr uint32_t kAreaShift = 25; // an id holds its area's number above this

class Listener;
std::mutex s_mutex; // of the listeners and what waits in them
std::vector<Listener*> s_listeners;
constexpr uint32_t kTitleUI = 1; // what of the system UI is up: something the game asked for, the guide
constexpr uint32_t kGuideUI = 2;
std::mutex s_systemUIMutex;
std::atomic<uint32_t> s_systemUI{0};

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

// With s_systemUIMutex held. The game only hears of the first part that comes and the last one that goes.
void SetSystemUI(uint32_t parts)
{
    const bool isUp = parts != 0;
    const bool wasUp = s_systemUI.exchange(parts) != 0;
    if (isUp == wasUp)
        return;
    platform::HoldInput(isUp);
    xam::PostNotification(xam::kNotifySystemUI, isUp ? 1 : 0);
}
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
    rexglue_guide::SetToastPosition(position);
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
    const std::lock_guard lock(s_systemUIMutex);
    if (s_systemUI)
        return false;
    SetSystemUI(kTitleUI);
    return true;
}

void EndSystemUI()
{
    const std::lock_guard lock(s_systemUIMutex);
    SetSystemUI(s_systemUI & ~kTitleUI);
}

void SetGuideUp(bool isUp)
{
    const std::lock_guard lock(s_systemUIMutex);
    SetSystemUI(isUp ? s_systemUI | kGuideUI : s_systemUI & ~kGuideUI);
}

uint32_t PassSystemUI()
{
    if (s_systemUI)
        return kErrorAccessDenied;
    PostNotification(kNotifySystemUI, 0);
    return kSuccess;
}
} // namespace xam
