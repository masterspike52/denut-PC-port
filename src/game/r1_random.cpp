#include "game/r1_random.h"

#include <mutex>

R1RandomR250 g_r250Random;     // 0x82DE7B58
R1RandomRanmar g_ranmarRandom; // 0x82DE7F78

namespace
{
std::recursive_mutex s_r250Lock;   // 0x82DE7B38, the R250 lock
std::recursive_mutex s_ranmarLock; // 0x82DE7F58, the RANMAR lock
bool g_r250Ready = false;          // the Xbox allocates a TLS slot (dword_82D883A0) the first time
bool g_ranmarReady = false;        // likewise dword_82D883A4

constexpr int32_t kR250Wrap = 249;
constexpr uint32_t kR250Tap = 103;

// Takes the lock only when the state asks for it.
class OptionalLock
{
public:
    OptionalLock(std::recursive_mutex& mutex, bool take) : mutex_(take ? &mutex : nullptr)
    {
        if (mutex_)
            mutex_->lock();
    }
    ~OptionalLock()
    {
        if (mutex_)
            mutex_->unlock();
    }

private:
    std::recursive_mutex* mutex_;
};
} // namespace

// 0x82C4ECF8. Seeds the shared R250 state with 1, once.
void R1_Audio_AudioSystem_c_Init_helper_82C4ECF8()
{
    if (g_r250Ready)
        return;
    g_r250Ready = true;
    g_r250Random.usesLock = 1;
    R1_Audio_AudioSystem_c_Init_helper_82C4EBF0(1, &g_r250Random);
    g_r250Random.isSeeded = 1;
}

// 0x82C4F398. Seeds the shared RANMAR state with 1802 and 9373, once.
void R1_Audio_AudioSystem_c_Init_helper_82C4F398()
{
    if (g_ranmarReady)
        return;
    g_ranmarReady = true;
    g_ranmarRandom.usesLock = 1;
    R1_Audio_AudioSystem_c_Init_helper_82C4ED60(1802, 9373, &g_ranmarRandom);
    g_ranmarRandom.isSeeded = 1;
}

// 0x82C4EBF0. Fills the table from the LCG, last entry first, then sets the diagonal bits.
void R1_Audio_AudioSystem_c_Init_helper_82C4EBF0(int32_t seed, R1RandomR250* state)
{
    OptionalLock lock(s_r250Lock, state->usesLock != 0);
    state->lcgState = seed;
    state->writeIndex = 0;
    state->tapIndex = kR250Tap;
    for (int32_t i = 249; i >= 0; --i)
    {
        const int32_t value = state->lcgState;
        const uint32_t low = static_cast<uint16_t>(value);
        const int32_t high = value >> 16;
        state->lcgState = static_cast<int32_t>(1103515245u * static_cast<uint32_t>(value) + 12345u);
        state->history[i] = ((20077u * low + 12345u) >> 16) + 16838u * low + 1103515245u * static_cast<uint32_t>(high);
    }

    uint32_t mask = 0xFFFFFFFF;
    uint32_t bit = 0x80000000;
    for (uint32_t k = 3; bit; k += 7)
    {
        state->history[k] = (state->history[k] & mask) | bit;
        mask >>= 1;
        bit >>= 1;
    }
}

// 0x82C4ED60. Marsaglia and Zaman's seeding, with the seeds first wrapped into 0-31328 and 0-30081.
void R1_Audio_AudioSystem_c_Init_helper_82C4ED60(int32_t ij, int32_t kl, R1RandomRanmar* state)
{
    if (ij < 0)
        ij += 31328 * static_cast<int32_t>(static_cast<uint32_t>(-1 - ij) / 31328u + 1);
    if (ij > 31328)
        ij -= 31328 * static_cast<int32_t>(static_cast<uint32_t>(ij - 31329) / 31328u + 1);
    if (kl < 0)
        kl += 30081 * static_cast<int32_t>(static_cast<uint32_t>(-1 - kl) / 30081u + 1);
    if (kl > 30081)
        kl -= 30081 * static_cast<int32_t>(static_cast<uint32_t>(kl - 30082) / 30081u + 1);

    int32_t i = ij / 177 % 177 + 2;
    int32_t j = ij % 177 + 2;
    int32_t k = kl / 169 % 178 + 1;
    int32_t l = kl % 169;

    OptionalLock lock(s_ranmarLock, state->usesLock != 0);
    for (float& entry : state->history)
    {
        float sum = 0.0f;
        float step = 0.5f;
        for (int bit = 0; bit < 24; ++bit)
        {
            const int32_t m = i * j % 179 * k % 179;
            i = j;
            j = k;
            k = m;
            l = (53 * l + 1) % 169;
            if (l * m % 64 >= 32)
                sum += step;
            step *= 0.5f;
        }
        entry = sum;
    }
    state->secondIndex = 33;
    state->firstIndex = 97;
    state->carry = 362436.0f / 16777216.0f;
    state->carryDecrement = 7654321.0f / 16777216.0f;
    state->isInitialised = 1;
    state->carryModulus = 16777213.0f / 16777216.0f;
}

// 0x82C4EA58. One R250 step; both indices wrap at 249.
int32_t Common_util_helper_82C4EA58(R1RandomR250* state)
{
    OptionalLock lock(s_r250Lock, state->usesLock != 0);
    state->history[state->writeIndex] ^= state->history[state->tapIndex];
    // 0x829FB270. abs, with 0x80000000 staying negative as on the Xbox.
    const uint32_t raw = state->history[state->writeIndex];
    const int32_t value = static_cast<int32_t>(static_cast<int32_t>(raw) < 0 ? 0u - raw : raw);
    if (++state->writeIndex == kR250Wrap)
        state->writeIndex = 0;
    if (++state->tapIndex == kR250Wrap)
        state->tapIndex = 0;
    return value;
}

// 0x82C4EB18. A value from low to high inclusive; low when the range is empty or one value.
int32_t Common_util_helper_82C4EB18(int32_t low, int32_t high, R1RandomR250* state)
{
    if (high < low)
        return low;
    const int64_t range = static_cast<int64_t>(high) - low + 1;
    if (range == 1)
        return low;
    const int64_t value = Common_util_helper_82C4EA58(state);
    return static_cast<int32_t>(value % range) + low;
}

// 0x82C4EB90. Uses the thread's own state when it has one; nothing gives a thread one, so the shared state.
int32_t Common_util_82C4EB90(int32_t low, int32_t high)
{
    return Common_util_helper_82C4EB18(low, high, &g_r250Random);
}
