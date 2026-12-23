#pragma once

#include <cstdint>
#include <functional>

struct XOverlapped;

// How the port's XAM and Live calls answer. One with an XOverlapped ends through FinishCall, or BeginCall and EndCall.
namespace xam
{
constexpr uint32_t kSuccess = 0;
constexpr uint32_t kErrorFileNotFound = 2;
constexpr uint32_t kErrorPathNotFound = 3;
constexpr uint32_t kErrorAccessDenied = 5;
constexpr uint32_t kErrorNoMoreFiles = 18;
constexpr uint32_t kErrorInvalidParameter = 87;
constexpr uint32_t kErrorInsufficientBuffer = 122;
constexpr uint32_t kErrorAlreadyExists = 183;
constexpr uint32_t kErrorIoIncomplete = 996;
constexpr uint32_t kErrorIoPending = 997;
constexpr uint32_t kErrorNotFound = 1168;
constexpr uint32_t kErrorCancelled = 1223;
constexpr uint32_t kErrorNoSuchUser = 1317;
constexpr uint32_t kErrorFunctionFailed = 1627;

constexpr uint32_t HResultOf(uint32_t error) // HRESULT_FROM_WIN32
{
    return error ? (error & 0xFFFF) | 0x80070000 : 0;
}

// For a call that's done already: returns the error itself without an overlapped, and with one ends it and returns
// kErrorIoPending as the Xbox does. result is what XGetOverlappedResult gives, such as the item count.
uint32_t FinishCall(XOverlapped* overlapped, uint32_t error, uint32_t result = 0);

// Marks a call as running, for one that ends later on any thread; its answer to the game is kErrorIoPending.
uint64_t BeginCall(XOverlapped* overlapped);
// Ends the call BeginCall gave the number for. False when the game cancelled it: the overlapped may be gone by then.
bool EndCall(uint64_t call, uint32_t error, uint32_t result = 0);
// The same, with fill first writing to the game's own buffers and returning the error: a cancel can't come between.
bool EndCall(uint64_t call, const std::function<uint32_t(uint32_t* result)>& fill);
bool IsCallPending(uint64_t call); // false once it's cancelled
} // namespace xam
