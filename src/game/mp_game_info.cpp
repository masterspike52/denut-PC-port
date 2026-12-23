#include "game/mp_game_info.h"

#include <cstdio>
#include <string>
#include <utility>

#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "game/hud_indicators.h"
#include "game/live_challenges.h"
#include "game/localization.h"
#include "game/mp_menu.h"
#include "game/mp_options.h"
#include "game/mp_results.h"
#include "game/mp_series.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/party_party.h"
#include "game/profiles.h"
#include "game/start_lobby.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kGameInfoScene = 98;
constexpr int32_t kConnected = 5;
constexpr int32_t kTextSize = 256;
constexpr int32_t kFrameCount = 25;
constexpr int32_t kTransitioning = 5;   // shownPage while a transition plays
constexpr int32_t kRaceCategory = 3;

// Per page: the frame that starts showing it (dword_820FFBC0) and the one that starts hiding it (dword_820FFBD8).
constexpr int32_t kShowFrames[5] = {0, 2, 8, 14, 20};
constexpr int32_t kHideFrames[5] = {0, 5, 11, 17, 23};

// off_82D8BA68, by the matchmaking menu's choice.
constexpr const char* kMatchMakingTips[] = {
    "TipMatchMakingOptionsAnyMatch",  "TipMatchMakingOptionsNewbs",       "TipMatchMakingOptionsMovinOn",
    "TipMatchMakingOptionsBuddyUp",   "TipMatchMakingOptionsSportHead",   "TipMatchMakingOptionsAthletes",
    "TipMatchMakingOptionsFightin",   "TipMatchMakingOptionsSpeedDemons", "TipMatchMakingOptionsDLC"};
// off_82D8B858 and off_82D8B8A0, the menus' option keys mp_prompts.cpp has too.
constexpr const char16_t* kVehicleTypeKeys[] = {u"AllVehicles", u"CustomVehicles", u"PresetVehicles"};
constexpr const char16_t* kTeamPlayKeys[] = {u"Either", u"NoTeams", u"Teams"};

// The Xbox indexes past a table with a value it doesn't list; here that gives no key.
template <size_t N>
const char16_t* KeyFor(const char16_t* const (&keys)[N], uint32_t value)
{
    return value < N ? keys[value] : u"";
}

std::u16string LocText(const char* key)
{
    char16_t text[kTextSize] = {};
    LocTextReader_Get(&g_multiplayerText, key, text, kTextSize, 1);
    return text;
}

// The texture name the image gets: the prefix, then the asset id in lowercase hex.
std::u16string TextureName(const char16_t* prefix, AssetId id)
{
    char hex[16] = {};
    std::snprintf(hex, sizeof(hex), "%x", id);
    std::u16string name = prefix;
    for (const char* c = hex; *c; ++c)
        name += static_cast<char16_t>(*c);
    return name;
}

// Loads the image's asset and makes its texture known to XUI by the name.
void LoadImage(MultiPlayerMenu_GameInfo_c* info, const std::u16string& name)
{
    Common_util_8254B058(static_cast<const TextureRecord*>(info->imageAsset), name.c_str(), &info->imageTexture, 0);
}

// The game the page shows, as the menus keep a chosen one.
struct ShownGame
{
    uint32_t unk00;
    int32_t category;         // 0x04, its category
    bool isRandom;            // 0x08, a random game of the category
    LiveChallenge* challenge; // 0x0C
};

// The game the series or the slave's lobby is on.
ShownGame CurrentGame(const LiveChallenge* current)
{
    LiveChallenge* const challenge = MultiPlayerMenu_util(current->id);
    return {current->id, challenge->category, false, challenge};
}
} // namespace

void* g_gameInfoClass;                // 0x82E10364
void* g_gameInfoBaseClass;            // 0x82E10360
void* g_gameInfoOptionsListClass;     // 0x82E1035C
void* g_gameInfoOptionsListBaseClass; // 0x82E10358

// 0x82CF19C0, its static initializer
// 0x82D01308 destroys them at exit: the array's destructor here.
const std::u16string kGameInfoFrames[kFrameCount] = { // 0x82E28EF8
    u"DoNothing",
    u"RankedOrSocialTransInStart", u"RankedOrSocialTransInEnd", u"RankedOrSocialTransInDone",
    u"RankedOrSocialTransOutStart", u"RankedOrSocialTransOutEnd", u"RankedOrSocialTransOutDone",
    u"PrivateMatchTransInStart", u"PrivateMatchTransInEnd", u"PrivateMatchTransInDone",
    u"PrivateMatchTransOutStart", u"PrivateMatchTransOutEnd", u"PrivateMatchTransOutDone",
    u"PrivateSeriesTransInStart", u"PrivateSeriesTransInEnd", u"PrivateSeriesTransInDone",
    u"PrivateSeriesTransOutStart", u"PrivateSeriesTransOutEnd", u"PrivateSeriesTransOutDone",
    u"CoopTransInStart", u"CoopTransInEnd", u"CoopTransInDone",
    u"CoopTransOutStart", u"CoopTransOutEnd", u"CoopTransOutDone"};

// 0x82573738
int32_t MultiPlayerMenu_GameInfo_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new MultiPlayerMenu_GameInfo_c();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825737B8
int32_t MultiPlayerMenu_GameInfo_ComponentOptionsList_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerMenu_GameInfo_ComponentOptionsList_c();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x82573868
MultiPlayerMenu_GameInfo_c::MultiPlayerMenu_GameInfo_c() : UIScene(kGameInfoScene) {}

// 0x82573940 is the deleting form: the base's destructor and Mem_Free.
MultiPlayerMenu_GameInfo_c::~MultiPlayerMenu_GameInfo_c() = default;

// 0x82573998. Its data's three bytes are isCurrentGame to isAlwaysShown; the titles get their texts and
// the rest start empty.
int32_t MultiPlayerMenu_GameInfo_c::OnInit(const void* data)
{
    const auto* const bytes = static_cast<const uint8_t*>(data);
    isCurrentGame = bytes[0];
    isSlaveGame = bytes[1];
    isAlwaysShown = bytes[2];
    XuiElementGetChildById(object, u"seriesTypeTitle", &seriesTypeTitle);
    XuiElementGetChildById(object, u"seriesType", &seriesType);
    XuiElementGetChildById(object, u"seriesImage", &seriesImage);
    XuiElementGetChildById(object, u"numSeriesGamesTitle", &numSeriesGamesTitle);
    XuiElementGetChildById(object, u"numSeriesGames", &numSeriesGames);
    XuiElementGetChildById(object, u"playListNameTitle", &playListNameTitle);
    XuiElementGetChildById(object, u"playListName", &playListName);
    XuiElementGetChildById(object, u"playListDescription", &playListDescription);
    XuiElementGetChildById(object, u"playListImage", &playListImage);
    XuiElementGetChildById(object, u"gameImage", &gameImage);
    XuiElementGetChildById(object, u"randomGameImage", &randomGameImage);
    XuiElementGetChildById(object, u"worldNameTitle", &worldNameTitle);
    XuiElementGetChildById(object, u"worldName", &worldName);
    XuiElementGetChildById(object, u"gameNameTitle", &gameNameTitle);
    XuiElementGetChildById(object, u"gameName", &gameName);
    XuiElementGetChildById(object, u"vehicleTypeTitle", &vehicleTypeTitle);
    XuiElementGetChildById(object, u"vehicleType", &vehicleType);
    XuiElementGetChildById(object, u"teamTypeTitle", &teamTypeTitle);
    XuiElementGetChildById(object, u"teamType", &teamType);
    XuiElementGetChildById(object, u"vehicleAdviseTitle", &vehicleAdviseTitle);
    XuiElementGetChildById(object, u"vehicleAdvice", &vehicleAdvice);
    XuiElementGetChildById(object, u"componentOptionsTitle", &componentOptionsTitle);
    XuiElementGetChildById(object, u"componentOptionsMenuList", &componentOptionsElement);
    if (!g_gameInfoOptionsListClass)
    {
        g_gameInfoOptionsListClass = XuiFindClass(u"MultiPlayerMenu_GameInfo_ComponentOptionsList_c");
        g_gameInfoOptionsListBaseClass = XuiFindClass(u"XuiList");
    }
    void* list = nullptr;
    XuiCpp_InstanceFromHandle(componentOptionsElement, &list);
    componentOptionsList = static_cast<MultiPlayerMenu_GameInfo_ComponentOptionsList_c*>(list);

    const std::pair<const char*, void*> titles[] = {
        {"mpmenus_GameInfoSeriesTypeTitle", seriesTypeTitle},
        {"mpmenus_GameInfoNumSeriesGamesTitle", numSeriesGamesTitle},
        {"mpmenus_GameInfoPlayListTitle", playListNameTitle},
        {"mpmenus_GameEntryInfoWorldName", worldNameTitle},
        {"mpmenus_GameEntryInfoGameName", gameNameTitle},
        {"mpmenus_AdvancedOptionsVehicleType", vehicleTypeTitle},
        {"mpmenus_AdvancedOptionsTeamPlayType", teamTypeTitle},
        {"mpmenus_GameEntryInfoVehicleAdviseTitle", vehicleAdviseTitle},
        {"mpmenus_AdvancedOptionsComponentOptions", componentOptionsTitle}};
    char16_t text[kTextSize] = {};
    for (const auto& [key, element] : titles)
    {
        LocTextReader_Get(&g_multiplayerText, key, text, kTextSize, 1);
        Common_util_82A25780(element, text);
    }
    XuiElementSetShow(componentOptionsTitle, 0);
    for (void* const element : {seriesType, numSeriesGames, playListName, playListDescription, worldName, gameName, vehicleType, teamType, vehicleAdvice})
        Common_util_82A25780(element, u"");

    NamedAssets_Find("live_randomrace", &randomRaceImage);
    NamedAssets_Find("live_randomsport", &randomSportImage);
    NamedAssets_Find("live_unknowngameimage", &placeholderImage);
    if (isCurrentGame)
    {
        if (const LiveChallenge* const challenge = Class82151840_util())
            imageAsset = Asset_Get(&challenge->image, 0);
    }
    usesSceneStacks = 0;
    return 1;
}

// 0x82573EA8
void MultiPlayerMenu_GameInfo_c::vf5()
{
    MultiPlayerMenu_GameInfo_c_ReleaseImages(this);
}

// 0x82573EB0. Shown while its page is filled and wanted; it finds its timeline's frames once, then follows them.
void MultiPlayerMenu_GameInfo_c::vf6(float)
{
    XuiElementSetShow(object, isPageFilled && isVisible);
    if (!hasFrames)
    {
        hasFrames = 1;
        for (int32_t i = 0; i < kFrameCount; ++i)
        {
            const int32_t result = XuiElementFindNamedFrame(object, kGameInfoFrames[i].c_str(), &frames[i]);
            if (result < 0 || (result == 0 && frames[i] == -1))
            {
                hasFrames = 0;
                break;
            }
        }
    }
    if (hasFrames)
    {
        XuiTimeline* timeline = nullptr;
        if (Common_util_821CC990(object, &timeline) >= 0 && timeline->reachedFrame >= 0)
            MultiPlayerMenu_GameInfo_c_UpdatePageTransition(this, timeline->namedFrames[timeline->reachedFrame].name);
    }
    if (!isAlwaysShown)
        XuiElementSetShow(object, Transitions_IsIdle() && g_lobbyCancelBox == kNoScene && !Live_HasPendingInvite());
    if (awaitsSlaveGame)
        MultiPlayerMenu_GameInfo_c_UpdateVehicleAndTeamTexts(this);
}

// 0x825681F0
MultiPlayerMenu_GameInfo_c* MultiPlayerMenu_GameInfo_c_FromHandle(void* object)
{
    if (!g_gameInfoClass)
    {
        g_gameInfoClass = XuiFindClass(u"MultiPlayerMenu_GameInfo_c");
        g_gameInfoBaseClass = XuiFindClass(u"XuiScene");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<MultiPlayerMenu_GameInfo_c*>(instance);
}

// 0x82574058
LiveChallenge* Class82151840_util()
{
    const MultiplayerInfo* const info = Multiplayer_GetInfo();
    if (!info->isSeries || !info->isSeriesRunning)
        return Multiplayer_Get();
    const auto game = static_cast<uint32_t>(Common_util_824DCC38()->seriesResults->finishedRounds);
    if (game >= static_cast<uint32_t>(Multiplayer_GetInfo()->seriesGames))
        return nullptr;
    LiveChallengeChoice entry{};
    return MultiplayerPrompts_util_824E4B48(&entry, Multiplayer_GetInfo(), game)->challenge;
}

// 0x82574100
void MultiPlayerMenu_GameInfo_c_ReleaseImages(MultiPlayerMenu_GameInfo_c* info)
{
    void* const images[] = {info->seriesImage, info->playListImage, info->gameImage, info->randomGameImage};
    for (void* const image : images)
        XuiFreeResources(image, 1);
    for (void* const image : images)
        Class82155C60_util_82A256B0(image, u"");
    if (info->imageTexture)
    {
        Common_util_82A53258(info->imageTexture, 1);
        info->imageTexture = nullptr;
    }
    if (info->imageAsset)
    {
        Asset_Release(info->imageAsset);
        info->imageAsset = nullptr;
    }
}

// 0x825741C8. A page is hidden before the next one is shown; at page 0 nothing more plays.
void MultiPlayerMenu_GameInfo_c_UpdatePageTransition(MultiPlayerMenu_GameInfo_c* info, const std::u16string& frame)
{
    if (info->shownPage == kTransitioning && kGameInfoFrames[info->doneFrame] == frame)
        info->shownPage = info->nextPage;
    if (info->shownPage == kTransitioning)
        return;
    if (info->wantedPage == info->shownPage)
    {
        MultiPlayerMenu_GameInfo_c_ShowCurrentPage(info);
        return;
    }
    if (info->shownPage)
    {
        info->nextPage = 0;
        info->startFrame = kHideFrames[info->shownPage] - 1;
        info->endFrame = kHideFrames[info->shownPage];
    }
    else
    {
        info->nextPage = info->wantedPage;
        info->startFrame = kShowFrames[info->wantedPage] - 1;
        info->endFrame = kShowFrames[info->wantedPage];
        info->isPageFilled = 0;
    }
    info->doneFrame = info->endFrame + 1;
    info->shownPage = kTransitioning;
    if (info->hasFrames)
    {
        XuiElementPlayTimeline(info->object, info->frames[info->startFrame], info->frames[info->startFrame],
                               info->frames[info->endFrame], 0, 0);
    }
}

// 0x82574300. Once connected, fills the wanted page; outside a game the old images go first.
void MultiPlayerMenu_GameInfo_c_ShowCurrentPage(MultiPlayerMenu_GameInfo_c* info)
{
    if (g_partyParty->state != kConnected || info->isPageFilled)
        return;
    if (!info->isCurrentGame)
        MultiPlayerMenu_GameInfo_c_ReleaseImages(info);
    switch (info->wantedPage)
    {
    case 0:
        info->isPageFilled = 1;
        break;
    case 1:
        info->isPageFilled = MultiPlayerMenu_GameInfo_c_ShowPlaylistInfo(info);
        break;
    case 2:
    case 4:
        info->isPageFilled = UsesStr_tex_mpGameInfo0x(info);
        break;
    case 3:
        info->isPageFilled = MultiPlayerMenu_GameInfo_c_ShowSeriesInfo(info);
        break;
    default:
        break;
    }
}

// 0x825743B0. The matchmaking menu's choice: its image, name and tip, the tip from the frontend texts when the
// menu texts lack it.
bool MultiPlayerMenu_GameInfo_c_ShowPlaylistInfo(MultiPlayerMenu_GameInfo_c* info)
{
    UIManager_B4* const menu = UIManager_Get()->menu;
    if (!menu)
        return false;
    UIManager_B4_30C* const playlists = menu->matchmakingMenu;
    const AssetId* const id = playlists->vf32();
    info->imageAsset = Asset_Get(id, 0);
    const std::u16string name = TextureName(u"tex://mpGameInfoPlaylist0x", *id);
    LoadImage(info, name);
    Class82155C60_util_82A256B0(info->playListImage, name.c_str());
    Common_util_82A25780(info->playListName, playlists->vf31());

    const std::string key = std::string("mpmenus_") + kMatchMakingTips[playlists->choice];
    char16_t text[kTextSize] = {};
    if (!LocTextReader_Get(&g_multiplayerText, key.c_str(), text, kTextSize, 1))
        LocTextReader_Get(&g_liveChallengeText, ("frontend__" + key).c_str(), text, kTextSize, 1);
    Common_util_82A25780(info->playListDescription, text);
    return true;
}

// 0x82574650
bool UsesStr_tex_mpGameInfo0x(MultiPlayerMenu_GameInfo_c* info)
{
    // The Xbox leaves the category unset with the default.
    ShownGame shown{0, 0, true, MultiPlayerMenu_util(0)};
    bool known = false;
    if (info->isCurrentGame || info->isSlaveGame)
    {
        if (const LiveChallenge* const current = Class82151840_util())
        {
            shown = CurrentGame(current);
            known = info->isCurrentGame || (g_slaveParty->state == kConnected && g_matchSettings);
        }
    }
    else if (UIManager_B4* const menu = UIManager_Get()->menu)
    {
        const MultiPlayerMenu_SpecificChallengeMenu_c_24& chosen = menu->challengeMenu->chosenChallenge;
        shown = {chosen.challengeId, static_cast<int32_t>(chosen.category), chosen.isRandom != 0,
                 static_cast<LiveChallenge*>(chosen.challenge)};
        known = true;
    }

    const std::u16string placeholderText = LocText("mpmenus_GameInfoUnknown");
    if (!known)
    {
        info->imageAsset = Asset_Get(&info->placeholderImage, 0);
        const std::u16string name = TextureName(u"tex://mpGameInfoUnknown0x", info->placeholderImage);
        LoadImage(info, name);
        Class82155C60_util_82A256B0(info->gameImage, name.c_str());
        Class82155C60_util_82A256B0(info->randomGameImage, u"");
        for (void* const element : {info->worldName, info->gameName, info->vehicleAdvice, info->vehicleType, info->teamType})
            Common_util_82A25780(element, placeholderText.c_str());
        XuiElementSetShow(info->componentOptionsTitle, 0);
        return false;
    }

    const LiveChallenge* const challenge = shown.challenge;
    if (shown.isRandom)
    {
        Common_util_82A25780(info->worldName, placeholderText.c_str());
        const bool race = shown.category == kRaceCategory;
        Common_util_82A25780(info->gameName, LocText(race ? "mpmenus_RandomRaceGame" : "mpmenus_RandomTaskGame").c_str());
        Common_util_82A25780(info->vehicleAdvice, placeholderText.c_str());
    }
    else
    {
        Common_util_82A25780(info->worldName, challenge->worldName.c_str());
        Common_util_82A25780(info->gameName, challenge->gameName.c_str());
        Common_util_82A25780(info->vehicleAdvice, MultiPlayerMenu_FormatVehicleAdvise(challenge).c_str());
    }
    if (info->wantedPage != 4)
        MultiPlayerMenu_GameInfo_c_UpdateVehicleAndTeamTexts(info);

    const AssetId* const id =
        shown.isRandom ? (shown.category == kRaceCategory ? &info->randomRaceImage : &info->randomSportImage) : &challenge->image;
    if (!info->imageAsset)
        info->imageAsset = Asset_Get(id, 0);
    const std::u16string name = TextureName(u"tex://mpGameInfo0x", *id);
    LoadImage(info, name);
    Class82155C60_util_82A256B0(shown.isRandom ? info->randomGameImage : info->gameImage, name.c_str());
    Class82155C60_util_82A256B0(shown.isRandom ? info->gameImage : info->randomGameImage, u"");
    return true;
}

// 0x82574C28. The slave's lobby gives them from its game, waiting while it has none; the menu from the party's fields.
void MultiPlayerMenu_GameInfo_c_UpdateVehicleAndTeamTexts(MultiPlayerMenu_GameInfo_c* info)
{
    char16_t text[kTextSize] = {};
    if (info->isSlaveGame)
    {
        if (!g_matchSettings)
        {
            const std::u16string placeholderText = LocText("mpmenus_GameInfoUnknown");
            Common_util_82A25780(info->vehicleType, placeholderText.c_str());
            Common_util_82A25780(info->teamType, placeholderText.c_str());
            info->awaitsSlaveGame = 1;
            return;
        }
        // The Xbox hands a null key for a mode past 1.
        const uint32_t mode = Class82159308_util_824B2008();
        const char* const key = mode == 0 ? g_liveGameTypes.vehicleTypeZeroKey : mode == 1 ? g_liveGameTypes.vehicleTypeOneKey : "";
        GameText_GetChallenge(key, text, kTextSize, 1);
        Common_util_82A25780(info->vehicleType, text);
        LocTextReader_Get(&g_multiplayerText, Multiplayer_IsTeamGame() ? "mpmenus_Teams" : "mpmenus_NoTeams", text,
                          kTextSize, 1);
        Common_util_82A25780(info->teamType, text);
        info->awaitsSlaveGame = 0;
        return;
    }
    MultiplayerSession* const party = g_partyParty;
    if (party->state != kConnected)
        return;
    UIManager_B4* const menu = UIManager_Get()->menu;
    if (!menu)
    {
        Common_util_82A25780(info->vehicleType, u"");
        Common_util_82A25780(info->teamType, u"");
        return;
    }
    const auto vehicleType = static_cast<uint8_t>(PartyFields(party)->vehicleMode.vf14());
    const auto teamPlay = static_cast<uint8_t>(PartyFields(party)->teamMode.vf14());
    Common_util_82A25780(info->vehicleType, MultiPlayerMenu_c_GetMenuText(menu->vehicleTypeMenu->menu,
                                                                     KeyFor(kVehicleTypeKeys, vehicleType), 1));
    Common_util_82A25780(info->teamType,
                         MultiPlayerMenu_c_GetMenuText(menu->teamPlayMenu->menu, KeyFor(kTeamPlayKeys, teamPlay), 1));
}

// 0x82574E70. The series menu's choice, its game count and image, once the slave's lobby has a game.
bool MultiPlayerMenu_GameInfo_c_ShowSeriesInfo(MultiPlayerMenu_GameInfo_c* info)
{
    UIManager_B4* const menu = UIManager_Get()->menu;
    const bool known = menu && g_slaveParty->state == kConnected && g_matchSettings;
    if (!known)
    {
        info->imageAsset = Asset_Get(&info->placeholderImage, 0);
        const std::u16string name = TextureName(u"tex://mpGameInfoUnknown0x", info->placeholderImage);
        LoadImage(info, name);
        Class82155C60_util_82A256B0(info->seriesImage, name.c_str());
        const std::u16string placeholderText = LocText("mpmenus_GameInfoUnknown");
        for (void* const element : {info->seriesType, info->numSeriesGames, info->vehicleType, info->teamType})
            Common_util_82A25780(element, placeholderText.c_str());
        XuiElementSetShow(info->componentOptionsTitle, 0);
        return false;
    }
    UIManager_B4_304* const series = menu->seriesTypeMenu;
    Common_util_82A25780(info->seriesType, series->vf31());
    const std::string games = std::to_string(static_cast<uint32_t>(Multiplayer_GetInfo()->seriesGames));
    Common_util_82A25780(info->numSeriesGames, std::u16string(games.begin(), games.end()).c_str());
    MultiPlayerMenu_GameInfo_c_UpdateVehicleAndTeamTexts(info);
    const AssetId* const id = series->vf32();
    info->imageAsset = Asset_Get(id, 0);
    const std::u16string name = TextureName(u"tex://mpGameInfoSeries0x", *id);
    LoadImage(info, name);
    Class82155C60_util_82A256B0(info->seriesImage, name.c_str());
    return true;
}

// 0x825751A0 is the deleting form: the kinds, the base's destructor and Mem_Free.
MultiPlayerMenu_GameInfo_ComponentOptionsList_c::~MultiPlayerMenu_GameInfo_ComponentOptionsList_c() = default;

// The vtable holds XuiClassList_vf1_wrapper itself here.
int32_t MultiPlayerMenu_GameInfo_ComponentOptionsList_c::HandleMessage(XuiMessage* message)
{
    return XuiClassList_vf1_wrapper(this, message);
}

// 0x82575218. The kind's option icon, or none.
int32_t MultiPlayerMenu_GameInfo_ComponentOptionsList_c::vf10(int32_t index, GameListItem* item)
{
    if (const AssetId* const icon = MultiPlayerMenu_GameInfo_ComponentOptionsList_c_vf10_helper(componentKinds.at(index)))
        ListItem_SetImageAsset(item, 0, icon);
    else
        ListItem_ClearImage(XuiSend_XM_2009(object, index), item, 0);
    return 1;
}

// The vtable holds Get32_1C_82CC58A8 itself here.
int32_t MultiPlayerMenu_GameInfo_ComponentOptionsList_c::vf12()
{
    return itemCount;
}

// 0x82575280
void MultiPlayerMenu_GameInfo_c_RegisterClasses()
{
    XuiClassInfo info{};
    info.name = u"MultiPlayerMenu_GameInfo_c";
    info.baseName = u"XuiScene";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = MultiPlayerMenu_GameInfo_c_CreateInstance;
    info.destroy = XuiCppScene_DestroyInstance;
    void* handle = nullptr;
    XuiRegisterClass(&info, &handle);
    g_gameInfoClass = XuiFindClass(u"MultiPlayerMenu_GameInfo_c");
    g_gameInfoBaseClass = XuiFindClass(u"XuiScene");

    info = XuiClassInfo{};
    info.name = u"MultiPlayerMenu_GameInfo_ComponentOptionsList_c";
    info.baseName = u"XuiList";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = MultiPlayerMenu_GameInfo_ComponentOptionsList_c_CreateInstance;
    info.destroy = XuiCppList_DestroyInstance;
    XuiRegisterClass(&info, &handle);
    g_gameInfoOptionsListClass = XuiFindClass(u"MultiPlayerMenu_GameInfo_ComponentOptionsList_c");
    g_gameInfoOptionsListBaseClass = XuiFindClass(u"XuiList");
}
