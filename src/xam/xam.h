#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "xam/handles.h"

struct XOverlapped;

// What the other library parts need of the port's users, enumerators and system UI. All of it is safe on any thread.
namespace xam
{
constexpr uint32_t kLocalUsers = 4;
constexpr uint32_t kTitleId = 0x4D5307ED;
constexpr uint32_t kErrorInvalidHandle = 6;

// The local player, controller 0's, from user\profile.json: a name of up to 15 characters and an XUID of its own.
bool IsSignedIn(uint32_t user);
uint64_t UserXuid(uint32_t user);    // 0 when no one's signed in
std::string UserName(uint32_t user); // empty when no one's signed in
bool IsMuted(uint64_t xuid);

// Copies of what the game last gave XUserSetContext and XUserSetProperty, by id.
struct UserContext
{
    uint32_t id;
    uint32_t value;
};
struct UserProperty
{
    uint32_t id; // its top 4 bits are the value's type
    std::vector<uint8_t> value;
};
std::vector<UserContext> UserContexts(uint32_t user);
std::vector<UserProperty> UserProperties(uint32_t user);

// What XamEnumerate_thunk (XEnumerate) works on; its handle comes from MakeHandle. One that has to wait for something
// overrides Enumerate, ends the call itself and returns kErrorIoPending.
class Enumerator : public HandleObject
{
public:
    // Puts the next items in the buffer: kSuccess, or kErrorNoMoreFiles without any left.
    virtual uint32_t Next(void* buffer, uint32_t size, uint32_t* items) = 0;
    virtual uint32_t Enumerate(void* buffer, uint32_t size, uint32_t* items, XOverlapped* overlapped);
};

// Notifications (platform.h has the listeners). Only the latest one of each id waits in a listener.
constexpr uint32_t kNotifySystemUI = 9; // param: whether it's up
void PostNotification(uint32_t id, uint32_t param);

// The system UI comes and goes: false when some of it is up already, which a call then answers with kErrorAccessDenied.
bool BeginSystemUI();
void EndSystemUI();
// For a dialog that a PC hasn't got: the game sees the player open it and back out at once.
uint32_t PassSystemUI();
} // namespace xam
