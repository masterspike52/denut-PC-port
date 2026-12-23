#pragma once

#include <memory>

// Handles to the port's own objects (searches, enumerators, sessions), which the game closes with CloseHandle.
namespace xam
{
struct HandleObject
{
    virtual ~HandleObject() = default;
};

void* MakeHandle(std::unique_ptr<HandleObject> object);
// The object while the handle is open, else null; it isn't kept alive for the caller.
HandleObject* ObjectOfHandle(void* handle);
bool CloseObjectHandle(void* handle); // false when it isn't one of these

template <typename T>
T* FromHandle(void* handle) // null too when the object isn't a T
{
    return dynamic_cast<T*>(ObjectOfHandle(handle));
}
} // namespace xam
