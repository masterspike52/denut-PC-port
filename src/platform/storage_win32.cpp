#include "platform/storage.h"

#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace platform
{
namespace
{
namespace fs = std::filesystem;

// A virus scanner or the search indexer can hold a file that was just written for a moment.
constexpr int kMoveTries = 40;
constexpr DWORD kMoveWaitMs = 25;

bool MoveWithRetries(const std::string& from, const std::string& to, DWORD flags)
{
    for (int i = 0; i < kMoveTries; ++i)
    {
        if (::MoveFileExA(from.c_str(), to.c_str(), flags | MOVEFILE_WRITE_THROUGH))
            return true;
        const DWORD error = ::GetLastError();
        if (error != ERROR_ACCESS_DENIED && error != ERROR_SHARING_VIOLATION)
            return false;
        ::Sleep(kMoveWaitMs);
    }
    return false;
}

bool FlushFile(const std::string& path)
{
    const HANDLE file = ::CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                      OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    const bool flushed = ::FlushFileBuffers(file) != FALSE;
    ::CloseHandle(file);
    return flushed;
}
} // namespace

bool ReadWholeFile(const std::string& path, std::vector<uint8_t>* out)
{
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if (!stream)
        return false;
    out->resize(static_cast<size_t>(stream.tellg()));
    stream.seekg(0);
    stream.read(reinterpret_cast<char*>(out->data()), static_cast<std::streamsize>(out->size()));
    return out->empty() || stream.good();
}

bool WriteWholeFile(const std::string& path, const void* data, size_t size)
{
    const std::string part = path + ".part";
    {
        std::ofstream stream(part, std::ios::binary | std::ios::trunc);
        stream.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
        stream.close();
        if (!stream)
            return false;
    }
    return FlushFile(part) && MoveWithRetries(part, path, MOVEFILE_REPLACE_EXISTING);
}

bool PathExists(const std::string& path)
{
    return ::GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool MakeFolder(const std::string& path)
{
    std::error_code error;
    fs::create_directories(path, error);
    return fs::is_directory(path, error);
}

bool DeleteTree(const std::string& path)
{
    for (int i = 0; i < kMoveTries; ++i)
    {
        std::error_code error;
        fs::remove_all(path, error);
        if (!PathExists(path))
            return true;
        ::Sleep(kMoveWaitMs);
    }
    return false;
}

bool FlushFolder(const std::string& path)
{
    std::error_code error;
    bool flushed = true;
    fs::recursive_directory_iterator entry(path, error);
    while (!error && entry != fs::recursive_directory_iterator())
    {
        if (entry->is_regular_file(error))
            flushed &= FlushFile(entry->path().string());
        entry.increment(error);
    }
    return flushed && !error;
}

bool MovePath(const std::string& from, const std::string& to)
{
    return MoveWithRetries(from, to, 0);
}

std::vector<std::string> Subfolders(const std::string& path)
{
    std::vector<std::string> names;
    WIN32_FIND_DATAA found;
    const HANDLE search = ::FindFirstFileA((path + "\\*").c_str(), &found);
    if (search == INVALID_HANDLE_VALUE)
        return names;
    do
    {
        const std::string name = found.cFileName;
        if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && name != "." && name != "..")
            names.push_back(name);
    } while (::FindNextFileA(search, &found));
    ::FindClose(search);
    std::sort(names.begin(), names.end());
    return names;
}

void DiskSpace(const std::string& path, uint64_t* total, uint64_t* available)
{
    ULARGE_INTEGER left{};
    ULARGE_INTEGER all{};
    const bool known = ::GetDiskFreeSpaceExA(path.c_str(), &left, &all, nullptr) != FALSE;
    *total = known ? all.QuadPart : 0;
    *available = known ? left.QuadPart : 0;
}
} // namespace platform
