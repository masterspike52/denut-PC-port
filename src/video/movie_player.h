#pragma once

#include <cstdint>

// The movie player's calls that only XUI's video control makes; the game's own are in libraries/xmedia.h.

constexpr int32_t kMovieEnded = 0x16660026;  // XMEDIA_W_EOF
constexpr int32_t kMovieNoData = 0x166600E8; // XMEDIA_W_NO_DATA: nothing decoded yet, so call again

// Flags of XMedia2Player_RenderNextFrame and XMediaVideoFrame.
constexpr uint32_t kMovieNoSync = 1; // return at once, with the time to wait instead
constexpr uint32_t kMovieLoop = 2;
constexpr uint32_t kMovieRepeatFrame = 4;

// Where XMedia2Player_CopyNextFrame copies the next frame's planes: Y, then U and V at half the size.
struct XMediaVideoFrame
{
    uint32_t format;      // 0x00, 1, planes; the only kind the game asks for
    uint32_t flags;       // 0x04, the flags above
    int32_t timeUntilDue; // 0x08, set to the milliseconds until the frame is due
    void* planes[3];      // 0x0C
    uint32_t planeSizes[3];   // 0x18, their sizes in bytes
    uint32_t planePitches[3]; // 0x24, their pitches
};

int32_t XMedia2Player_AddRef(void* player);                 // 0x82A67AD0, adds a reference
int32_t XMedia2Player_CopyNextFrame(void* player, XMediaVideoFrame* destination); // 0x82A67AF0, 0 when it gave a frame
