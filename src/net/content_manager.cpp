#include <atomic>
#include <cstdint>

#include "libraries/xnet.h"
#include "net/live_calls.h"

// The client of the game's content server, which held the shared photos, replays and blueprints. The server is gone:
// the manager runs as it does without Live, and each call to the service fails before it starts.
namespace
{
constexpr int32_t kNoTask = static_cast<int32_t>(0x80500003);     // what the library says of a task it doesn't know
constexpr int32_t kBadArgument = static_cast<int32_t>(0x80500004); // and of a missing output
constexpr int32_t kTaskRunning = 2;
constexpr uint32_t kManagerTask = 1;

std::atomic<bool> s_managerRuns{false};

int32_t NotLoggedOn()
{
    return static_cast<int32_t>(xam::HResultOf(net::kErrorNotLoggedOn));
}

int32_t RefuseTask(uint32_t* task, uint32_t* transfer = nullptr)
{
    if (transfer)
        *transfer = 0;
    if (!task)
        return kBadArgument;
    *task = 0;
    return NotLoggedOn();
}
} // namespace

// 0x82BF6018. The task it gives is the manager itself, which runs until it's closed.
int32_t ContentManager_Initialize(uint32_t, void*, const char*, void*, uint32_t* task)
{
    if (!task)
        return kBadArgument;
    s_managerRuns = true;
    *task = kManagerTask;
    return 0;
}

// 0x82BF6C08. The callbacks tell of tasks that end and of transfers, and there are none.
int32_t ContentManager_SetCallbacks(ContentTaskCallback, ContentNotifyCallback, void*)
{
    return 0;
}

// 0x82BF75B8
int32_t ContentManager_CloseTask(uint32_t task)
{
    if (task != kManagerTask || !s_managerRuns.exchange(false))
        return kNoTask;
    return 0;
}

// 0x82B6E700
void XTS_TaskClose(uint32_t task)
{
    ContentManager_CloseTask(task);
}

// 0x8225D578
int32_t Common_util_8225D578(uint32_t task)
{
    return task == kManagerTask && s_managerRuns ? kTaskRunning : kNoTask;
}

// 0x82BF6CE8
int32_t DataRef_helper_82BF6CE8(uint32_t, void*, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t)
{
    return kNoTask;
}

// 0x82BF6DF8
int32_t Class82125114_util_helper(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t)
{
    return kNoTask;
}

// 0x82BF6F08
bool Class82125114_util_helper_82BF6F08()
{
    return false;
}

// 0x82BF6FD8
bool Class82156DB0_util_helper_82BF6FD8()
{
    return false;
}

// 0x82BF70A8
int32_t ContentTransfer_Update_helper(uint32_t, uint32_t*)
{
    return kNoTask;
}

// 0x82BF7180
int32_t LocalAlbum_util_helper(uint32_t, uint32_t*)
{
    return kNoTask;
}

// 0x82BF7258
uint32_t Class82156DB0_util_82BF7258()
{
    return 0;
}

// 0x82BF7320
int32_t Class82157F48_util_82BF7320(uint32_t, uint32_t* info)
{
    return info ? kNoTask : kBadArgument;
}

// 0x82BF73F0
int32_t Class82125114_util_82BF73F0(uint32_t, void*, uint32_t, uint32_t* task)
{
    return RefuseTask(task);
}

// 0x82BF74D8
int32_t Class82156DB0_util_82BF74D8(uint32_t)
{
    return kNoTask;
}

// 0x82BF77A0
int32_t UsesStr_FlagForAdminInvestigation(uint32_t, uint32_t, uint32_t* task)
{
    return RefuseTask(task);
}

// 0x82BF7838
int32_t UsesStr_SubmitRating(uint32_t, uint32_t, int16_t, void*, uint32_t* task)
{
    return RefuseTask(task);
}

// 0x824A9340
int32_t Class8212504C_vf4_helper(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, const char16_t*, const char16_t*,
                                 void*, uint32_t* transfer, uint32_t* task)
{
    return RefuseTask(task, transfer);
}

// 0x824A9630
int32_t Class82125070_vf4_helper(uint32_t, uint32_t, const char16_t*, const char16_t*, uint64_t, void*,
                                 uint32_t* transfer, uint32_t* task)
{
    return RefuseTask(task, transfer);
}

// 0x824A9980
int32_t Unreferenced_helper_824A9980(uint32_t, uint32_t, uint32_t* task)
{
    return RefuseTask(task);
}

// 0x824A9B38
int32_t Class821250A8_vf4_helper(uint32_t, uint32_t, const char16_t*, const char16_t*, uint64_t, uint32_t, void*,
                                 uint32_t* transfer, uint32_t* task)
{
    return RefuseTask(task, transfer);
}

// 0x824A9E88
int32_t Unreferenced_helper_824A9E88(uint32_t, uint32_t, uint32_t* task)
{
    return RefuseTask(task);
}

// 0x824AA2A8
int32_t Class82125114_vf4_helper(uint32_t, uint32_t, uint32_t, uint32_t, const char16_t*, const XSystemTime*, float,
                                 float, uint32_t, bool, uint32_t, const uint64_t*, uint32_t, uint32_t, void*, void*,
                                 void*, uint32_t* task)
{
    return RefuseTask(task);
}

// 0x824AAA48
int32_t Class82125088_util(uint32_t, uint64_t, uint32_t, uint32_t, uint32_t, const uint64_t*, uint32_t, uint32_t,
                           void*, void*, void*, uint32_t* task)
{
    return RefuseTask(task);
}

// 0x824AAF70
int32_t Class82125088_util_824AAF70(uint32_t, uint64_t, uint32_t, uint32_t, uint32_t, const uint64_t*, void*, void*,
                                    void*, uint32_t* task)
{
    return RefuseTask(task);
}

// 0x824AB500
int32_t Class821250F4_util(uint32_t, uint64_t, uint32_t, uint32_t, uint32_t, const uint64_t*, uint32_t, uint32_t,
                           void*, void*, void*, uint32_t* task)
{
    return RefuseTask(task);
}

// 0x824AB880
int32_t Class821250F4_util_824AB880(uint32_t, uint64_t, uint32_t, uint32_t, uint32_t, const uint64_t*, void*, void*,
                                    void*, uint32_t* task)
{
    return RefuseTask(task);
}
