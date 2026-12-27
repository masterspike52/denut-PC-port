#include "xam/content.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "assets/json.h"
#include "core/io/async_file_system.h"
#include "game/achievements.h"
#include "game/objects.h"
#include "libraries/xam.h"
#include "platform/platform.h"
#include "platform/storage.h"
#include "xam/handles.h"
#include "xam/overlapped.h"
#include "xam/text.h"
#include "xam/xam.h"

// XContent on folders: a save is user\saves\<name> and a downloaded package content\dlc\<name>, each with a
// package.json, its thumbnail.png and the package's own files under files\.
namespace
{
using assets::Json;

constexpr uint32_t kDevice = 1; // the only one: the disk with the user folder
constexpr uint32_t kDeviceHardDisk = 1;
constexpr uint64_t kMostFreeBytes = 0xFFFFF000; // the game keeps the low 32 bits only
constexpr uint32_t kErrorDeviceNotConnected = 1167;

constexpr uint32_t kTypeSave = 1;
constexpr uint32_t kTypeMarketplace = 2;

constexpr uint32_t kDispositionMask = 0xF; // of XContentCreate's flags
constexpr uint32_t kCreateNew = 1;
constexpr uint32_t kCreateAlways = 2;
constexpr uint32_t kOpenExisting = 3;
constexpr uint32_t kOpenAlways = 4;
constexpr uint32_t kTruncateExisting = 5;
constexpr uint32_t kCreatedNew = 1; // what it answers
constexpr uint32_t kOpenedExisting = 2;

constexpr uint32_t kThumbnailLimit = 15616; // 16 KB less the package's own part
constexpr uint32_t kDirectoryAttribute = 0x10;

// Beside a save's folder. A name can't end in one of these, as its dots are written as %2E.
constexpr const char* kNewSuffix = ".new"; // being written; it's whole once it has its package.json
constexpr const char* kOldSuffix = ".old"; // the save it takes the place of
constexpr const char* kDeadSuffix = ".del";

struct OpenPackage
{
    std::string root;
    std::string folder;
    bool writing = false; // into the folder's .new
    bool failed = false;
    std::u16string displayName;
};

std::mutex s_mutex; // of the open packages, and of every change to the folders
std::vector<OpenPackage> s_open;

std::string SavesFolder()
{
    return platform::UserFolder() + "\\saves";
}

std::string MarketplaceFolder()
{
    return platform::HostPath("GAME:\\dlc");
}

bool IsPlain(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '-';
}

std::string FolderOfName(std::string_view name)
{
    constexpr const char* kHex = "0123456789ABCDEF";
    std::string folder;
    for (const char c : name)
    {
        if (IsPlain(c))
        {
            folder += c;
            continue;
        }
        const auto byte = static_cast<uint8_t>(c);
        folder += '%';
        folder += kHex[byte >> 4];
        folder += kHex[byte & 15];
    }
    return folder;
}

int HexDigit(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

std::string NameOfFolder(std::string_view folder)
{
    std::string name;
    for (size_t i = 0; i < folder.size(); ++i)
    {
        if (folder[i] == '%' && i + 2 < folder.size() && HexDigit(folder[i + 1]) >= 0 && HexDigit(folder[i + 2]) >= 0)
        {
            name += static_cast<char>(HexDigit(folder[i + 1]) << 4 | HexDigit(folder[i + 2]));
            i += 2;
        }
        else
        {
            name += folder[i];
        }
    }
    return name;
}

// The package's folder; empty for a type or a name that can't be one.
std::string FolderOf(const XContentData& content)
{
    const std::string_view name(content.fileName, strnlen(content.fileName, sizeof(content.fileName)));
    if (name.empty())
        return {};
    if (content.contentType == kTypeSave)
        return SavesFolder() + "\\" + FolderOfName(name);
    if (content.contentType == kTypeMarketplace)
        return MarketplaceFolder() + "\\" + FolderOfName(name);
    return {};
}

std::string InfoPath(const std::string& folder)
{
    return folder + "\\package.json";
}

std::string FilesPath(const std::string& folder)
{
    return folder + "\\files";
}

std::string ThumbnailPath(const std::string& folder)
{
    return folder + "\\thumbnail.png";
}

bool IsPackage(const std::string& folder)
{
    return platform::PathExists(InfoPath(folder)) && platform::PathExists(FilesPath(folder));
}

bool WriteInfo(const std::string& folder, uint32_t type, const std::u16string& displayName)
{
    Json file = Json::Object();
    file.Set("displayName", Json::String(xam::ToUtf8(displayName)));
    file.Set("type", Json::Unsigned(type));
    const std::string text = file.Dump();
    return platform::WriteWholeFile(InfoPath(folder), text.data(), text.size());
}

std::u16string ReadDisplayName(const std::string& folder)
{
    std::vector<uint8_t> text;
    Json file;
    std::string why;
    if (!platform::ReadWholeFile(InfoPath(folder), &text) ||
        !Json::Parse({reinterpret_cast<const char*>(text.data()), text.size()}, &file, &why) ||
        file.GetKind() != Json::Kind::Object)
        return {};
    const Json* const name = file.Find("displayName");
    return name && name->GetKind() == Json::Kind::String ? xam::ToUtf16(name->Text()) : std::u16string();
}

// Puts a whole .new in the save's place. When it can't, the old save stays and the .new waits for the next try.
bool TakePlace(const std::string& folder)
{
    const std::string fresh = folder + kNewSuffix;
    const std::string old = folder + kOldSuffix;
    if (platform::PathExists(folder) && (!platform::DeleteTree(old) || !platform::MovePath(folder, old)))
        return false;
    if (!platform::MovePath(fresh, folder))
    {
        if (platform::PathExists(old))
            platform::MovePath(old, folder);
        return false;
    }
    platform::DeleteTree(old);
    return true;
}

bool IsOpen(const std::string& folder)
{
    return std::any_of(s_open.begin(), s_open.end(), [&](const OpenPackage& open) { return open.folder == folder; });
}

// Settles what a crash or a power cut left beside a save.
void Recover(const std::string& folder)
{
    if (IsOpen(folder))
        return;
    const std::string fresh = folder + kNewSuffix;
    const std::string old = folder + kOldSuffix;
    const std::string dead = folder + kDeadSuffix;
    if (platform::PathExists(dead))
        platform::DeleteTree(dead);
    if (platform::PathExists(fresh))
    {
        if (IsPackage(fresh))
            TakePlace(folder);
        else
            platform::DeleteTree(fresh);
    }
    if (platform::PathExists(old))
    {
        if (platform::PathExists(folder))
            platform::DeleteTree(old);
        else
            platform::MovePath(old, folder);
    }
}

void RecoverAll()
{
    const std::string saves = SavesFolder();
    for (const std::string& name : platform::Subfolders(saves))
    {
        const size_t dot = name.find('.');
        if (dot != std::string::npos)
            Recover(saves + "\\" + name.substr(0, dot));
    }
}

// Whether the game wrote something, and none of it came out empty.
bool HasWrittenFiles(const std::string& folder)
{
    bool any = false;
    for (const platform::FoundFile& file : platform::FindFiles((FilesPath(folder) + "\\*").c_str()))
    {
        if (file.attributes & kDirectoryAttribute)
            continue;
        if (!file.size)
            return false;
        any = true;
    }
    return any;
}

uint32_t OpenContent(uint32_t user, const char* rootName, const XContentData& content, uint32_t flags,
                     uint32_t* disposition)
{
    *disposition = 0;
    const bool marketplace = content.contentType == kTypeMarketplace;
    if (!marketplace && !xam::IsSignedIn(user))
        return xam::kErrorNoSuchUser;
    if (content.deviceId != kDevice)
        return kErrorDeviceNotConnected;
    const uint32_t how = flags & kDispositionMask;
    const std::string folder = FolderOf(content);
    if (folder.empty() || !rootName || !*rootName || how < kCreateNew || how > kTruncateExisting)
        return xam::kErrorInvalidParameter;

    std::lock_guard lock(s_mutex);
    if (IsOpen(folder))
        return xam::kErrorAccessDenied;
    if (!marketplace)
        Recover(folder);
    const bool exists = IsPackage(folder);
    if (exists && how == kCreateNew)
        return xam::kErrorAlreadyExists;
    if (!exists && (how == kOpenExisting || how == kTruncateExisting || marketplace))
        return xam::kErrorPathNotFound;

    OpenPackage open;
    open.root = rootName;
    open.folder = folder;
    open.writing = !exists || how == kCreateAlways || how == kTruncateExisting;
    if (open.writing && marketplace)
        return xam::kErrorAccessDenied;
    const std::string shown = open.writing ? folder + kNewSuffix : folder;
    if (open.writing)
    {
        open.displayName = xam::FromWide(content.displayName, std::size(content.displayName));
        if (!platform::DeleteTree(shown) || !platform::MakeFolder(FilesPath(shown)))
            return xam::kErrorAccessDenied;
    }
    if (!platform::MountFolder(rootName, FilesPath(shown)))
        return xam::kErrorAlreadyExists;
    *disposition = exists ? kOpenedExisting : kCreatedNew;
    s_open.push_back(std::move(open));
    return xam::kSuccess;
}

bool IsWriting(std::string_view rootName)
{
    std::lock_guard lock(s_mutex);
    return std::any_of(s_open.begin(), s_open.end(),
                       [&](const OpenPackage& open) { return open.writing && open.root == rootName; });
}

uint32_t CloseContent(const std::string& rootName)
{
    std::unique_lock lock(s_mutex);
    const auto found = std::find_if(s_open.begin(), s_open.end(),
                                    [&](const OpenPackage& open) { return open.root == rootName; });
    if (found == s_open.end())
        return xam::kErrorNotFound;
    const OpenPackage open = *found;
    platform::UnmountFolder(rootName.c_str());
    if (!open.writing)
    {
        s_open.erase(found);
        return xam::kSuccess;
    }

    // It stays among the open ones meanwhile, which keeps everything else away from its folders.
    lock.unlock();
    const std::string fresh = open.folder + kNewSuffix;
    const bool isWhole = !open.failed && HasWrittenFiles(fresh) && platform::FlushFolder(fresh) &&
                         WriteInfo(fresh, kTypeSave, open.displayName);
    lock.lock();
    std::erase_if(s_open, [&](const OpenPackage& other) { return other.folder == open.folder; });
    if (!isWhole)
    {
        platform::DeleteTree(fresh);
        return xam::kErrorFunctionFailed;
    }
    return TakePlace(open.folder) ? xam::kSuccess : xam::kErrorAccessDenied;
}

uint32_t DeleteContent(uint32_t user, const XContentData& content)
{
    if (!xam::IsSignedIn(user))
        return xam::kErrorNoSuchUser;
    const std::string folder = FolderOf(content);
    if (folder.empty())
        return xam::kErrorInvalidParameter;
    if (content.contentType != kTypeSave)
        return xam::kErrorAccessDenied;
    std::lock_guard lock(s_mutex);
    if (IsOpen(folder))
        return xam::kErrorAccessDenied;
    Recover(folder);
    if (!platform::PathExists(folder))
        return xam::kErrorFileNotFound;
    // Moved away first, so that it's gone in one step. A .new that couldn't take its place goes too.
    const std::string dead = folder + kDeadSuffix;
    if (!platform::DeleteTree(folder + kNewSuffix) || !platform::DeleteTree(dead) ||
        !platform::MovePath(folder, dead))
        return xam::kErrorAccessDenied;
    platform::DeleteTree(dead);
    return xam::kSuccess;
}

uint32_t WriteThumbnail(uint32_t user, const XContentData& content, const void* thumbnail, uint32_t size)
{
    if (!xam::IsSignedIn(user))
        return xam::kErrorNoSuchUser;
    const std::string folder = FolderOf(content);
    if (folder.empty() || !thumbnail || !size || size > kThumbnailLimit)
        return xam::kErrorInvalidParameter;
    if (content.contentType != kTypeSave)
        return xam::kErrorAccessDenied;
    std::lock_guard lock(s_mutex);
    const bool writing = std::any_of(s_open.begin(), s_open.end(), [&](const OpenPackage& open) {
        return open.writing && open.folder == folder;
    });
    if (!writing)
        Recover(folder);
    const std::string target = writing ? folder + kNewSuffix : folder;
    if (!platform::PathExists(target))
        return xam::kErrorFileNotFound;
    return platform::WriteWholeFile(ThumbnailPath(target), thumbnail, size) ? xam::kSuccess : xam::kErrorAccessDenied;
}

uint32_t ReadThumbnail(const XContentData& content, void* thumbnail, uint32_t* size)
{
    const std::string folder = FolderOf(content);
    if (folder.empty() || !size)
        return xam::kErrorInvalidParameter;
    std::vector<uint8_t> image;
    {
        std::lock_guard lock(s_mutex);
        if (content.contentType == kTypeSave)
            Recover(folder);
        if (!platform::ReadWholeFile(ThumbnailPath(folder), &image) || image.empty())
            return xam::kErrorFileNotFound;
    }
    const uint32_t capacity = *size;
    *size = static_cast<uint32_t>(image.size());
    if (!thumbnail)
        return xam::kSuccess;
    if (capacity < image.size())
        return xam::kErrorInsufficientBuffer;
    std::memcpy(thumbnail, image.data(), image.size());
    return xam::kSuccess;
}

class ContentEnumerator : public xam::Enumerator
{
public:
    ContentEnumerator(uint32_t type, uint32_t perCall_) : perCall(perCall_)
    {
        std::lock_guard lock(s_mutex);
        if (type == kTypeSave)
            RecoverAll();
        const std::string parent = type == kTypeSave ? SavesFolder() : MarketplaceFolder();
        for (const std::string& folder : platform::Subfolders(parent))
        {
            const std::string path = parent + "\\" + folder;
            const std::string name = NameOfFolder(folder);
            if (folder.find('.') != std::string::npos || FolderOfName(name) != folder || !IsPackage(path))
                continue;
            XContentData content{};
            if (name.size() >= sizeof(content.fileName)) // the game needs the null
                continue;
            content.deviceId = kDevice;
            content.contentType = type;
            xam::CopyWide(ReadDisplayName(path), content.displayName, std::size(content.displayName));
            std::memcpy(content.fileName, name.data(), name.size());
            packages.push_back(content);
        }
    }

    uint32_t Next(void* buffer, uint32_t size, uint32_t* items) override
    {
        *items = 0;
        if (!buffer || size / sizeof(XContentData) < perCall)
            return xam::kErrorInsufficientBuffer;
        const size_t count = std::min<size_t>(perCall, packages.size() - next);
        if (!count)
            return xam::kErrorNoMoreFiles;
        std::memcpy(buffer, packages.data() + next, count * sizeof(XContentData));
        next += count;
        *items = static_cast<uint32_t>(count);
        return xam::kSuccess;
    }

private:
    const uint32_t perCall;
    std::vector<XContentData> packages;
    size_t next = 0;
};

// The packages of the other games, of which a PC has none.
class CrossTitleEnumerator : public xam::Enumerator
{
public:
    uint32_t Next(void*, uint32_t, uint32_t* items) override
    {
        *items = 0;
        return xam::kErrorNoMoreFiles;
    }
};
} // namespace

namespace xam
{
bool HasMarketplaceContent()
{
    const std::string parent = MarketplaceFolder();
    const std::vector<std::string> folders = platform::Subfolders(parent);
    return std::any_of(folders.begin(), folders.end(),
                       [&](const std::string& folder) { return IsPackage(parent + "\\" + folder); });
}

void NoteContentWriteFailed()
{
    std::lock_guard lock(s_mutex);
    for (OpenPackage& open : s_open)
        open.failed |= open.writing;
}
} // namespace xam

// 0x826F0910
uint32_t j_XamContentDelete(uint32_t userIndex, const void* content, XOverlapped* overlapped)
{
    return xam::FinishCall(overlapped, DeleteContent(userIndex, *static_cast<const XContentData*>(content)));
}

// 0x826F0918. Here a save that was written takes the place of the old one.
uint32_t j_XamContentClose(const char* rootName, XOverlapped* overlapped)
{
    if (!overlapped || !IsWriting(rootName))
        return xam::FinishCall(overlapped, CloseContent(rootName));
    const uint64_t call = xam::BeginCall(overlapped);
    platform::DoOnDiskThread(
        [call, root = std::string(rootName)]
        {
            xam::EndCall(call, CloseContent(root));
            IoThread_Kick(); // whose request it is
        });
    return xam::kErrorIoPending;
}

// 0x826F0928
uint32_t j_XamContentSetThumbnail(uint32_t userIndex, const void* content, const void* thumbnail, uint32_t size,
                                  void* overlapped)
{
    return xam::FinishCall(static_cast<XOverlapped*>(overlapped),
                           WriteThumbnail(userIndex, *static_cast<const XContentData*>(content), thumbnail, size));
}

// 0x826F0930. Without a buffer it only gives the size.
uint32_t XamContentGetThumbnail(uint32_t, const void* content, void* thumbnail, uint32_t* thumbnailSize,
                                void* overlapped)
{
    return xam::FinishCall(static_cast<XOverlapped*>(overlapped),
                           ReadThumbnail(*static_cast<const XContentData*>(content), thumbnail, thumbnailSize));
}

// 0x826F0938. Device 0 stands for any.
uint32_t j_XamContentCreateEnumerator(uint32_t userIndex, uint32_t deviceId, uint32_t contentType, uint32_t,
                                      uint32_t items, uint32_t* bufferSize, void** handle)
{
    if (!items || !handle || (contentType != kTypeSave && contentType != kTypeMarketplace))
        return xam::kErrorInvalidParameter;
    *handle = nullptr;
    if (contentType == kTypeSave && !xam::IsSignedIn(userIndex))
        return xam::kErrorNoSuchUser;
    if (deviceId && deviceId != kDevice)
        return kErrorDeviceNotConnected;
    if (bufferSize)
        *bufferSize = items * static_cast<uint32_t>(sizeof(XContentData));
    *handle = xam::MakeHandle(std::make_unique<ContentEnumerator>(contentType, items));
    return xam::kSuccess;
}

// 0x826F0940
uint32_t XamContentGetDeviceState(uint32_t deviceId, void* overlapped)
{
    return xam::FinishCall(static_cast<XOverlapped*>(overlapped),
                           deviceId == kDevice ? xam::kSuccess : kErrorDeviceNotConnected);
}

// 0x826F0948
uint32_t j_XamContentGetDeviceData(uint32_t deviceId, XDeviceData* data)
{
    *data = {};
    if (deviceId != kDevice)
        return kErrorDeviceNotConnected;
    uint64_t available = 0;
    platform::DiskSpace(platform::UserFolder(), &data->totalBytes, &available);
    data->deviceId = kDevice;
    data->deviceType = kDeviceHardDisk;
    data->freeBytes = std::min(available, kMostFreeBytes);
    xam::CopyWide(u"This PC", data->friendlyName, std::size(data->friendlyName));
    return xam::kSuccess;
}

// 0x826F0950. The size with the package's hash blocks, which the game compares with the free space.
uint32_t XContentCalculateSize(uint64_t size, uint32_t directories)
{
    constexpr uint32_t kBlock = 0x1000;
    constexpr uint32_t kHashesPerBlock = 170;
    const uint32_t table = ((directories * 64 + 0x103F) << 1) & 0xFFFFE000;
    const uint32_t data = (static_cast<uint32_t>(size) + kBlock - 1) & ~(kBlock - 1);
    const uint32_t blocks = (table + data) / kBlock;
    const uint32_t level0 = (blocks + kHashesPerBlock - 1) / kHashesPerBlock;
    const uint32_t level1 = level0 <= 1 ? 0 : (level0 + kHashesPerBlock - 1) / kHashesPerBlock;
    const uint32_t level2 = level1 <= 1 ? 0 : (level1 + kHashesPerBlock - 1) / kHashesPerBlock;
    return (2 * (level0 + level1 + level2) + blocks + 26) * kBlock;
}

// 0x826F09D0. The overlapped's result is the disposition too.
uint32_t XContentCreate(uint32_t userIndex, const char* rootName, const XContentData* content, uint32_t flags,
                        uint32_t* disposition, uint32_t* licenseMask, XOverlapped* overlapped)
{
    uint32_t answer = 0;
    const uint32_t error = OpenContent(userIndex, rootName, *content, flags, &answer);
    if (disposition)
        *disposition = answer;
    if (licenseMask)
        *licenseMask = error || content->contentType != kTypeMarketplace ? 0 : 0xFFFFFFFF;
    return xam::FinishCall(overlapped, error, answer);
}

// 0x826F0C10. XContentCrossTitleCreate: the enumeration below never finds one to open.
uint32_t ContentDatabase_vf2_helper_826F0C10(uint32_t, const char*, const XContentCrossTitleData*, uint32_t, uint32_t*,
                                           uint32_t*, uint32_t, uint32_t)
{
    return xam::kErrorPathNotFound;
}

// 0x826F0D58. XContentCreateCrossTitleEnumerator.
uint32_t ContentDatabase_vf2_helper_826F0D58(uint32_t userIndex, uint32_t, uint32_t contentType, uint32_t flags,
                                           uint32_t items, uint32_t* bufferSize, void** handle)
{
    constexpr uint32_t kTypePublisher = 3;
    if (contentType == kTypePublisher || flags || items != 1 || !handle)
        return xam::kErrorInvalidParameter;
    *handle = nullptr;
    if (bufferSize)
        *bufferSize = sizeof(XContentCrossTitleData);
    if (!xam::IsSignedIn(userIndex))
        return xam::kErrorNoSuchUser;
    *handle = xam::MakeHandle(std::make_unique<CrossTitleEnumerator>());
    return xam::kSuccess;
}

// 0x826F1128. XEnumerateCrossTitle.
uint32_t ContentDatabase_vf2_helper_826F1128(void* handle, XContentCrossTitleData* buffer, uint32_t size,
                                           uint32_t* items, XOverlapped* overlapped)
{
    if (!buffer || size != sizeof(XContentCrossTitleData))
        return xam::kErrorInvalidParameter;
    return XamEnumerate_thunk(handle, buffer, size, items, overlapped);
}
