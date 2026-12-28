#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "core/string_util.h"
#include "platform/handles_posix.h"
#include "platform/platform.h"
#include "platform/storage.h"

// platform.h's files, with Win32's error values. What Windows would do later is done before the call returns.
namespace platform
{
namespace
{
constexpr uint32_t kFileNotFound = 2;
constexpr uint32_t kPathNotFound = 3;
constexpr uint32_t kTooManyOpenFiles = 4;
constexpr uint32_t kAccessDenied = 5;
constexpr uint32_t kInvalidHandle = 6;
constexpr uint32_t kGeneralFailure = 31;
constexpr uint32_t kHandleEof = 38;
constexpr uint32_t kFileExists = 80;
constexpr uint32_t kInvalidParameter = 87;
constexpr uint32_t kDiskFull = 112;
constexpr uint32_t kNegativeSeek = 131;
constexpr uint32_t kAlreadyExists = 183;
constexpr uint32_t kIsDirectory = 267;
constexpr uint32_t kFailed = UINT32_MAX;

// Of OpenHandle.
constexpr uint32_t kGenericRead = 0x80000000;
constexpr uint32_t kGenericWrite = 0x40000000;
constexpr uint32_t kGenericAll = 0x10000000;
constexpr uint32_t kCreateNew = 1;
constexpr uint32_t kCreateAlways = 2;
constexpr uint32_t kOpenExisting = 3;
constexpr uint32_t kOpenAlways = 4;
constexpr uint32_t kTruncateExisting = 5;

constexpr uint32_t kReadOnly = 0x1; // attributes
constexpr uint32_t kDirectory = 0x10;
constexpr uint32_t kNormal = 0x80;

constexpr mode_t kUsualRights = 0666;

thread_local uint32_t t_lastError = 0;

struct File : NativeHandle
{
    explicit File(int descriptor_) : descriptor(descriptor_) {}
    ~File() override { ::close(descriptor); }

    const int descriptor;
};

struct Operation // what a FileOp holds
{
    uint64_t offset;
    Event* event;
    uint32_t error;
    uint32_t transferred;
};
static_assert(sizeof(Operation) <= sizeof(FileOp));

struct DoneRead
{
    FileReadDone done;
    FileOp* op;
};
thread_local std::vector<DoneRead> t_doneReads; // whose callbacks the next SleepAlertable runs

Operation& OperationOf(FileOp* op)
{
    return *reinterpret_cast<Operation*>(op->storage);
}

int DescriptorOf(void* file)
{
    return file ? FromHandle<File>(file)->descriptor : -1;
}

uint32_t ErrorNow()
{
    switch (errno)
    {
    case ENOENT:
        return kFileNotFound;
    case ENOTDIR:
        return kPathNotFound;
    case EMFILE:
    case ENFILE:
        return kTooManyOpenFiles;
    case EACCES:
    case EPERM:
    case EROFS:
    case EISDIR:
        return kAccessDenied;
    case EBADF:
        return kInvalidHandle;
    case EEXIST:
        return kFileExists;
    case EINVAL:
        return kInvalidParameter;
    case ENOSPC:
    case EDQUOT:
        return kDiskFull;
    default:
        return kGeneralFailure;
    }
}

bool Succeeded(bool isGood)
{
    if (!isGood)
        t_lastError = ErrorNow();
    return isGood;
}

// A file that isn't there gets another error than one whose folder isn't.
uint32_t ErrorOfPath(const std::string& path)
{
    const uint32_t error = ErrorNow();
    if (error != kFileNotFound)
        return error;
    const size_t slash = path.find_last_of('/', path.size() > 1 ? path.size() - 2 : 0);
    return slash == std::string::npos || !slash || PathExists(path.substr(0, slash)) ? kFileNotFound : kPathNotFound;
}

void* Open(const std::string& path, int flags)
{
    const int descriptor = ::open(path.c_str(), flags | O_CLOEXEC, kUsualRights);
    if (descriptor < 0)
    {
        t_lastError = ErrorOfPath(path);
        return nullptr;
    }
    struct stat status{};
    if (::fstat(descriptor, &status) == 0 && S_ISDIR(status.st_mode))
    {
        ::close(descriptor);
        t_lastError = kAccessDenied;
        return nullptr;
    }
    return AsHandle(new File(descriptor));
}

// Everything that was asked for, unless the file ends.
template <typename Step>
bool TransferAll(uint32_t size, uint32_t* done, Step step)
{
    *done = 0;
    while (*done < size)
    {
        const ssize_t moved = step(*done, size - *done);
        if (moved < 0 && errno == EINTR)
            continue;
        if (moved < 0)
        {
            t_lastError = ErrorNow();
            return false;
        }
        if (!moved)
            break;
        *done += static_cast<uint32_t>(moved);
    }
    return true;
}

bool ReadAt(int file, void* buffer, uint32_t size, uint64_t offset, uint32_t* bytesRead)
{
    return TransferAll(size, bytesRead, [&](uint32_t from, uint32_t left) {
        return ::pread(file, static_cast<char*>(buffer) + from, left, static_cast<off_t>(offset + from));
    });
}

bool WriteAt(int file, const void* buffer, uint32_t size, uint64_t offset, uint32_t* bytesWritten)
{
    return TransferAll(size, bytesWritten, [&](uint32_t from, uint32_t left) {
        return ::pwrite(file, static_cast<const char*>(buffer) + from, left, static_cast<off_t>(offset + from));
    });
}

// A read from the end of the file on fails, as an overlapped one does.
bool ReadOperation(void* file, void* buffer, uint32_t size, FileOp* op)
{
    Operation& operation = OperationOf(op);
    bool isGood = ReadAt(DescriptorOf(file), buffer, size, operation.offset, &operation.transferred);
    if (isGood && size && !operation.transferred)
    {
        t_lastError = kHandleEof;
        isGood = false;
    }
    operation.error = isGood ? 0 : t_lastError;
    return isGood;
}

uint64_t TicksOf(const timespec& time)
{
    constexpr int64_t kTicksTo1970 = 116'444'736'000'000'000;
    return static_cast<uint64_t>(int64_t{time.tv_sec} * 10'000'000 + time.tv_nsec / 100 + kTicksTo1970);
}

bool Matches(const char* name, const char* pattern)
{
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; };
    for (; *pattern; ++pattern, ++name)
    {
        if (*pattern == '*')
        {
            for (const char* rest = name;; ++rest)
            {
                if (Matches(rest, pattern + 1))
                    return true;
                if (!*rest)
                    return false;
            }
        }
        if (!*name || (*pattern != '?' && lower(*pattern) != lower(*name)))
            return false;
    }
    return !*name;
}
} // namespace

uint32_t LastError()
{
    return t_lastError;
}

void SetLastError(uint32_t error)
{
    t_lastError = error;
}

bool DirectoryExists(const char* path)
{
    struct stat status{};
    return ::stat(HostPath(path).c_str(), &status) == 0 && S_ISDIR(status.st_mode);
}

uint32_t FileStatus(const char* path)
{
    const std::string place = HostPath(path);
    struct stat status{};
    if (::stat(place.c_str(), &status) != 0)
        return ErrorOfPath(place);
    return S_ISDIR(status.st_mode) ? kIsDirectory : 0;
}

void* FileOpen(const char* path, FileMode mode)
{
    return Open(HostPath(path), mode == FileMode::Read ? O_RDONLY : O_RDWR | O_CREAT | O_TRUNC);
}

bool FileClose(void* file)
{
    return CloseNativeHandle(file);
}

uint32_t FileSize(void* file)
{
    return FileSize(file, nullptr);
}

bool FileSetPointer(void* file, uint32_t offset)
{
    return Succeeded(::lseek(DescriptorOf(file), static_cast<off_t>(offset), SEEK_SET) >= 0);
}

bool FileSetEnd(void* file)
{
    const off_t at = ::lseek(DescriptorOf(file), 0, SEEK_CUR);
    return Succeeded(at >= 0 && ::ftruncate(DescriptorOf(file), at) == 0);
}

bool FileDelete(const char* path)
{
    const std::string place = HostPath(path);
    if (::unlink(place.c_str()) == 0)
        return true;
    t_lastError = ErrorOfPath(place);
    return false;
}

void FileOpBegin(FileOp* op, uint32_t offset)
{
    OperationOf(op) = {offset, CreateManualResetEvent(), 0, 0};
}

bool FileOpIsDone(FileOp* op)
{
    return TryWaitEvent(OperationOf(op).event);
}

bool FileOpHasEvent(const FileOp* op)
{
    return reinterpret_cast<const Operation*>(op->storage)->event != nullptr;
}

void FileOpEnd(FileOp* op)
{
    Event* const event = OperationOf(op).event;
    WaitEvent(event);
    DestroyEvent(event);
}

bool FileRead(void* file, void* buffer, uint32_t size, uint32_t* bytesRead, FileOp* op)
{
    const bool isGood = ReadOperation(file, buffer, size, op);
    *bytesRead = OperationOf(op).transferred;
    if (OperationOf(op).event)
        SetEvent(OperationOf(op).event);
    return isGood;
}

bool FileWrite(void* file, const void* buffer, uint32_t size, uint32_t* bytesWritten, FileOp* op)
{
    Operation& operation = OperationOf(op);
    const bool isGood = WriteAt(DescriptorOf(file), buffer, size, operation.offset, &operation.transferred);
    operation.error = isGood ? 0 : t_lastError;
    *bytesWritten = operation.transferred;
    if (operation.event)
        SetEvent(operation.event);
    return isGood;
}

bool FileOpResult(void*, FileOp* op)
{
    const uint32_t error = OperationOf(op).error;
    if (error)
        t_lastError = error;
    return !error;
}

bool FileReadAlertable(void* file, void* buffer, uint32_t size, uint32_t offset, FileOp* op, FileReadDone done)
{
    OperationOf(op) = {offset, nullptr, 0, 0};
    if (!ReadOperation(file, buffer, size, op))
        return false;
    t_doneReads.push_back({done, op});
    return true;
}

void SleepAlertable(uint32_t milliseconds)
{
    if (t_doneReads.empty())
    {
        SleepThread(milliseconds);
        return;
    }
    for (const DoneRead& read : std::exchange(t_doneReads, {}))
        read.done(OperationOf(read.op).error, OperationOf(read.op).transferred, read.op);
}

void* OpenHandle(const char* path, uint32_t access, uint32_t, uint32_t disposition, uint32_t)
{
    const bool writes = (access & (kGenericWrite | kGenericAll)) != 0;
    const bool reads = (access & (kGenericRead | kGenericAll)) != 0 || !writes;
    int flags = writes ? (reads ? O_RDWR : O_WRONLY) : O_RDONLY;
    const std::string place = HostPath(path);
    const bool wasThere = PathExists(place);
    switch (disposition)
    {
    case kCreateNew:
        flags |= O_CREAT | O_EXCL;
        break;
    case kCreateAlways:
        flags |= O_CREAT | O_TRUNC;
        break;
    case kOpenExisting:
        break;
    case kOpenAlways:
        flags |= O_CREAT;
        break;
    case kTruncateExisting:
        flags |= O_TRUNC;
        break;
    default:
        t_lastError = kInvalidParameter;
        return nullptr;
    }
    void* const file = Open(place, flags);
    if (file && (disposition == kCreateAlways || disposition == kOpenAlways))
        t_lastError = wasThere ? kAlreadyExists : 0;
    return file;
}

uint32_t SeekFile(void* file, int32_t distance, int32_t* distanceHigh, uint32_t method)
{
    constexpr int kOrigins[] = {SEEK_SET, SEEK_CUR, SEEK_END};
    const int64_t whole = distanceHigh ? (int64_t{*distanceHigh} << 32) | static_cast<uint32_t>(distance) : distance;
    if (method >= std::size(kOrigins))
    {
        t_lastError = kInvalidParameter;
        return kFailed;
    }
    const off_t at = ::lseek(DescriptorOf(file), static_cast<off_t>(whole), kOrigins[method]);
    if (at < 0)
    {
        t_lastError = errno == EINVAL ? kNegativeSeek : ErrorNow();
        return kFailed;
    }
    t_lastError = 0; // as the position can look like a failure
    if (distanceHigh)
        *distanceHigh = static_cast<int32_t>(int64_t{at} >> 32);
    return static_cast<uint32_t>(at);
}

uint32_t FileSize(void* file, uint32_t* sizeHigh)
{
    struct stat status{};
    if (!Succeeded(::fstat(DescriptorOf(file), &status) == 0))
        return kFailed;
    t_lastError = 0;
    if (sizeHigh)
        *sizeHigh = static_cast<uint32_t>(static_cast<uint64_t>(status.st_size) >> 32);
    return static_cast<uint32_t>(status.st_size);
}

bool ReadFileNow(void* file, void* buffer, uint32_t size, const uint64_t* offset, uint32_t* bytesRead)
{
    const int descriptor = DescriptorOf(file);
    if (!offset)
        return TransferAll(size, bytesRead, [&](uint32_t from, uint32_t left)
                           { return ::read(descriptor, static_cast<char*>(buffer) + from, left); });
    if (!ReadAt(descriptor, buffer, size, *offset, bytesRead))
        return false;
    ::lseek(descriptor, static_cast<off_t>(*offset + *bytesRead), SEEK_SET); // Windows moves it with these too
    if (*bytesRead || !size)
        return true;
    t_lastError = kHandleEof;
    return false;
}

bool WriteFileNow(void* file, const void* buffer, uint32_t size, const uint64_t* offset, uint32_t* bytesWritten)
{
    const int descriptor = DescriptorOf(file);
    if (!offset)
        return TransferAll(size, bytesWritten, [&](uint32_t from, uint32_t left)
                           { return ::write(descriptor, static_cast<const char*>(buffer) + from, left); });
    const bool isGood = WriteAt(descriptor, buffer, size, *offset, bytesWritten);
    ::lseek(descriptor, static_cast<off_t>(*offset + *bytesWritten), SEEK_SET);
    return isGood;
}

std::vector<FoundFile> FindFiles(const char* pattern)
{
    std::vector<FoundFile> files;
    std::string folder = HostPath(pattern);
    const size_t slash = folder.find_last_of('/');
    std::string mask = slash == std::string::npos ? folder : folder.substr(slash + 1);
    folder = slash == std::string::npos ? "." : folder.substr(0, slash + 1);
    if (mask == "*.*")
        mask = "*"; // which also has names without a dot
    DIR* const search = ::opendir(folder.c_str());
    if (!search)
        return files;
    while (const dirent* const entry = ::readdir(search))
    {
        const std::string name = entry->d_name;
        struct stat status{};
        if (name == "." || name == ".." || !Matches(name.c_str(), mask.c_str()) ||
            ::stat((folder + "/" + name).c_str(), &status) != 0)
            continue;
        const bool isFolder = S_ISDIR(status.st_mode);
        const uint32_t kind = isFolder ? kDirectory : status.st_mode & S_IWUSR ? kNormal : kReadOnly;
#ifdef __APPLE__
        files.push_back({name, kind, TicksOf(status.st_birthtimespec), TicksOf(status.st_atimespec),
                         TicksOf(status.st_mtimespec), isFolder ? 0 : static_cast<uint64_t>(status.st_size)});
#else
        files.push_back({name, kind, TicksOf(status.st_mtim), TicksOf(status.st_atim), TicksOf(status.st_mtim),
                         isFolder ? 0 : static_cast<uint64_t>(status.st_size)});
#endif
    }
    ::closedir(search);
    // In the order that Windows lists them in.
    std::sort(files.begin(), files.end(), [](const FoundFile& a, const FoundFile& b)
              { return String_CompareCaseless(a.name.c_str(), b.name.c_str()) < 0; });
    return files;
}
} // namespace platform
