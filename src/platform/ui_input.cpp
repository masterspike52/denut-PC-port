#include "platform/ui_input.h"

#include <mutex>
#include <utility>

namespace platform::ui_input
{
namespace
{
constexpr size_t kMostEvents = 1024; // more only wait while nothing takes them

struct Queue
{
    std::mutex lock;
    std::vector<Event> events;
};

Queue& TheQueue()
{
    static auto* const queue = new Queue; // the window's thread uses it to the very end
    return *queue;
}
} // namespace

void Post(const Event& event)
{
    Queue& queue = TheQueue();
    const std::lock_guard guard(queue.lock);
    std::vector<Event>& events = queue.events;
    if (event.kind == Kind::MouseMove && !events.empty() && events.back().kind == Kind::MouseMove)
        events.back() = event;
    else if (events.size() < kMostEvents)
        events.push_back(event);
}

std::vector<Event> Take()
{
    Queue& queue = TheQueue();
    const std::lock_guard guard(queue.lock);
    return std::exchange(queue.events, {});
}
} // namespace platform::ui_input
