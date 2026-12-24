#pragma once

#include <cstdint>
#include <utility>

#include "platform/platform.h"

namespace render
{
// How long a frame that isn't shown may take making the GPU's copies of the game's textures, targets and buffers.
class CopyAllowance
{
public:
    // Without a limit when it's 0.
    void Set(uint32_t milliseconds)
    {
        m_isLimited = milliseconds != 0;
        m_left = platform::QueryFrequency() * milliseconds / 1000;
    }

    bool IsLimited() const { return m_isLimited; }

    // While it's set, nothing is left out: the draw's results may be needed later.
    void SetRequired(bool isRequired) { m_isRequired = isRequired; }

    // Makes the copy, using up the time that takes, or returns false when there's none left.
    template <typename Make>
    bool Use(Make&& make)
    {
        if (!m_isLimited)
        {
            make();
            return true;
        }
        if (m_left <= 0 && !m_isRequired)
        {
            ++m_leftOut;
            return false;
        }
        const int64_t start = platform::QueryCounter();
        make();
        m_left -= platform::QueryCounter() - start;
        return true;
    }

    uint32_t LeftOut() const { return m_leftOut; }
    uint32_t TakeLeftOut() { return std::exchange(m_leftOut, 0); }

private:
    int64_t m_left = 0;
    uint32_t m_leftOut = 0;
    bool m_isLimited = false;
    bool m_isRequired = false;
};
} // namespace render
