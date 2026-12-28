#include <chrono>
#include <cstdio>
#include <ratio>
#include <vector>

#include "game/content_albums.h"
#include "libraries/xam.h"
#include "libraries/xaudio.h"
#include "platform/platform.h"
#include "xam/content.h"
#include "xam/handles.h"

// XAPI's file, event, time and handle calls. Files are read and written at once, also when the game passes an
// overlapped: it's over when the call returns, which the game's polling takes as well as a pending one.
namespace
{
constexpr uint32_t kErrorNoMoreFiles = 18;
constexpr uint32_t kErrorHandleEof = 38;
constexpr uint32_t kErrorIoIncomplete = 996;
constexpr uint32_t kErrorFileNotFound = 2;
constexpr uint32_t kStatusPending = 259;
constexpr uint32_t kStatusUnsuccessful = 0xC0000001;
constexpr uintptr_t kInvalidHandle = ~uintptr_t{0};

struct FileSearch : xam::HandleObject
{
    std::vector<platform::FoundFile> files;
    size_t next = 0;
};

void FillFindData(const platform::FoundFile& file, XFindData* data)
{
    *data = {};
    data->attributes = file.attributes;
    data->creationTime = file.creationTime;
    data->lastAccessTime = file.lastAccessTime;
    data->lastWriteTime = file.lastWriteTime;
    data->sizeHigh = static_cast<uint32_t>(file.size >> 32);
    data->sizeLow = static_cast<uint32_t>(file.size);
    std::snprintf(data->fileName, sizeof(data->fileName), "%s", file.name.c_str());
}

void EndFileCall(XFileOverlapped* overlapped, bool succeeded, uint32_t bytes)
{
    overlapped->bytesTransferred = bytes;
    overlapped->status = succeeded ? 0 : kStatusUnsuccessful;
    if (overlapped->event)
        platform::SetEvent(static_cast<platform::Event*>(overlapped->event));
}

uint64_t OffsetOf(const XFileOverlapped* overlapped)
{
    return overlapped ? (uint64_t{overlapped->offsetHigh} << 32) | overlapped->offset : 0;
}

using FileTicks = std::chrono::duration<int64_t, std::ratio<1, 10'000'000>>;

constexpr std::chrono::sys_days kFileTimeStart{std::chrono::year{1601} / std::chrono::January / 1};

void FillSystemTime(uint64_t fileTime, XSystemTime* time)
{
    const FileTicks sinceStart{static_cast<int64_t>(fileTime)};
    const auto days = std::chrono::floor<std::chrono::days>(sinceStart);
    const std::chrono::sys_days date = kFileTimeStart + days;
    const std::chrono::year_month_day calendar{date};
    const std::chrono::hh_mm_ss clock{std::chrono::floor<std::chrono::milliseconds>(sinceStart - days)};
    time->year = static_cast<uint16_t>(static_cast<int>(calendar.year()));
    time->month = static_cast<uint16_t>(static_cast<unsigned>(calendar.month()));
    time->dayOfWeek = static_cast<uint16_t>(std::chrono::weekday{date}.c_encoding());
    time->day = static_cast<uint16_t>(static_cast<unsigned>(calendar.day()));
    time->hour = static_cast<uint16_t>(clock.hours().count());
    time->minute = static_cast<uint16_t>(clock.minutes().count());
    time->second = static_cast<uint16_t>(clock.seconds().count());
    time->milliseconds = static_cast<uint16_t>(clock.subseconds().count());
}
} // namespace

// 0x826F0250
uint32_t CloseHandle(void* handle)
{
    return xam::CloseObjectHandle(handle) || platform::CloseNativeHandle(handle) ? 1 : 0;
}

// 0x826F0298. The game never gives a name or attributes.
void* CreateEventW(void*, int32_t manualReset, int32_t initialState, const char16_t*)
{
    return manualReset ? platform::CreateManualResetEvent(initialState != 0)
                       : platform::CreateAutoResetEvent(initialState != 0);
}

// 0x826F1250
void* FindFirstFileA(const char* path, XFindData* data)
{
    auto search = std::make_unique<FileSearch>();
    search->files = platform::FindFiles(path);
    if (search->files.empty())
    {
        platform::SetLastError(kErrorFileNotFound);
        return reinterpret_cast<void*>(kInvalidHandle);
    }
    FillFindData(search->files[0], data);
    search->next = 1;
    return xam::MakeHandle(std::move(search));
}

// 0x826F17C8
int32_t FindNextFileA(void* find, XFindData* data)
{
    auto* const search = xam::FromHandle<FileSearch>(find);
    if (!search || search->next == search->files.size())
    {
        platform::SetLastError(kErrorNoMoreFiles);
        return 0;
    }
    FillFindData(search->files[search->next++], data);
    return 1;
}

// 0x826F12E0
void* CreateFileA(const char* path, uint32_t access, uint32_t shareMode, void*, uint32_t disposition, uint32_t flags,
                  void*)
{
    void* const file = platform::OpenHandle(path, access, shareMode, disposition, flags);
    return file ? file : reinterpret_cast<void*>(kInvalidHandle);
}

// 0x826F14D8
uint32_t SetFilePointer(void* file, int32_t distance, int32_t* distanceHigh, uint32_t method)
{
    return platform::SeekFile(file, distance, distanceHigh, method);
}

// 0x826F1980
uint32_t GetFileSize(void* file, uint32_t* sizeHigh)
{
    return platform::FileSize(file, sizeHigh);
}

// 0x826F1648. With an overlapped, reading at the end of the file fails, as on Windows.
int32_t ReadFile(void* file, void* buffer, uint32_t size, uint32_t* read, XFileOverlapped* overlapped)
{
    const uint64_t offset = OffsetOf(overlapped);
    uint32_t bytes = 0;
    bool succeeded = platform::ReadFileNow(file, buffer, size, overlapped ? &offset : nullptr, &bytes);
    if (succeeded && overlapped && size && !bytes)
    {
        platform::SetLastError(kErrorHandleEof);
        succeeded = false;
    }
    if (read)
        *read = bytes;
    if (overlapped)
        EndFileCall(overlapped, succeeded, bytes);
    return succeeded ? 1 : 0;
}

// 0x826F1DA8
int32_t WriteFile(void* file, const void* buffer, uint32_t size, uint32_t* written, XFileOverlapped* overlapped)
{
    const uint64_t offset = OffsetOf(overlapped);
    uint32_t bytes = 0;
    const bool succeeded = platform::WriteFileNow(file, buffer, size, overlapped ? &offset : nullptr, &bytes);
    if (!succeeded || bytes != size)
    {
        // Closing the save package then keeps the old one; the game still sees this write's own error.
        const uint32_t error = platform::LastError();
        xam::NoteContentWriteFailed();
        platform::SetLastError(error);
    }
    if (written)
        *written = bytes;
    if (overlapped)
        EndFileCall(overlapped, succeeded, bytes);
    return succeeded ? 1 : 0;
}

// 0x826F1C58
int32_t GetOverlappedResult(void*, XFileOverlapped* overlapped, uint32_t* transferred, int32_t wait)
{
    if (overlapped->status == kStatusPending)
    {
        if (!wait || !overlapped->event)
        {
            platform::SetLastError(kErrorIoIncomplete);
            return 0;
        }
        platform::WaitEvent(static_cast<platform::Event*>(overlapped->event));
    }
    *transferred = overlapped->bytesTransferred;
    return static_cast<int32_t>(overlapped->status) >= 0 ? 1 : 0;
}

// 0x82274F48. The audio system's reads: internalHigh is all ones until the bytes are there.
int32_t j_SetLastError_wrapper(void*, void* overlapped, uint32_t* transferred, int32_t)
{
    const uintptr_t bytes = static_cast<const XactOverlapped*>(overlapped)->internalHigh;
    if (bytes == ~uintptr_t{0})
    {
        *transferred = 0;
        platform::SetLastError(kErrorIoIncomplete);
        return 0;
    }
    *transferred = static_cast<uint32_t>(bytes);
    platform::SetLastError(0);
    return 1;
}

// 0x826F1A78
uint32_t j_GetLastError()
{
    return platform::LastError();
}

// 0x826F4210. The game only hands its own module on to ContentManager_Initialize.
void* GetModuleHandleA(const char*)
{
    static char s_module;
    return &s_module;
}

// 0x826F4250
void GetLocalTime(XSystemTime* time)
{
    FillSystemTime(platform::LocalTime(), time);
}

// 0x826F42E8. The day of the week isn't looked at.
bool SystemTimeToFileTime(const XSystemTime* time, uint64_t* fileTime)
{
    using namespace std::chrono;
    const year_month_day date{year{time->year}, month{time->month}, day{time->day}};
    if (time->year < 1601 || !date.ok() || time->hour > 23 || time->minute > 59 || time->second > 59 ||
        time->milliseconds > 999)
    {
        return false;
    }
    const FileTicks ticks = (sys_days{date} - kFileTimeStart) + hours{time->hour} + minutes{time->minute} +
                            seconds{time->second} + milliseconds{time->milliseconds};
    *fileTime = static_cast<uint64_t>(ticks.count());
    return true;
}

// 0x826F1AC0
bool FileTimeToSystemTime(const uint64_t* fileTime, XSystemTime* time)
{
    if (*fileTime >> 63)
        return false;
    FillSystemTime(*fileTime, time);
    return true;
}

// 0x826F4388. CompareFileTime.
int32_t Class8212503C_util_826F4388(const uint64_t* a, const uint64_t* b)
{
    return *a < *b ? -1 : *a > *b ? 1 : 0;
}
