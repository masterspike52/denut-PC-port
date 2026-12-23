#pragma once

#include <cstdint>

#include "platform/platform.h"
#include "xam/overlapped.h"

// What the calls into the Xbox's Live library have in common.
namespace net
{
// Ends a call that's done. Without an overlapped a failure returns kErrorFunctionFailed, with the HRESULT as the last
// error.
inline uint32_t Finish(XOverlapped* overlapped, uint32_t error, uint32_t result = 0)
{
    if (overlapped || !error)
        return xam::FinishCall(overlapped, error, result);
    platform::SetLastError(xam::HResultOf(error));
    return xam::kErrorFunctionFailed;
}

constexpr uint32_t kErrorNotLoggedOn = 1245; // ERROR_NOT_LOGGED_ON

// Whether the user is signed in to Live, which what's beyond system link needs.
inline bool IsOnLive(int32_t user)
{
    platform::SigninInfo info;
    return user >= 0 && user < 4 && !platform::GetSigninInfo(static_cast<uint32_t>(user), 0, &info) && info.state == 2;
}
} // namespace net
