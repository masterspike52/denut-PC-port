#include "xam/achievements.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "game/achievements.h"
#include "platform/platform.h"
#include "platform/system_ui.h"
#include "xam/content.h"
#include "xam/handles.h"
#include "xam/overlapped.h"
#include "xam/profile.h"
#include "xam/text.h"
#include "xam/xam.h"

namespace
{
constexpr uint32_t kMaxItems = 100;
constexpr uint32_t kFlagsOfAll = 0xE; // each achievement's flags in the game's configuration
constexpr uint32_t kFlagAchieved = 0x20000;
constexpr size_t kLabelLength = 33; // with the null
constexpr size_t kTextLength = 101;
constexpr uintptr_t kPointerLimit = uintptr_t{1} << 32;

// XACHIEVEMENT_DETAILS as the Xbox lays it out; the texts follow the array in the caller's buffer.
struct AchievementDetails
{
    uint32_t id;
    uint32_t label; // the addresses fit, as the game's heap lies below 4 GB
    uint32_t description;
    uint32_t unachieved;
    uint32_t imageId;
    uint32_t score;
    uint32_t timeLow; // of the unlock, known only for one written online
    uint32_t timeHigh;
    uint32_t flags; // 0x20
};
static_assert(sizeof(AchievementDetails) == 36);

struct AchievementWrite // XUSER_ACHIEVEMENT
{
    uint32_t user;
    uint32_t id;
};

constexpr uint32_t kItemSize =
    static_cast<uint32_t>(sizeof(AchievementDetails) + sizeof(char16_t) * (kLabelLength + 2 * kTextLength));

// Those of the DLC show once it's there, or when the player has one already.
bool IsListed(uint32_t user, uint32_t id, bool withDlc)
{
    return id <= xam::kOwnAchievementCount || withDlc || xam::HasAchievement(user, id);
}

uint32_t PlaceText(std::u16string_view text, size_t capacity, char16_t** at)
{
    char16_t* const start = *at;
    const size_t length = std::min(text.size(), capacity - 1);
    std::copy_n(text.data(), length, start);
    start[length] = 0;
    *at += length + 1;
    const auto address = reinterpret_cast<uintptr_t>(start);
    return address < kPointerLimit ? static_cast<uint32_t>(address) : 0;
}

class AchievementEnumerator : public xam::Enumerator
{
public:
    AchievementEnumerator(uint32_t user_, uint32_t start, uint32_t perCall_) : user(user_), perCall(perCall_)
    {
        const bool withDlc = xam::HasMarketplaceContent();
        for (uint32_t id = 1; id <= xam::kAchievementCount; ++id)
        {
            if (IsListed(user, id, withDlc))
                ids.push_back(id);
        }
        next = std::min<size_t>(start, ids.size());
    }

    uint32_t Next(void* buffer, uint32_t size, uint32_t* items) override
    {
        *items = 0;
        if (!buffer || size < perCall * kItemSize)
            return xam::kErrorInsufficientBuffer;
        const auto count = static_cast<uint32_t>(std::min<size_t>(perCall, ids.size() - next));
        if (!count)
            return xam::kErrorNoMoreFiles;
        std::memset(buffer, 0, size);
        auto* const details = static_cast<AchievementDetails*>(buffer);
        auto* text = reinterpret_cast<char16_t*>(details + count);
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint32_t id = ids[next++];
            const xam::AchievementInfo& info = *xam::FindAchievement(id);
            AchievementDetails& entry = details[i];
            entry.id = id;
            entry.label = PlaceText(info.name, kLabelLength, &text);
            entry.description = PlaceText(info.earned, kTextLength, &text);
            entry.unachieved = PlaceText(info.howTo, kTextLength, &text);
            entry.imageId = id;
            entry.score = info.score;
            entry.flags = kFlagsOfAll | (xam::HasAchievement(user, id) ? kFlagAchieved : 0);
        }
        *items = count;
        return xam::kSuccess;
    }

private:
    const uint32_t user;
    const uint32_t perCall;
    std::vector<uint32_t> ids;
    size_t next = 0;
};

std::u16string ScoreText(uint32_t score)
{
    return xam::ToUtf16(std::to_string(score) + "G");
}
} // namespace

namespace xam
{
std::string AchievementImage(uint32_t id)
{
    return platform::HostPath(("GAME:\\achievements\\" + std::to_string(id) + ".png").c_str());
}
} // namespace xam

// 0x826EFCD0. The game writes every achievement a save has each time it's loaded, so only a new one pops up.
uint32_t XUserWriteAchievements(uint32_t count, const void* achievements, XOverlapped* overlapped)
{
    const auto* const writes = static_cast<const AchievementWrite*>(achievements);
    uint32_t error = xam::kSuccess;
    for (uint32_t i = 0; i < count; ++i)
    {
        const xam::AchievementInfo* const info = xam::FindAchievement(writes[i].id);
        if (!xam::IsSignedIn(writes[i].user))
            error = xam::kErrorNoSuchUser;
        else if (!info)
            error = xam::kErrorInvalidParameter;
        else if (xam::EarnAchievement(writes[i].user, writes[i].id))
            platform::ShowToast(u"Achievement unlocked", ScoreText(info->score) + u" - " + info->name,
                                xam::AchievementImage(writes[i].id));
    }
    return xam::FinishCall(overlapped, error);
}

// 0x826F0038
uint32_t XUserCreateAchievementEnumerator(uint32_t titleId, uint32_t userIndex, uint64_t xuid, uint32_t,
                                          uint32_t startingIndex, uint32_t items, uint32_t* bufferSize, void** handle)
{
    if (!items || items > kMaxItems || !handle)
        return xam::kErrorInvalidParameter;
    *handle = nullptr;
    if (!xam::IsSignedIn(userIndex))
        return xam::kErrorNoSuchUser;
    if ((titleId && titleId != xam::kTitleId) || (xuid && xuid != xam::UserXuid(userIndex)))
        return xam::kErrorNotFound;
    if (bufferSize)
        *bufferSize = items * kItemSize;
    *handle = xam::MakeHandle(std::make_unique<AchievementEnumerator>(userIndex, startingIndex, items));
    return xam::kSuccess;
}

// 0x826F0660
uint32_t XamShowAchievementsUI_thunk(uint32_t userIndex)
{
    if (!xam::IsSignedIn(userIndex))
        return xam::kErrorNoSuchUser;
    if (!xam::BeginSystemUI())
        return xam::kErrorAccessDenied;
    const bool withDlc = xam::HasMarketplaceContent();
    std::vector<platform::AchievementRow> rows;
    uint32_t score = 0;
    uint32_t total = 0;
    for (uint32_t id = 1; id <= xam::kAchievementCount; ++id)
    {
        if (!IsListed(userIndex, id, withDlc))
            continue;
        const xam::AchievementInfo& info = *xam::FindAchievement(id);
        platform::AchievementRow row;
        row.name = info.name;
        row.score = info.score;
        row.earned = xam::HasAchievement(userIndex, id);
        row.description = row.earned ? info.earned : info.howTo;
        row.image = xam::AchievementImage(id);
        total += info.score;
        score += row.earned ? info.score : 0;
        rows.push_back(std::move(row));
    }
    const std::u16string title = xam::ToUtf16(xam::UserName(userIndex)) + u" - " +
                                 xam::ToUtf16(std::to_string(score)) + u" of " + ScoreText(total);
    platform::ShowAchievementList(title, std::move(rows), xam::EndSystemUI);
    return xam::kSuccess;
}
