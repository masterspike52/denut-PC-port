#pragma once

#include <cstdint>
#include <string>

// vtable 0x821639B4, only a destructor, 24 bytes on the Xbox: the slots LiveCreateMatch asks for. The party keeps a
// copy at 0xF8.
class MatchSlots
{
public:
    virtual ~MatchSlots(); // 0x826A43F0, slot 0: the deleting destructor
    uint8_t hasSlots = 0;           // 0x04, set when there are any slots
    uint32_t publicSlotsTaken = 0;  // 0x08, the public slots taken, as a Live search reports them
    uint32_t privateSlotsTaken = 0; // 0x0C, the private slots taken
    uint32_t publicSlots = 0;       // 0x10, the public slots
    uint32_t privateSlots = 0;      // 0x14, the private slots
};
bool MatchSearch_util_826A45E0(const MatchSlots* a, const MatchSlots* b); // 0x826A45E0, they differ
// The slots as "[PS: valid, Pub: taken/all, Priv: taken/all]", or "[PS: invalid]" when there are none.
std::string UsesStr_PS_invalid(const MatchSlots* slots); // 0x826A4438
