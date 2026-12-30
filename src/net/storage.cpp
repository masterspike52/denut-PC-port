#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <utility>

#include "game/online_services.h"
#include "libraries/xnet.h"
#include "net/live_calls.h"
#include "online/client.h"
#include "online/files.h"
#include "online/service.h"
#include "xam/text.h"
#include "xam/xam.h"

// Live's storage: the files of the online service (src/online/files.h).
using net::Finish;
using net::kErrorNotLoggedOn;

namespace
{
constexpr size_t kLongestPath = 0x200;

// XSTORAGE_DOWNLOAD_TO_MEMORY_RESULTS
#pragma pack(push, 1)
struct DownloadResults
{
    uint32_t size;
    uint64_t owner;
    uint64_t created; // in units of 100 ns since 1601
};
#pragma pack(pop)
static_assert(sizeof(DownloadResults) == 20);

uint64_t FileTimeOf(int64_t seconds) // since 1970
{
    constexpr uint64_t kUnitsPerSecond = 10'000'000;
    constexpr uint64_t kSecondsTo1970 = 11'644'473'600;
    return (static_cast<uint64_t>(seconds) + kSecondsTo1970) * kUnitsPerSecond;
}

// The Xbox's bytes of what says where the file is, which is a number when it's four bytes long.
std::string InfoText(const void* info, uint32_t size)
{
    if (!info || !size)
        return {};
    if (size != sizeof(uint32_t))
        return online::HexOf(info, size);
    uint32_t number;
    std::memcpy(&number, info, sizeof(number));
    char text[16];
    std::snprintf(text, sizeof(text), "%08X", number);
    return text;
}

uint32_t BuildPath(uint64_t owner, uint32_t facility, const void* info, uint32_t infoSize, const char16_t* name,
                   char16_t* path, uint32_t* length)
{
    if (!path || !length)
        return xam::kErrorInvalidParameter;
    const std::string item = name ? xam::ToUtf8(name) : std::string();
    const std::u16string built = xam::ToUtf16(online::FilePath(facility, owner, InfoText(info, infoSize), item));
    const uint32_t room = std::exchange(*length, static_cast<uint32_t>(built.size() + 1));
    if (built.size() + 1 > room)
        return Finish(nullptr, xam::kErrorInsufficientBuffer);
    xam::CopyWide(built, path, room);
    return xam::kSuccess;
}

std::string PathOf(const char16_t* path)
{
    return xam::ToUtf8(xam::FromWide(path, kLongestPath));
}

// The paths go right behind the entries.
uint32_t FillList(const online::FileList& list, uint32_t size, XStorageEnumerateResults* results)
{
    auto* const files = reinterpret_cast<XStorageFileInfo*>(results + 1);
    auto* const start = reinterpret_cast<uint8_t*>(results);
    size_t next = sizeof(*results) + list.files.size() * sizeof(XStorageFileInfo);
    next = (next + 1) & ~size_t(1);
    *results = {list.total, 0, files};
    for (const online::ListedFile& file : list.files)
    {
        const std::u16string path = xam::ToUtf16(file.path);
        const size_t bytes = (path.size() + 1) * sizeof(char16_t);
        if (next + bytes > size)
            return xam::kErrorInsufficientBuffer;
        auto* const text = reinterpret_cast<char16_t*>(start + next);
        xam::CopyWide(path, text, path.size() + 1);
        next += bytes;
        XStorageFileInfo info{};
        info.installedSize = file.size;
        info.path = text;
        std::memcpy(&files[results->returnedCount++], &info, sizeof(info));
    }
    return xam::kSuccess;
}
} // namespace

// 0x82A04490. XStorageDownloadToMemory
uint32_t ReplaySaving_util_82A04490(uint32_t, const char16_t* path, uint32_t bufferSize, void* buffer,
                                    uint32_t resultsSize, void* results, XOverlapped* overlapped)
{
    if (!path || !buffer || !overlapped)
        return xam::kErrorInvalidParameter;
    if (!online::IsOnline())
        return Finish(overlapped, kErrorNotLoggedOn);
    online::Download(PathOf(path), [=, call = xam::BeginCall(overlapped)](const std::optional<online::File>& file) {
        xam::EndCall(call, [&](uint32_t* size) {
            if (!file)
                return xam::kErrorFunctionFailed;
            if (file->bytes.size() > bufferSize)
                return xam::kErrorInsufficientBuffer;
            std::memcpy(buffer, file->bytes.data(), file->bytes.size());
            *size = static_cast<uint32_t>(file->bytes.size());
            const DownloadResults about = {*size, file->owner, FileTimeOf(file->created)};
            if (results && resultsSize >= sizeof(about))
                std::memcpy(results, &about, sizeof(about));
            return xam::kSuccess;
        });
    });
    return xam::kErrorIoPending;
}

// 0x82A04770. XStorageEnumerate
uint32_t UsesStr_V_3i_OSInfo_helper_82A04770(uint32_t, const char16_t* path, uint32_t first, uint32_t most,
                                             uint32_t resultsSize, void* results, XOverlapped* overlapped)
{
    if (!path || !results || resultsSize < sizeof(XStorageEnumerateResults) || !overlapped)
        return xam::kErrorInvalidParameter;
    if (!online::IsOnline())
        return Finish(overlapped, kErrorNotLoggedOn);
    online::ListFiles(PathOf(path), first, most,
                      [=, call = xam::BeginCall(overlapped)](const std::optional<online::FileList>& list) {
        xam::EndCall(call, [&](uint32_t*) {
            return list ? FillList(*list, resultsSize, static_cast<XStorageEnumerateResults*>(results))
                        : xam::kErrorFunctionFailed;
        });
    });
    return xam::kErrorIoPending;
}

// 0x82A049F8. XStorageUploadFromMemory
uint32_t UsesStr_leaderboard_upload_replay_helper_82A049F8(uint32_t, const char16_t* path, uint32_t size,
                                                           const void* buffer, XOverlapped* overlapped)
{
    if (!path || !buffer || !overlapped)
        return xam::kErrorInvalidParameter;
    if (!online::IsOnline())
        return Finish(overlapped, kErrorNotLoggedOn);
    online::Upload(PathOf(path), std::string(static_cast<const char*>(buffer), size),
                   [call = xam::BeginCall(overlapped)](const std::string& problem) {
        xam::EndCall(call, problem.empty() ? xam::kSuccess : xam::kErrorFunctionFailed);
    });
    return xam::kErrorIoPending;
}

// 0x82A057D0. XStorageBuildServerPath
uint32_t Group82A057D0(uint32_t user, uint32_t facility, const void* info, uint32_t infoSize, const char16_t* name,
                       char16_t* path, uint32_t* length)
{
    if (!online::IsOnline() || !net::IsOnLive(static_cast<int32_t>(user)))
        return Finish(nullptr, kErrorNotLoggedOn);
    return BuildPath(xam::UserXuid(user), facility, info, infoSize, name, path, length);
}

// 0x82A05868. XStorageBuildServerPathByXuid
uint32_t ReplaySaving_util_helper_82A05868(uint64_t xuid, uint32_t facility, const void* info, uint32_t infoSize,
                                           const char16_t* name, char16_t* path, uint32_t* length)
{
    if (!online::IsOnline())
        return Finish(nullptr, kErrorNotLoggedOn);
    return BuildPath(xuid, facility, info, infoSize, name, path, length);
}

// 0x82A057C8. A storage call's progress in percent, which only its end tells of here.
uint32_t Group826C60D8_82A057C8(XOverlapped*, uint32_t* percent, void*, void*)
{
    if (percent)
        *percent = 0;
    return xam::kSuccess;
}
