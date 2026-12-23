#include "xam/overlapped.h"

#include <atomic>
#include <mutex>
#include <unordered_map>

#include "game/achievements.h"
#include "libraries/xam.h"
#include "platform/platform.h"

namespace xam
{
namespace
{
std::mutex s_mutex;
std::unordered_map<uint64_t, XOverlapped*> s_pending;
uint64_t s_nextCall = 1;

// The game polls the first word from its own threads, so that's written last.
void SetState(XOverlapped* overlapped, uint32_t state)
{
    std::atomic_ref<uint32_t>(overlapped->state).store(state, std::memory_order_release);
}

uint32_t StateOf(XOverlapped* overlapped)
{
    return std::atomic_ref<uint32_t>(overlapped->state).load(std::memory_order_acquire);
}

void Store(XOverlapped* overlapped, uint32_t error, uint32_t result)
{
    // Once the state's stored the game may reuse the overlapped, so its event is read first.
    auto* const event = static_cast<platform::Event*>(overlapped->event);
    overlapped->result = result;
    overlapped->extendedError = HResultOf(error);
    SetState(overlapped, error);
    if (event)
        platform::SetEvent(event);
}
} // namespace

uint32_t FinishCall(XOverlapped* overlapped, uint32_t error, uint32_t result)
{
    if (!overlapped)
        return error;
    Store(overlapped, error, result);
    return kErrorIoPending;
}

uint64_t BeginCall(XOverlapped* overlapped)
{
    std::lock_guard lock(s_mutex);
    const uint64_t call = s_nextCall++;
    s_pending.emplace(call, overlapped);
    overlapped->result = 0;
    overlapped->extendedError = 0;
    if (overlapped->event)
        platform::ResetEvent(static_cast<platform::Event*>(overlapped->event));
    SetState(overlapped, kErrorIoPending);
    return call;
}

bool EndCall(uint64_t call, uint32_t error, uint32_t result)
{
    return EndCall(call, [error, result](uint32_t* out) {
        *out = result;
        return error;
    });
}

bool EndCall(uint64_t call, const std::function<uint32_t(uint32_t* result)>& fill)
{
    std::lock_guard lock(s_mutex);
    const auto found = s_pending.find(call);
    if (found == s_pending.end())
        return false;
    XOverlapped* const overlapped = found->second;
    s_pending.erase(found);
    uint32_t result = 0;
    const uint32_t error = fill(&result);
    Store(overlapped, error, result);
    return true;
}

bool IsCallPending(uint64_t call)
{
    std::lock_guard lock(s_mutex);
    return s_pending.contains(call);
}
} // namespace xam

// 0x826F0738
uint32_t XGetOverlappedResult(XOverlapped* overlapped, uint32_t* result, bool wait)
{
    if (xam::StateOf(overlapped) == xam::kErrorIoPending)
    {
        if (!wait || !overlapped->event)
            return xam::kErrorIoIncomplete;
        platform::WaitEvent(static_cast<platform::Event*>(overlapped->event));
    }
    if (result)
        *result = overlapped->result;
    return xam::StateOf(overlapped);
}

// 0x826F0620. XGetOverlappedExtendedError.
uint32_t XGetOverlappedResult_826F0620(XOverlapped* overlapped)
{
    if (!overlapped)
        return platform::LastError();
    if (xam::StateOf(overlapped) == xam::kErrorIoPending)
        return xam::kErrorIoIncomplete;
    return overlapped->extendedError;
}

// 0x826F06F8. Only calls that still run change; the caller may free the overlapped as soon as this returns.
uint32_t XCancelOverlapped(XOverlapped* overlapped)
{
    std::lock_guard lock(xam::s_mutex);
    for (auto it = xam::s_pending.begin(); it != xam::s_pending.end(); ++it)
    {
        if (it->second != overlapped)
            continue;
        xam::s_pending.erase(it);
        xam::Store(overlapped, xam::kErrorCancelled, 0);
        break;
    }
    return 0;
}
