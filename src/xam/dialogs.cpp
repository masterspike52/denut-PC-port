#include <algorithm>
#include <optional>
#include <string>
#include <utility>

#include "game/achievements.h"
#include "game/profiles.h"
#include "guide.h"
#include "guide/host.h"
#include "keyboard.h"
#include "libraries/xam.h"
#include "xam/overlapped.h"
#include "xam/text.h"
#include "xam/xam.h"

namespace
{
constexpr int32_t kStorageDevice = 1; // the one device of xam/content.cpp

std::string TextOf(const char16_t* text)
{
    return text ? xam::ToUtf8(text) : std::string();
}
} // namespace

// 0x826F0650. XShowKeyboardUI: the guide's keyboard; backing out of it ends the call as cancelled.
uint32_t j_XamShowKeyboardUI(int32_t, uint32_t, const char16_t* defaultText, const char16_t* title,
                             const char16_t* description, char16_t* result, int32_t length, XOverlapped* overlapped)
{
    if (!result || length < 2 || !overlapped)
        return xam::kErrorInvalidParameter;
    if (!xam::BeginSystemUI())
        return xam::kErrorAccessDenied;
    const uint64_t call = xam::BeginCall(overlapped);
    rexglue_guide::KeyboardRequest request;
    request.title = TextOf(title);
    request.description = TextOf(description);
    request.text = TextOf(defaultText);
    request.max_length = static_cast<size_t>(length) - 1;
    request.done = [call, result, length](const std::optional<std::string>& accepted) {
        xam::EndSystemUI();
        xam::EndCall(call, [&](uint32_t*) {
            if (!accepted)
                return xam::kErrorCancelled;
            xam::CopyWide(xam::ToUtf16(*accepted), result, static_cast<size_t>(length));
            return xam::kSuccess;
        });
    };
    rexglue_guide::ShowTitleKeyboard(std::move(request));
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

// 0x826F0648. Controller 0's player is always signed in here, so it's for the online account.
uint32_t XamShowSigninUI(uint32_t, uint32_t)
{
    if (!xam::BeginSystemUI())
        return xam::kErrorAccessDenied;
    rexglue_guide::ShowSignIn(xam::EndSystemUI);
    return xam::kSuccess;
}

// 0x826F0658. XShowGamerCardUI
uint32_t XamShowGamerCardUIForXUID_thunk(uint32_t, uint64_t xuid)
{
    if (!xam::BeginSystemUI())
        return xam::kErrorAccessDenied;
    const auto isIt = [xuid](const auto& entry) { return entry.second->xuid == xuid; };
    const auto found = std::find_if(g_allProfiles.begin(), g_allProfiles.end(), isIt);
    guide::ShowGamercard(xuid, found == g_allProfiles.end() ? std::string() : found->second->userName,
                         xam::EndSystemUI);
    return xam::kSuccess;
}

// 0x826F0668. XShowPlayerReviewUI: reviews were Xbox Live's.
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
