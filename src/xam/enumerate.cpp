#include "game/achievements.h"
#include "xam/handles.h"
#include "xam/overlapped.h"
#include "xam/xam.h"

namespace xam
{
uint32_t Enumerator::Enumerate(void* buffer, uint32_t size, uint32_t* items, XOverlapped* overlapped)
{
    uint32_t count = 0;
    const uint32_t error = Next(buffer, size, &count);
    if (items)
        *items = count;
    return FinishCall(overlapped, error, count);
}
} // namespace xam

// 0x826F0720. XEnumerate.
uint32_t XamEnumerate_thunk(void* handle, void* buffer, uint32_t size, uint32_t* itemsReturned,
                            XOverlapped* overlapped)
{
    if (itemsReturned)
        *itemsReturned = 0;
    auto* const enumerator = xam::FromHandle<xam::Enumerator>(handle);
    if (!enumerator)
        return xam::kErrorInvalidHandle;
    return enumerator->Enumerate(buffer, size, itemsReturned, overlapped);
}
