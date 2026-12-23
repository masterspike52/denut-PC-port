#include "game/online_services.h"

#include <cstring>
#include <cwchar>

#include "core/memory.h"
#include "core/string_util.h"
#include "core/system_clock.h"
#include "game/profiles.h"
#include "game/session.h"
#include "libraries/xam.h"
#include "libraries/xnet.h"
#include "platform/platform.h"

namespace
{
constexpr int32_t kOnlineServicesIdle = 0;
constexpr int32_t kOnlineServicesListTitleFile = 1;
constexpr int32_t kOnlineServicesListingTitleFile = 2;
constexpr int32_t kOnlineServicesTitleFileListed = 3;
constexpr int32_t kOnlineServicesDownloadUserFile = 4;
constexpr int32_t kOnlineServicesDownloadingUserFile = 5;
constexpr int32_t kOnlineServicesUserFileDownloaded = 6;
constexpr int32_t kOnlineServicesFailed = 7;
constexpr int32_t kOnlineServicesClosed = 8;
constexpr int32_t kOnlineServicesDestroyed = 9;

constexpr uint32_t kSharedPlayer = 255;
constexpr uint32_t kSignedInToLive = 2;
constexpr int32_t kLocalPlayers = 4;
constexpr int32_t kMaxFailures = 4;
constexpr float kRetryDelay = 5.0f;
constexpr uint32_t kTimeoutMilliseconds = 20000;
constexpr uint32_t kTitleFileResultsSize = 1232;
constexpr uint32_t kTitleFileMaxResults = 16;
constexpr uint32_t kDownloadResultsSize = 20;
constexpr uint32_t kFileReady = 3;
constexpr uint32_t kPathLength = 261;
constexpr uint32_t kUserFileSeparators = 4;
constexpr uint32_t kFacilityPerTitle = 2;

// Inlined four times in the destructor and Group824C2EE0: deletes each entry and empties the list.
template <typename File>
void DeleteFiles(std::list<File*>& files)
{
    while (!files.empty())
    {
        delete files.front();
        files.pop_front();
    }
}

// Inlined in OnlineServices_GetFile: a whole match against name when set, else a case-blind match of path's end.
bool NameMatches(const OnlineUserFile* file, const wchar_t* name)
{
    if (!std::wcslen(name))
        return false;
    if (!file->name.empty())
        return file->name.compare(name) == 0;
    if (file->path.empty())
        return false;
    const wchar_t* const path = file->path.c_str();
    const size_t length = std::wcslen(path);
    const size_t nameLength = std::wcslen(name);
    if (length < nameLength)
        return false;
    return _wcsicmp(path + (length - nameLength), name) == 0;
}

// Inlined three times: the player has the multiplayer privilege.
bool HasMultiplayer(uint32_t index)
{
    const Profile* const player =
        index == kSharedPlayer ? g_session.players[0] : Profile_FindLocal(static_cast<int32_t>(index));
    return player && player->multiplayerPrivilege;
}

uint32_t NowMilliseconds()
{
    return static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds());
}

// The Xbox widens the 32-bit deadline before comparing it with the 64-bit clock.
bool TimedOut(uint32_t started)
{
    const uint64_t deadline = static_cast<uint32_t>(started + kTimeoutMilliseconds);
    return deadline <= SystemClock_GetInstance()->GetMilliseconds();
}

const char16_t* Wide16(const std::wstring& text)
{
    return reinterpret_cast<const char16_t*>(text.c_str());
}
} // namespace

// 0x824C35C8
OnlineTitleFile::OnlineTitleFile(const wchar_t* pattern, uint32_t player) : namePattern(pattern), playerIndex(player)
{
    results = static_cast<XStorageEnumerateResults*>(Mem_Alloc(kTitleFileResultsSize));
    if (results)
    {
        resultsSize = kTitleFileResultsSize;
        std::memset(results, 0, kTitleFileResultsSize);
    }
}

// 0x824C3678 is the deleting form: the destructor and Mem_Free.
// 0x824C36D0
OnlineTitleFile::~OnlineTitleFile()
{
    Mem_Free(results);
    results = nullptr;
}

// 0x824C3270. The data gets a spare zero byte past the file's size.
OnlineUserFile::OnlineUserFile(const std::wstring& name, uint64_t owner, uint32_t size, uint32_t player)
    : path(name), playerIndex(player), ownerXuid(owner)
{
    std::memset(unk0C, 0, sizeof(unk0C));
    contents = Mem_Alloc(size + 1);
    if (contents)
    {
        std::memset(contents, 0, size + 1);
        this->size = size;
    }
}

// 0x824C3348 is the deleting form: the destructor and Mem_Free.
// 0x824C33A0
OnlineUserFile::~OnlineUserFile()
{
    Mem_Free(contents);
    contents = nullptr;
}

// 0x824C2568
OnlineServices::OnlineServices() = default;

// 0x824C30D0
// 0x824C2740 is its deleting form.
OnlineServices::~OnlineServices()
{
    DeleteFiles(pendingUserFiles);
    DeleteFiles(finishedUserFiles);
    DeleteFiles(pendingTitleFiles);
    DeleteFiles(listedTitleFiles);
    currentDownload = nullptr;
    currentListing = nullptr;
    state = kOnlineServicesDestroyed;
}

// 0x8226C8B8
OnlineServices* OnlineServices_Get()
{
    static OnlineServices services;
    return &services;
}

// 0x8226C908. 4 while a file of listedTitleFiles is unfinished with isListed clear, 1 while currentListing or a file of
// pendingTitleFiles is unfinished, 0 when listedTitleFiles had an unfinished file, else 3.
uint32_t OnlineServices_GetTitleFileState(OnlineServices* online)
{
    if (online->state == kOnlineServicesClosed)
        return 4;
    bool waiting = false;
    for (const OnlineTitleFile* file : online->listedTitleFiles)
    {
        if (!file->ownerXuid)
        {
            if (!file->isListed)
                return 4;
            waiting = true;
        }
    }
    if (online->currentListing && !online->currentListing->ownerXuid)
        return 1;
    for (const OnlineTitleFile* file : online->pendingTitleFiles)
    {
        if (!file->ownerXuid)
            return 1;
    }
    return waiting ? 0 : 3;
}

// 0x824C3728. 2 while currentDownload or a file of pendingUserFiles is unfinished, 5 for an unfinished file of
// finishedUserFiles without isDownloaded.
uint32_t OnlineServices_GetUserFileState(OnlineServices* online)
{
    if (online->state == kOnlineServicesClosed)
        return 4;
    for (const OnlineUserFile* file : online->pendingUserFiles)
    {
        if (!file->ownerXuid)
            return 2;
    }
    if (online->currentDownload && !online->currentDownload->ownerXuid)
        return 2;
    for (const OnlineUserFile* file : online->finishedUserFiles)
    {
        if (!file->ownerXuid && !file->isDownloaded)
            return 5;
    }
    return 0;
}

// 0x824C38E0. Finds the unfinished file of finishedUserFiles the name matches; true with its data once it has some.
bool OnlineServices_GetFile(OnlineServices* online, const wchar_t* name, void** data, uint32_t* size)
{
    *data = nullptr;
    *size = 0;
    for (const OnlineUserFile* file : online->finishedUserFiles)
    {
        if (file->ownerXuid || !NameMatches(file, name))
            continue;
        if (!file->isDownloaded)
            return false;
        *data = file->contents;
        *size = file->size;
        return true;
    }
    return false;
}

// 0x824C2798. Lists the title's OSInfo files, downloads each one it finds, and retries 5 seconds after a failure.
void UsesStr_V_3i_OSInfo(OnlineServices* online)
{
    switch (online->state)
    {
    case kOnlineServicesIdle:
    {
        for (int32_t i = 0; i < kLocalPlayers; ++i)
        {
            if (online->failureCount && online->lastFailureTime + kRetryDelay >= SystemClock_GetInstance()->GetSeconds())
                continue;
            if (!HasMultiplayer(static_cast<uint32_t>(i)) || online->state == kOnlineServicesClosed)
                continue;
            uint32_t state = OnlineServices_GetTitleFileState(online);
            if (!state)
                state = OnlineServices_GetUserFileState(online);
            if (state != kFileReady)
                continue;
            if (online->failureCount >= kMaxFailures)
            {
                online->state = kOnlineServicesClosed;
                continue;
            }
            wchar_t pattern[kPathLength];
            std::swprintf(pattern, kPathLength - 1, L"*V%.3i.OSInfo", 4);
            pattern[kPathLength - 1] = 0;
            online->pendingTitleFiles.push_back(new OnlineTitleFile(pattern, static_cast<uint32_t>(i)));
        }
        if (!online->pendingUserFiles.empty())
            online->state = kOnlineServicesDownloadUserFile;
        else if (!online->pendingTitleFiles.empty())
            online->state = kOnlineServicesListTitleFile;
        return;
    }
    case kOnlineServicesListTitleFile:
        online->currentListing = online->pendingTitleFiles.front();
        online->pendingTitleFiles.pop_front();
        if (UsesStr_V_3i_OSInfo_helper_824C3408(online))
            online->state = kOnlineServicesListingTitleFile;
        return;
    case kOnlineServicesListingTitleFile:
    {
        OnlineTitleFile* const title = online->currentListing;
        if (title->overlapped.state != kErrorIoPending)
        {
            uint32_t result = 0;
            const uint32_t error = XGetOverlappedResult(&title->overlapped, &result, false);
            if (!error)
                online->state = kOnlineServicesTitleFileListed;
            else
                Group824C2EE0(online, 9, error);
            return;
        }
        if (!TimedOut(title->startTime))
            return;
        if (!XCancelOverlapped(&title->overlapped))
            delete title;
        online->currentListing = nullptr;
        Group824C2EE0(online, 12, 0);
        return;
    }
    case kOnlineServicesTitleFileListed:
    {
        OnlineTitleFile* const title = online->currentListing;
        const XStorageEnumerateResults* const results = title->results;
        if (results->returnedCount != results->totalCount)
        {
            Group824C2EE0(online, 10, 0);
            return;
        }
        for (int32_t i = 0; i < static_cast<int32_t>(results->returnedCount); ++i)
        {
            const XStorageFileInfo& info = results->files[i];
            online->pendingUserFiles.push_back(new OnlineUserFile(info.path, title->ownerXuid, info.installedSize, title->playerIndex));
        }
        title->isListed = 1;
        online->listedTitleFiles.push_front(title);
        online->currentListing = nullptr;
        online->state = kOnlineServicesIdle;
        return;
    }
    case kOnlineServicesDownloadUserFile:
        online->currentDownload = online->pendingUserFiles.front();
        online->pendingUserFiles.pop_front();
        if (UsesStr_V_3i_OSInfo_helper(online))
            online->state = kOnlineServicesDownloadingUserFile;
        return;
    case kOnlineServicesDownloadingUserFile:
    {
        OnlineUserFile* file = online->currentDownload;
        if (file->overlapped.state != kErrorIoPending)
        {
            uint32_t result = 0;
            const uint32_t error = XGetOverlappedResult(&file->overlapped, &result, true);
            if (!error && file->totalBytes == file->size)
            {
                file->downloadedSize = file->totalBytes;
                online->state = kOnlineServicesUserFileDownloaded;
                return;
            }
            Group824C2EE0(online, 2, error);
        }
        file = online->currentDownload;
        if (!file || !TimedOut(file->startTime))
            return;
        if (!XCancelOverlapped(&file->overlapped))
            delete file;
        online->currentDownload = nullptr;
        Group824C2EE0(online, 13, 0);
        return;
    }
    case kOnlineServicesUserFileDownloaded:
    {
        OnlineUserFile* const file = online->currentDownload;
        UsesStr_V_3i_OSInfo_helper_824C3AB8(file);
        online->finishedUserFiles.push_back(file);
        file->totalBytes = 0;
        std::memset(file->unk0C, 0, sizeof(file->unk0C));
        online->currentDownload = nullptr;
        online->state = kOnlineServicesIdle;
        return;
    }
    case kOnlineServicesFailed:
        online->failedResult = 0;
        online->failedError = 0;
        online->failedStep = 0;
        online->lastFailureTime = SystemClock_GetInstance()->GetSeconds();
        ++online->failureCount;
        online->state = kOnlineServicesIdle;
        return;
    default:
        return;
    }
}

// 0x824C2D88
bool UsesStr_V_3i_OSInfo_helper(OnlineServices* online)
{
    OnlineUserFile* const file = online->currentDownload;
    if (!file->contents)
    {
        Group824C2EE0(online, 3, 0);
        return false;
    }
    if (!HasMultiplayer(file->playerIndex))
    {
        Group824C2EE0(online, 6, 0);
        return false;
    }
    char16_t path[kPathLength];
    path[0] = 0;
    WString_CopyN(path, kPathLength, Wide16(file->path), kPathLength);
    path[kPathLength - 1] = 0;
    if (!Group824C3C58(file->playerIndex))
    {
        Group824C2EE0(online, 5, 0);
        return false;
    }
    const uint32_t error = ReplaySaving_util_82A04490(file->playerIndex, path, file->size, file->contents,
                                                      kDownloadResultsSize, &file->totalBytes, &file->overlapped);
    if (error != kErrorIoPending)
    {
        Group824C2EE0(online, 5, error);
        return false;
    }
    file->startTime = NowMilliseconds();
    return true;
}

// 0x824C2EE0. The Xbox also copies currentDownload's name into a buffer it never reads.
void Group824C2EE0(OnlineServices* online, uint32_t step, uint32_t error)
{
    online->failedResult = error;
    online->state = kOnlineServicesFailed;
    online->failedError = j_GetLastError();
    online->failedStep = step;
    delete online->currentDownload;
    online->currentDownload = nullptr;
    DeleteFiles(online->pendingUserFiles);
    DeleteFiles(online->finishedUserFiles);
    delete online->currentListing;
    online->currentListing = nullptr;
    DeleteFiles(online->pendingTitleFiles);
    DeleteFiles(online->listedTitleFiles);
}

// 0x824C3408. Builds the server path for the pattern, per user when ownerXuid is set, and starts listing it.
bool UsesStr_V_3i_OSInfo_helper_824C3408(OnlineServices* online)
{
    OnlineTitleFile* const title = online->currentListing;
    uint32_t pathLength = kPathLength;
    if (!title->resultsSize)
    {
        Group824C2EE0(online, 4, 0);
        return false;
    }
    if (!HasMultiplayer(title->playerIndex))
    {
        Group824C2EE0(online, 6, 0);
        return false;
    }
    char16_t pattern[kPathLength] = {};
    WString_CopyN(pattern, kPathLength, Wide16(title->namePattern), kPathLength - 1);
    if (!Group824C3C58(title->playerIndex))
    {
        Group824C2EE0(online, 1, 0);
        return false;
    }
    char16_t serverPath[kPathLength];
    uint32_t error = Group82A057D0(title->playerIndex, kFacilityPerTitle + (title->ownerXuid != 0), nullptr, 0, pattern,
                                   serverPath, &pathLength);
    if (error)
    {
        Group824C2EE0(online, 1, error);
        return false;
    }
    if (!Group824C3C58(title->playerIndex))
    {
        Group824C2EE0(online, 8, 0);
        return false;
    }
    error = UsesStr_V_3i_OSInfo_helper_82A04770(title->playerIndex, serverPath, 0, kTitleFileMaxResults, title->resultsSize,
                                                title->results, &title->overlapped);
    if (error != kErrorIoPending)
    {
        Group824C2EE0(online, 8, error);
        return false;
    }
    title->startTime = NowMilliseconds();
    return true;
}

// 0x824C3AB8. Turns the name's slashes into backslashes and keeps what follows its fourth backslash in name.
void UsesStr_V_3i_OSInfo_helper_824C3AB8(OnlineUserFile* file)
{
    file->isDownloaded = 1;
    if (std::wcschr(file->path.c_str(), L'/'))
    {
        // The Xbox leaves path[259] unset when the name is 259 characters or longer.
        wchar_t path[kPathLength] = {};
        std::wcsncpy(path, file->path.c_str(), kPathLength - 2);
        path[kPathLength - 1] = 0;
        for (wchar_t* c = path; *c; ++c)
        {
            if (*c == L'/')
                *c = L'\\';
        }
        file->path = path;
    }
    wchar_t name[kPathLength];
    std::wcsncpy(name, file->path.c_str(), kPathLength - 1);
    name[kPathLength - 1] = 0;
    size_t i = 0;
    for (uint32_t separators = 0; separators < kUserFileSeparators && name[i]; ++i)
    {
        if (name[i] == L'\\')
            ++separators;
    }
    file->name = name + i;
}

// 0x824C3C58
bool Group824C3C58(uint32_t player)
{
    if (player >= static_cast<uint32_t>(kLocalPlayers))
        return false;
    platform::SigninInfo info = {};
    return !platform::GetSigninInfo(player, 0, &info) && info.state == kSignedInToLive && g_ethernetConnected;
}
