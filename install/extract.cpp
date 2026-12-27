#include "install/extract.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <fstream>
#include <functional>
#include <vector>

namespace install
{
namespace
{
namespace fs = std::filesystem;

constexpr uint32_t kTitleId = 0x4D5307ED;
constexpr uint32_t kMarketplaceContent = 2;
constexpr uint32_t kTitleUpdateContent = 0xB0000;
constexpr std::string_view kTitleUpdateNumber = "#3"; // in its display name
constexpr std::string_view kSystemUpdate = "$SystemUpdate/";

// Written last, so a folder with them has everything.
constexpr std::string_view kLastOfDisc = "default.xex";
constexpr std::string_view kLastOfTitleUpdate = "db_index.txt";

constexpr size_t kChunkBytes = 4 << 20;

using Reader = std::function<bool(uint64_t at, size_t count, uint8_t* out)>;

bool IsSame(const Reader& read, uint64_t size, const fs::path& path, Monitor& monitor, uint64_t* counted)
{
    std::error_code error;
    if (fs::file_size(path, error) != size || error)
        return false;
    std::ifstream stream(path, std::ios::binary);
    std::vector<uint8_t> wanted(kChunkBytes);
    std::vector<uint8_t> found(kChunkBytes);
    for (uint64_t at = 0; at < size && !monitor.IsStopping();)
    {
        const size_t count = static_cast<size_t>(std::min<uint64_t>(kChunkBytes, size - at));
        if (!read(at, count, wanted.data()) ||
            !stream.read(reinterpret_cast<char*>(found.data()), static_cast<std::streamsize>(count)) ||
            std::memcmp(wanted.data(), found.data(), count) != 0)
            return false;
        at += count;
        monitor.Add(count);
        *counted = at;
    }
    return true;
}

// Written beside its place and then moved, so a file that exists is whole.
bool Store(const Reader& read, uint64_t size, const fs::path& path, Monitor& monitor, std::string* why)
{
    uint64_t counted = 0;
    if (IsSame(read, size, path, monitor, &counted))
        return !monitor.IsStopping();

    std::error_code error;
    fs::create_directories(path.parent_path(), error);
    fs::path part = path;
    part += ".part";
    std::ofstream stream(part, std::ios::binary | std::ios::trunc);
    std::vector<uint8_t> chunk(kChunkBytes);
    for (uint64_t at = 0; at < size && stream && !monitor.IsStopping();)
    {
        const size_t count = static_cast<size_t>(std::min<uint64_t>(kChunkBytes, size - at));
        if (!read(at, count, chunk.data()))
        {
            stream.close();
            fs::remove(part, error);
            *why = std::format("{} can't be read", path.filename().string());
            return false;
        }
        stream.write(reinterpret_cast<const char*>(chunk.data()), static_cast<std::streamsize>(count));
        at += count;
        if (at > counted)
        {
            monitor.Add(at - counted);
            counted = at;
        }
    }
    stream.close();
    if (stream && !monitor.IsStopping())
    {
        fs::rename(part, path, error);
        if (!error)
            return true;
    }
    if (!monitor.IsStopping())
        *why = std::format("{} can't be written", path.string());
    fs::remove(part, error);
    return false;
}

// Of the nearest folder above that exists.
uint64_t FreeBytes(const fs::path& folder)
{
    std::error_code error;
    for (fs::path place = fs::absolute(folder, error); !place.empty(); place = place.parent_path())
    {
        const fs::space_info space = fs::space(place, error);
        if (!error)
            return space.available;
        if (place == place.parent_path())
            break;
    }
    return UINT64_MAX;
}

bool OpenPackage(const fs::path& path, uint32_t contentType, LivePackage* package, std::string* why)
{
    if (!package->Open(path, why))
        return false;
    return package->TitleId() == kTitleId && package->ContentType() == contentType;
}
} // namespace

bool OpenGameDisc(const fs::path& path, DiscImage* disc, std::string* why)
{
    if (!disc->Open(path, why))
        return false;
    if (disc->TitleId() == kTitleId)
        return true;
    *why = "this isn't the disc of Banjo-Kazooie: Nuts & Bolts";
    return false;
}

bool OpenTitleUpdate(const fs::path& path, LivePackage* package, std::string* why)
{
    if (OpenPackage(path, kTitleUpdateContent, package, why) &&
        package->DisplayName().find(kTitleUpdateNumber) != std::string::npos)
        return true;
    *why = "this isn't title update 3 of Banjo-Kazooie: Nuts & Bolts";
    return false;
}

bool OpenDlc(const fs::path& path, LivePackage* package, std::string* why)
{
    if (OpenPackage(path, kMarketplaceContent, package, why))
        return true;
    *why = "this isn't downloaded content of Banjo-Kazooie: Nuts & Bolts";
    return false;
}

bool HasDisc(const fs::path& folder)
{
    std::error_code error;
    return fs::is_regular_file(folder / kLastOfDisc, error) && fs::is_directory(folder / "Bundle", error);
}

bool HasTitleUpdate(const fs::path& folder)
{
    std::error_code error;
    return fs::is_regular_file(folder / kLastOfTitleUpdate, error);
}

bool ExtractDisc(const fs::path& image, const fs::path& folder, uint64_t roomToLeave, Monitor& monitor,
                 std::string* why)
{
    DiscImage disc;
    if (!OpenGameDisc(image, &disc, why))
        return false;
    std::vector<DiscImage::File> files = disc.Files();
    std::erase_if(files, [](const DiscImage::File& file) { return file.name.starts_with(kSystemUpdate); });
    std::stable_partition(files.begin(), files.end(),
                          [](const DiscImage::File& file) { return file.name != kLastOfDisc; });

    uint64_t total = 0;
    uint64_t missing = roomToLeave;
    for (const DiscImage::File& file : files)
    {
        std::error_code error;
        total += file.size;
        if (fs::file_size(folder / file.name, error) != file.size || error)
            missing += file.size;
    }
    if (const uint64_t room = FreeBytes(folder); missing > room)
    {
        constexpr double kGigabyte = 1 << 30;
        *why = std::format("not enough room: this needs {:.1f} GB, and {:.1f} GB is free",
                           static_cast<double>(missing) / kGigabyte, static_cast<double>(room) / kGigabyte);
        return false;
    }

    monitor.Begin(Step::Disc, total);
    for (const DiscImage::File& file : files)
    {
        monitor.SetFile(file.name);
        const auto read = [&](uint64_t at, size_t count, uint8_t* out) { return disc.Read(file.at + at, count, out); };
        if (!Store(read, file.size, folder / file.name, monitor, why))
            return false;
    }
    return !monitor.IsStopping();
}

bool ExtractTitleUpdate(const fs::path& path, const fs::path& folder, Monitor& monitor, std::string* why)
{
    LivePackage package;
    if (!OpenTitleUpdate(path, &package, why))
        return false;
    std::vector<LivePackage::File> files = package.Files();
    std::stable_partition(files.begin(), files.end(),
                          [](const LivePackage::File& file) { return file.name != kLastOfTitleUpdate; });
    uint64_t total = 0;
    for (const LivePackage::File& file : files)
        total += file.size;

    monitor.Begin(Step::TitleUpdate, total);
    for (const LivePackage::File& file : files)
    {
        monitor.SetFile(file.name);
        std::vector<uint8_t> bytes;
        if (fs::path(file.name).filename() != file.name || !package.Read(file, &bytes))
        {
            *why = "the title update is damaged";
            return false;
        }
        const auto read = [&](uint64_t at, size_t count, uint8_t* out) {
            std::memcpy(out, bytes.data() + at, count);
            return true;
        };
        if (!Store(read, bytes.size(), folder / file.name, monitor, why))
            return false;
    }
    return !monitor.IsStopping();
}

bool AddDlc(const fs::path& path, const fs::path& folder, Monitor& monitor, std::string* why)
{
    LivePackage package;
    if (!OpenDlc(path, &package, why))
        return false;
    std::ifstream stream(path, std::ios::binary);
    const uint64_t size = fs::file_size(path);
    monitor.Begin(Step::Dlc, size);
    monitor.SetFile(path.filename().string());
    const fs::path target = folder / path.filename();
    std::error_code error;
    if (fs::equivalent(path, target, error))
        return true;
    const auto read = [&](uint64_t at, size_t count, uint8_t* out) {
        stream.clear();
        stream.seekg(static_cast<std::streamoff>(at));
        stream.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(count));
        return stream.gcount() == static_cast<std::streamsize>(count);
    };
    return Store(read, size, target, monitor, why);
}
} // namespace install
