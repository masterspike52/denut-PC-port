#pragma once

#include <cstdint>
#include <vector>

#include "game/network.h"
#include "xam/xam.h"

// The game's XSessions, kept on each machine that's in one.
namespace net
{
// A session hosted here as a search result describes it.
struct Advert
{
    struct Property
    {
        uint32_t id; // the top 4 bits are the type: 1 an int32, 2 an int64, 3 a double
        uint64_t value; // its bytes
    };

    XSessionInfo info{};
    uint32_t openPublic = 0;
    uint32_t openPrivate = 0;
    uint32_t filledPublic = 0;
    uint32_t filledPrivate = 0;
    std::vector<xam::UserContext> contexts; // the hosting user's
    std::vector<Property> properties;
};
// With an id the hosted session that has it, else every one that matchmaking may offer now.
std::vector<Advert> HostedSessions(const XnKid* id);
} // namespace net
