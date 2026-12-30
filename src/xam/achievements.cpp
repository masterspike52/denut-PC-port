#include "xam/achievements.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "game/achievements.h"
#include "guide.h"
#include "platform/low_address.h"
#include "platform/platform.h"
#include "xam/content.h"
#include "xam/handles.h"
#include "xam/overlapped.h"
#include "xam/profile.h"
#include "xam/xam.h"

namespace
{
constexpr uint32_t kMaxItems = 100;
constexpr uint32_t kFlagsOfAll = 0xE; // each achievement's flags in the game's configuration
constexpr uint32_t kFlagAchieved = 0x20000;
constexpr size_t kLabelLength = 33; // with the null
constexpr size_t kTextLength = 101;

// XACHIEVEMENT_DETAILS as the Xbox lays it out; the texts follow the array in the caller's buffer.
struct AchievementDetails
{
    uint32_t id;
    uint32_t label; // the addresses fit, as the game's heap lies in the low range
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

uint32_t PlaceText(std::u16string_view text, size_t capacity, char16_t** at)
{
    char16_t* const start = *at;
    const size_t length = std::min(text.size(), capacity - 1);
    std::copy_n(text.data(), length, start);
    start[length] = 0;
    *at += length + 1;
    return platform::IsLowPointer(start) ? platform::LowAddress(start) : 0;
}

class AchievementEnumerator : public xam::Enumerator
{
public:
    AchievementEnumerator(uint32_t user, uint32_t start, uint32_t perCall_)
        : perCall(perCall_), listed(xam::ListedAchievements(user)), next(std::min<size_t>(start, listed.size()))
    {
    }

    uint32_t Next(void* buffer, uint32_t size, uint32_t* items) override
    {
        *items = 0;
        if (!buffer || size < perCall * kItemSize)
            return xam::kErrorInsufficientBuffer;
        const auto count = static_cast<uint32_t>(std::min<size_t>(perCall, listed.size() - next));
        if (!count)
            return xam::kErrorNoMoreFiles;
        std::memset(buffer, 0, size);
        auto* const details = static_cast<AchievementDetails*>(buffer);
        auto* text = reinterpret_cast<char16_t*>(details + count);
        for (uint32_t i = 0; i < count; ++i)
        {
            const xam::ListedAchievement& achievement = listed[next++];
            const xam::AchievementInfo& info = *achievement.info;
            AchievementDetails& entry = details[i];
            entry.id = achievement.id;
            entry.label = PlaceText(info.name, kLabelLength, &text);
            entry.description = PlaceText(info.earned, kTextLength, &text);
            entry.unachieved = PlaceText(info.howTo, kTextLength, &text);
            entry.imageId = achievement.id;
            entry.score = info.score;
            entry.flags = kFlagsOfAll | (achievement.isEarned ? kFlagAchieved : 0);
        }
        *items = count;
        return xam::kSuccess;
    }

private:
    const uint32_t perCall;
    const std::vector<xam::ListedAchievement> listed;
    size_t next;
};
} // namespace

namespace xam
{
std::vector<ListedAchievement> ListedAchievements(uint32_t user)
{
    std::vector<ListedAchievement> listed;
    const bool withDlc = HasMarketplaceContent();
    for (uint32_t id = 1; id <= kAchievementCount; ++id)
    {
        ListedAchievement achievement{id, FindAchievement(id), false, 0};
        achievement.isEarned = HasAchievement(user, id, &achievement.earnedAt);
        if (id <= kOwnAchievementCount || withDlc || achievement.isEarned)
            listed.push_back(achievement);
    }
    return listed;
}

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
        if (!xam::IsSignedIn(writes[i].user))
            error = xam::kErrorNoSuchUser;
        else if (!xam::FindAchievement(writes[i].id))
            error = xam::kErrorInvalidParameter;
        else if (xam::EarnAchievement(writes[i].user, writes[i].id))
            rexglue_guide::AchievementUnlocked(writes[i].id);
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
    rexglue_guide::ShowAchievements(xam::EndSystemUI);
    return xam::kSuccess;
}
