#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Native replacements for the Xbox 360 system calls that game code makes.
namespace platform
{
using ThreadEntry = uint32_t (*)(void* param);

// The game's own threads go ahead of those that a graphics driver compiles shaders on, which can take every processor.
constexpr int32_t kGamePriority = 1;

uint32_t CurrentThreadId();
void* DuplicateCurrentThread();
// Starts suspended, like the game's CreateThread(..., CREATE_SUSPENDED, ...) calls, and with kGamePriority.
void* CreateGameThread(ThreadEntry entry, void* param, uint32_t* outThreadId);
void SetThreadProcessor(void* thread, uint32_t processor);
void SetThreadPriority(void* thread, int32_t priority); // Win32 priority values
void SetCurrentThreadPriority(int32_t priority);
int32_t CurrentThreadPriority();
void ResumeGameThread(void* thread);
void WaitGameThread(void* thread); // until it exits
void CloseGameThread(void* thread);
void YieldThread();
void SleepThread(uint32_t milliseconds);

void StartClock();    // sleeps and TickCount are a millisecond apart from then on, as on the Xbox, instead of 16
uint32_t TickCount(); // GetTickCount, in milliseconds
int64_t QueryCounter();
int64_t QueryFrequency();
uint64_t SystemTime(); // KeQuerySystemTime: 100 ns units since 1601, UTC

// _controlfp(_DN_FLUSH, _MCW_DN) for the calling thread; the Xbox also set 24-bit precision, which x64 lacks.
void FlushDenormals();

// XInputGetState succeeding for this controller index (0-3).
bool PadConnected(uint32_t index);
// Each of the two controllers has the other's index from then on, in everything here.
void SwapPads(uint32_t index, uint32_t other);

// XINPUT_STATE.
struct PadInput
{
    uint32_t packetNumber;
    uint16_t buttons;
    uint8_t leftTrigger;
    uint8_t rightTrigger;
    int16_t thumbLX;
    int16_t thumbLY;
    int16_t thumbRX;
    int16_t thumbRY;
};
constexpr uint32_t kPadNotConnected = 1167; // ERROR_DEVICE_NOT_CONNECTED
// XInputGetState: 0 on success, else the error.
uint32_t GetPadInput(uint32_t index, PadInput* input);
// XInputSetState with the low- and high-frequency motor speeds: 0 on success, else the error.
uint32_t SetPadVibration(uint32_t index, uint16_t left, uint16_t right);

// XINPUT_KEYSTROKE, 8 bytes.
struct Keystroke
{
    uint16_t virtualKey;
    char16_t unicode;
    uint16_t flags; // 1 key down, 2 key up, 4 repeat
    uint8_t userIndex;
    uint8_t hidCode;
};
constexpr uint32_t kAnyUser = 255; // XUSER_INDEX_ANY
// XInputGetKeystroke: 0 when a keystroke was read, else the error.
uint32_t GetKeystroke(uint32_t index, uint32_t flags, Keystroke* keystroke);

// While held, pads and keystrokes read to the game as untouched, and after that until every button is let go.
void HoldInput(bool hold);

struct Event;
Event* CreateAutoResetEvent(bool signaled = false);
Event* CreateManualResetEvent(bool signaled = false);
void DestroyEvent(Event* event);
void SetEvent(Event* event);
void ResetEvent(Event* event);
void WaitEvent(Event* event);
bool TryWaitEvent(Event* event); // true if it was signalled; an auto-reset event is consumed
bool WaitEventFor(Event* event, uint32_t milliseconds); // false on timeout

// For waits that end at a time to well under a millisecond. Each is one thread's at a time.
struct WaitTimer;
WaitTimer* CreateWaitTimer(); // null when there's none
void DestroyWaitTimer(WaitTimer* timer);
// Until the event is signalled or so much time has gone by, as QueryCounter counts it. Without any it's just the event.
void WaitEventOrTimer(Event* event, WaitTimer* timer, int64_t time);

// Growable heap; blocks are 16-byte aligned and HeapSize works on any heap's block.
// Heap and physical blocks all lie in the low range (low_address.h), since Caff data stores pointers in 32 bits.
struct Heap;
Heap* CreateHeap(size_t initialSize);
void* HeapAlloc(Heap* heap, size_t size);
void* HeapRealloc(Heap* heap, void* block, size_t size);
bool HeapFree(Heap* heap, void* block);
size_t HeapSize(Heap* heap, const void* block);

// XPhysicalAlloc/XPhysicalFree: the PC has no separate physical memory, so these are aligned low-heap blocks.
void* PhysicalAlloc(size_t size, size_t alignment, uint32_t protect);
void PhysicalFree(void* block);
size_t PhysicalSize(const void* block); // XPhysicalSize
uint64_t FreeMemory(); // bytes of the PC's memory that no program uses, those of the file cache included
// The whole pages of a range lose what they have, and take up no memory until something is written there again.
void EmptyPages(void* start, size_t size);

// XGetLanguage/XGetLocale/XGetGameRegion, numbered like the Xbox values.
uint32_t GetLanguage();
uint32_t GetLocale();
uint32_t GetGameRegion();

// XEnableScreenSaver; disabling it keeps the PC's display and system awake.
void EnableScreenSaver(bool enable);

// XVIDEO_MODE, the fields the game reads.
struct VideoMode
{
    uint32_t width;
    uint32_t height;
    bool interlaced;
    bool wideScreen;
    bool hiDef;
};
// XGetVideoMode; reports a progressive widescreen 1280x720 display.
void GetVideoMode(VideoMode* mode);

// XNotifyCreateListener, over xam::PostNotification; CloseHandle ends it. In xam/notifications.cpp, like the next two.
void* CreateNotificationListener(uint64_t areas);
// XNotifyGetNext. Only the latest notification of each id waits.
bool NotifyGetNext(void* listener, uint32_t filter, uint32_t* id, uintptr_t* param);
// XNotifyPositionUI, for the achievement popups.
void NotifyPositionUI(uint32_t position);

// XUSER_SIGNIN_INFO.
struct SigninInfo
{
    uint64_t xuid;
    uint32_t flags;
    uint32_t state; // 0 not signed in, 1 signed in locally, 2 signed in to Live
    uint32_t guestNumber;
    uint32_t sponsorIndex;
    char name[16];
};
constexpr uint32_t kNoSuchUser = 1317; // ERROR_NO_SUCH_USER
// XUserGetSigninInfo: controller 0 is signed in locally, as user\profile.json says; the others have no user.
// In xam/users.cpp.
uint32_t GetSigninInfo(uint32_t index, uint32_t flags, SigninInfo* info);
// 0x821D5610, over XUserCheckPrivilege.
// The PC has no Live account to restrict, so every privilege is granted.
uint32_t CheckPrivilege(uint32_t index, uint32_t privilege, bool* granted);

// The PC path of a game path: "GAME:\" is the content folder denut_install fills, next to the exe, "UPDATE:\" its
// update folder, and a mounted name its folder.
std::string HostPath(const char* path);
// Makes "name:\" the folder, a PC path, until it's unmounted; false when the name is taken or not there.
bool MountFolder(const char* name, const std::string& folder);
bool UnmountFolder(const char* name);
std::string UserFolder(); // where saves, the profile and settings are kept: "user" next to the exe
bool DirectoryExists(const char* path);
// 0 for a file, 267 (ERROR_DIRECTORY) for a directory, else the GetFileAttributes error.
uint32_t FileStatus(const char* path);

// Overlapped file I/O with Win32 semantics; failures return false or nullptr and set LastError.
enum class FileMode
{
    Read,  // shared read, existing file
    Write, // read-write, created or truncated
};
struct FileOp
{
    alignas(8) unsigned char storage[32]; // an OVERLAPPED
};
uint32_t LastError();
void SetLastError(uint32_t error);
void* FileOpen(const char* path, FileMode mode);
bool FileClose(void* file);
uint32_t FileSize(void* file); // 0xFFFFFFFF on failure
bool FileSetPointer(void* file, uint32_t offset);
bool FileSetEnd(void* file);
bool FileDelete(const char* path);
// Clears the op, sets its file offset and gives it a manual-reset event.
void FileOpBegin(FileOp* op, uint32_t offset);
bool FileOpIsDone(FileOp* op);
bool FileOpHasEvent(const FileOp* op);
void FileOpEnd(FileOp* op); // waits for the event, then closes it
bool FileRead(void* file, void* buffer, uint32_t size, uint32_t* bytesRead, FileOp* op);
bool FileWrite(void* file, const void* buffer, uint32_t size, uint32_t* bytesWritten, FileOp* op);
bool FileOpResult(void* file, FileOp* op);
// ReadFileEx: done runs on this thread in a later SleepAlertable, and op must stay valid until then.
using FileReadDone = void (*)(uint32_t error, uint32_t bytesRead, FileOp* op);
bool FileReadAlertable(void* file, void* buffer, uint32_t size, uint32_t offset, FileOp* op, FileReadDone done);
void SleepAlertable(uint32_t milliseconds); // SleepEx, which returns early once a callback ran

// The Win32 calls the game makes itself (xam/files.cpp), with Win32's values for access, disposition and flags.
void* OpenHandle(const char* path, uint32_t access, uint32_t shareMode, uint32_t disposition, uint32_t flags);
bool CloseNativeHandle(void* handle);
uint32_t SeekFile(void* file, int32_t distance, int32_t* distanceHigh, uint32_t method);
uint32_t FileSize(void* file, uint32_t* sizeHigh);
// At offset in the file, or without one at its pointer; either way the call is over when it returns.
bool ReadFileNow(void* file, void* buffer, uint32_t size, const uint64_t* offset, uint32_t* bytesRead);
bool WriteFileNow(void* file, const void* buffer, uint32_t size, const uint64_t* offset, uint32_t* bytesWritten);

// What a folder has that matches a pattern such as "SAVE:\*.*", with Win32's attributes and 100 ns times.
struct FoundFile
{
    std::string name;
    uint32_t attributes;
    uint64_t creationTime;
    uint64_t lastAccessTime;
    uint64_t lastWriteTime;
    uint64_t size;
};
std::vector<FoundFile> FindFiles(const char* pattern);

// A time zone's local time and the calendar, in 100 ns units since 1601.
uint64_t LocalTime();

// Stands in for an XLockFree queue created with the blocking flag and an infinite timeout.
struct BlockingQueue;
BlockingQueue* CreateBlockingQueue();
void QueuePush(BlockingQueue* queue, void* item);
void* QueuePop(BlockingQueue* queue);
// The non-blocking pop that queues created without the blocking flag use.
bool QueueTryPop(BlockingQueue* queue, void** item);
bool QueueIsEmpty(BlockingQueue* queue);
void DestroyQueue(BlockingQueue* queue);
}
