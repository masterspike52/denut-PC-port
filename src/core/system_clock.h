#pragma once

#include <cstdarg>
#include <cstdint>
#include <string>

struct Profile;
struct ProfileCreateArg;

// vtable 0x8210D424. Slot 0 traps in this class; GameSystemClock makes it a no-op.
// Profile_CreateLocal and Profile_CreateRemote make their profiles through CreateProfile.
class SystemClock
{
public:
    virtual void vf0();          // 0x827EF008
    virtual void vf1();          // 0x824E3AD0, does nothing
    virtual float GetSeconds();  // 0x8224B7C8
    virtual uint64_t GetMilliseconds(); // 0x8224B818
    virtual uint64_t GetMicroseconds(); // 0x8227F4F0
    virtual int Printf(const char* format, ...); // 0x8227F528, formats through VPrintf
    virtual void vf6();          // 0x824E3AD0, does nothing
    virtual void vf7();          // 0x824E3AD0
    virtual void vf8();          // 0x824E3AD0
    virtual void vf9();          // 0x824E3AD0
    virtual void vf10();         // 0x824E3AD0
    virtual void vf11();         // 0x824E3AD0
    virtual Profile* CreateProfile(int32_t isRealPlayer, int32_t isRemote, int32_t padIndex, uint64_t id, ProfileCreateArg arg,
                                   const std::string& name, int32_t multiplayer, bool isGuest, int32_t sponsor, int32_t userContent,
                                   int32_t profileViewing, bool skipsStorage, bool lacksCommunications); // 0x82687228
    virtual ~SystemClock() = default; // 0x824971C0
    virtual int VPrintf(const char* format, va_list args); // 0x8227F580, the text is dropped

    uint8_t unk04 = 0;
};

// vtable 0x8200398C; Game_Init installs one as the clock instance.
class GameSystemClock : public SystemClock
{
public:
    void vf0() override; // 0x824E3AD0, does nothing
    int Printf(const char* format, ...) override; // 0x824E3AD0, does nothing
    Profile* CreateProfile(int32_t isRealPlayer, int32_t isRemote, int32_t padIndex, uint64_t id, ProfileCreateArg arg,
                           const std::string& name, int32_t multiplayer, bool isGuest, int32_t sponsor, int32_t userContent, int32_t profileViewing,
                           bool skipsStorage, bool lacksCommunications) override; // 0x82497208, a 408-byte player
};

extern SystemClock* g_systemClock; // 0x82E19C24

SystemClock* SystemClock_GetInstance(); // 0x8224BBD0

// Millisecond times from SystemClock::GetMilliseconds; state is 0 unstarted, 1 running, 2 held.
struct PausableTimer // 0x823D5520
{
    uint64_t startTime = 0;    // 0x00
    uint64_t heldDuration = 0; // 0x08
    uint64_t holdTime = 0;     // 0x10, the time it was held at
    int32_t state = 0;         // 0x18
};

PausableTimer* Common_util_823D5520();           // 0x823D5520
void Common_util_823D5590(PausableTimer* timer); // 0x823D5590
uint64_t WorldHook4_util_823D5610(const PausableTimer* timer); // 0x823D5610, the time it has run
