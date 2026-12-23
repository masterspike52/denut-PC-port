#include <algorithm>
#include <string>
#include <utility>

#include "game/achievements.h"
#include "libraries/xam.h"
#include "platform/system_ui.h"
#include "xam/overlapped.h"
#include "xam/xam.h"

namespace
{
constexpr int32_t kStorageDevice = 1; // the one device of xam/content.cpp

std::u16string TextOr(const char16_t* text)
{
    return text ? std::u16string(text) : std::u16string();
}
} // namespace

// 0x826F0650. XShowKeyboardUI: the port's own text window; backing out of it ends the call as cancelled.
uint32_t j_XamShowKeyboardUI(int32_t, uint32_t, const char16_t* defaultText, const char16_t* title,
                             const char16_t* description, char16_t* result, int32_t length, XOverlapped* overlapped)
{
    if (!result || length < 2 || !overlapped)
        return xam::kErrorInvalidParameter;
    platform::TextEntry entry;
    entry.title = TextOr(title);
    entry.description = TextOr(description);
    entry.text = TextOr(defaultText);
    entry.capacity = static_cast<uint32_t>(length) - 1;
    if (!xam::BeginSystemUI())
        return xam::kErrorAccessDenied;
    const uint64_t call = xam::BeginCall(overlapped);
    platform::ShowTextEntry(std::move(entry), [call, result, length](bool accepted, const std::u16string& text) {
        xam::EndSystemUI();
        xam::EndCall(call, [&](uint32_t*) {
            if (!accepted)
                return xam::kErrorCancelled;
            const size_t count = std::min(text.size(), static_cast<size_t>(length) - 1);
            std::copy_n(text.data(), count, result);
            result[count] = 0;
            return xam::kSuccess;
        });
    });
    return xam::kErrorIoPending;
}

// 0x826F0680. XShowDeviceSelectorUI: with a single device the Xbox chooses it without asking, too.
uint32_t j_XamShowDeviceSelectorUI(int32_t, int32_t, uint32_t, uint64_t, void* deviceId, XOverlapped* overlapped)
{
    if (!deviceId || !overlapped)
        return xam::kErrorInvalidParameter;
    *static_cast<int32_t*>(deviceId) = kStorageDevice;
    return xam::FinishCall(overlapped, xam::kSuccess);
}

// 0x826F0648. Controller 0's player is always signed in and no one else can be.
uint32_t XamShowSigninUI(uint32_t, uint32_t)
{
    return xam::PassSystemUI();
}

// 0x826F0658. XShowGamerCardUI: gamer cards are Xbox Live's.
uint32_t XamShowGamerCardUIForXUID_thunk(uint32_t, uint64_t)
{
    return xam::PassSystemUI();
}

// 0x826F0668. XShowPlayerReviewUI: so are reviews.
uint32_t j_XamShowPlayerReviewUI(uint32_t, uint64_t)
{
    return xam::PassSystemUI();
}

// 0x826F0670. XShowMarketplaceUI: there's nothing to buy, and the game goes on once the UI is gone.
uint32_t XamShowMarketplaceUI_thunk(int32_t, int32_t, uint64_t, int32_t)
{
    return xam::PassSystemUI();
}

// 0x826F06A8. Message 0x21012 to app 0xFE sets whether the sign-in UI offers a guest, which a PC hasn't got.
void XMsgInProcessCall_wrapper(int32_t)
{
}

// 0x82C0B648. The Xbox's own music player stops for the game's movies; a PC has none.
void XMPOverrideBackgroundMusic()
{
}

// 0x82C0B720
void XMPRestoreBackgroundMusic()
{
}
