#pragma once

// What the game takes as a Win32 handle, all of which CloseNativeHandle can close.
namespace platform
{
struct NativeHandle
{
    NativeHandle() = default;
    NativeHandle(const NativeHandle&) = delete;
    NativeHandle& operator=(const NativeHandle&) = delete;
    virtual ~NativeHandle() = default;
    virtual void Close() { delete this; }
};

inline void* AsHandle(NativeHandle* object)
{
    return object;
}

template <typename Object>
Object* FromHandle(void* handle)
{
    return static_cast<Object*>(static_cast<NativeHandle*>(handle));
}
} // namespace platform
