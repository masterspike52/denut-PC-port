#include "core/system_clock.h"

#include <cstdio>
#include <cstdlib>
#include <new>

#include "core/memory.h"
#include "game/profiles.h"
#include "platform/platform.h"

SystemClock* g_systemClock;

namespace
{
// The Xbox counts at 49.875 MHz and scales by 1250/62347; the PC uses its own counter frequency.
uint64_t CounterToMicroseconds()
{
    const uint64_t counter = static_cast<uint64_t>(platform::QueryCounter());
    const uint64_t frequency = static_cast<uint64_t>(platform::QueryFrequency());
    return counter / frequency * 1000000u + counter % frequency * 1000000u / frequency;
}
}

// 0x827EF008
void SystemClock::vf0()
{
    std::abort();
}

// 0x824E3AD0
void SystemClock::vf1()
{
}

// 0x8224B7C8. Counted from the game's start, since a float of the time since a PC's, which can be weeks, gets coarse.
// It starts at kStart so that a time of 0 is long ago, as on an Xbox that has been on for a while.
float SystemClock::GetSeconds()
{
    constexpr double kStart = 1000.0;
    static const uint64_t s_start = CounterToMicroseconds();
    return static_cast<float>(kStart + static_cast<double>(CounterToMicroseconds() - s_start) * 0.000001);
}

// 0x8224B818
uint64_t SystemClock::GetMilliseconds()
{
    return CounterToMicroseconds() / 1000u;
}

// 0x8227F4F0
uint64_t SystemClock::GetMicroseconds()
{
    return CounterToMicroseconds();
}

// 0x8227F528
int SystemClock::Printf(const char* format, ...)
{
    va_list args;
    va_start(args, format);
    const int result = VPrintf(format, args);
    va_end(args);
    return result;
}

// 0x824E3AD0
void SystemClock::vf6()
{
}

// 0x824E3AD0
void SystemClock::vf7()
{
}

// 0x824E3AD0
void SystemClock::vf8()
{
}

// 0x824E3AD0
void SystemClock::vf9()
{
}

// 0x824E3AD0
void SystemClock::vf10()
{
}

// 0x824E3AD0
void SystemClock::vf11()
{
}

// 0x82687228. A 232-byte profile on the Xbox; the port's Profile also holds the player fields.
Profile* SystemClock::CreateProfile(int32_t isRealPlayer, int32_t isRemote, int32_t padIndex, uint64_t id, ProfileCreateArg arg,
                                    const std::string& name, int32_t multiplayer, bool isGuest, int32_t sponsor, int32_t userContent,
                                    int32_t profileViewing, bool skipsStorage, bool lacksCommunications)
{
    void* memory = Mem_Alloc(sizeof(Profile));
    if (!memory)
        return nullptr;
    return new (memory) Profile(isRealPlayer, isRemote, padIndex, id, arg, name, multiplayer, isGuest, sponsor, userContent, profileViewing, skipsStorage, lacksCommunications);
}

// 0x8227F580. The release build formats into a stack buffer and never prints it.
int SystemClock::VPrintf(const char* format, va_list args)
{
    char text[0x1000];
    return std::vsnprintf(text, sizeof(text), format, args);
}

// 0x824E3AD0
void GameSystemClock::vf0()
{
}

// 0x824E3AD0
int GameSystemClock::Printf(const char*, ...)
{
    return 0;
}

// 0x82497208. A 408-byte player.
Profile* GameSystemClock::CreateProfile(int32_t isRealPlayer, int32_t isRemote, int32_t padIndex, uint64_t id, ProfileCreateArg arg,
                                      const std::string& name, int32_t multiplayer, bool isGuest, int32_t sponsor, int32_t userContent,
                                      int32_t profileViewing, bool skipsStorage, bool lacksCommunications)
{
    void* memory = Mem_Alloc(sizeof(Player));
    if (!memory)
        return nullptr;
    return new (memory) Player(isRealPlayer, isRemote, padIndex, id, arg, name, multiplayer, isGuest, sponsor, userContent, profileViewing, skipsStorage, lacksCommunications);
}

// 0x8224BBD0
SystemClock* SystemClock_GetInstance()
{
    if (!g_systemClock)
    {
        static SystemClock s_fallbackClock; // 0x82E2945C
        g_systemClock = &s_fallbackClock;
    }
    return g_systemClock;
}

// 0x823D5520
PausableTimer* Multiplayer_GetPlayTimer()
{
    static PausableTimer s_instance; // 0x82E2B680
    return &s_instance;
}

// 0x823D5610. The running time less the time spent held, or while held up to when it was held.
uint64_t PausableTimer_GetElapsed(const PausableTimer* timer)
{
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    const uint64_t end = timer->state == 1 ? now : timer->holdTime;
    return end - timer->heldDuration - timer->startTime;
}

// 0x823D5590. State 0 starts the count, state 2 carries on from where it was held.
void PausableTimer_Run(PausableTimer* timer)
{
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    if (timer->state == 0)
    {
        timer->startTime = now;
        timer->holdTime = 0;
        timer->heldDuration = 0;
    }
    else if (timer->state == 2)
    {
        timer->heldDuration = timer->heldDuration - timer->holdTime + now;
    }
    timer->state = 1;
}
