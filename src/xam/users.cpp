#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <map>
#include <mutex>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "assets/json.h"
#include "game/achievements.h"
#include "game/objects.h"
#include "libraries/xam.h"
#include "platform/platform.h"
#include "platform/storage.h"
#include "xam/overlapped.h"
#include "xam/profile.h"
#include "xam/xam.h"

namespace
{
using assets::Json;

constexpr uint32_t kSignedInLocally = 1;
constexpr uint32_t kSignedInToLive = 2;
constexpr size_t kNameLength = 15;
constexpr const char* kDefaultName = "Player";
constexpr uint64_t kOfflineXuid = 0xE000000000000000; // the top half byte of every offline XUID
constexpr uint64_t kXuidNumber = 0x0000FFFFFFFFFFFF;

constexpr uint32_t kSettingYAxisInversion = 0x10040002;     // XPROFILE_GAMER_YAXIS_INVERSION
constexpr uint32_t kSettingControllerVibration = 0x10040003; // XPROFILE_OPTION_CONTROLLER_VIBRATION
constexpr int32_t kVibrationOn = 3;
constexpr uint32_t kMaxSettings = 32;
constexpr uint32_t kSourceNoValue = 0; // XUSER_PROFILE_SOURCE
constexpr uint32_t kSourceDefault = 1;

struct LocalPlayer
{
    std::string name = kDefaultName;
    uint64_t xuid = 0;
    bool invertY = false;
    bool vibration = true;
    std::vector<uint64_t> muted;
    std::map<uint32_t, uint64_t> achievements; // when each was earned, in 100 ns units since 1601
    std::vector<uint32_t> gamerPictures;

    std::map<uint32_t, uint32_t> contexts; // these two last as long as the game runs
    std::map<uint32_t, std::vector<uint8_t>> properties;
};

// Of the online service. It stands in for the profile's name and XUID, but is never saved with them.
struct OnlinePlayer
{
    std::string name;
    uint64_t xuid = 0; // 0 for none
    bool isOnline = false;

    bool operator==(const OnlinePlayer&) const = default;
};

std::mutex s_mutex;

std::string ProfilePath()
{
    return platform::UserFolder() + "\\profile.json";
}

std::string HexOf(uint64_t value)
{
    char text[24];
    std::snprintf(text, sizeof(text), "0x%016llX", static_cast<unsigned long long>(value));
    return text;
}

bool ParseHex(const Json& value, uint64_t* out)
{
    const std::string& text = value.Text();
    if (value.GetKind() != Json::Kind::String || !(text.starts_with("0x") || text.starts_with("0X")))
        return false;
    const char* const end = text.data() + text.size();
    const auto result = std::from_chars(text.data() + 2, end, *out, 16);
    return result.ec == std::errc() && result.ptr == end;
}

// What the game's fonts and its 16-byte name fields can hold.
std::string CleanName(std::string_view text)
{
    std::string name;
    for (const char c : text)
    {
        if (c >= ' ' && c <= '~' && name.size() < kNameLength)
            name += c;
    }
    return name.empty() ? kDefaultName : name;
}

uint64_t NewXuid()
{
    std::random_device random;
    const uint64_t number = (uint64_t{random()} << 32 | random()) & kXuidNumber;
    return kOfflineXuid | (number ? number : 1);
}

void SavePlayer(const LocalPlayer& player)
{
    Json file = Json::Object();
    file.Set("name", Json::String(player.name));
    file.Set("xuid", Json::String(HexOf(player.xuid)));
    file.Set("invertY", Json::Bool(player.invertY));
    file.Set("vibration", Json::Bool(player.vibration));
    Json& muted = file.Set("muted", Json::Array());
    for (const uint64_t xuid : player.muted)
        muted.Add(Json::String(HexOf(xuid)));
    Json& pictures = file.Set("gamerPictures", Json::Array());
    for (const uint32_t id : player.gamerPictures)
        pictures.Add(Json::Unsigned(id));
    Json& achievements = file.Set("achievements", Json::Array());
    for (const auto& [id, time] : player.achievements)
    {
        Json entry = Json::Object();
        entry.Set("id", Json::Unsigned(id));
        entry.Set("time", Json::Unsigned(time));
        achievements.Add(std::move(entry));
    }
    // Loading a save can earn many achievements at once, of which only the last text has to reach the disk.
    static std::mutex lock;
    static std::string unwritten;
    const std::lock_guard guard(lock);
    const bool isAsked = !unwritten.empty();
    unwritten = file.Dump();
    if (isAsked)
        return;
    platform::DoOnDiskThread(
        []
        {
            std::string text;
            {
                const std::lock_guard taking(lock);
                text.swap(unwritten);
            }
            platform::WriteWholeFile(ProfilePath(), text.data(), text.size());
        });
}

void ReadPlayer(const Json& file, LocalPlayer* player)
{
    if (const Json* const name = file.Find("name"); name && name->GetKind() == Json::Kind::String)
        player->name = CleanName(name->Text());
    if (const Json* const xuid = file.Find("xuid"))
        ParseHex(*xuid, &player->xuid);
    if (const Json* const invertY = file.Find("invertY"))
        invertY->GetBool(&player->invertY);
    if (const Json* const vibration = file.Find("vibration"))
        vibration->GetBool(&player->vibration);
    if (const Json* const muted = file.Find("muted"); muted && muted->GetKind() == Json::Kind::Array)
    {
        for (size_t i = 0; i < muted->Count(); ++i)
        {
            uint64_t xuid = 0;
            if (ParseHex(muted->At(i), &xuid))
                player->muted.push_back(xuid);
        }
    }
    if (const Json* const pictures = file.Find("gamerPictures"); pictures && pictures->GetKind() == Json::Kind::Array)
    {
        for (size_t i = 0; i < pictures->Count(); ++i)
        {
            uint64_t id = 0;
            if (pictures->At(i).GetUnsigned(&id))
                player->gamerPictures.push_back(static_cast<uint32_t>(id));
        }
    }
    const Json* const achievements = file.Find("achievements");
    if (!achievements || achievements->GetKind() != Json::Kind::Array)
        return;
    for (size_t i = 0; i < achievements->Count(); ++i)
    {
        const Json& entry = achievements->At(i);
        if (entry.GetKind() != Json::Kind::Object)
            continue;
        const Json* const id = entry.Find("id");
        const Json* const time = entry.Find("time");
        uint64_t number = 0;
        uint64_t earned = 0;
        if (id && id->GetUnsigned(&number) && time && time->GetUnsigned(&earned))
            player->achievements[static_cast<uint32_t>(number)] = earned;
    }
}

LocalPlayer LoadPlayer()
{
    LocalPlayer player;
    const std::string path = ProfilePath();
    std::vector<uint8_t> text;
    if (platform::ReadWholeFile(path, &text))
    {
        Json file;
        std::string why;
        if (Json::Parse({reinterpret_cast<const char*>(text.data()), text.size()}, &file, &why) &&
            file.GetKind() == Json::Kind::Object)
        {
            ReadPlayer(file, &player);
        }
        else
        {
            // Kept for whoever edited it, as the new one takes its place.
            platform::DeleteTree(path + ".broken");
            platform::MovePath(path, path + ".broken");
        }
    }
    if (!player.xuid)
    {
        player.xuid = NewXuid();
        SavePlayer(player);
    }
    return player;
}

// With s_mutex held. Read from the file once.
LocalPlayer& ThePlayer()
{
    static LocalPlayer player = LoadPlayer();
    return player;
}

// With s_mutex held too.
OnlinePlayer& TheOnlinePlayer()
{
    static OnlinePlayer player;
    return player;
}

// As the game is to know them.
OnlinePlayer KnownPlayer()
{
    std::lock_guard lock(s_mutex);
    const OnlinePlayer& online = TheOnlinePlayer();
    return online.xuid ? online : OnlinePlayer{ThePlayer().name, ThePlayer().xuid, false};
}
} // namespace

namespace xam
{
bool IsSignedIn(uint32_t user)
{
    return user == 0;
}

uint64_t UserXuid(uint32_t user)
{
    return IsSignedIn(user) ? KnownPlayer().xuid : 0;
}

std::string UserName(uint32_t user)
{
    return IsSignedIn(user) ? KnownPlayer().name : std::string();
}

void SetOnlinePlayer(const std::string& name, uint64_t xuid, bool isOnline)
{
    const OnlinePlayer player = xuid ? OnlinePlayer{CleanName(name), xuid, isOnline} : OnlinePlayer{};
    {
        std::lock_guard lock(s_mutex);
        if (std::exchange(TheOnlinePlayer(), player) == player)
            return;
    }
    PostNotification(kNotifySignInChanged, 1);
    PostNotification(kNotifyOnlineChanged, player.isOnline ? kOnlineEstablished : kOnlineDisconnected);
}

bool IsMuted(uint64_t xuid)
{
    std::lock_guard lock(s_mutex);
    const std::vector<uint64_t>& muted = ThePlayer().muted;
    return std::find(muted.begin(), muted.end(), xuid) != muted.end();
}

std::vector<UserContext> UserContexts(uint32_t user)
{
    std::vector<UserContext> out;
    if (!IsSignedIn(user))
        return out;
    std::lock_guard lock(s_mutex);
    for (const auto& [id, value] : ThePlayer().contexts)
        out.push_back({id, value});
    return out;
}

std::vector<UserProperty> UserProperties(uint32_t user)
{
    std::vector<UserProperty> out;
    if (!IsSignedIn(user))
        return out;
    std::lock_guard lock(s_mutex);
    for (const auto& [id, value] : ThePlayer().properties)
        out.push_back({id, value});
    return out;
}

bool HasAchievement(uint32_t user, uint32_t id, uint64_t* earnedAt)
{
    if (!IsSignedIn(user))
        return false;
    std::lock_guard lock(s_mutex);
    const auto& achievements = ThePlayer().achievements;
    const auto found = achievements.find(id);
    if (earnedAt)
        *earnedAt = found == achievements.end() ? 0 : found->second;
    return found != achievements.end();
}

bool EarnAchievement(uint32_t user, uint32_t id)
{
    if (!IsSignedIn(user))
        return false;
    std::lock_guard lock(s_mutex);
    LocalPlayer& player = ThePlayer();
    if (!player.achievements.try_emplace(id, platform::SystemTime()).second)
        return false;
    SavePlayer(player);
    return true;
}
} // namespace xam

namespace platform
{
uint32_t GetSigninInfo(uint32_t index, uint32_t, SigninInfo* info)
{
    *info = {};
    if (!xam::IsSignedIn(index))
        return kNoSuchUser;
    const OnlinePlayer player = KnownPlayer();
    info->xuid = player.xuid;
    info->state = player.isOnline ? kSignedInToLive : kSignedInLocally;
    std::snprintf(info->name, sizeof(info->name), "%s", player.name.c_str());
    return 0;
}
} // namespace platform

// 0x821CB3A8
uint32_t j_XamUserGetSigninState(uint32_t userIndex)
{
    platform::SigninInfo info;
    return platform::GetSigninInfo(userIndex, 0, &info) ? 0 : info.state;
}

// 0x826EFE80
uint32_t j_XamUserGetName(uint32_t userIndex, char* name, uint32_t size)
{
    if (!size)
        return xam::kErrorInvalidParameter;
    std::snprintf(name, size, "%s", xam::UserName(userIndex).c_str());
    return xam::IsSignedIn(userIndex) ? xam::kSuccess : xam::kErrorNoSuchUser;
}

// 0x826F00C0
uint32_t XUserGetXUID(uint32_t userIndex, uint64_t* xuid)
{
    *xuid = xam::UserXuid(userIndex);
    return xam::IsSignedIn(userIndex) ? xam::kSuccess : xam::kErrorNoSuchUser;
}

// 0x82A03E60. The game reads two settings of the controller; any other comes back without a value.
uint32_t XUserReadProfileSettings(uint32_t titleId, uint32_t userIndex, uint32_t count, const uint32_t* settingIds,
                                  uint32_t* bufferSize, void* results, XOverlapped* overlapped)
{
    if (!count || count > kMaxSettings || !settingIds || !bufferSize || (!results && *bufferSize) ||
        (titleId && titleId != xam::kTitleId))
        return xam::kErrorInvalidParameter;
    const uint32_t needed =
        static_cast<uint32_t>(sizeof(XUserReadProfileSettingResult) + count * sizeof(XUserProfileSetting));
    if (!results || *bufferSize < needed)
    {
        *bufferSize = needed;
        return xam::kErrorInsufficientBuffer;
    }
    if (!xam::IsSignedIn(userIndex))
        return xam::FinishCall(overlapped, xam::kErrorNoSuchUser);

    std::memset(results, 0, needed);
    auto* const result = static_cast<XUserReadProfileSettingResult*>(results);
    auto* const settings = reinterpret_cast<XUserProfileSetting*>(result + 1);
    result->count = count;
    result->settings = settings;
    {
        std::lock_guard lock(s_mutex);
        const LocalPlayer& player = ThePlayer();
        for (uint32_t i = 0; i < count; ++i)
        {
            XUserProfileSetting& setting = settings[i];
            setting.user = userIndex;
            setting.settingId = settingIds[i];
            setting.type = static_cast<uint8_t>(settingIds[i] >> 28);
            setting.source = kSourceDefault;
            if (settingIds[i] == kSettingYAxisInversion)
                setting.value.i32 = player.invertY ? 1 : 0;
            else if (settingIds[i] == kSettingControllerVibration)
                setting.value.i32 = player.vibration ? kVibrationOn : 0;
            else
                setting.source = kSourceNoValue;
        }
    }
    return xam::FinishCall(overlapped, xam::kSuccess);
}

// 0x826EFD50. XUserSetContextEx.
uint32_t Presence_util_826EFD50(uint32_t userIndex, uint32_t id, uint32_t value, XOverlapped* overlapped)
{
    if (!xam::IsSignedIn(userIndex))
        return xam::FinishCall(overlapped, xam::kErrorNoSuchUser);
    {
        std::lock_guard lock(s_mutex);
        ThePlayer().contexts[id] = value;
    }
    return xam::FinishCall(overlapped, xam::kSuccess);
}

// 0x826EFDE0. XUserSetContext.
uint32_t SharedVf0_util_826EFDE0(uint32_t userIndex, uint32_t id, uint32_t value)
{
    return Presence_util_826EFD50(userIndex, id, value, nullptr);
}

// 0x826EFDE8. XUserSetPropertyEx.
uint32_t Presence_util_826EFDE8(uint32_t userIndex, uint32_t id, uint32_t size, const void* value,
                                XOverlapped* overlapped)
{
    if (!xam::IsSignedIn(userIndex))
        return xam::FinishCall(overlapped, xam::kErrorNoSuchUser);
    const auto* const bytes = static_cast<const uint8_t*>(value);
    {
        std::lock_guard lock(s_mutex);
        ThePlayer().properties[id].assign(bytes, bytes + size);
    }
    return xam::FinishCall(overlapped, xam::kSuccess);
}

// 0x82C523B8. XUserMuteListQuery; the Xbox sends it to the Live library as message 0x5800E.
uint32_t XMsgInProcessCall_wrapper_82C523B8(uint32_t, uint64_t xuid, int32_t* onList)
{
    *onList = xam::IsMuted(xuid) ? 1 : 0;
    return xam::kSuccess;
}

// 0x826F0020. XUserAwardGamerPicture. A PC has nowhere to pick one, so the profile only remembers it.
uint32_t XamWriteGamerTile_thunk(uint32_t userIndex, uint32_t tile, uint32_t, XOverlapped* overlapped)
{
    if (!xam::IsSignedIn(userIndex))
        return xam::FinishCall(overlapped, xam::kErrorNoSuchUser);
    {
        std::lock_guard lock(s_mutex);
        LocalPlayer& player = ThePlayer();
        std::vector<uint32_t>& pictures = player.gamerPictures;
        if (std::find(pictures.begin(), pictures.end(), tile) == pictures.end())
        {
            pictures.push_back(tile);
            SavePlayer(player);
        }
    }
    return xam::FinishCall(overlapped, xam::kSuccess);
}
