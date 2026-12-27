#pragma once

#include <atomic>
#include <cstdint>

namespace render
{
// The most pictures to show in a second, or 0 for as many as there can be. The backend that shows them between the
// game's updates keeps to it on its own; the game keeps its updates to it.
inline std::atomic<uint32_t> g_mostPicturesPerSecond{0};

// Set to show each picture from the display's vertical blank on, so that it's never torn.
inline std::atomic<bool> g_waitsForVerticalBlank{false};

// The pictures that wait to be shown at a later time than this are left out. See SkipPicturesAfter.
inline std::atomic<int64_t> g_lastPictureAhead{INT64_MAX};

constexpr int64_t kFullWaitsPerSecond = 200; // showing one only takes longer than that when the display has no room

// How many pictures of that size are kept at most to be shown later, which all take memory on the graphics card.
constexpr uint32_t MostKeptPictures(uint32_t width, uint32_t height)
{
    constexpr uint64_t kMostBytes = 384 << 20;
    constexpr uint64_t kMost = 24;
    const uint64_t bytes = uint64_t{width} * height * 4;
    return static_cast<uint32_t>(bytes && kMostBytes / bytes < kMost ? kMostBytes / bytes : kMost);
}
} // namespace render
