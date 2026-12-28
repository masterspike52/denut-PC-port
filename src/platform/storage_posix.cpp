#include "platform/storage.h"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <system_error>

#include "core/string_util.h"
#include "platform/paths.h"

namespace platform
{
namespace
{
namespace fs = std::filesystem;

bool Flush(const std::string& path, int flags)
{
    const int file = ::open(path.c_str(), flags | O_CLOEXEC);
    if (file < 0)
        return false;
    const bool isFlushed = ::fsync(file) == 0;
    ::close(file);
    return isFlushed;
}

std::string FolderOf(const std::string& path)
{
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? "." : slash ? path.substr(0, slash) : "/";
}

// Puts what the folder has under that name, in whichever case, at the end of it. False when there's nothing.
bool AddPart(std::string& folder, const std::string& part)
{
    std::string exact = folder + part;
    if (::access(exact.c_str(), F_OK) == 0)
    {
        folder = std::move(exact);
        return true;
    }
    DIR* const search = ::opendir(folder.empty() ? "." : folder.c_str());
    if (!search)
        return false;
    bool isFound = false;
    while (const dirent* const entry = ::readdir(search))
    {
        if (String_CompareCaseless(entry->d_name, part.c_str()) != 0)
            continue;
        folder += entry->d_name;
        isFound = true;
        break;
    }
    ::closedir(search);
    return isFound;
}

fs::path ProgramPath()
{
    std::error_code error;
#ifdef __APPLE__
    char path[4096];
    uint32_t size = sizeof(path);
    if (::_NSGetExecutablePath(path, &size) != 0)
        return fs::current_path(error) / "denut";
    const fs::path file = fs::weakly_canonical(path, error);
    // Of an app, what's next to its folder: denut.app/Contents/MacOS/denut.
    for (fs::path place = file; place != place.parent_path(); place = place.parent_path())
    {
        if (place.extension() == ".app")
            return place;
    }
    return file;
#else
    if (const char* const image = std::getenv("APPIMAGE")) // which is the file, as what's inside can't be written to
        return image;
    return fs::read_symlink("/proc/self/exe", error);
#endif
}
} // namespace

std::string GameFolder()
{
    static const std::string folder = ProgramPath().parent_path().string();
    return folder;
}

std::string NativePath(std::string path)
{
    std::replace(path.begin(), path.end(), '\\', '/');
    if (path.empty() || ::access(path.c_str(), F_OK) == 0)
        return path;
    std::string found;
    size_t at = 0;
    while (at < path.size())
    {
        const size_t part = path.find_first_not_of('/', at);
        found += path[at] == '/' ? "/" : "";
        if (part == std::string::npos)
            break;
        const size_t end = std::min(path.find('/', part), path.size());
        if (!AddPart(found, path.substr(part, end - part)))
            return found + path.substr(part); // the rest is yet to be made, or isn't there
        at = end;
    }
    return found;
}

bool ReadWholeFile(const std::string& path, std::vector<uint8_t>* out)
{
    const std::string place = NativePath(path);
    std::error_code error;
    std::ifstream stream(place, std::ios::binary | std::ios::ate);
    if (!stream || fs::is_directory(place, error))
        return false;
    out->resize(static_cast<size_t>(stream.tellg()));
    stream.seekg(0);
    stream.read(reinterpret_cast<char*>(out->data()), static_cast<std::streamsize>(out->size()));
    return out->empty() || stream.good();
}

bool WriteWholeFile(const std::string& path, const void* data, size_t size)
{
    const std::string place = NativePath(path);
    const std::string part = place + ".part";
    {
        std::ofstream stream(part, std::ios::binary | std::ios::trunc);
        stream.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
        stream.close();
        if (!stream)
            return false;
    }
    return Flush(part, O_WRONLY) && std::rename(part.c_str(), place.c_str()) == 0 && Flush(FolderOf(place), O_RDONLY);
}

bool PathExists(const std::string& path)
{
    return ::access(NativePath(path).c_str(), F_OK) == 0;
}

bool MakeFolder(const std::string& path)
{
    const std::string place = NativePath(path);
    std::error_code error;
    fs::create_directories(place, error);
    return fs::is_directory(place, error);
}

bool DeleteTree(const std::string& path)
{
    const std::string place = NativePath(path);
    std::error_code error;
    fs::remove_all(place, error);
    return !PathExists(place);
}

bool FlushFolder(const std::string& path)
{
    std::error_code error;
    bool isFlushed = true;
    fs::recursive_directory_iterator entry(NativePath(path), error);
    while (!error && entry != fs::recursive_directory_iterator())
    {
        const bool isFolder = entry->is_directory(error);
        isFlushed &= Flush(entry->path().string(), isFolder ? O_RDONLY : O_WRONLY);
        entry.increment(error);
    }
    return isFlushed && !error;
}

bool MovePath(const std::string& from, const std::string& to)
{
    const std::string source = NativePath(from);
    const std::string place = NativePath(to);
    return !PathExists(place) && std::rename(source.c_str(), place.c_str()) == 0 && Flush(FolderOf(place), O_RDONLY);
}

std::vector<std::string> Subfolders(const std::string& path)
{
    std::vector<std::string> names;
    std::error_code error;
    for (fs::directory_iterator entry(NativePath(path), error), end; !error && entry != end; entry.increment(error))
    {
        std::error_code unknown;
        if (entry->is_directory(unknown))
            names.push_back(entry->path().filename().string());
    }
    std::sort(names.begin(), names.end());
    return names;
}

void DiskSpace(const std::string& path, uint64_t* total, uint64_t* available)
{
    struct statvfs space{};
    const bool isKnown = ::statvfs(NativePath(path).c_str(), &space) == 0;
    *total = isKnown ? uint64_t{space.f_blocks} * space.f_frsize : 0;
    *available = isKnown ? uint64_t{space.f_bavail} * space.f_frsize : 0;
}
} // namespace platform
