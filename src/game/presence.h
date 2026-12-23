#pragma once

#include <cstdint>
#include <map>

#include "game/achievements.h"

struct Profile;

// A context or property value waiting to be sent, 24 bytes.
struct PresenceEntry
{
    uint64_t xuid;      // 0x00, the owner's
    uint32_t id;        // 0x08
    int32_t value;      // 0x0C
    uint32_t used;      // 0x10
    uint8_t isProperty; // 0x14, sent with XUserSetPropertyEx when set, else XUserSetContextEx
    uint8_t unk15[0x3];
};

// One pad's presence record at 0x82E1AB00, 464 bytes on the Xbox; offsets in comments are the Xbox's.
struct PresenceRecord
{
    Profile* profile;                       // 0x00, the profile the maps belong to
    std::map<uint32_t, int32_t> contexts;   // 0x04, the last context values
    std::map<uint32_t, int32_t> properties; // 0x24, the last property values
    PresenceEntry entries[15];              // 0x48
    XOverlapped overlapped;                 // 0x1B0
    int32_t isWriting;                      // 0x1CC, set while a write is in flight
};

void Presence_Set_821CC008(Profile* profile, uint32_t id, int32_t value, bool isProperty); // 0x821CC008
void Presence_Flush(uint8_t pad);                                                          // 0x82285490
