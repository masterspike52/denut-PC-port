#include "platform/platform.h"

#include <windows.h>
#include <mmsystem.h>

#include <float.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "platform/paths.h"

namespace platform
{
namespace
{
struct ThreadStart
{
    ThreadEntry entry;
    void* param;
};

DWORD WINAPI ThreadTrampoline(LPVOID raw)
{
    ThreadStart start = *static_cast<ThreadStart*>(raw);
    delete static_cast<ThreadStart*>(raw);
    return start.entry(start.param);
}
}

uint32_t CurrentThreadId()
{
    return ::GetCurrentThreadId();
}

void* DuplicateCurrentThread()
{
    HANDLE handle = nullptr;
    ::DuplicateHandle(::GetCurrentProcess(), ::GetCurrentThread(), ::GetCurrentProcess(), &handle, 0, FALSE,
                      DUPLICATE_SAME_ACCESS);
    return handle;
}

void* CreateGameThread(ThreadEntry entry, void* param, uint32_t* outThreadId)
{
    auto* start = new ThreadStart{entry, param};
    DWORD threadId = 0;
    HANDLE thread = ::CreateThread(nullptr, 0, ThreadTrampoline, start, CREATE_SUSPENDED, &threadId);
    if (thread)
        ::SetThreadPriority(thread, kGamePriority);
    else
        delete start;
    if (outThreadId)
        *outThreadId = threadId;
    return thread;
}

void SetThreadProcessor(void* thread, uint32_t processor)
{
    ::SetThreadIdealProcessor(static_cast<HANDLE>(thread), processor);
}

void SetThreadPriority(void* thread, int32_t priority)
{
    ::SetThreadPriority(static_cast<HANDLE>(thread), priority);
}

void SetCurrentThreadPriority(int32_t priority)
{
    ::SetThreadPriority(::GetCurrentThread(), priority);
}

int32_t CurrentThreadPriority()
{
    return ::GetThreadPriority(::GetCurrentThread());
}

void ResumeGameThread(void* thread)
{
    ::ResumeThread(static_cast<HANDLE>(thread));
}

void WaitGameThread(void* thread)
{
    ::WaitForSingleObject(static_cast<HANDLE>(thread), INFINITE);
}

void CloseGameThread(void* thread)
{
    ::CloseHandle(static_cast<HANDLE>(thread));
}

void YieldThread()
{
    ::SwitchToThread();
}

void SleepThread(uint32_t milliseconds)
{
    ::Sleep(milliseconds);
}

void EnableScreenSaver(bool enable)
{
    ::SetThreadExecutionState(enable ? ES_CONTINUOUS : ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED);
}

void StartClock()
{
    ::timeBeginPeriod(1);
}

uint32_t TickCount()
{
    return ::timeGetTime();
}

int64_t QueryCounter()
{
    LARGE_INTEGER value;
    ::QueryPerformanceCounter(&value);
    return value.QuadPart;
}

int64_t QueryFrequency()
{
    LARGE_INTEGER value;
    ::QueryPerformanceFrequency(&value);
    return value.QuadPart;
}

uint64_t SystemTime()
{
    FILETIME time;
    ::GetSystemTimeAsFileTime(&time);
    return (static_cast<uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

void FlushDenormals()
{
    unsigned int control;
    _controlfp_s(&control, _DN_FLUSH, _MCW_DN);
}

Event* CreateAutoResetEvent(bool signaled)
{
    return reinterpret_cast<Event*>(::CreateEventW(nullptr, FALSE, signaled ? TRUE : FALSE, nullptr));
}

Event* CreateManualResetEvent(bool signaled)
{
    return reinterpret_cast<Event*>(::CreateEventW(nullptr, TRUE, signaled ? TRUE : FALSE, nullptr));
}

void DestroyEvent(Event* event)
{
    ::CloseHandle(reinterpret_cast<HANDLE>(event));
}

void SetEvent(Event* event)
{
    ::SetEvent(reinterpret_cast<HANDLE>(event));
}

void ResetEvent(Event* event)
{
    ::ResetEvent(reinterpret_cast<HANDLE>(event));
}

void WaitEvent(Event* event)
{
    ::WaitForSingleObject(reinterpret_cast<HANDLE>(event), INFINITE);
}

bool TryWaitEvent(Event* event)
{
    return ::WaitForSingleObject(reinterpret_cast<HANDLE>(event), 0) == WAIT_OBJECT_0;
}

bool WaitEventFor(Event* event, uint32_t milliseconds)
{
    return ::WaitForSingleObject(reinterpret_cast<HANDLE>(event), milliseconds) == WAIT_OBJECT_0;
}

WaitTimer* CreateWaitTimer()
{
    HANDLE timer = ::CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!timer)
        timer = ::CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    return reinterpret_cast<WaitTimer*>(timer);
}

void DestroyWaitTimer(WaitTimer* timer)
{
    ::CloseHandle(reinterpret_cast<HANDLE>(timer));
}

void WaitEventOrTimer(Event* event, WaitTimer* timer, int64_t time)
{
    constexpr int64_t kTimerUnits = 10'000'000; // a second of them
    const HANDLE handles[] = {reinterpret_cast<HANDLE>(event), reinterpret_cast<HANDLE>(timer)};
    LARGE_INTEGER due{};
    due.QuadPart = -std::max<int64_t>(time * kTimerUnits / QueryFrequency(), 1); // negative for a time from now
    const bool isTimed = time > 0 && ::SetWaitableTimer(handles[1], &due, 0, nullptr, nullptr, FALSE);
    ::WaitForMultipleObjects(isTimed ? 2 : 1, handles, FALSE, INFINITE);
}

uint64_t FreeMemory()
{
    MEMORYSTATUSEX status = {sizeof(status)};
    return GlobalMemoryStatusEx(&status) ? status.ullAvailPhys : 0;
}

void EmptyPages(void* start, size_t size)
{
    constexpr uintptr_t kPage = 4096;
    const uintptr_t first = (reinterpret_cast<uintptr_t>(start) + kPage - 1) & ~(kPage - 1);
    const uintptr_t end = (reinterpret_cast<uintptr_t>(start) + size) & ~(kPage - 1);
    if (first >= end)
        return;
    // DiscardVirtualMemory does the same, but takes a hundred times as long once Direct3D 12 is there.
    void* const pages = reinterpret_cast<void*>(first);
    ::VirtualAlloc(pages, end - first, MEM_RESET, PAGE_READWRITE);
    ::VirtualUnlock(pages, end - first); // which puts pages that aren't locked out of memory
}

std::string GameFolder()
{
    char path[MAX_PATH];
    const DWORD length = GetModuleFileNameA(nullptr, path, MAX_PATH);
    std::string directory(path, length);
    const size_t slash = directory.find_last_of("\\/");
    if (slash != std::string::npos)
        directory.resize(slash);
    return directory;
}

std::string NativePath(std::string path)
{
    return path;
}

bool DirectoryExists(const char* path)
{
    const DWORD attributes = GetFileAttributesA(HostPath(path).c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}

uint32_t FileStatus(const char* path)
{
    const DWORD attributes = GetFileAttributesA(HostPath(path).c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
        return ::GetLastError();
    return (attributes & FILE_ATTRIBUTE_DIRECTORY) ? ERROR_DIRECTORY : ERROR_SUCCESS;
}

namespace
{
static_assert(sizeof(OVERLAPPED) == sizeof(FileOp));

OVERLAPPED* AsOverlapped(FileOp* op)
{
    return reinterpret_cast<OVERLAPPED*>(op->storage);
}
} // namespace

uint32_t LastError()
{
    return ::GetLastError();
}

void SetLastError(uint32_t error)
{
    ::SetLastError(error);
}

// The Xbox build also asks for FILE_FLAG_NO_BUFFERING; PC sector sizes vary, so it's left off.
void* FileOpen(const char* path, FileMode mode)
{
    const std::string hostPath = HostPath(path);
    HANDLE file;
    if (mode == FileMode::Read)
        file = CreateFileA(hostPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OVERLAPPED, nullptr);
    else
        file = CreateFileA(hostPath.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, CREATE_ALWAYS, FILE_FLAG_OVERLAPPED, nullptr);
    return file == INVALID_HANDLE_VALUE ? nullptr : file;
}

bool FileClose(void* file)
{
    return CloseHandle(file) != FALSE;
}

uint32_t FileSize(void* file)
{
    return GetFileSize(file, nullptr);
}

bool FileSetPointer(void* file, uint32_t offset)
{
    return SetFilePointer(file, static_cast<LONG>(offset), nullptr, FILE_BEGIN) != INVALID_SET_FILE_POINTER;
}

bool FileSetEnd(void* file)
{
    return SetEndOfFile(file) != FALSE;
}

bool FileDelete(const char* path)
{
    return DeleteFileA(HostPath(path).c_str()) != FALSE;
}

void FileOpBegin(FileOp* op, uint32_t offset)
{
    OVERLAPPED* overlapped = AsOverlapped(op);
    *overlapped = {};
    overlapped->Offset = offset;
    overlapped->hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
}

bool FileOpIsDone(FileOp* op)
{
    return WaitForSingleObject(AsOverlapped(op)->hEvent, 0) != WAIT_TIMEOUT;
}

bool FileOpHasEvent(const FileOp* op)
{
    return reinterpret_cast<const OVERLAPPED*>(op->storage)->hEvent != nullptr;
}

void FileOpEnd(FileOp* op)
{
    HANDLE event = AsOverlapped(op)->hEvent;
    WaitForSingleObject(event, INFINITE);
    CloseHandle(event);
}

bool FileRead(void* file, void* buffer, uint32_t size, uint32_t* bytesRead, FileOp* op)
{
    DWORD read = 0;
    const BOOL ok = ReadFile(file, buffer, size, &read, AsOverlapped(op));
    *bytesRead = read;
    return ok != FALSE;
}

bool FileWrite(void* file, const void* buffer, uint32_t size, uint32_t* bytesWritten, FileOp* op)
{
    DWORD written = 0;
    const BOOL ok = WriteFile(file, buffer, size, &written, AsOverlapped(op));
    *bytesWritten = written;
    return ok != FALSE;
}

bool FileOpResult(void* file, FileOp* op)
{
    DWORD transferred = 0;
    return GetOverlappedResult(file, AsOverlapped(op), &transferred, FALSE) != FALSE;
}

namespace
{
// ReadFileEx leaves hEvent to its caller, so it carries the callback.
void CALLBACK AlertableReadDone(DWORD error, DWORD bytesRead, LPOVERLAPPED overlapped)
{
    const auto done = reinterpret_cast<FileReadDone>(overlapped->hEvent);
    done(error, bytesRead, reinterpret_cast<FileOp*>(overlapped));
}
} // namespace

bool FileReadAlertable(void* file, void* buffer, uint32_t size, uint32_t offset, FileOp* op, FileReadDone done)
{
    OVERLAPPED* overlapped = AsOverlapped(op);
    *overlapped = {};
    overlapped->Offset = offset;
    overlapped->hEvent = reinterpret_cast<HANDLE>(done);
    return ReadFileEx(file, buffer, size, overlapped, AlertableReadDone) != FALSE;
}

void SleepAlertable(uint32_t milliseconds)
{
    ::SleepEx(milliseconds, TRUE);
}

// Left synchronous and buffered whatever the flags say, so that ReadFileNow and WriteFileNow end before they return.
void* OpenHandle(const char* path, uint32_t access, uint32_t shareMode, uint32_t disposition, uint32_t flags)
{
    const DWORD kept = flags & ~static_cast<DWORD>(FILE_FLAG_OVERLAPPED | FILE_FLAG_NO_BUFFERING);
    // The game adds GENERIC_ALL to its reads and writes. Windows then denies files the user may change but not own.
    if (access & (GENERIC_READ | GENERIC_WRITE))
        access &= ~static_cast<uint32_t>(GENERIC_ALL);
    HANDLE file = ::CreateFileA(HostPath(path).c_str(), access, shareMode, nullptr, disposition, kept, nullptr);
    return file == INVALID_HANDLE_VALUE ? nullptr : file;
}

bool CloseNativeHandle(void* handle)
{
    return ::CloseHandle(handle) != FALSE;
}

uint32_t SeekFile(void* file, int32_t distance, int32_t* distanceHigh, uint32_t method)
{
    LONG high = distanceHigh ? *distanceHigh : 0;
    const DWORD low = ::SetFilePointer(file, distance, distanceHigh ? &high : nullptr, method);
    if (distanceHigh)
        *distanceHigh = high;
    return low;
}

uint32_t FileSize(void* file, uint32_t* sizeHigh)
{
    DWORD high = 0;
    const DWORD low = ::GetFileSize(file, &high);
    if (sizeHigh)
        *sizeHigh = high;
    return low;
}

namespace
{
OVERLAPPED AtOffset(const uint64_t* offset)
{
    OVERLAPPED at = {};
    if (offset)
    {
        at.Offset = static_cast<DWORD>(*offset);
        at.OffsetHigh = static_cast<DWORD>(*offset >> 32);
    }
    return at;
}

uint64_t TicksOf(const FILETIME& time)
{
    return (uint64_t{time.dwHighDateTime} << 32) | time.dwLowDateTime;
}
} // namespace

bool ReadFileNow(void* file, void* buffer, uint32_t size, const uint64_t* offset, uint32_t* bytesRead)
{
    OVERLAPPED at = AtOffset(offset);
    DWORD read = 0;
    const BOOL ok = ::ReadFile(file, buffer, size, &read, offset ? &at : nullptr);
    *bytesRead = read;
    return ok != FALSE;
}

bool WriteFileNow(void* file, const void* buffer, uint32_t size, const uint64_t* offset, uint32_t* bytesWritten)
{
    OVERLAPPED at = AtOffset(offset);
    DWORD written = 0;
    const BOOL ok = ::WriteFile(file, buffer, size, &written, offset ? &at : nullptr);
    *bytesWritten = written;
    return ok != FALSE;
}

// The Xbox doesn't list "." and "..".
std::vector<FoundFile> FindFiles(const char* pattern)
{
    std::vector<FoundFile> files;
    WIN32_FIND_DATAA data;
    HANDLE search = ::FindFirstFileA(HostPath(pattern).c_str(), &data);
    if (search == INVALID_HANDLE_VALUE)
        return files;
    do
    {
        if (std::strcmp(data.cFileName, ".") == 0 || std::strcmp(data.cFileName, "..") == 0)
            continue;
        files.push_back({data.cFileName, data.dwFileAttributes, TicksOf(data.ftCreationTime),
                         TicksOf(data.ftLastAccessTime), TicksOf(data.ftLastWriteTime),
                         (uint64_t{data.nFileSizeHigh} << 32) | data.nFileSizeLow});
    } while (::FindNextFileA(search, &data));
    ::FindClose(search);
    return files;
}

uint64_t LocalTime()
{
    SYSTEMTIME local;
    ::GetLocalTime(&local);
    FILETIME time = {};
    ::SystemTimeToFileTime(&local, &time);
    return TicksOf(time);
}
}
