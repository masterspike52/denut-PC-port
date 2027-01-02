#include "game/profiles.h"

#include <cstring>
#include <initializer_list>

#include "core/memory.h"
#include "core/system_clock.h"
#include "game/game_globals.h"
#include "game/game_state.h"
#include "game/multiplayer.h"
#include "game/session.h"
#include "libraries/xam.h"
#include "platform/platform.h"

std::atomic<int32_t> g_savesInFlight;          // 0x82D8CCF0
uint8_t g_haveSignInsBeenPolled;               // 0x82E1AA9A
uint8_t g_isSignOutPending;                    // 0x82E1AA9B
uint8_t g_haveVoiceRightsChanged;              // 0x82E1AABA
uint32_t g_nextProfileKey;                     // 0x82E1AAD0
void* g_systemListener;                        // 0x82E1AAD4
uint64_t g_signOutStartTime;                   // 0x82E1AAD8
std::map<uint32_t, Profile*> g_allProfiles;    // 0x82E293BC
std::map<uint32_t, Profile*> g_localProfiles;  // 0x82E293DC
std::map<uint32_t, Profile*> g_aiProfiles;     // 0x82E293FC
std::map<uint32_t, Profile*> g_remoteProfiles; // 0x82E2941C

namespace
{
constexpr uint32_t kNotSignedIn = 0;
constexpr uint32_t kSignedInToLive = 2;
constexpr uint32_t kGuestFlag = 2; // XUSER_INFO_FLAG_GUEST
constexpr uint32_t kNoSponsor = 4;
constexpr uint32_t kPrivilegeMultiplayer = 0xFE;         // XPRIVILEGE_MULTIPLAYER_SESSIONS
constexpr uint32_t kPrivilegeCommunications = 0xFC;      // XPRIVILEGE_COMMUNICATIONS
constexpr uint32_t kPrivilegeProfileViewing = 0xF9;      // XPRIVILEGE_PROFILE_VIEWING
constexpr uint32_t kPrivilegeProfileViewingFriends = 0xF8;
constexpr uint32_t kPrivilegeUserContent = 0xF7;         // XPRIVILEGE_USER_CREATED_CONTENT
constexpr uint32_t kPrivilegeUserContentFriends = 0xF6;
constexpr uint64_t kSignOutGraceMs = 1980;
constexpr uint64_t kSystemNotifications = 1; // XNOTIFY_SYSTEM
constexpr uint32_t kMuteListChanged = 17;    // XN_SYS_MUTELISTCHANGED

// 0 when the full privilege is granted, 1 for friends only, 2 for neither or a failed check.
int32_t PrivilegeLevel(uint32_t index, uint32_t full, uint32_t friendsOnly)
{
    bool granted = false;
    if (platform::CheckPrivilege(index, full, &granted) != 0)
        return 2;
    if (granted)
        return 0;
    if (platform::CheckPrivilege(index, friendsOnly, &granted) != 0)
        return 2;
    return granted ? 1 : 2;
}
const auto kNoHandle = reinterpret_cast<void*>(static_cast<intptr_t>(-1));
constexpr uint32_t kLocalPlayerFlag = 37; // set in flag set 0 of every new local player
} // namespace

// 0x822ED480
ProfileVolatileData* BitArray_Create(uint32_t bits)
{
    const uint32_t bytes = (bits + 7) >> 3;
    const uint32_t size = sizeof(ProfileVolatileData) + ((bytes + 3) & ~3u);
    auto* array = static_cast<ProfileVolatileData*>(Mem_AllocZeroed(size));
    if (array)
    {
        array->bitCount = bits;
        array->size = bytes;
        array->data = reinterpret_cast<uint8_t*>(array + 1);
    }
    return array;
}

// 0x822ED4E8. The whole bytes between are always read from the array's second one, right only while first is under 8.
bool BitArray_IsRangeSet(const ProfileVolatileData* array, uint32_t first, uint32_t end)
{
    const uint32_t firstByte = first >> 3;
    const uint32_t endByte = end >> 3;
    const uint32_t endMask = 0xFFu >> (8 - (end & 7));
    const uint32_t firstMask = (0xFFu << (first & 7)) & 0xFF;
    const uint8_t* const data = array->data;
    if (firstByte == endByte)
        return (data[firstByte] & endMask & firstMask) == (endMask & firstMask);
    if ((data[firstByte] & firstMask) != firstMask || (endMask && (data[endByte] & endMask) != endMask))
        return false;
    const uint8_t* byte = data + 1;
    for (uint32_t i = firstByte + 1; i < endByte; ++i, ++byte)
    {
        if (*byte != 0xFF)
            return false;
    }
    return true;
}

// 0x826C8F08
Profile::Profile(int32_t local, int32_t ai, int32_t pad, uint64_t id, const ProfileCreateArg& arg,
                 const std::string& name, int32_t multiplayer, bool guest, int32_t sponsor, int32_t userContent, int32_t profileViewing, bool signedOut,
                 bool communicationsBlocked)
    : isLocal(static_cast<uint8_t>(local)), userName(name), xuid(id), netAddress(arg)
{
    isAI = static_cast<uint8_t>(ai);
    isAlive = 1;
    profileKey = g_nextProfileKey++;
    multiplayerPrivilege = multiplayer;
    padIndex = pad;
    isGuest = guest;
    sponsorPad = sponsor;
    userContentPrivilege = userContent;
    profileViewingPrivilege = profileViewing;
    lacksCommunications = communicationsBlocked;
    remoteHasGamercard = 0;
    referenceCount = 1;
    hasRequestedSkill = 0;
    skillRequest = 0;
    isSignedOut = signedOut;
    for (int i = 0; i < 5; ++i)
    {
        skillMu[i] = 0.0f;
        skillGames[i] = 0;
        skillSigma[i] = 0.0f;
    }
}

// 0x826C8CD0. The last reference takes the profile out of its map; nothing frees it here.
void Profile::Release()
{
    if (--referenceCount)
        return;

    std::map<uint32_t, Profile*>* profiles = &g_remoteProfiles;
    if (isLocal)
    {
        if (lacksCommunications)
            g_haveVoiceRightsChanged = 1;
        profiles = isAI ? &g_aiProfiles : &g_localProfiles;
    }
    profiles->erase(profileKey);
    isAlive = 0;
}

// 0x826C8C08. The name and the map go with the object.
Profile::~Profile() = default;

void Profile::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x82286FD0. A local player (local set, ai clear) also gets its flag sets and game state counters.
Player::Player(int32_t local, int32_t ai, int32_t pad, uint64_t id, const ProfileCreateArg& arg,
               const std::string& name, int32_t multiplayer, bool guest, int32_t sponsor, int32_t userContent, int32_t profileViewing, bool signedOut,
               bool communicationsBlocked)
    : Profile(local, ai, pad, id, arg, name, multiplayer, guest, sponsor, userContent, profileViewing, signedOut, communicationsBlocked)
{
    contentDatabase = 255;
    saveDatabase = 255;
    dlcDatabase = 255;
    contentDevice = 0;
    isContentDeviceReady = 0;
    hasDevAchievement = 0;
    gameEndTime = 0;
    isBanned = 0;
    saveDevice = 0;
    isSaveDeviceReady = 0;
    isDlcReady = 0;
    enumerationBuffer = nullptr;
    needsStorageCheck = 0;
    asksAboutExistingSave = 0;
    isSaveDeviceSettled = 0;
    team = 2;
    playerColour = -1;
    enumeratedAchievements = -2;
    liveListener = kNoHandle;
    std::memset(otherTitleSaves, 0, sizeof(otherTitleSaves));
    unk120 = nullptr;
    collectedNotes = nullptr;
    unk128 = nullptr;
    unk12C = nullptr;
    progressFlags = nullptr;
    counters = nullptr;
    canSave = 0;
    hasUnsavedProgress = 1;
    firstUnsavedTime = -1.0f;
    hasBackupToWrite = 0;
    lastProgressTime = -1.0f;
    flags = nullptr;
    globalFlags = nullptr;
    volatileFlags = nullptr;
    if (!local || ai)
        return;

    flags = BitArray_Create(g_gameStateDefinition.flagCount);
    globalFlags = BitArray_Create(g_gameStateDefinition.globalFlagCount);
    volatileFlags = BitArray_Create(g_gameStateDefinition.volatileFlagCount);
    Player_SetFlag(this, 0, kLocalPlayerFlag, false);
    progressFlags = BitArray_Create(g_progressBitCount);
    std::memset(progressFlags->data, 0, progressFlags->size);
    collectedNotes = BitArray_Create(g_collectableBitCount);
    counters = static_cast<int32_t*>(Mem_AllocZeroed(4 * g_gameStateDefinition.counterCount));
    counters[242] = 50;
    counters[243] = 50;
    counters[245] = 100;
    counters[246] = 100;
    counters[244] = 100;
}

// 0x821DD210
void Player::Release()
{
    Profile::Release();
    Profile_UnmountStorage(this, 1);
    Player_ReleaseStorage(this);
    if (liveListener != kNoHandle)
    {
        CloseHandle(liveListener);
        liveListener = kNoHandle;
    }
}

// 0x82287258. An enumeration still running (enumeratedAchievements not negative) is cancelled first.
Player::~Player()
{
    for (ProfileVolatileData* set : {flags, globalFlags, volatileFlags})
    {
        if (set)
            Mem_Free(set);
    }
    for (void* block : {unk120, static_cast<void*>(collectedNotes), unk128, unk12C})
    {
        if (block)
            Mem_Free(block);
    }
    if (progressFlags)
        Mem_Free(progressFlags);
    if (counters)
        Mem_Free(counters);
    if (enumeratedAchievements >= 0)
    {
        XCancelOverlapped(&enumerationOverlapped);
        CloseHandle(enumerator);
    }
}

// 0x821D9068
void Profiles_PollSignIns()
{
    bool signedOut[kLocalProfileCount] = {};
    bool anySignedOut = false;
    g_haveSignInsBeenPolled = 1;

    for (int32_t i = 0; i < kLocalProfileCount; ++i)
    {
        platform::SigninInfo info = {};
        const uint32_t error = platform::GetSigninInfo(static_cast<uint32_t>(i), 0, &info);
        Profile* profile = Profile_FindLocal(i);
        if (error || info.state == kNotSignedIn)
        {
            if (profile && !profile->isSignedOut)
            {
                anySignedOut = true;
                signedOut[i] = true;
            }
            continue;
        }

        // A guest takes its privileges from its sponsor's profile.
        const bool guest = (info.flags & kGuestFlag) != 0;
        const bool online = info.state == kSignedInToLive && g_ethernetConnected;
        const int32_t sponsor = guest ? static_cast<int32_t>(info.sponsorIndex) : kNoSponsor;
        int32_t multiplayer = 0;
        int32_t userContent = 0;
        int32_t profileViewing = 0;
        uint8_t noCommunications = 0;
        if (online)
        {
            if (guest)
            {
                if (Profile* sponsorProfile = Profile_FindLocal(sponsor))
                {
                    multiplayer = sponsorProfile->multiplayerPrivilege;
                    userContent = sponsorProfile->userContentPrivilege;
                    profileViewing = g_isSignOutPending ? 2 : sponsorProfile->profileViewingPrivilege;
                    noCommunications = sponsorProfile->lacksCommunications;
                }
                else
                {
                    userContent = 2;
                    profileViewing = 2;
                }
            }
            else
            {
                const uint32_t user = static_cast<uint32_t>(i);
                bool granted = false;
                multiplayer =
                    platform::CheckPrivilege(user, kPrivilegeMultiplayer, &granted) == 0 && granted ? 2 : 1;
                userContent = PrivilegeLevel(user, kPrivilegeUserContent, kPrivilegeUserContentFriends);
                profileViewing = PrivilegeLevel(user, kPrivilegeProfileViewing, kPrivilegeProfileViewingFriends);
                granted = false;
                noCommunications =
                    platform::CheckPrivilege(user, kPrivilegeCommunications, &granted) != 0 || !granted;
            }
        }

        if (profile)
        {
            // The Xbox makes the player anew for this, without their save. Here an online account came, went or got a new
            // name, and the next session's address has it.
            if (!guest && !profile->isSignedOut && (profile->xuid != info.xuid || profile->userName != info.name))
            {
                profile->userName = info.name;
                profile->xuid = info.xuid;
                if (g_currentNetworkSettings)
                    g_currentNetworkSettings->hasAddress = 0;
            }
            const bool renamed = !profile->isSignedOut && std::strcmp(profile->userName.c_str(), info.name) != 0;
            const bool sponsorChanged = guest && profile->isGuest && profile->sponsorPad != sponsor;
            if (!renamed && !sponsorChanged)
            {
                profile->userContentPrivilege = userContent;
                if (profileViewing != (g_isSignOutPending ? 2 : profile->profileViewingPrivilege))
                    profile->profileViewingPrivilege = profileViewing;
                if (noCommunications != profile->lacksCommunications)
                {
                    profile->lacksCommunications = noCommunications;
                    g_haveVoiceRightsChanged = 1;
                }
                if (profile->isSignedOut)
                {
                    profile->userName = info.name;
                    profile->isSignedOut = 0;
                    profile->xuid = info.xuid;
                }
                if (profile->multiplayerPrivilege != multiplayer)
                {
                    profile->xuid = info.xuid;
                    if (profile->multiplayerPrivilege != 2 || multiplayer != 1)
                        profile->multiplayerPrivilege = multiplayer;
                    profile->isGuest = multiplayer ? guest : 0;
                    profile->sponsorPad = multiplayer ? sponsor : kNoSponsor;
                }
                continue;
            }
            profile->Release();
        }

        Profile_CreateLocal(i, std::string(info.name), info.xuid, ProfileCreateArg{}, multiplayer, guest, sponsor,
                            userContent, profileViewing);
        g_haveVoiceRightsChanged = 1;
    }

    if (anySignedOut)
    {
        const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
        if (!g_isSignOutPending)
        {
            g_signOutStartTime = now;
            g_isSignOutPending = 1;
        }
        else if (now - g_signOutStartTime >= kSignOutGraceMs)
        {
            for (int32_t i = 0; i < kLocalProfileCount; ++i)
            {
                if (signedOut[i])
                    Profile_FindLocal(i)->Release();
            }
            g_isSignOutPending = 0;
        }
    }
    else
    {
        g_isSignOutPending = 0;
    }

    if (!g_systemListener)
        g_systemListener = platform::CreateNotificationListener(kSystemNotifications);
    uint32_t id;
    uintptr_t param;
    if (platform::NotifyGetNext(g_systemListener, 0, &id, &param) && id == kMuteListChanged)
        g_haveVoiceRightsChanged = 1;
}

// 0x821DD268. The first profile in g_localProfiles whose padIndex is the index, or null.
Profile* Profile_FindLocal(int32_t index)
{
    for (const auto& [key, profile] : g_localProfiles)
    {
        if (profile->padIndex == index)
            return profile;
    }
    return nullptr;
}

// 0x826C9448
bool Profiles_IsCommunicationBlocked()
{
    for (int32_t i = 0; i < 4; ++i)
    {
        const Profile* const profile = Profile_FindLocal(i);
        if (profile && profile->lacksCommunications)
            return true;
    }
    return false;
}

// 0x826C9278
int32_t Profile_GetMuteState(Profile* profile, const uint64_t* xuid)
{
    int32_t onList = 0;
    const bool muted = XUserMuteListQuery(static_cast<uint32_t>(profile->padIndex), *xuid, &onList) == 0 &&
                       onList != 0;
    const auto it = profile->mutedXuids.find(*xuid);
    if (it == profile->mutedXuids.end())
        return muted ? 0 : 2;
    if (!muted)
        return 1;
    profile->mutedXuids.erase(it);
    return 0;
}

// 0x826C9220
int32_t Profile_GetMuteStateForPad(int32_t user, const uint64_t* xuid)
{
    if (Profile* const profile = Profile_FindLocal(user))
        return Profile_GetMuteState(profile, xuid);
    return 2;
}

// 0x826C9348
bool Profile_SetMuted(Profile* profile, const uint64_t* xuid, bool add)
{
    int32_t onList = 0;
    const bool muted = XUserMuteListQuery(static_cast<uint32_t>(profile->padIndex), *xuid, &onList) == 0 &&
                       onList != 0;
    const auto it = profile->mutedXuids.find(*xuid);
    if (it == profile->mutedXuids.end())
    {
        if (!add || muted)
            return false;
        profile->mutedXuids.insert(*xuid);
        return true;
    }
    if (!muted && add)
        return false;
    profile->mutedXuids.erase(it);
    return true;
}

// 0x82287320. Makes an AI player's profile; the session's "BanjoHolder" ones come from here too.
Profile* Profile_CreateAI(const std::string& name)
{
    const ProfileCreateArg arg = {};
    Profile* profile = SystemClock_GetInstance()->CreateProfile(1, 1, 4, g_nextProfileKey | 0xCAFE0000, arg, name, 0,
                                                                false, 4, 0, 0, false, false);
    g_aiProfiles.emplace(profile->profileKey, profile);
    g_allProfiles.emplace(profile->profileKey, profile);
    return profile;
}

// 0x826C8DA8
Profile* Profile_CreateLocal(int32_t index, const std::string& name, uint64_t xuid, ProfileCreateArg address,
                             int32_t multiplayer, bool guest, int32_t sponsor, int32_t userContent,
                             int32_t profileViewing)
{
    Profile* profile = SystemClock_GetInstance()->CreateProfile(1, 0, index, xuid, address, name, multiplayer, guest,
                                                                sponsor, userContent, profileViewing, false, false);
    g_localProfiles.emplace(profile->profileKey, profile);
    g_allProfiles.emplace(profile->profileKey, profile);
    return profile;
}

// 0x826C9028. Takes a reference on a live g_remoteProfiles profile with the same arg, pad and XUID, else makes one.
Profile* Profile_AcquireRemote(const std::string& name, const uint64_t* xuid, int32_t index,
                                       const ProfileCreateArg* arg)
{
    for (const auto& [key, profile] : g_remoteProfiles)
    {
        if (std::memcmp(&profile->netAddress, arg, sizeof(ProfileCreateArg)) == 0 && profile->padIndex == index &&
            *xuid == profile->xuid && !profile->isLocal)
        {
            ++profile->referenceCount;
            return profile;
        }
    }
    Profile* const profile = SystemClock_GetInstance()->CreateProfile(0, 0, index, *xuid, *arg, name, 0, false, 4,
                                                                      0, 0, false, false);
    g_remoteProfiles.emplace(profile->profileKey, profile);
    g_allProfiles.emplace(profile->profileKey, profile);
    return profile;
}

namespace
{
// Inlined in each accessor below: a guest stands for its sponsor, 255 meaning the session's first player.
Profile* SponsoringProfile(Profile* profile)
{
    while (profile->isGuest)
    {
        const uint32_t sponsor = static_cast<uint32_t>(profile->sponsorPad);
        profile = sponsor == 255 ? g_session.players[0] : Profile_FindLocal(static_cast<int32_t>(sponsor));
    }
    return profile;
}
} // namespace

// 0x82287C68
uint32_t Profile_IsDlcReady(Profile* profile)
{
    return SponsoringProfile(profile)->isDlcReady;
}

// 0x82287AC8
uint32_t Profile_GetDlcDatabase(Profile* profile)
{
    return SponsoringProfile(profile)->dlcDatabase;
}

// 0x822876B8
int32_t Profile_IsContentDeviceReady(Profile* profile)
{
    return SponsoringProfile(profile)->isContentDeviceReady;
}

// 0x82287788
uint32_t Profile_GetContentDatabase(Profile* profile)
{
    return SponsoringProfile(profile)->contentDatabase;
}

// 0x822879F8
uint32_t Profile_GetSaveDatabase(Profile* profile)
{
    return SponsoringProfile(profile)->saveDatabase;
}

// 0x82287928
int32_t Profile_IsSaveDeviceReady(Profile* profile)
{
    return SponsoringProfile(profile)->isSaveDeviceReady;
}

// 0x82287858
int32_t Profile_GetSaveDevice(Profile* profile)
{
    return SponsoringProfile(profile)->saveDevice;
}

// 0x82287B98
uint32_t Profile_GetDlcDevice(Profile* profile)
{
    return SponsoringProfile(profile)->dlcDevice;
}

// 0x822874F8. The player with the key; null for -1. The key must be there.
Profile* Profile_FindByKey(uint32_t key)
{
    if (key == 0xFFFFFFFFu)
        return nullptr;
    return g_allProfiles.at(key);
}

// 0x826C8E98
bool Profile_HasGamercard(const Profile* profile)
{
    if (!profile->isLocal)
        return profile->remoteHasGamercard != 0;
    if (profile->isGuest || profile->isSignedOut)
        return false;
    return !profile->isAI;
}

// 0x822875E8
int32_t Profile_GetContentDevice(Profile* profile)
{
    return SponsoringProfile(profile)->contentDevice;
}

// 0x82287648
void Profile_SetContentDeviceReady(Profile* profile, int32_t value)
{
    SponsoringProfile(profile)->isContentDeviceReady = value;
}

// 0x822877E8
void Profile_SetSaveDevice(Profile* profile, int32_t value)
{
    SponsoringProfile(profile)->saveDevice = value;
}

// 0x822878B8
void Profile_SetSaveDeviceReady(Profile* profile, int32_t value)
{
    SponsoringProfile(profile)->isSaveDeviceReady = value;
}

// 0x82287A58
void Profile_SetDlcDatabase(Profile* profile, uint32_t value)
{
    SponsoringProfile(profile)->dlcDatabase = value;
}

// 0x82287B28
void Profile_SetDlcDevice(Profile* profile, uint32_t value)
{
    SponsoringProfile(profile)->dlcDevice = value;
}

// 0x82287BF8
void Profile_SetDlcReady(Profile* profile, uint32_t value)
{
    SponsoringProfile(profile)->isDlcReady = value;
}

// 0x82287578
void Profile_SetContentDevice(Profile* profile, int32_t value)
{
    SponsoringProfile(profile)->contentDevice = value;
}

// 0x82287718
void Profile_SetContentDatabase(Profile* profile, uint32_t value)
{
    SponsoringProfile(profile)->contentDatabase = value;
}

// 0x82287988
void Profile_SetSaveDatabase(Profile* profile, uint32_t value)
{
    SponsoringProfile(profile)->saveDatabase = value;
}
