#include "game/session.h"

#include <string>
#include <utility>

#include "core/array.h"
#include "core/game_callbacks.h"
#include "core/system_clock.h"
#include "game/challenges.h"
#include "game/engine.h"
#include "game/game_mode.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/xam.h"
#include "libraries/xui.h"
#include "platform/platform.h"

Session g_session;
int32_t g_sponsorStorageBoxIds[4]; // 0x82DE9170
int32_t g_storageBoxesReady;       // 0x82E18230
int32_t g_firstPlayerPad;          // 0x82E19A64

namespace
{
constexpr uint32_t kSystemUINotification = 9;                // XN_SYS_UI
constexpr uint32_t kInviteAcceptedNotification = 0x2000007; // XN_LIVE_INVITE_ACCEPTED
constexpr uint64_t kLiveNotificationArea = 2;
constexpr int32_t kAchievementWhatsThatSmell = 41;
constexpr uint32_t kNotificationPositionDefault = 2;
constexpr uint32_t kNotificationPositionMoved = 5;
constexpr uint8_t kSessionPlayerIndex = 0xFF;

void* const kNoListener = reinterpret_cast<void*>(intptr_t(-1));

// Inlined at each use: index 0xFF means the session's first player.
Profile* LocalProfile(uint32_t index)
{
    if (index == kSessionPlayerIndex)
        return g_session.players[0];
    return Profile_FindLocal(static_cast<int32_t>(index));
}

// Inlined: the scene id on top of a scene stack, or -1 when it's empty.
uint32_t TopScene(const Array* stack)
{
    if (stack->end == stack->begin)
        return 0xFFFFFFFFu;
    return *reinterpret_cast<const uint32_t*>(stack->end - stack->elementSize);
}

void CloseScene(int32_t* sceneId)
{
    uint32_t id = static_cast<uint32_t>(*sceneId);
    App_CloseScene(g_app, &id, 0);
    *sceneId = -1;
}

GameWorld* CurrentWorld()
{
    return g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
}

// Inlined: true with no world, an empty 0x4A1C stack, or a shown top entry.
bool WorldStackTopShown()
{
    GameWorld* const world = CurrentWorld();
    if (!world)
        return true;
    WorldLevel* const holder = world->level;
    const MultiplayerSceneStack& stack = holder->menuStack;
    if (!stack.sceneCount)
        return true;
    return XuiElementIsShown(stack.scenes[stack.sceneCount - 1]->object);
}

// Inlined: g_isOnline with the UI manager's isInLobby.
bool MultiplayerUiBusy()
{
    return g_isOnline && UIManager_Get()->isInLobby;
}

// UIString_FromName (0x82688B10) and UIString_Destroy (0x824C4000) are std::wstring's
// range constructor and destructor.
std::u16string WidenName(const std::string& name)
{
    return std::u16string(name.begin(), name.end());
}
} // namespace

int32_t g_startMatchMessageBoxId = -1; // 0x82D8BB18

// 0x82286078. With a key, moves that entry from playerIndices to retiredPlayerIndices; with null, all of them.
void Session_RetirePlayers(Profile* key)
{
    if (key)
    {
        auto it = g_session.playerIndices.find(key);
        if (it != g_session.playerIndices.end())
            g_session.retiredPlayerIndices[key] = it->second;
        g_session.playerIndices.erase(key);
        return;
    }
    std::swap(g_session.playerIndices, g_session.retiredPlayerIndices);
    g_session.playerIndices.clear();
}

// 0x822859F0. Maps the player to the value; when either is already in playerIndices, all of it is retired first.
void Session_InsertPlayer(Profile* player, uint32_t value)
{
    bool taken = false;
    for (const auto& [key, mapped] : g_session.playerIndices)
    {
        if (key == player || mapped == value)
            taken = true;
    }
    if (taken)
        Session_RetirePlayers(nullptr);
    g_session.playerIndices.insert({player, value});
}

// 0x82285D20. Records each session player still the local profile at its pad, granted or offline, in promptedPlayers;
// any other player, or no first player yet, sets lostLocalProfile.
void Session_RecordPromptedPlayers()
{
    if (!g_session.hasFirstPlayer)
    {
        g_session.lostLocalProfile = 1;
        return;
    }
    for (int32_t i = 0; i < g_session.humanPlayerCount; ++i)
    {
        Profile* const player = g_session.players[i];
        const int32_t pad = player->padIndex;
        Profile* const local = pad == 255 ? g_session.players[0] : Profile_FindLocal(pad);
        if (player != local)
            g_session.lostLocalProfile = 1;
        else if (player->multiplayerPrivilege != 2)
            g_session.promptedPlayers[player->padIndex] = player;
    }
}

// 0x82285DC8. The player's value, from playerIndices and then retiredPlayerIndices; 0 when it's in neither. Walks
// the maps in key order.
uint32_t Session_LookupPlayerValue(Profile* player)
{
    for (const auto& [key, value] : g_session.playerIndices)
    {
        if (key == player)
            return value;
    }
    for (const auto& [key, value] : g_session.retiredPlayerIndices)
    {
        if (key == player)
            return value;
    }
    return 0;
}

// 0x82285F20. The first player mapped to value, in playerIndices and then in retiredPlayerIndices.
Profile* Session_FindPlayerByValue(int32_t value)
{
    for (const auto& [player, mapped] : g_session.playerIndices)
    {
        if (mapped == static_cast<uint32_t>(value))
            return player;
    }
    for (const auto& [player, mapped] : g_session.retiredPlayerIndices)
    {
        if (mapped == static_cast<uint32_t>(value))
            return player;
    }
    return nullptr;
}

// 0x82285898. Doesn't read its profile argument, which the port drops.
bool Session_CanJoin()
{
    if (!g_isOnline)
        return false;
    if (static_cast<uint32_t>(g_session.humanPlayerCount) >= 2 || !MultiplayerUiBusy() || !WorldStackTopShown())
        return false;
    const bool unset = g_startMatchMessageBoxId == -1;
    if (!unset || UIManager_Get()->menu->isConfirmingLeave)
        return false;
    return Transitions_IsIdle();
}

// 0x82288540
void Session_OnSaveLoaded(uintptr_t result, Profile* profile)
{
    profile->needsStorageCheck = 1;
    profile->asksAboutExistingSave = result != 0;
}

// 0x82286150. Adds, releases and loads the save of each pad's player.
void Session_UpdatePlayers()
{
    uint32_t slot = 0; // keeps its value from the pads before, as on the Xbox
    for (uint32_t i = 0; i < kLocalProfileCount; ++i)
    {
        Profile* const profile = Profile_FindLocal(static_cast<int32_t>(i));

        bool found = false;
        if (profile)
        {
            for (uint32_t k = 0; k < static_cast<uint32_t>(g_session.playerCount); ++k)
            {
                if (g_session.players[k] == profile)
                {
                    slot = k;
                    found = true;
                    break;
                }
            }
        }
        if (!found)
        {
            for (uint32_t k = 0; k < static_cast<uint32_t>(g_session.playerCount); ++k)
            {
                if (g_session.players[k]->padIndex == static_cast<int32_t>(i))
                {
                    slot = k;
                    found = true;
                    break;
                }
            }
        }

        bool requested = false;
        if (g_session.signInPad == static_cast<int32_t>(i) &&
            (!g_session.systemUIVisible ||
             (profile && (g_slaveParty->mode != 2 || profile->multiplayerPrivilege == 2) && !profile->isGuest)))
        {
            requested = true;
            g_session.signInPad = -1;
        }
        if (g_session.confirmedSlotPad != -1 || g_session.confirmedKazooiePad != -1)
            requested = true;

        bool pressed = false;
        if (g_session.players[0] != profile)
        {
            ControllerPad* const pad = g_controllerPads[i];
            if (pad && (pad->padState.samples[pad->padState.latestIndex].pressed & 0x1010) && Session_CanJoin())
                pressed = true;
        }

        // A guest whose sponsor isn't players[0].
        if ((pressed || requested) && profile && profile->isGuest && g_session.hasFirstPlayer &&
            profile->sponsorPad != g_session.players[0]->padIndex)
        {
            if (requested)
            {
                Profile* const first = g_session.players[0];
                Profile* const sponsor = profile->sponsorPad == kSessionPlayerIndex
                                             ? first
                                             : Profile_FindLocal(profile->sponsorPad);
                const std::u16string firstName = WidenName(first->userName);
                const std::u16string sponsorName = WidenName(sponsor->userName);
                UI_ShowMessage(UIManager_Get(), 63, sponsorName, firstName);
            }
            else
            {
                XamSetGuestSigninOffered(1);
                XamShowSigninUI(4, 2);
                g_session.signInPad = static_cast<int32_t>(i);
                g_session.systemUIVisible = 1;
            }
            pressed = false;
            requested = false;
        }

        const bool add = !found && (pressed || requested);

        bool clash = profile == nullptr;
        if (profile)
        {
            for (int32_t k = 0; k < g_session.playerCount; ++k)
            {
                Profile* const other = g_session.players[k];
                if (other && other != profile && other->padIndex == profile->padIndex)
                    clash = true;
            }
        }
        else if (g_session.joinBoxOpen && g_session.joinBoxPad == static_cast<int32_t>(i) && g_session.joinBoxScene != -1)
        {
            CloseScene(&g_session.joinBoxScene);
        }

        const bool leave = i == static_cast<uint32_t>(g_session.leavingPad) && MultiplayerUiBusy() &&
                           WorldStackTopShown();
        const bool release = found && (clash || (leave && profile != g_session.players[0]));

        if (add)
        {
            Session_AddPlayer(i, profile, requested);
        }
        else if (release)
        {
            if (slot)
            {
                Session_ReleaseHolders(false);
                if (g_session.players[0]->isGuest)
                {
                    Session_Reset();
                }
                else
                {
                    Player_ReleaseStorage(g_session.players[1]);
                    g_session.playersChanged = 1;
                    --g_session.playerCount;
                    g_session.releasedPlayers[1] = g_session.players[1];
                    g_session.players[1] = nullptr;
                    --g_session.humanPlayerCount;
                }
            }
            else
            {
                Session_Reset();
                g_session.lostLocalProfile = 1;
                Session_OnHostLeft();
            }
        }

        if (found && profile && g_session.wasSignedOut[slot] && !profile->isSignedOut)
        {
            bool transition = false;
            GameWorld* const world = CurrentWorld();
            if (world && !g_isLoadingPumping)
            {
                const AssetId id = world->assetId;
                transition = Level_IsTransition(&id);
            }
            profile->canSave = 0;
            if (g_isOnline)
            {
                Session_Reset();
            }
            else
            {
                if (!profile->isGuest)
                    Profile_ChooseSaveDevice(profile, 0, Session_OnSaveLoaded, !transition, 1);
                g_session.wasSignedOut[slot] = 0;
            }
        }
    }
    g_session.joinConfirmed = 0;
    g_session.leavingPad = -1;
}

// 0x82287EE0. Sets each local player's presence values from the current world and multiplayer state.
void Session_UpdatePresence()
{
    constexpr uint32_t kPresenceContext = 0x8001;
    constexpr uint32_t kPresenceProfileValue = 0x1000000A;
    constexpr int32_t kPresenceCounter = 57; // the game state counter that presence value shows

    for (uint32_t i = 0; i < kLocalProfileCount; ++i)
    {
        Profile* const profile = LocalProfile(i);
        if (!profile)
            continue;

        bool inSession = false;
        for (Profile* player : g_session.players)
        {
            if (player == profile)
                inSession = true;
        }
        if (!inSession)
        {
            Presence_SetValue(profile, kPresenceContext, 0, false);
            continue;
        }

        if (!CurrentWorld() || Game_IsLoading())
            continue;
        GameWorld* const world = CurrentWorld();
        PitStopGarage* const garage = world->level->garage;
        auto isInGarage = [&] { return garage && Garage_IncludesPlayer(garage, profile); };

        if (Level_IsTransition(&world->assetId))
        {
            Presence_SetValue(profile, kPresenceContext, 0, false);
            continue;
        }

        // These three end by setting the presence value from the profile's counters.
        int32_t context = -1;
        if (Movie_SameAsset(&g_mainMenuSceneId, &world->assetId) || Level_IsMainMenu(&world->assetId))
        {
            context = 2;
        }
        else if (Movie_SameAsset(&g_garageLevelId, &world->assetId))
        {
            context = isInGarage() ? 4 : 5;
        }
        else if (!g_isOnline)
        {
            if (Movie_SameAsset(&g_klungosArcadeLevelId, &world->assetId))
            {
                Presence_SetValue(profile, kPresenceContext, 1, false);
                Presence_SetValue(profile, 4, 1, false);
            }
            else if (world->levelNumber < 9 && world->levelNumber > 0)
            {
                Presence_SetValue(profile, kPresenceContext, 1, false);
                Presence_SetValue(profile, 4, world->levelNumber, false);
            }
            else
            {
                continue;
            }
            Presence_SetValue(profile, kPresenceProfileValue, profile->counters[kPresenceCounter], true);
            continue;
        }
        if (context != -1)
        {
            Presence_SetValue(profile, kPresenceContext, context, false);
            Presence_SetValue(profile, kPresenceProfileValue, profile->counters[kPresenceCounter], true);
            continue;
        }

        CurrentLiveChallenge* const multiplayer = Multiplayer_Get();
        MultiplayerSession* const state = g_slaveParty;
        MultiplayerInfo* const info = Multiplayer_GetInfo();
        if (info->isSeries && info->isSeriesRunning)
        {
            Presence_SetValue(profile, kPresenceContext, 3, false);
            Presence_SetValue(profile, 8, Multiplayer_IsTeamGame(), false);
            Presence_SetValue(profile, 0x10000005, Multiplayer_GetRound(Multiplayer_GetInfo()) + 1, true);
            Presence_SetValue(profile, 0x10000006, Multiplayer_GetInfo()->seriesGames, true);
        }
        else if (!MultiplayerUiBusy() && multiplayer && state->state == 5)
        {
            Presence_SetValue(profile, kPresenceContext, 6, false);
            Presence_SetValue(profile, 8, Multiplayer_IsTeamGame(), false);
            Presence_SetValue(profile, 5, multiplayer->id, false);
        }
        else if (MultiplayerUiBusy())
        {
            Presence_SetValue(profile, kPresenceContext, isInGarage() ? 8 : 7, false);
        }
    }
}

// 0x8224B660
void Session_Reset()
{
    Hooks_Call(50, 0);
    Session_RetirePlayers(nullptr);
    g_session.playerCount = 0;
    g_session.humanPlayerCount = 0;
    for (int i = 0; i < kSessionPlayerCount; ++i)
    {
        if (g_session.players[i])
        {
            Player_ReleaseStorage(g_session.players[i]);
            g_session.releasedPlayers[i] = g_session.players[i];
        }
        g_session.players[i] = nullptr;
    }

    g_session.playersChanged = 0;
    g_session.hasFirstPlayer = 0;
    g_session.confirmedSlotPad = -1;
    g_session.signInPad = -1;
    g_session.confirmedKazooiePad = -1;
    g_session.leavingPad = -1;
    if (g_session.joinBoxScene != -1)
        CloseScene(&g_session.joinBoxScene);
    g_session.joinBoxOpen = 0;
    g_firstPlayerPad = 255;

    if (g_session.banjoProfile)
        g_session.banjoProfile->Release();
    if (g_session.kazooieProfile)
        g_session.kazooieProfile->Release();

    if (g_storageBoxesReady)
    {
        for (int32_t& sceneId : g_sponsorStorageBoxIds)
        {
            if (sceneId != -1)
                CloseScene(&sceneId);
        }
    }
}

// 0x82212D18. Falls back to the player Session_Reset released from the slot; a player with isAI set counts as none.
Profile* Session_GetLocalPlayerInSlot(uint32_t slot, bool skipReleased)
{
    if (Profile* player = g_session.players[slot])
        return player->isAI ? nullptr : player;
    Profile* released = g_session.releasedPlayers[slot];
    if (released && !skipReleased)
        return released->isAI ? nullptr : released;
    return nullptr;
}

// 0x821DBC18
void Session_Update()
{
    uint32_t id;
    uintptr_t param;
    while (platform::NotifyGetNext(g_session.listener, 0, &id, &param))
    {
        if (id == kSystemUINotification)
            g_session.systemUIVisible = param != 0;
    }

    Profiles_PollSignIns();
    for (uint32_t i = 0; i < kLocalProfileCount; ++i)
    {
        Profile* profile = LocalProfile(i);
        if (!profile)
            continue;

        const uint64_t key = profile->xuid;
        const int32_t status = UserStatusCache_Query(UserStatusCache_Get(), key);
        if (status == 2)
        {
            if (!profile->hasDevAchievement)
            {
                profile->hasDevAchievement = 1;
                Player_AwardAchievement(profile, kAchievementWhatsThatSmell);
            }
        }
        else if (status == 1)
        {
            profile->isBanned = 1;
        }

        if (profile->needsStorageCheck)
            Player_CheckStorage(profile);

        if (g_isNetworkReady && profile->isAlive)
        {
            if (profile->liveListener == kNoListener)
                profile->liveListener = platform::CreateNotificationListener(kLiveNotificationArea);
            if (profile->liveListener != kNoListener)
            {
                uint32_t inviteId = 0;
                uintptr_t inviteParam;
                if (platform::NotifyGetNext(profile->liveListener, kInviteAcceptedNotification, &inviteId, &inviteParam))
                    Profile_MountContent(profile);
            }
        }
    }

    if (!g_session.remoteProfilesCreated)
    {
        for (Profile*& remote : g_session.remoteProfiles)
            remote = Profile_CreateAI(std::string("BanjoHolder"));
        g_session.remoteProfilesCreated = 1;
    }

    Session_UpdatePlayers();
    if (g_isNetworkReady && g_partyParty->isJoinPending && !g_isOnline && !Storage_IsMessageBoxOpen())
        Hooks_Call(51, 0);
    Session_UpdatePresence();

    // Notifications sit at position 5 while g_currentWorldSlot's object has queued entries or is the
    // g_startIntroLevelId movie.
    WorldSlot* const holder = g_currentWorldSlot;
    if (holder && holder->world)
    {
        if (RingQueue_Count(holder->world->level->dialogQueue) || Movie_SameAsset(&g_startIntroLevelId, holder->world))
        {
            if (!g_session.notificationsMoved)
            {
                platform::NotifyPositionUI(kNotificationPositionMoved);
                g_session.notificationsMoved = 1;
            }
        }
        else if (g_session.notificationsMoved)
        {
            platform::NotifyPositionUI(kNotificationPositionDefault);
            g_session.notificationsMoved = 0;
        }
    }

    for (uint32_t i = 0; i < kLocalProfileCount; ++i)
    {
        Profile* profile = LocalProfile(i);
        if (profile && profile->isAlive)
            Player_PollAchievements(profile);
    }

    // Each player's focus scene that isn't on top of its scene stack gets its focus registered again.
    for (uint32_t i = 0; i < kSessionFocusSlots; ++i)
    {
        const int32_t sceneId = g_session.focusScenes[i];
        if (sceneId == -1)
            continue;

        uint32_t stackIndex = i;
        Array* const* const stacks = g_app->sceneStacks->stacks;
        if (i < 2 && !Session_GetLocalPlayerInSlot(i, 0))
            stackIndex = 2;
        if (TopScene(stacks[stackIndex]) == static_cast<uint32_t>(sceneId))
            continue;

        if (void* object = App_FindScene(g_app, static_cast<uint32_t>(sceneId)))
        {
            if (UIScene* scene = UIScene_FromObject(object))
            {
                UIScene_UnregisterFocus(scene);
                UIScene_RegisterFocus(scene);
            }
        }
    }
}

namespace
{
constexpr uint32_t kJoinTextLength = 256;
} // namespace

// 0x82286758. Adds the pad's player to the next slot; false while a prompt or the sign-in UI is up instead.
bool Session_AddPlayer(uint32_t index, Profile* profile, bool requested)
{
    if (g_session.joinBoxOpen)
        return false;

    const uint32_t slot = static_cast<uint32_t>(g_session.playerCount);
    if (g_session.joinConfirmed)
    {
        if (g_session.confirmedSlotPad != -1 || g_session.confirmedKazooiePad != -1)
            return false;
    }
    else
    {
        if (g_session.confirmedSlotPad != -1)
        {
            Session_AddPlayerToSlot(LocalProfile(static_cast<uint32_t>(g_session.confirmedSlotPad)), slot);
            g_session.confirmedSlotPad = -1;
            return true;
        }
        if (g_session.confirmedKazooiePad != -1)
        {
            // The Xbox also looks the profile up here and drops the result.
            Session_AddKazooieToSlot(static_cast<uint32_t>(g_session.confirmedKazooiePad), slot);
            g_session.confirmedKazooiePad = -1;
            return true;
        }
    }

    const bool needsPrivilege = g_slaveParty->mode == 2;
    if (profile)
    {
        if (needsPrivilege && profile->multiplayerPrivilege != 2)
        {
            if (!requested && g_session.signInPad == -1)
            {
                XamSetGuestSigninOffered(1);
                XamShowSigninUI(1, 0x400000);
                g_session.signInPad = static_cast<int32_t>(index);
                g_session.systemUIVisible = 1;
            }
            return false;
        }
        if (slot == 0)
        {
            Session_SetFirstPlayer(profile);
            return true;
        }

        MultiplayerSession* const party = g_partyParty;
        if (party->state != 5 || MultiplayerSession_CountPlayers(party) <= 1)
        {
            Session_AddPlayerToSlot(profile, slot);
            return true;
        }

        char16_t text[kJoinTextLength] = {};
        const bool host = MultiplayerSession_HasHost(party) && party->localMachine && party->localMachine->isHost;
        LocTextReader_Get(&g_multiplayerText,
                          host ? "mpmenus_playertwotrytojoinpartywhenhost" : "mpmenus_playertwotrytojoinparty", text,
                          kJoinTextLength, 1);
        g_session.joinBoxScene = MessageBox_ShowYesNo(nullptr, CurrentWorld(), text, "confirm", Session_OnJoinConfirmed,
                                               nullptr, "cancel", Session_OnJoinCancelled, nullptr, 0, 0,
                                               0);
        g_session.joinBoxPad = static_cast<int32_t>(index);
        g_session.joinBoxOpen = 1;
        return false;
    }

    if (!requested)
    {
        XamSetGuestSigninOffered(1);
        XamShowSigninUI(g_session.playerCount ? 4 : 1, needsPrivilege ? 2 : 0);
        g_session.signInPad = static_cast<int32_t>(index);
        g_session.systemUIVisible = 1;
        return false;
    }

    if (!g_session.hasFirstPlayer)
    {
        g_session.banjoProfile = Profile_CreateNamedLocal(std::string("Banjo"), index);
        Session_SetFirstPlayer(g_session.banjoProfile);
    }
    else if (slot == 1 && g_isOnline && !needsPrivilege)
    {
        MultiplayerSession* const party = g_partyParty;
        if (party->state == 5 && MultiplayerSession_CountPlayers(party) > 1)
        {
            char16_t text[kJoinTextLength] = {};
            LocTextReader_Get(&g_multiplayerText, "mpmenus_playertwotrytojoinparty", text, kJoinTextLength, 1);
            MessageBox_ShowYesNo(nullptr, CurrentWorld(), text, "confirm", Session_OnKazooieJoinConfirmed,
                                 nullptr, "cancel", Session_OnJoinCancelled, nullptr, 0, 0, 0);
            g_session.joinBoxPad = static_cast<int32_t>(index);
            g_session.joinBoxOpen = 1;
        }
        else
        {
            Session_AddKazooieToSlot(index, slot);
        }
    }
    g_session.signInPad = -1;
    return !g_isOnline;
}

// 0x82286CB0. Releases the players with isAI set that aren't remote holders, from the last slot down.
void Session_ReleaseHolders(bool retire)
{
    if (!g_session.hasFirstPlayer)
        return;
    for (uint32_t k = static_cast<uint32_t>(g_session.playerCount); k > 0; --k)
    {
        Profile* const profile = g_session.players[k - 1];
        if (!profile->isAI || g_session.remoteProfiles[k - 1] == profile)
            continue;
        if (retire)
            Session_RetirePlayers(profile);
        profile->Release();
        g_session.releasedPlayers[k - 1] = profile;
        g_session.players[k - 1] = nullptr;
        --g_session.playerCount;
    }
}

// 0x8228E248. With g_storageBoxesReady set, closes the scenes in g_sponsorStorageBoxIds, g_storageMessageBoxIds and
// g_dlcCorruptMessageBoxId.
void Session_OnHostLeft()
{
    if (!g_storageBoxesReady)
        return;
    for (int32_t& sceneId : g_sponsorStorageBoxIds)
    {
        if (sceneId != -1)
            CloseScene(&sceneId);
    }
    for (int32_t& sceneId : g_storageMessageBoxIds)
    {
        if (sceneId != -1)
            CloseScene(&sceneId);
    }
    if (g_dlcCorruptMessageBoxId != -1)
        CloseScene(&g_dlcCorruptMessageBoxId);
}

// 0x82288308. Puts the profile in the slot and loads its save unless it's a guest or has isSignedOut set.
void Session_AddPlayerToSlot(Profile* profile, uint32_t slot)
{
    g_session.players[slot] = profile;
    g_session.wasSignedOut[slot] = profile->isSignedOut;
    g_session.signInPad = -1;
    g_session.confirmedSlotPad = -1;
    ++g_session.playerCount;
    ++g_session.humanPlayerCount;
    g_session.confirmedKazooiePad = -1;
    g_session.joinConfirmed = 0;
    g_session.playersChanged = 1;
    profile->enumeratedAchievements = -1;
    if (!profile->isSignedOut && !profile->isGuest)
    {
        profile->canSave = 0;
        Profile_ChooseSaveDevice(profile, 0, Session_OnSaveLoaded, false, 1);
    }
}

// 0x822883C8. Makes the "Kazooie" profile for the pad and puts it in the slot.
void Session_AddKazooieToSlot(uint32_t index, uint32_t slot)
{
    g_session.kazooieProfile = Profile_CreateNamedLocal(std::string("Kazooie"), index);
    g_session.players[slot] = g_session.kazooieProfile;
    g_session.signInPad = -1;
    g_session.confirmedSlotPad = -1;
    g_session.confirmedKazooiePad = -1;
    g_session.joinConfirmed = 0;
    g_session.playersChanged = 1;
    ++g_session.humanPlayerCount;
    ++g_session.playerCount;
}

// 0x82286B88. Makes the pad's profile the session's player: -1 takes the first signed-in pad, 255 the current player.
bool Session_SetFirstPlayerFromPad(int32_t pad)
{
    Profile* const first = g_session.players[0];
    Profile* const profile = pad == 255 ? first : Profile_FindLocal(pad);
    if (first && profile == first)
    {
        g_firstPlayerPad = first->padIndex;
        return true;
    }
    if (pad == -1)
    {
        for (int32_t i = 0; i < 4; ++i)
        {
            if (Profile* found = Profile_FindLocal(i))
            {
                Session_SetFirstPlayer(found);
                return true;
            }
        }
        return false;
    }
    if (!profile || profile->isSignedOut || profile->isGuest)
    {
        XamSetGuestSigninOffered(0);
        XamShowSigninUI(1, 0);
        Session_Reset();
        g_session.signInPad = pad;
        g_session.systemUIVisible = 1;
        return false;
    }
    if (g_session.hasFirstPlayer)
        Session_Reset();
    return Session_AddPlayer(static_cast<uint32_t>(pad), profile, false);
}

// 0x82285AD8. Makes the profile the session's first player; a guest brings its sponsor in as the second.
void Session_SetFirstPlayer(Profile* profile)
{
    g_session.playerCount = 1;
    g_session.players[0] = profile;
    g_session.players[1] = nullptr;
    g_session.humanPlayerCount = 1;
    g_firstPlayerPad = profile->padIndex;
    g_session.hasFirstPlayer = 1;
    profile->enumeratedAchievements = -1;
    if (profile->isGuest)
    {
        g_session.players[1] = Profile_FindLocal(g_session.players[0]->sponsorPad);
        g_session.playerCount = 2;
        g_session.humanPlayerCount = 2;
        profile->canSave = 0;
    }
    else
    {
        profile->canSave = 0;
        Profile_ChooseSaveDevice(profile, 0, Session_OnSaveLoaded, false, 1);
    }
    g_session.wasSignedOut[0] = profile->isSignedOut;
    Hooks_Call(49, 0);
}

// 0x82287408. Makes a local profile for the pad through CreateProfile and records it like Profile_CreateLocal.
Profile* Profile_CreateNamedLocal(const std::string& name, uint32_t index)
{
    const ProfileCreateArg arg = {};
    Profile* const profile = SystemClock_GetInstance()->CreateProfile(1, 0, static_cast<int32_t>(index), 0, arg, name,
                                                                      0, false, 4, 2, 2, true, false);
    g_localProfiles.emplace(profile->profileKey, profile);
    g_allProfiles.emplace(profile->profileKey, profile);
    return profile;
}

// 0x82288288. The join box's confirm: hands the pad to Session_AddPlayerToSlot on the next call.
bool Session_OnJoinConfirmed(void*, Profile*)
{
    g_session.joinBoxOpen = 0;
    g_session.joinBoxScene = -1;
    g_session.joinConfirmed = 1;
    g_session.confirmedSlotPad = g_session.joinBoxPad;
    return true;
}

// 0x822882B8. The second join box's confirm: hands the pad to Session_AddKazooieToSlot on the next call.
bool Session_OnKazooieJoinConfirmed(void*, Profile*)
{
    g_session.joinBoxOpen = 0;
    g_session.joinBoxScene = -1;
    g_session.joinConfirmed = 1;
    g_session.confirmedKazooiePad = g_session.joinBoxPad;
    return true;
}

// 0x822882E8. Both join boxes' cancel.
bool Session_OnJoinCancelled(void*, Profile*)
{
    g_session.joinBoxOpen = 0;
    g_session.joinBoxScene = -1;
    return true;
}
