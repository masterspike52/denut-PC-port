#include "game/mp_menu_lists.h"

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <string>
#include <vector>

#include "core/array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/math.h"
#include "core/string_util.h"
#include "game/achievements.h"
#include "game/engine.h"
#include "game/hud_indicators.h"
#include "game/live_challenges.h"
#include "game/mp_menu.h"
#include "game/mp_options.h"
#include "game/mp_prompts.h"
#include "game/mp_series.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/party_party.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/xam.h"
#include "libraries/xui.h"

void* g_multiplayerMenuClass;     // 0x82E10334
void* g_multiplayerMenuBaseClass; // 0x82E10330
uint8_t g_mainMenuItemsFilled[8]; // 0x82E1A844

namespace
{
constexpr int32_t kChoices = 3;
constexpr uint32_t kVehicleKind = 1;
constexpr uint32_t kTeamKind = 2;
constexpr int32_t kSelectSound = 0;
constexpr int32_t kStartMode = 3;

// off_82D8B858 and off_82D8B864: the vehicle type menu's keys and tips.
constexpr const char16_t* kVehicleKeys[kChoices] = {u"AllVehicles", u"CustomVehicles", u"PresetVehicles"};
constexpr const char* kVehicleTips[kChoices] = {"TipVehicleTypeAll", "TipVehicleTypeCustom", "TipVehicleTypePreset"};
// off_82D8B8A0 and off_82D8B8AC: the team play menu's.
constexpr const char16_t* kTeamKeys[kChoices] = {u"Either", u"NoTeams", u"Teams"};
constexpr const char* kTeamTips[kChoices] = {"TipTeamPlayAny", "TipTeamPlaySolo", "TipTeamPlayTeam"};

// off_82D8B9D0 and off_82D8B9D8: the network menu's.
constexpr const char16_t* kNetworkKeys[2] = {u"Live", u"SystemLink"};
constexpr const char* kNetworkTips[2] = {"TipNetworkLive", "TipNetworkSystemlink"};
constexpr int32_t kNetworkChoices = 2;

constexpr int32_t kRankedType = 0;
constexpr int32_t kSocialType = 1;
constexpr int32_t kPrivateType = 2;
constexpr int32_t kSeriesType = 3;
constexpr int32_t kCoopType = 4;
constexpr int32_t kNoType = 5; // ends the lists
// off_82D8B9E0 and off_82D8BA08: the match types' keys and tips.
constexpr const char16_t* kTypeKeys[kNoType] = {u"RankedMatch", u"SocialMatch", u"PrivateMatch", u"PrivateSeries",
                                                u"Coop"};
constexpr const char* kTypeTips[kNoType] = {"TipMatchTypeRanked", "TipMatchTypeSocial", "TipMatchTypePrivateMatch",
                                            "TipMatchTypePrivateSeries", "TipMatchTypeCoop"};
// dword_82D8BA1C and dword_82D8BA30, by the network menu's mode through off_82D8BA3C.
constexpr int32_t kLiveTypes[] = {kRankedType, kSocialType, kPrivateType, kSeriesType, kNoType};
constexpr int32_t kSystemLinkTypes[] = {kPrivateType, kSeriesType, kNoType};
constexpr const int32_t* kTypeLists[2] = {kLiveTypes, kSystemLinkTypes};
constexpr uint32_t kKeyUp = 0x5810;        // VK_PAD_DPAD_UP
constexpr uint32_t kKeyDown = 0x5811;      // VK_PAD_DPAD_DOWN
constexpr uint32_t kKeyThumbUp = 0x5820;   // VK_PAD_LTHUMB_UP
constexpr uint32_t kKeyThumbDown = 0x5821; // VK_PAD_LTHUMB_DOWN

constexpr uint32_t kSeriesKind = 5;
constexpr int32_t kCustomSeries = 3;
constexpr int32_t kNoSeries = 4; // ends the lists
// off_82D8B900 and off_82D8B920: the series types' keys and tips.
constexpr const char16_t* kSeriesKeys[kNoSeries] = {u"All", u"AllRaces", u"AllTasks", u"CustomSeries"};
constexpr const char* kSeriesTips[kNoSeries] = {"TipPrivateSeriesTypeAll", "TipPrivateSeriesTypeAllRaces",
                                                "TipPrivateSeriesTypeAllTasks", "TipPrivateSeriesTypeCustomSeries"};
// off_82D8B958, by the network menu's mode: both list every type.
constexpr int32_t kSeriesTypes[] = {0, 1, 2, kCustomSeries, kNoSeries};
constexpr const int32_t* kSeriesLists[2] = {kSeriesTypes, kSeriesTypes};
constexpr float kSeriesOpacity = 0.8f; // the match types' private series while the series types show
constexpr float kOtherOpacity = 0.5f;  // the rest

constexpr uint32_t kChallengeTypeKind = 3;
// off_82D8BB5C and off_82D8BB68: the challenge type menu's keys and tips.
constexpr const char16_t* kChallengeTypeKeys[kChoices] = {u"AllTypes", u"Tasks", u"Races"};
constexpr const char* kChallengeTypeTips[kChoices] = {"TipChallengeTypeAny", "TipChallengeTypeTasks",
                                                      "TipChallengeTypeRaces"};

constexpr uint32_t kComponentKind = 4;
constexpr int32_t kComponentKinds = 5;
constexpr uint32_t kKeyY = 0x5803; // VK_PAD_Y
constexpr uint32_t kComponentDefaults[kComponentKinds] = {1, 1, 1, 1, 1}; // 0x82101A64
// off_82D8BB48: the component options menu's tips.
constexpr const char* kComponentTips[kComponentKinds] = {
    "TipComponentOptionsWeapons", "TipComponentOptionsPropulsion", "TipComponentOptionsGadgets",
    "TipComponentOptionsWheels", "TipComponentOptionsWings"};

constexpr int32_t kVehicleMenu = 0;
constexpr int32_t kTeamMenu = 1;
constexpr int32_t kComponentMenu = 3;
constexpr int32_t kNoMenu = 4; // ends the lists
// off_82D8BBAC and off_82D8BBBC: the advanced options menu's keys and tips.
constexpr const char16_t* kAdvancedKeys[kNoMenu] = {u"AdvancedOptionsVehicleType", u"AdvancedOptionsTeamPlayType",
                                                    u"AdvancedOptionsChallengeType", u"AdvancedOptionsComponentOptions"};
constexpr const char* kAdvancedTips[kNoMenu] = {"TipAdvancedOptionsVehicleType", "TipAdvancedOptionsTeamPlayType",
                                                "TipAdvancedOptionsChallengeType", "TipAdvancedOptionsComponentOptions"};
// off_82D8BBF0, by the match type: ranked and social get the challenge type, the private ones the component options.
constexpr int32_t kMatchMenus[] = {kVehicleMenu, kTeamMenu, 2, kNoMenu};
constexpr int32_t kPrivateMenus[] = {kVehicleMenu, kTeamMenu, kComponentMenu, kNoMenu};
constexpr int32_t kNoMenus[] = {kNoMenu};
constexpr const int32_t* kAdvancedLists[kNoType] = {kMatchMenus, kMatchMenus, kPrivateMenus, kPrivateMenus, kNoMenus};

// The main menu's item kinds, g_mainMenuItemKinds's values.
constexpr int32_t kCoopBuddyItem = 0;
constexpr int32_t kStartItem = 2;
constexpr int32_t kMatchTypeItem = 3;
constexpr int32_t kSeriesItem = 4;
constexpr int32_t kChallengeItem = 5;
constexpr int32_t kRulesItem = 6;
constexpr int32_t kPlaylistItem = 7;
constexpr int32_t kItemKinds = 8;
// off_82D8BA98 and off_82D8BAF8: the kinds' keys and XUI visuals.
constexpr const char16_t* kMainKeys[kItemKinds] = {u"FindCoopBuddy",   u"Network",         u"Start",
                                                   u"MatchType",       u"SeriesChallenge", u"SingleChallenge",
                                                   u"AdvancedOptions", u"MatchMakingOptions"};
constexpr const char16_t* kMainVisuals[kItemKinds] = {
    u"mp_main_menu_list_item_icon_nosubtext", u"network_menu_list_item",
    u"mp_main_menu_list_item_start",          u"mp_main_menu_list_item_icon",
    u"mp_main_menu_list_item_customseries",   u"mp_main_menu_list_item_icon_dlc",
    u"mp_main_menu_list_item_icon_matchrules", u"mp_main_menu_list_item_icon"};
// off_82D8BAB8 and off_82D8BAD8: the tips for the host and for the rest.
constexpr const char* kMainHostTips[kItemKinds] = {
    "TipMainFindCoopBuddy",   "TipMainNetwork",         "TipMainStartDLC",        "TipMainMatchType",
    "TipMainSeriesChallenge", "TipMainSingleChallenge", "TipMainAdvancedOptions", "TipMainMatchMakingOptionsDLC"};
constexpr const char* kMainGuestTips[kItemKinds] = {"TipMainNotHost", "TipMainNotHost", "TipMainStartNotHost",
                                                    "TipMainNotHost", "TipMainNotHost", "TipMainNotHost",
                                                    "TipMainNotHost", "TipMainNotHost"};
constexpr uint8_t kDlcItems[kItemKinds] = {0, 0, 0, 0, 0, 1, 0, 0}; // byte_820FFBB8
constexpr float kItemGap = 10.0f;
constexpr int32_t kRefusedSound = 5;
constexpr int32_t kNoMessageBox = -1;
constexpr int32_t kLiveMode = 2;
constexpr int32_t kConnected = 5;
constexpr int32_t kCoopPair = 2; // the party list's count once both co-op players are in

constexpr uint32_t kMatchMakingKind = 6;
constexpr int32_t kPlaylists = 9;
constexpr int32_t kRestrictedPlaylists = 4; // while Session_HasContentRestrictedPlayer holds
constexpr int32_t kDlcPlaylist = 8;
// off_82D8BA44 and off_82D8BA68: the playlists' keys and tips.
constexpr const char16_t* kPlaylistKeys[kPlaylists] = {
    u"MatchMakingOptionsAnyMatch", u"MatchMakingOptionsNewbs",    u"MatchMakingOptionsMovinOn",
    u"MatchMakingOptionsBuddyUp",  u"MatchMakingOptionsSportHead", u"MatchMakingOptionsAthletes",
    u"MatchMakingOptionsFightin",  u"MatchMakingOptionsSpeedDemons", u"MatchMakingOptionsDLC"};
constexpr const char* kPlaylistTips[kPlaylists] = {
    "TipMatchMakingOptionsAnyMatch", "TipMatchMakingOptionsNewbs",    "TipMatchMakingOptionsMovinOn",
    "TipMatchMakingOptionsBuddyUp",  "TipMatchMakingOptionsSportHead", "TipMatchMakingOptionsAthletes",
    "TipMatchMakingOptionsFightin",  "TipMatchMakingOptionsSpeedDemons", "TipMatchMakingOptionsDLC"};
// byte_82D8BA8C: the playlists ranked allows with two or more in the party list.
constexpr uint8_t kRankedPlaylists[kPlaylists] = {1, 1, 1, 1, 1, 1, 1, 1, 1};

bool IsHost(const MultiplayerSession* party)
{
    return party->localMachine && party->localMachine->isHost;
}

// Inlined into each pop: the top menu takes the pop's transitions, then the cue plays.
void PopMenu(MultiPlayerMenu_c* menu, int32_t startFrame, int32_t endFrame, int32_t doneFrame, int32_t cue)
{
    MultiPlayerMenuStackEntry& top = menu->menus[menu->menuCount - 1];
    top.startFrame = startFrame;
    top.endFrame = endFrame;
    top.doneFrame = doneFrame;
    top.isPopped = 1;
    Audio_PlayCueFromTable(g_frontendSounds, cue);
}

// Inlined wherever the match type changes: the other menus follow once the list has its menu.
void SetType(MultiPlayerMenu_MatchTypeMenu_c* list, int32_t type)
{
    list->matchType = type;
    if (list->menu)
        MultiPlayerMenu_MatchTypeMenu_c_UpdateOtherMenus(list, type);
}

// Inlined into each refill: deletes the items the list has.
void DeleteItems(XuiClassList* list)
{
    const auto count = static_cast<int32_t>(Array_Count(list->listItems));
    if (count > 0)
        XuiList_DeleteItems(list->object, 0, count);
}

void ShowTick(void* list, int32_t index, bool show)
{
    void* const control = XuiList_GetItemControl(list, index);
    ListItem_ShowTickIcon(&control, show);
}

// Inlined twice: the item's image state flips and its column 1 image goes.
void RedrawComponent(MultiPlayerMenu_ComponentOptionsMenu_c* list, int32_t index, GameListItem* item)
{
    list->drawToggles[index] = list->drawToggles[index] == 1 ? 2 : 1;
    ListItem_ClearImage(XuiList_GetItemControl(list->object, index), item, 1);
}

// Inlined twice: the options go to the party's field in a new ComponentOptionsVDT.
void SendComponentOptions(const MultiPlayerMenu_ComponentOptionsMenu_c* list)
{
    auto* const options = new ComponentOptionsVDT;
    std::copy(std::begin(list->lastOptions), std::end(list->lastOptions), options->options);
    NetField_SetRefPtr(&PartyFields(g_partyParty)->componentOptions, options);
}
} // namespace

// 0x82570E48
MultiPlayerMenu_c* MultiPlayerMenu_c_FromHandle(void* object)
{
    if (!g_multiplayerMenuClass)
    {
        g_multiplayerMenuClass = XuiFindClass(u"MultiPlayerMenu_c");
        g_multiplayerMenuBaseClass = XuiFindClass(u"XuiScene");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<MultiPlayerMenu_c*>(instance);
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t MultiPlayerMenuList::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

namespace
{
// The body of 0x82570EC0, which both list kinds' vtables hold: climbs past the XuiGroup parents to the scene.
MultiPlayerMenu_c* FindMenu(void* object)
{
    void* parent = nullptr;
    XuiElementGetParent(object, &parent);
    while (XuiGetObjectClass(parent) == XuiFindClass(u"XuiGroup"))
        XuiElementGetParent(parent, &parent);
    return MultiPlayerMenu_c_FromHandle(parent);
}
} // namespace

// 0x82570EC0
void MultiPlayerMenuList::OnInit()
{
    menu = FindMenu(object);
}

// 0x82CC58B0
int32_t MultiPlayerMenuList::GetItemCount()
{
    return itemCount;
}

// 0x82576ED0
bool MultiPlayerMenuList::Open()
{
    return Refill();
}

// 0x824E3AD0
void MultiPlayerMenuList::Close(int32_t) {}

// 0x826B9BC8
int32_t MultiPlayerMenuList::HandleKey(int32_t, uint32_t)
{
    return 0;
}

// 0x826B9BC8
int32_t MultiPlayerMenuList::ClearMatchSearches()
{
    return 0;
}

// 0x82570F30
const char* MultiPlayerMenuList::GetTitleKey()
{
    return "";
}

// 0x82576F18
const char16_t* MultiPlayerMenuList::GetChoiceText()
{
    return u"";
}

// 0x826B9BC8
const AssetId* MultiPlayerMenuList::GetChoiceImage()
{
    return nullptr;
}

// 0x826B9BC8
bool MultiPlayerMenuList::CanViewOptions()
{
    return false;
}

// 0x826B9BC8
int32_t MultiPlayerMenuList::IsCurrentItemDlc()
{
    return 0;
}

// 0x826B9BC8
int32_t MultiPlayerMenuList::vf35()
{
    return 0;
}

// 0x8256FB58. Under a pushed menu the Xbox asks CanViewOptions before the host check; the answer is the same.
void MultiPlayerMenuList::FillButtonBarLabels(ButtonBarLabels* labels, int32_t mode)
{
    const char* const back = MultiPlayerMenu_c_GetBackButtonKey(menu);
    const bool host = IsHost(g_partyParty);
    if (mode == kStartMode)
    {
        if (host)
            labels->a = "mpfrontend_start";
    }
    else
    {
        if (!menu->menuCount)
        {
            ButtonBarLabels_Clear(labels);
            return;
        }
        if (host)
            labels->a = "mpfrontend_select";
        else if (CanViewOptions())
            labels->a = "mpfrontend_viewoptions";
    }
    labels->b = back;
}

// The constructor is inlined into MultiPlayerMenu_NetworkMenu_c_CreateInstance.
MultiPlayerMenu_NetworkMenu_c::MultiPlayerMenu_NetworkMenu_c() : choice(UIManager_Get()->allowsLive ? 0 : 1) {}

// 0x82578570 is the deleting form: the base's destructor and Mem_Free.
MultiPlayerMenu_NetworkMenu_c::~MultiPlayerMenu_NetworkMenu_c() = default;

// 0x825785C8
int32_t MultiPlayerMenu_NetworkMenu_c::FillItem(int32_t index, GameListItem* item)
{
    ListItem_SetText(item, 0, MultiPlayerMenu_c_GetMenuText(menu, kNetworkKeys[index], 1));
    return 1;
}

// 0x825786D8. An enabled choice names the friends caption, refills the match types and pops, which does nothing here.
void MultiPlayerMenu_NetworkMenu_c::ChooseItem(int32_t index)
{
    if (!XuiList_IsItemEnabled(object, index))
        return;
    MultiPlayerMenu_SetFriendsOrSyslinkCaption(this, index);
    menu->matchTypeMenu->Refill();
    Close(0);
}

// 0x82578620
bool MultiPlayerMenu_NetworkMenu_c::Refill()
{
    if (itemCount)
        DeleteItems(this);
    itemCount = kNetworkChoices;
    XuiClassList_InsertItemsAtTop(this, kNetworkChoices);
    XuiList_SetCurrentItemInView(object, choice);
    return true;
}

// 0x825786A0. The Xbox reads before the table without a current item; this gives "".
const char* MultiPlayerMenu_NetworkMenu_c::GetTipKey()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    return current >= 0 ? kNetworkTips[current] : "";
}

// 0x82578758
const char16_t* MultiPlayerMenu_NetworkMenu_c::GetChoiceText()
{
    return MultiPlayerMenu_c_GetMenuText(menu, kNetworkKeys[choice], 1);
}

// 0x82578778
void MultiPlayerMenu_SetFriendsOrSyslinkCaption(MultiPlayerMenu_NetworkMenu_c* list, int32_t mode)
{
    MultiPlayerMenu_c* const menu = list->menu;
    list->choice = mode;
    const char16_t* const key = mode ? u"SyslinkPartiesCaption" : u"FriendsCaption";
    XuiTextElement_SetText(menu->friendsCaption, MultiPlayerMenu_c_GetMenuText(menu, key, 1));
}

// 0x8256A7A8
int32_t MultiPlayerMenu_NetworkMenu_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerMenu_NetworkMenu_c();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x8257F2F0
MultiPlayerMenu_PrivateSeriesTypeMenu_c::MultiPlayerMenu_PrivateSeriesTypeMenu_c()
{
    MultiplayerOptions* const options = MultiplayerOptions_Get();
    MultiplayerOptions_AttachMenu(options, this, kSeriesKind);
    MultiplayerOptions_RestoreMenu(options, kSeriesKind);
    NamedAssets_Find("texture_multiplayer_seriestype_all", &typeImages[0]);
    NamedAssets_Find("texture_multiplayer_seriestype_allraces", &typeImages[1]);
    NamedAssets_Find("texture_multiplayer_seriestype_allsports", &typeImages[2]);
    NamedAssets_Find("texture_multiplayer_seriestype_custom", &typeImages[kCustomSeries]);
}

// 0x8257F3A8 is the deleting form: the options let go of the list, then the base's destructor and Mem_Free.
MultiPlayerMenu_PrivateSeriesTypeMenu_c::~MultiPlayerMenu_PrivateSeriesTypeMenu_c()
{
    MultiplayerOptions_DetachMenu(MultiplayerOptions_Get(), kSeriesKind);
}

// 0x8257F410. The tick shows on the row whose index is the type, while the match type is the private series.
int32_t MultiPlayerMenu_PrivateSeriesTypeMenu_c::FillItem(int32_t index, GameListItem* item)
{
    const int32_t type = listedTypes[index];
    if (!IsHost(g_partyParty))
        ListItem_SetEnabled(item, 0);
    ListItem_SetText(item, 0, MultiPlayerMenu_c_GetMenuText(menu, kSeriesKeys[type], 1));
    ListItem_SetImageAsset(item, 1, &typeImages[type]);
    ShowTick(object, index, menu->matchTypeMenu->matchType == kSeriesType && index == seriesType);
    return 1;
}

// 0x8257F620. Dims the match types under it, the private series less.
bool MultiPlayerMenu_PrivateSeriesTypeMenu_c::Open()
{
    Refill();
    MultiPlayerMenu_c_PushMenu(menu, this, 13, 14, 15);
    const MultiPlayerMenu_MatchTypeMenu_c* const types = menu->matchTypeMenu;
    for (int32_t i = 0; i < types->itemCount; ++i)
        XuiElementSetOpacity(XuiList_GetItemControl(types->object, i),
                             types->listedTypes[i] == kSeriesType ? kSeriesOpacity : kOtherOpacity);
    return true;
}

// 0x8257F6E0
void MultiPlayerMenu_PrivateSeriesTypeMenu_c::Close(int32_t cue)
{
    PopMenu(menu, 16, 17, 18, cue);
    const MultiPlayerMenu_MatchTypeMenu_c* const types = menu->matchTypeMenu;
    for (int32_t i = 0; i < types->itemCount; ++i)
        XuiElementSetOpacity(XuiList_GetItemControl(types->object, i), 1.0f);
}

// 0x8257F7A0. Up goes back to the match types.
int32_t MultiPlayerMenu_PrivateSeriesTypeMenu_c::HandleKey(int32_t, uint32_t key)
{
    if (key != kKeyThumbUp && key != kKeyUp)
        return 0;
    Close(1);
    return 1;
}

// 0x8257F7F0. Picking any type makes the match a private series.
void MultiPlayerMenu_PrivateSeriesTypeMenu_c::ChooseItem(int32_t index)
{
    if (listedTypes[index] == kCustomSeries)
        menu->mainMenu->itemsToReselect[kSeriesItem] = 1;
    menu->popsToMainMenu = 1;
    seriesType = listedTypes[index];
    Close(0);
    SetType(menu->matchTypeMenu, kSeriesType);
    Player_NoteProgressTime(g_session.players[0]);
}

// 0x8257F510. Keeps the current type, else falls back to the first; the Xbox scrolls to the type, not its row.
bool MultiPlayerMenu_PrivateSeriesTypeMenu_c::Refill()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    int32_t wanted = current < 0 ? seriesType : listedTypes[current];
    if (itemCount)
        DeleteItems(this);
    filledForNetwork = menu->networkMenu->choice;
    listedTypes = kSeriesLists[filledForNetwork];
    bool found = false;
    for (itemCount = 0; listedTypes[itemCount] != kNoSeries; ++itemCount)
    {
        if (listedTypes[itemCount] == wanted)
            found = true;
    }
    XuiClassList_InsertItemsAtTop(this, itemCount);
    if (!found)
    {
        wanted = listedTypes[0];
        seriesType = wanted;
    }
    XuiList_SetCurrentItemInView(object, wanted);
    return true;
}

// 0x8257F8A0. The Xbox reads listedTypes[-1] without a current item; this gives "".
const char* MultiPlayerMenu_PrivateSeriesTypeMenu_c::GetTipKey()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    return current >= 0 ? kSeriesTips[listedTypes[current]] : "";
}

// The vtable holds 0x825782F8 itself here.
const char* MultiPlayerMenu_PrivateSeriesTypeMenu_c::GetTitleKey()
{
    return "TitleMatchType";
}

// 0x8257F8F0
const char16_t* MultiPlayerMenu_PrivateSeriesTypeMenu_c::GetChoiceText()
{
    return MultiPlayerMenu_c_GetMenuText(menu, kSeriesKeys[seriesType], 1);
}

// 0x8257F910
const AssetId* MultiPlayerMenu_PrivateSeriesTypeMenu_c::GetChoiceImage()
{
    return &typeImages[seriesType];
}

// 0x8256AAC0
int32_t MultiPlayerMenu_PrivateSeriesTypeMenu_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerMenu_PrivateSeriesTypeMenu_c();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x82577D18. Starts at the options' saved type where it's allowed: ranked and social only with allowsLive set, where
// ranked becomes social, and co-op only when the UI manager's isCoop asks for it.
MultiPlayerMenu_MatchTypeMenu_c::MultiPlayerMenu_MatchTypeMenu_c()
{
    if (UIManager_Get()->isCoop)
    {
        SetType(this, kCoopType);
    }
    else
    {
        const MultiplayerOptions* const options = MultiplayerOptions_Get();
        int32_t type = options->hasMatchType ? options->matchType : kNoType;
        const UIManager* const manager = UIManager_Get();
        bool allowed = true;
        if (type == kRankedType || type == kSocialType)
            allowed = manager->allowsLive;
        else if (type == kCoopType || type == kNoType)
            allowed = false;
        if (allowed)
        {
            if (type == kRankedType)
                type = kSocialType;
            SetType(this, type);
        }
        else
        {
            SetType(this, manager->allowsLive ? kSocialType : kPrivateType);
        }
    }
    NamedAssets_Find("texture_multiplayer_matchtype_ranked", &typeImages[kRankedType]);
    NamedAssets_Find("texture_multiplayer_matchtype_social", &typeImages[kSocialType]);
    NamedAssets_Find("texture_multiplayer_matchtype_privatematch", &typeImages[kPrivateType]);
    NamedAssets_Find("texture_multiplayer_matchtype_privateseries", &typeImages[kSeriesType]);
}

// 0x82577E70 is the deleting form: the base's destructor and Mem_Free.
MultiPlayerMenu_MatchTypeMenu_c::~MultiPlayerMenu_MatchTypeMenu_c() = default;

// 0x82577EC8. Only the host may change it.
int32_t MultiPlayerMenu_MatchTypeMenu_c::FillItem(int32_t index, GameListItem* item)
{
    const int32_t type = listedTypes[index];
    if (!IsHost(g_partyParty))
        ListItem_SetEnabled(item, 0);
    ListItem_SetText(item, 0, MultiPlayerMenu_c_GetMenuText(menu, kTypeKeys[type], 1));
    ListItem_SetImageAsset(item, 1, &typeImages[type]);
    ShowTick(object, index, type == matchType);
    return 1;
}

// 0x825780F0
bool MultiPlayerMenu_MatchTypeMenu_c::Open()
{
    Refill();
    MultiPlayerMenu_c_PushMenu(menu, this, 7, 8, 9);
    return true;
}

// 0x82578140
void MultiPlayerMenu_MatchTypeMenu_c::Close(int32_t cue)
{
    PopMenu(menu, 10, 11, 12, cue);
}

// 0x82578188. Down on the private series opens the series types.
int32_t MultiPlayerMenu_MatchTypeMenu_c::HandleKey(int32_t index, uint32_t key)
{
    if (index < 0 || listedTypes[index] != kSeriesType || (key != kKeyThumbDown && key != kKeyDown))
        return 0;
    menu->seriesTypeMenu->Open();
    return 1;
}

// 0x825781F8. The private series opens the series types instead of being taken.
void MultiPlayerMenu_MatchTypeMenu_c::ChooseItem(int32_t index)
{
    const auto type = static_cast<uint32_t>(listedTypes[index]);
    if (type < kPrivateType)
    {
        SetType(this, static_cast<int32_t>(type));
        Close(0);
        menu->mainMenu->itemsToReselect[kPlaylistItem] = 1;
    }
    else if (type == kPrivateType)
    {
        SetType(this, kPrivateType);
        Close(0);
        menu->mainMenu->itemsToReselect[kChallengeItem] = 1;
    }
    else if (type < kCoopType)
    {
        menu->seriesTypeMenu->Open();
    }
    Player_NoteProgressTime(g_session.players[0]);
}

// 0x82577FB8. Lists the types of the network menu's mode, keeping the current one; one that isn't listed falls back
// to the first, unless it's co-op.
bool MultiPlayerMenu_MatchTypeMenu_c::Refill()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    const int32_t wanted = current < 0 ? matchType : listedTypes[current];
    if (itemCount)
        DeleteItems(this);
    int32_t selected = -1;
    filledForNetwork = menu->networkMenu->choice;
    listedTypes = kTypeLists[filledForNetwork];
    for (itemCount = 0; listedTypes[itemCount] != kNoType; ++itemCount)
    {
        if (listedTypes[itemCount] == wanted)
            selected = itemCount;
    }
    XuiClassList_InsertItemsAtTop(this, itemCount);
    if (selected == -1 && matchType != kCoopType)
    {
        SetType(this, listedTypes[0]);
        selected = 0;
    }
    XuiList_SetCurrentItemInView(object, selected);
    return true;
}

// 0x82578308. The Xbox reads listedTypes[-1] without a current item; this gives "".
const char* MultiPlayerMenu_MatchTypeMenu_c::GetTipKey()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    return current >= 0 ? kTypeTips[listedTypes[current]] : "";
}

// 0x825782F8
const char* MultiPlayerMenu_MatchTypeMenu_c::GetTitleKey()
{
    return "TitleMatchType";
}

// 0x82578358. A private series is named by the series type menu.
const char16_t* MultiPlayerMenu_MatchTypeMenu_c::GetChoiceText()
{
    const auto type = static_cast<uint32_t>(matchType);
    if (type == kSeriesType)
        return menu->seriesTypeMenu->GetChoiceText();
    if (type >= static_cast<uint32_t>(kNoType))
        return nullptr;
    return MultiPlayerMenu_c_GetMenuText(menu, kTypeKeys[type], 1);
}

// 0x825783B0
const AssetId* MultiPlayerMenu_MatchTypeMenu_c::GetChoiceImage()
{
    if (matchType == kCoopType)
        return nullptr;
    if (matchType == kSeriesType)
        return menu->seriesTypeMenu->GetChoiceImage();
    return &typeImages[matchType];
}

// 0x825783F8
bool MultiPlayerMenu_MatchTypeMenu_c::CanViewOptions()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    return current >= 0 && listedTypes[current] == kSeriesType;
}

// 0x8256A388
int32_t MultiPlayerMenu_MatchTypeMenu_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerMenu_MatchTypeMenu_c();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x825777A0
MultiPlayerMenu_MatchMakingOptionsMenu_c::MultiPlayerMenu_MatchMakingOptionsMenu_c()
{
    MultiplayerOptions* const options = MultiplayerOptions_Get();
    MultiplayerOptions_AttachMenu(options, this, kMatchMakingKind);
    MultiplayerOptions_RestoreMenu(options, kMatchMakingKind);
    NamedAssets_Find("texture_multiplayer_playlist_random", &playlistImages[0]);
    NamedAssets_Find("texture_multiplayer_playlist_newbies", &playlistImages[1]);
    NamedAssets_Find("texture_multiplayer_playlist_movinon", &playlistImages[2]);
    NamedAssets_Find("texture_multiplayer_playlist_buddyup", &playlistImages[3]);
    NamedAssets_Find("texture_multiplayer_playlist_athletes", &playlistImages[5]);
    NamedAssets_Find("texture_multiplayer_playlist_sporthead", &playlistImages[4]);
    NamedAssets_Find("texture_multiplayer_playlist_fightin", &playlistImages[6]);
    NamedAssets_Find("texture_multiplayer_playlist_speeddemons", &playlistImages[7]);
    NamedAssets_Find("texture_multiplayer_playlist_dlc", &playlistImages[kDlcPlaylist]);
}

// 0x825778A8 is the deleting form: the options let go of the list, then the base's destructor and Mem_Free.
MultiPlayerMenu_MatchMakingOptionsMenu_c::~MultiPlayerMenu_MatchMakingOptionsMenu_c()
{
    MultiplayerOptions_DetachMenu(MultiplayerOptions_Get(), kMatchMakingKind);
}

// 0x82577910. Only the host may pick, what the match type allows; the DLC playlist also needs g_loadedDlcCount above 0.
int32_t MultiPlayerMenu_MatchMakingOptionsMenu_c::FillItem(int32_t index, GameListItem* item)
{
    bool enabled = IsHost(g_partyParty) && MultiPlayerMenu_MatchMakingOptionsMenu_c_IsPlaylistAllowed(menu->matchTypeMenu->matchType, index);
    if (index == kDlcPlaylist)
        enabled = enabled && g_loadedDlcCount > 0;
    ListItem_SetEnabled(item, enabled);
    ListItem_SetText(item, 0, MultiPlayerMenu_c_GetMenuText(menu, kPlaylistKeys[index], 1));
    ListItem_SetImageAsset(item, 1, &playlistImages[index]);
    ShowTick(object, index, index == choice);
    return 1;
}

// 0x82577AF0
bool MultiPlayerMenu_MatchMakingOptionsMenu_c::Open()
{
    Refill();
    MultiPlayerMenu_c_PushMenu(menu, this, 25, 26, 27);
    return true;
}

// 0x82577B40
void MultiPlayerMenu_MatchMakingOptionsMenu_c::Close(int32_t cue)
{
    PopMenu(menu, 28, 29, 30, cue);
}

// 0x82577B88
void MultiPlayerMenu_MatchMakingOptionsMenu_c::ChooseItem(int32_t index)
{
    choice = index;
    Close(0);
    Player_NoteProgressTime(g_session.players[0]);
}

// 0x82577A30. Only the first four playlists while Session_HasContentRestrictedPlayer holds.
bool MultiPlayerMenu_MatchMakingOptionsMenu_c::Refill()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    if (itemCount)
        DeleteItems(this);
    itemCount = Session_HasContentRestrictedPlayer() ? kRestrictedPlaylists : kPlaylists;
    XuiClassList_InsertItemsAtTop(this, itemCount);
    XuiList_SetCurrentItemInView(object, current < 0 ? choice : current);
    return true;
}

// 0x82577BD0. The Xbox reads before the table without a current item; this gives "".
const char* MultiPlayerMenu_MatchMakingOptionsMenu_c::GetTipKey()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    return current >= 0 ? kPlaylistTips[current] : "";
}

// 0x82577C08
const char* MultiPlayerMenu_MatchMakingOptionsMenu_c::GetTitleKey()
{
    return "TitlePlaylist";
}

// 0x82577C18
const char16_t* MultiPlayerMenu_MatchMakingOptionsMenu_c::GetChoiceText()
{
    return MultiPlayerMenu_c_GetMenuText(menu, kPlaylistKeys[choice], 1);
}

// 0x82577C38
const AssetId* MultiPlayerMenu_MatchMakingOptionsMenu_c::GetChoiceImage()
{
    return &playlistImages[choice];
}

// 0x82577C50
bool MultiPlayerMenu_MatchMakingOptionsMenu_c::CanViewOptions()
{
    return XuiList_GetCurrentItem(object) == kDlcPlaylist;
}

// 0x8256A728
int32_t MultiPlayerMenu_MatchMakingOptionsMenu_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerMenu_MatchMakingOptionsMenu_c();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x82577C90
bool MultiPlayerMenu_MatchMakingOptionsMenu_c_IsPlaylistAllowed(int32_t type, int32_t playlist)
{
    if (type == kSocialType)
        return true;
    if (type != kRankedType)
        return false;
    const MultiPlayerMenu_c* const menu = UIManager_Get()->menu;
    const auto parties = menu ? static_cast<uint32_t>(menu->party->GetItemCount()) : 0u;
    if (parties > 1)
        return kRankedPlaylists[playlist] != 0;
    return true;
}

// 0x82584BC0
MultiPlayerMenu_VehicleTypeMenu_c::MultiPlayerMenu_VehicleTypeMenu_c()
{
    MultiplayerOptions* const options = MultiplayerOptions_Get();
    MultiplayerOptions_AttachMenu(options, this, kVehicleKind);
    MultiplayerOptions_RestoreMenu(options, kVehicleKind);
    NamedAssets_Find("texture_multiplayer_vehiclechoice_any", &choiceImages[0]);
    NamedAssets_Find("texture_multiplayer_vehiclechoice_custom", &choiceImages[1]);
    NamedAssets_Find("texture_multiplayer_vehiclechoice_preset", &choiceImages[2]);
}

// 0x82584C70 is the deleting form: the options let go of the list, then the base's destructor and Mem_Free.
MultiPlayerMenu_VehicleTypeMenu_c::~MultiPlayerMenu_VehicleTypeMenu_c()
{
    MultiplayerOptions_DetachMenu(MultiplayerOptions_Get(), kVehicleKind);
}

// 0x82584CD8. Only the host may change it.
int32_t MultiPlayerMenu_VehicleTypeMenu_c::FillItem(int32_t index, GameListItem* item)
{
    if (!IsHost(g_partyParty))
        ListItem_SetEnabled(item, 0);
    ListItem_SetText(item, 0, MultiPlayerMenu_c_GetMenuText(menu, kVehicleKeys[index], 1));
    ListItem_SetImageAsset(item, 1, &choiceImages[index]);
    ShowTick(object, index, index == choice);
    return 1;
}

// 0x82584DA8. While Session_HasContentRestrictedPlayer holds, only presets may be chosen.
bool MultiPlayerMenu_VehicleTypeMenu_c::Refill()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    if (itemCount)
        DeleteItems(this);
    itemCount = kChoices;
    XuiClassList_InsertItemsAtTop(this, kChoices);
    if (Session_HasContentRestrictedPlayer())
    {
        XuiSend_XM_CONTROL_SET_ENABLE(XuiList_GetItemControl(object, 0), 0);
        XuiSend_XM_CONTROL_SET_ENABLE(XuiList_GetItemControl(object, 1), 0);
    }
    else
    {
        void* const first = XuiList_GetItemControl(object, 0);
        XuiSend_XM_CONTROL_SET_ENABLE(first, XuiControlIsEnabled(first));
        void* const second = XuiList_GetItemControl(object, 1);
        XuiSend_XM_CONTROL_SET_ENABLE(second, XuiControlIsEnabled(second));
        void* const control = XuiList_GetItemControl(object, 0);
        XuiSend_XM_CONTROL_SET_ENABLE(control, allowsFirstItem && XuiControlIsEnabled(control));
    }
    XuiList_SetCurrentItemInView(object, current < 0 ? choice : current);
    return true;
}

// 0x82584ED8
void MultiPlayerMenu_VehicleTypeMenu_c::ChooseItem(int32_t index)
{
    const int32_t old = choice;
    choice = index;
    Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
    if (old == index)
        return;
    ShowTick(object, index, true);
    ShowTick(object, old, false);
    Player_NoteProgressTime(g_session.players[0]);
}

// 0x82584F60
const char* MultiPlayerMenu_VehicleTypeMenu_c::GetTipKey()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    return current >= 0 ? kVehicleTips[current] : "";
}

// The vtable holds 0x82571A58 itself here.
const char* MultiPlayerMenu_VehicleTypeMenu_c::GetTitleKey()
{
    return "TitleMatchRules";
}

// 0x82584FA8
const char16_t* MultiPlayerMenu_VehicleTypeMenu_c::GetChoiceText()
{
    return MultiPlayerMenu_c_GetMenuText(menu, kVehicleKeys[choice], 1);
}

// The vtable holds 0x82584FC8 itself here.
const AssetId* MultiPlayerMenu_VehicleTypeMenu_c::GetChoiceImage()
{
    return &choiceImages[choice];
}

// 0x82584FE0
const char16_t* MultiPlayerMenu_VehicleTypeMenu_c::GetSettingName()
{
    return MultiPlayerMenu_c_GetMenuText(menu, u"AdvancedOptionsVehicleType", 1);
}

// 0x8256ACC0
int32_t MultiPlayerMenu_VehicleTypeMenu_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerMenu_VehicleTypeMenu_c();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x82584640
MultiPlayerMenu_TeamPlayMenu_c::MultiPlayerMenu_TeamPlayMenu_c()
{
    MultiplayerOptions* const options = MultiplayerOptions_Get();
    MultiplayerOptions_AttachMenu(options, this, kTeamKind);
    MultiplayerOptions_RestoreMenu(options, kTeamKind);
    NamedAssets_Find("texture_multiplayer_teamplaychoice_any", &choiceImages[0]);
    NamedAssets_Find("texture_multiplayer_teamplaychoice_solo", &choiceImages[1]);
    NamedAssets_Find("texture_multiplayer_teamplaychoice_teams", &choiceImages[2]);
}

// 0x825846F0 is the deleting form: the options let go of the list, then the base's destructor and Mem_Free.
MultiPlayerMenu_TeamPlayMenu_c::~MultiPlayerMenu_TeamPlayMenu_c()
{
    MultiplayerOptions_DetachMenu(MultiplayerOptions_Get(), kTeamKind);
}

// 0x82584758. Only the host may change it.
int32_t MultiPlayerMenu_TeamPlayMenu_c::FillItem(int32_t index, GameListItem* item)
{
    if (!IsHost(g_partyParty))
        ListItem_SetEnabled(item, 0);
    ListItem_SetText(item, 0, MultiPlayerMenu_c_GetMenuText(menu, kTeamKeys[index], 1));
    ListItem_SetImageAsset(item, 1, &choiceImages[index]);
    ShowTick(object, index, index == choice);
    return 1;
}

// 0x82584828
bool MultiPlayerMenu_TeamPlayMenu_c::Refill()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    if (itemCount)
        DeleteItems(this);
    itemCount = kChoices;
    XuiClassList_InsertItemsAtTop(this, kChoices);
    void* const control = XuiList_GetItemControl(object, 0);
    XuiSend_XM_CONTROL_SET_ENABLE(control, allowsFirstItem && XuiControlIsEnabled(control));
    XuiList_SetCurrentItemInView(object, current < 0 ? choice : current);
    return true;
}

// 0x825848E8
void MultiPlayerMenu_TeamPlayMenu_c::ChooseItem(int32_t index)
{
    const int32_t old = choice;
    choice = index;
    Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
    if (old == index)
        return;
    ShowTick(object, index, true);
    ShowTick(object, old, false);
    Player_NoteProgressTime(g_session.players[0]);
}

// 0x82584970
const char* MultiPlayerMenu_TeamPlayMenu_c::GetTipKey()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    return current >= 0 ? kTeamTips[current] : "";
}

// 0x82571A58, shared with the vehicle type and component options menus.
const char* MultiPlayerMenu_TeamPlayMenu_c::GetTitleKey()
{
    return "TitleMatchRules";
}

// 0x825849B8
const char16_t* MultiPlayerMenu_TeamPlayMenu_c::GetChoiceText()
{
    return MultiPlayerMenu_c_GetMenuText(menu, kTeamKeys[choice], 1);
}

// 0x82584FC8, shared with the vehicle type menu.
const AssetId* MultiPlayerMenu_TeamPlayMenu_c::GetChoiceImage()
{
    return &choiceImages[choice];
}

// 0x825849D8
const char16_t* MultiPlayerMenu_TeamPlayMenu_c::GetSettingName()
{
    return MultiPlayerMenu_c_GetMenuText(menu, u"AdvancedOptionsTeamPlayType", 1);
}

// 0x8256AC40
int32_t MultiPlayerMenu_TeamPlayMenu_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerMenu_TeamPlayMenu_c();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// The constructor is inlined into MultiPlayerMenu_ComponentOptionsMenu_c_CreateInstance.
MultiPlayerMenu_ComponentOptionsMenu_c::MultiPlayerMenu_ComponentOptionsMenu_c()
{
    std::copy(std::begin(kComponentDefaults), std::end(kComponentDefaults), lastOptions);
    std::fill(std::begin(drawToggles), std::end(drawToggles), 1);
    MultiplayerOptions* const options = MultiplayerOptions_Get();
    MultiplayerOptions_AttachMenu(options, this, kComponentKind);
    MultiplayerOptions_RestoreMenu(options, kComponentKind);
}

// 0x82571640 is the deleting form: the options let go of the list, then the base's destructor and Mem_Free.
MultiPlayerMenu_ComponentOptionsMenu_c::~MultiPlayerMenu_ComponentOptionsMenu_c()
{
    MultiplayerOptions_DetachMenu(MultiplayerOptions_Get(), kComponentKind);
}

// 0x825716A8. Only the host may change them.
int32_t MultiPlayerMenu_ComponentOptionsMenu_c::FillItem(int32_t index, GameListItem* item)
{
    if (!IsHost(g_partyParty))
        ListItem_SetEnabled(item, 0);
    const std::u16string name = MultiPlayerMenu_GetLocStringByIndex(static_cast<uint32_t>(index));
    ListItem_SetText(item, 0, name.c_str());
    ShowTick(object, index, false);
    RedrawComponent(this, index, item ? item : Item(index));
    return 1;
}

// 0x82571858. Y puts the defaults back.
int32_t MultiPlayerMenu_ComponentOptionsMenu_c::HandleKey(int32_t, uint32_t key)
{
    if (key != kKeyY)
        return 0;
    MultiPlayerMenu_ComponentOptionsMenu_c_ResetToDefaults(this);
    return 1;
}

// 0x82571890. The first two kinds go round three options, the rest are on or off; the party gets them all.
void MultiPlayerMenu_ComponentOptionsMenu_c::ChooseItem(int32_t index)
{
    if (index == 0 || index == 1)
        lastOptions[index] = lastOptions[index] == 2 ? 0 : lastOptions[index] + 1;
    else
        lastOptions[index] ^= 1;
    RedrawComponent(this, index, Item(index));
    SendComponentOptions(this);
}

// 0x825717B8
bool MultiPlayerMenu_ComponentOptionsMenu_c::Refill()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    if (itemCount)
        DeleteItems(this);
    itemCount = kComponentKinds;
    XuiClassList_InsertItemsAtTop(this, kComponentKinds);
    if (current >= 0)
        XuiList_SetCurrentItemInView(object, current);
    return true;
}

// 0x82571A10
const char* MultiPlayerMenu_ComponentOptionsMenu_c::GetTipKey()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    return current >= 0 ? kComponentTips[current] : "";
}

// The vtable holds 0x82571A58 itself here.
const char* MultiPlayerMenu_ComponentOptionsMenu_c::GetTitleKey()
{
    return "TitleMatchRules";
}

// 0x82571B68. The host also gets Y to reset.
void MultiPlayerMenu_ComponentOptionsMenu_c::FillButtonBarLabels(ButtonBarLabels* labels, int32_t mode)
{
    MultiPlayerMenuList::FillButtonBarLabels(labels, mode);
    const char* const back = MultiPlayerMenu_c_GetBackButtonKey(menu);
    if (IsHost(g_partyParty))
    {
        labels->a = "mpfrontend_select";
        labels->b = back;
        labels->y = "mpfrontend_reset";
    }
    else
    {
        labels->b = back;
    }
}

// 0x82571A68
void MultiPlayerMenu_ComponentOptionsMenu_c_ResetToDefaults(MultiPlayerMenu_ComponentOptionsMenu_c* list)
{
    std::copy(std::begin(kComponentDefaults), std::end(kComponentDefaults), list->lastOptions);
    list->Refill();
    SendComponentOptions(list);
}

// 0x8256A530
int32_t MultiPlayerMenu_ComponentOptionsMenu_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerMenu_ComponentOptionsMenu_c();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x82570F40 is the deleting form: the base's destructor and Mem_Free.
MultiPlayerMenu_AdvancedOptionsMenu_c::~MultiPlayerMenu_AdvancedOptionsMenu_c() = default;

// 0x82570F98. The second column names the menu's choice.
int32_t MultiPlayerMenu_AdvancedOptionsMenu_c::FillItem(int32_t index, GameListItem* item)
{
    const int32_t menu = listedMenus[index];
    ListItem_SetText(item, 0, MultiPlayerMenu_c_GetMenuText(this->menu, kAdvancedKeys[menu], 1));
    const char16_t* choice = u"";
    if (menu == kVehicleMenu)
        choice = this->menu->vehicleTypeMenu->GetChoiceText();
    else if (menu == kTeamMenu)
        choice = this->menu->teamPlayMenu->GetChoiceText();
    else if (menu == kComponentMenu)
        choice = this->menu->componentMenu->GetChoiceText();
    ListItem_SetText(item, 1, choice);
    return 1;
}

// 0x82571140. The challenge type has no menu to open.
void MultiPlayerMenu_AdvancedOptionsMenu_c::ChooseItem(int32_t index)
{
    const int32_t menu = listedMenus[index];
    if (menu == kVehicleMenu)
        this->menu->vehicleTypeMenu->Open();
    else if (menu == kTeamMenu)
        this->menu->teamPlayMenu->Open();
    else if (menu == kComponentMenu)
        this->menu->componentMenu->Open();
    chosenItem = index;
}

// 0x82571050
bool MultiPlayerMenu_AdvancedOptionsMenu_c::Refill()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    if (itemCount)
        DeleteItems(this);
    listedMenus = kAdvancedLists[menu->matchTypeMenu->matchType];
    for (itemCount = 0; listedMenus[itemCount] != kNoMenu; ++itemCount)
    {
    }
    XuiClassList_InsertItemsAtTop(this, itemCount);
    XuiList_SetCurrentItemInView(object, current < 0 ? chosenItem : current);
    return true;
}

// 0x825711C8. The Xbox reads listedMenus[-1] without a current item; this gives "".
const char* MultiPlayerMenu_AdvancedOptionsMenu_c::GetTipKey()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    return current >= 0 ? kAdvancedTips[listedMenus[current]] : "";
}

// 0x826B9BD0
bool MultiPlayerMenu_AdvancedOptionsMenu_c::CanViewOptions()
{
    return true;
}

// 0x8256A408
int32_t MultiPlayerMenu_AdvancedOptionsMenu_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerMenu_AdvancedOptionsMenu_c();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// The constructor is inlined into MultiPlayerMenu_ChallengeTypeMenu_c_CreateInstance.
MultiPlayerMenu_ChallengeTypeMenu_c::MultiPlayerMenu_ChallengeTypeMenu_c()
{
    MultiplayerOptions* const options = MultiplayerOptions_Get();
    MultiplayerOptions_AttachMenu(options, this, kChallengeTypeKind);
    MultiplayerOptions_RestoreMenu(options, kChallengeTypeKind);
}

// 0x82571428 is the deleting form: the options let go of the list, then the base's destructor and Mem_Free.
MultiPlayerMenu_ChallengeTypeMenu_c::~MultiPlayerMenu_ChallengeTypeMenu_c()
{
    MultiplayerOptions_DetachMenu(MultiplayerOptions_Get(), kChallengeTypeKind);
}

// 0x82571490. Only the host may change it.
int32_t MultiPlayerMenu_ChallengeTypeMenu_c::FillItem(int32_t index, GameListItem* item)
{
    if (!IsHost(g_partyParty))
        ListItem_SetEnabled(item, 0);
    ListItem_SetText(item, 0, MultiPlayerMenu_c_GetMenuText(menu, kChallengeTypeKeys[index], 1));
    return 1;
}

// 0x825715C0
void MultiPlayerMenu_ChallengeTypeMenu_c::ChooseItem(int32_t index)
{
    choice = index;
    Close(0);
}

// 0x82571520
bool MultiPlayerMenu_ChallengeTypeMenu_c::Refill()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    if (itemCount)
        DeleteItems(this);
    itemCount = kChoices;
    XuiClassList_InsertItemsAtTop(this, kChoices);
    XuiList_SetCurrentItemInView(object, current < 0 ? choice : current);
    return true;
}

// 0x825715D8
const char* MultiPlayerMenu_ChallengeTypeMenu_c::GetTipKey()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    return current >= 0 ? kChallengeTypeTips[current] : "";
}

// 0x82571620
const char16_t* MultiPlayerMenu_ChallengeTypeMenu_c::GetChoiceText()
{
    return MultiPlayerMenu_c_GetMenuText(menu, kChallengeTypeKeys[choice], 1);
}

// 0x8256A490
int32_t MultiPlayerMenu_ChallengeTypeMenu_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerMenu_ChallengeTypeMenu_c();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x82575468. Every kind's item starts enabled.
MultiPlayerMenu_MainMenu_c::MultiPlayerMenu_MainMenu_c()
{
    std::fill(std::begin(g_mainMenuItemsEnabled), std::end(g_mainMenuItemsEnabled), uint8_t{1});
}

// 0x82575510 is the deleting form: the scene forgets its lists, then the base's destructor and Mem_Free.
MultiPlayerMenu_MainMenu_c::~MultiPlayerMenu_MainMenu_c()
{
    MultiPlayerMenu_c* const menu = this->menu;
    menu->mainMenu = nullptr;
    menu->networkMenu = nullptr;
    menu->matchTypeMenu = nullptr;
    menu->seriesTypeMenu = nullptr;
    menu->challengeMenu = nullptr;
    menu->vehicleTypeMenu = nullptr;
    menu->customSeriesMenu = nullptr;
    menu->party = nullptr;
    menu->friends = nullptr;
    menu->busyScreen = nullptr;
    menu->tipsBoxElement = nullptr;
    menu->startLobby = nullptr;
}

// 0x825755A0. Names the kind's choice and shows its images, then places the item: centred, below the ones before it.
int32_t MultiPlayerMenu_MainMenu_c::FillItem(int32_t index, GameListItem* item)
{
    const int32_t kind = g_mainMenuItemKinds[index];
    MultiPlayerMenu_c* const menu = this->menu;
    ListItem_SetText(item, 0, MultiPlayerMenu_c_GetMenuText(menu, kMainKeys[kind], 1));
    std::u16string text;
    std::vector<AssetId> images;
    const auto addImage = [&images](const AssetId* image) {
        if (image)
            images.push_back(*image);
    };
    const auto setText = [&text](const char16_t* name) {
        if (name)
            text = name;
    };
    void* const control = XuiList_GetItemControl(object, index);
    switch (kind)
    {
    case kCoopBuddyItem:
        images.push_back(firstKindImage);
        break;
    case kStartItem:
        ListItem_SetEnabled(item, IsHost(g_partyParty));
        break;
    case kMatchTypeItem:
        setText(menu->matchTypeMenu->GetChoiceText());
        addImage(menu->matchTypeMenu->GetChoiceImage());
        break;
    case kSeriesItem:
        setText(menu->customSeriesMenu->GetChoiceText());
        addImage(menu->customSeriesMenu->GetChoiceImage());
        break;
    case kChallengeItem:
        setText(menu->challengeMenu->GetChoiceText());
        addImage(menu->challengeMenu->GetChoiceImage());
        break;
    case kRulesItem:
        addImage(menu->vehicleTypeMenu->GetChoiceImage());
        addImage(menu->teamPlayMenu->GetChoiceImage());
        break;
    case kPlaylistItem:
        setText(menu->matchmakingMenu->GetChoiceText());
        addImage(menu->matchmakingMenu->GetChoiceImage());
        break;
    default:
        break;
    }

    uint32_t id = 0;
    XUIElementPropVal value;
    XUIElementPropVal_Init(&value);
    XUIElementPropVal_SetString(&value, kMainVisuals[kind]);
    XuiObjectGetPropertyId(control, u"Visual", &id);
    XuiObjectSetProperty(control, id, 0, &value);
    g_mainMenuItemsFilled[kind] = 1;
    if (!text.empty())
        ListItem_SetText(item, 1, text.c_str());
    int32_t column = 2;
    for (const AssetId& image : images)
        ListItem_SetImageAsset(item, column++, &image);
    if (kDlcItems[kind])
        ListItem_ShowDlcIcon(&control, true);

    if (!hasFirstPosition)
    {
        Vec4 first;
        XuiElementGetPosition(control, &first);
        hasFirstPosition = 1;
        firstItemX = first.x;
        firstItemY = first.y;
    }
    MainMenuItemSize& size = itemSizes[kind];
    if (!size.isMeasured)
    {
        void* visual = nullptr;
        XuiVisual_CreateWithoutFlags(kMainVisuals[kind], u"", &visual);
        XuiSend_XM_GET_BOUNDS(visual, &size.width, &size.height);
        XuiDestroyObject(visual);
        size.isMeasured = 1;
    }
    float y = firstItemY;
    for (int32_t i = 0; i < index; ++i)
        y += itemSizes[g_mainMenuItemKinds[i]].height + kItemGap;
    float width = 0.0f;
    float height = 0.0f;
    XuiSend_XM_GET_BOUNDS(object, &width, &height);
    const float inner = width - firstItemX * 2.0f;
    Vec4 position;
    XuiElementGetPosition(control, &position);
    position.x = inner * 0.5f + firstItemX - size.width * 0.5f;
    position.y = y;
    XuiElement_SetPositionFromHandle(control, &position);
    ListItem_SetEnabled(item, g_mainMenuItemsEnabled[kind]);
    XUIElementPropVal_Clear(&value);
    return 1;
}

// 0x82576018
bool MultiPlayerMenu_MainMenu_c::Open()
{
    Refill();
    MultiPlayerMenu_c_PushMenu(menu, this, 1, 2, 3);
    return true;
}

// 0x82576068
void MultiPlayerMenu_MainMenu_c::Close(int32_t cue)
{
    PopMenu(menu, 4, 5, 6, cue);
}

// 0x825760B0. Start asks the host to confirm; the rest open their menus.
void MultiPlayerMenu_MainMenu_c::ChooseItem(int32_t index)
{
    MultiPlayerMenu_c* const menu = this->menu;
    switch (g_mainMenuItemKinds[index])
    {
    case kCoopBuddyItem:
        UIManager_Get(); // all it does
        break;
    case kStartItem:
        if (g_startMatchMessageBoxId != kNoMessageBox)
            break;
        if (g_partyParty->state == kConnected && IsHost(g_partyParty) && g_session.hasFirstPlayer)
        {
            const char16_t* const text = MultiPlayerMenu_c_GetMenuText(menu, u"startmatchconfirmation", 1);
            g_startMatchMessageBoxId = MessageBox_ShowYesNo(
                g_session.players[0], reinterpret_cast<void*>(menu->ownerWorld), text, "mpfrontend_yes",
                MultiPlayerMenu_MainMenu_c_OnStartMatchConfirmed, nullptr, "mpfrontend_no",
                MultiPlayerMenu_MainMenu_c_OnStartMatchDeclined, nullptr, MultiPlayerMenu_MainMenu_c_OnStartMatchDeclined,
                nullptr, 0);
        }
        else
        {
            Audio_PlayCueFromTable(g_frontendSounds, kRefusedSound);
        }
        break;
    case kMatchTypeItem:
        menu->matchTypeMenu->Open();
        break;
    case kSeriesItem:
    {
        MultiPlayerMenuList* const list =
            menu->customSeriesMenu->challenges.empty() ? static_cast<MultiPlayerMenuList*>(menu->customSeriesOptionsMenu) : menu->customSeriesMenu;
        MultiPlayerMenu_c_PushMenu(menu, list, 37, 38, 39);
        menu->showsCustomSeries = 1;
        break;
    }
    case kChallengeItem:
        menu->challengeMenu->Open();
        break;
    case kRulesItem:
        MultiPlayerMenu_c_PushMenu(menu, menu->vehicleTypeMenu, 31, 32, 33);
        menu->showsMatchRules = 1;
        break;
    case kPlaylistItem:
        menu->matchmakingMenu->Open();
        break;
    default:
        break;
    }
}

// 0x82575D90. Start, then what the match type has; a kind's itemsToReselect flag chooses its item while nothing's
// pushed on top.
bool MultiPlayerMenu_MainMenu_c::Refill()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    if (itemCount)
        DeleteItems(this);
    itemCount = 0;
    const auto add = [this](int32_t kind) { g_mainMenuItemKinds[itemCount++] = kind; };
    add(kStartItem);
    MultiPlayerMenu_c* const menu = this->menu;
    const int32_t type = menu->matchTypeMenu->matchType;
    if (type == kCoopType)
    {
        if (menu->party->GetItemCount() == kCoopPair)
            add(kChallengeItem);
        else if (!menu->networkMenu->choice && g_partyParty->mode == kLiveMode)
            add(kCoopBuddyItem);
    }
    if (!UIManager_Get()->isCoop)
        add(kMatchTypeItem);
    if (type == kPrivateType)
        add(kChallengeItem);
    if (type == kSeriesType && menu->seriesTypeMenu->seriesType == kCustomSeries)
        add(kSeriesItem);
    if (type == kPrivateType || type == kSeriesType)
        add(kRulesItem);
    if (static_cast<uint32_t>(type) <= static_cast<uint32_t>(kSocialType))
        add(kPlaylistItem);
    if (!itemCount)
        return true;
    XuiClassList_InsertItemsAtTop(this, itemCount);
    XuiList_SetCurrentItem(object, current < 0 ? 0 : current);
    if (menu->menuCount != 1)
        return true;
    for (int32_t i = 0; i < itemCount; ++i)
    {
        const int32_t kind = g_mainMenuItemKinds[i];
        if (itemsToReselect[kind])
        {
            ChooseItem(i);
            XuiList_SetCurrentItem(object, i);
            itemsToReselect[kind] = 0;
        }
    }
    return true;
}

// 0x82575C78. Only while connected.
const char* MultiPlayerMenu_MainMenu_c::GetTipKey()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    if (current < 0 || g_partyParty->state != kConnected)
        return "";
    const int32_t kind = g_mainMenuItemKinds[current];
    return IsHost(g_partyParty) ? kMainHostTips[kind] : kMainGuestTips[kind];
}

// 0x82575D30. The Xbox reads before g_mainMenuItemKinds without a current item; this gives "".
const char16_t* MultiPlayerMenu_MainMenu_c::GetChoiceText()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    if (current < 0)
        return u"";
    return MultiPlayerMenu_c_GetMenuText(menu, kMainKeys[g_mainMenuItemKinds[current]], 1);
}

// 0x825763C0. The series, challenge, rules and playlist items.
bool MultiPlayerMenu_MainMenu_c::CanViewOptions()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    if (current < 0)
        return false;
    const int32_t kind = g_mainMenuItemKinds[current];
    return kind >= kSeriesItem && kind <= kPlaylistItem;
}

// 0x8256A5F8
int32_t MultiPlayerMenu_MainMenu_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerMenu_MainMenu_c();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x825762A0. A series also restarts at its first game.
bool MultiPlayerMenu_MainMenu_c_OnStartMatchConfirmed(void*, Profile*)
{
    if (g_partyParty->state == kConnected && IsHost(g_partyParty) && g_session.hasFirstPlayer)
    {
        MultiplayerPrompts_StartMM(UIManager_Get()->matchmaking, g_session.players[0]);
        MultiplayerInfo* const info = Multiplayer_GetInfo();
        if (info->isSeries)
        {
            info->isSeriesRunning = 0;
            PartyGlobalFields* const fields = PartyFields(info->party);
            NetField_SetByteInRange(&fields->seriesIndex, 0);
            LiveChallengeChoice challenge;
            NetField_SetChallengeChoice(&fields->gameType, MultiplayerSeries_GetCurrentChallenge(&challenge, info));
            info->menuReturnCount = 0;
            info->seriesEndedCount = 0;
        }
    }
    g_startMatchMessageBoxId = kNoMessageBox;
    return true;
}

// 0x825763A8
bool MultiPlayerMenu_MainMenu_c_OnStartMatchDeclined(void*, Profile*)
{
    g_startMatchMessageBoxId = kNoMessageBox;
    return true;
}

namespace
{
using ChallengeEntry = ChallengeMenuEntry;

constexpr int32_t kRaceCategory = 3;
constexpr int32_t kSportCategory = 2;
constexpr uint32_t kChallengeCategories = 6;
constexpr uint32_t kChallengeKind = 0;
constexpr uint32_t kKeyRightShoulder = 0x5804; // VK_PAD_RSHOULDER

const LiveChallenge* Challenge(const ChallengeEntry& entry)
{
    return static_cast<const LiveChallenge*>(entry.challenge);
}

ChallengeEntry MakeEntry(uint32_t id, bool random)
{
    LiveChallenge* const challenge = LiveChallenges_GetById(id);
    return {id, static_cast<uint32_t>(challenge->category), static_cast<uint8_t>(random), {}, challenge};
}

// The next challenge of the challenge's category, or null at its end.
LiveChallenge* NextInCategory(const LiveChallenge* challenge)
{
    const std::vector<LiveChallenge*>& list = g_liveChallengeCategories[challenge->category].challenges;
    const uint32_t next = challenge->categoryIndex + 1;
    return next < list.size() ? list[next] : nullptr;
}

// Random picks match on their category alone.
bool SameChallenge(const ChallengeEntry& a, const ChallengeEntry& b)
{
    return a.isRandom == b.isRandom && a.category == b.category && (b.isRandom || a.challengeId == b.challengeId);
}

const char16_t* RandomKey(uint32_t category)
{
    return category == kRaceCategory ? u"RandomRaceGame" : u"RandomTaskGame";
}
} // namespace

// 0x8257F990
MultiPlayerMenu_SpecificChallengeMenu_c::MultiPlayerMenu_SpecificChallengeMenu_c()
    : MultiPlayerMenu_SpecificChallengeMenu_c(false)
{
}

// Inlined into both constructors; the series' list takes no option.
MultiPlayerMenu_SpecificChallengeMenu_c::MultiPlayerMenu_SpecificChallengeMenu_c(bool series)
    : isForSeries(series), chosenChallenge(MakeEntry(0, true))
{
    MultiPlayerMenu_SpecificChallengeMenu_c_BuildChallengeLists(this);
}

// 0x8257FAA0
MultiPlayerMenu_SpecificChallengeMenu_c::~MultiPlayerMenu_SpecificChallengeMenu_c()
{
    if (!isForSeries)
        MultiplayerOptions_DetachMenu(MultiplayerOptions_Get(), kChallengeKind);
}

// 0x8257FA50 is the deleting form: the destructor and Mem_Free.

// 0x8257FB18
void MultiPlayerMenu_SpecificChallengeMenu_c_BuildChallengeLists(MultiPlayerMenu_SpecificChallengeMenu_c* menu)
{
    NamedAssets_Find("live_randomrace", &menu->randomRaceImage);
    NamedAssets_Find("live_randomsport", &menu->randomSportImage);
    const ChallengeEntry random = MakeEntry(0, true);
    menu->coopRaceChallenges.push_back(random);
    menu->raceChallenges.push_back(random);
    menu->coopSportChallenges.push_back(random);
    menu->sportChallenges.push_back(random);
    SpecificChallengeMenu_FillRandomEntries(menu);
    MultiPlayerMenu_SpecificChallengeMenu_c_SetCategory(menu, menu->showsRaces ? kRaceCategory : kSportCategory);
    for (uint32_t category = 0; category < kChallengeCategories; ++category)
    {
        if (!g_liveChallengeCategories[category].hasChallenges)
            continue;
        for (LiveChallenge* challenge = LiveChallenges_GetFirst(static_cast<int32_t>(category), true); challenge;
             challenge = NextInCategory(challenge))
        {
            const ChallengeEntry entry = MakeEntry(challenge->id, false);
            const bool coop = challenge->coopLevel != 0;
            if (static_cast<int32_t>(entry.category) == kRaceCategory)
            {
                menu->raceChallenges.push_back(entry);
                if (coop)
                    menu->coopRaceChallenges.push_back(entry);
            }
            else
            {
                menu->sportChallenges.push_back(entry);
                if (coop)
                    menu->coopSportChallenges.push_back(entry);
            }
        }
    }
    if (!menu->isForSeries)
    {
        MultiplayerOptions* const options = MultiplayerOptions_Get();
        MultiplayerOptions_AttachMenu(options, menu, kChallengeKind);
        if (MultiplayerOptions_HasLoadedChallenge(options))
            MultiplayerOptions_RestoreMenu(options, kChallengeKind);
    }
}

// 0x82580060. The Xbox climbs to the scene a second time for the category caption.
void MultiPlayerMenu_SpecificChallengeMenu_c::OnInit()
{
    MultiPlayerMenuList::OnInit();
    void* group = nullptr;
    XuiElementGetChildById(menu->object, u"toggleSpecificChallengeGroup", &group);
    XuiElementGetChildById(group, u"toggleCaption", &categoryCaption);
}

// 0x82580100
void MultiPlayerMenu_SpecificChallengeMenu_c::OnUpdate()
{
    const int32_t top = XuiList_GetTopItem(object);
    if (top == lastTopItem)
        return;
    for (int32_t i = top; i < static_cast<int32_t>(XuiList_GetItemCount(object)); ++i)
    {
        if (XuiList_GetItemControl(object, i))
            MultiPlayerMenu_SpecificChallengeMenu_c_UpdateItemIcons(this, i);
    }
    lastTopItem = top;
}

// 0x82580180. A DLC challenge is enabled for the host only while g_loadedDlcCount is above 0.
int32_t MultiPlayerMenu_SpecificChallengeMenu_c::FillItem(int32_t index, GameListItem* item)
{
    const bool host = IsHost(g_partyParty);
    const ChallengeEntry entry = shownChallenges->at(static_cast<size_t>(index));
    const LiveChallenge* const challenge = Challenge(entry);
    ListItem_SetText(item, 0,
                     entry.isRandom ? MultiPlayerMenu_c_GetMenuText(menu, RandomKey(entry.category), 1)
                                 : challenge->gameName.c_str());
    bool enabled = host;
    if (entry.isRandom)
    {
        ListItem_SetImageAsset(item, 1, static_cast<int32_t>(entry.category) == kRaceCategory ? &randomRaceImage : &randomSportImage);
    }
    else
    {
        ListItem_SetImageAsset(item, 1, &challenge->image);
        if (challenge->isDlc)
            enabled = host && g_loadedDlcCount > 0;
    }
    ListItem_SetEnabled(item, enabled);
    MultiPlayerMenu_SpecificChallengeMenu_c_UpdateItemIcons(this, index);
    return 1;
}

// 0x82580300
void MultiPlayerMenu_SpecificChallengeMenu_c_UpdateItemIcons(MultiPlayerMenu_SpecificChallengeMenu_c* menu, int32_t index)
{
    const ChallengeEntry entry = menu->shownChallenges->at(static_cast<size_t>(index));
    void* const control = XuiList_GetItemControl(menu->object, index);
    ListItem_ShowDlcIcon(&control, !entry.isRandom && Challenge(entry)->isDlc);
    bool tick;
    if (menu->isForSeries)
    {
        const std::vector<ChallengeEntry>& series = menu->menu->customSeriesMenu->challenges;
        tick = std::any_of(series.begin(), series.end(),
                           [&entry](const ChallengeEntry& challenge) { return SameChallenge(challenge, entry); });
    }
    else
    {
        tick = SameChallenge(menu->chosenChallenge, entry);
    }
    ListItem_ShowTickIcon(&control, tick);
}

// 0x825805C8
bool MultiPlayerMenu_SpecificChallengeMenu_c::Open()
{
    MultiPlayerMenu_SpecificChallengeMenu_c_SetCategory(this, static_cast<int32_t>(chosenChallenge.category));
    Refill();
    if (isForSeries)
        MultiPlayerMenu_c_PushMenu(menu, this, 43, 44, 45);
    else
        MultiPlayerMenu_c_PushMenu(menu, this, 19, 20, 21);
    return true;
}

// 0x82580640
void MultiPlayerMenu_SpecificChallengeMenu_c::Close(int32_t cue)
{
    if (isForSeries)
        PopMenu(menu, 46, 47, 48, cue);
    else
        PopMenu(menu, 22, 23, 24, cue);
}

// 0x825806D0. Y shows the item in the game entry info, the right shoulder the other category.
int32_t MultiPlayerMenu_SpecificChallengeMenu_c::HandleKey(int32_t index, uint32_t key)
{
    if (key == kKeyY)
    {
        if (index >= 0)
        {
            const ChallengeEntry& entry = shownChallenges->at(static_cast<size_t>(index));
            if (menu->entryInfo)
                GameEntryInfoPanel_Show(menu->entryInfo, &entry);
        }
        return 1;
    }
    if (key == kKeyRightShoulder)
    {
        MultiPlayerMenu_SpecificChallengeMenu_c_SetCategory(this, showsRaces ? kSportCategory : kRaceCategory);
        Refill();
        return 1;
    }
    return 0;
}

// 0x82580770. A random pick gets a fresh challenge as it's chosen.
void MultiPlayerMenu_SpecificChallengeMenu_c::ChooseItem(int32_t index)
{
    if (!XuiList_IsItemEnabled(object, index))
        return;
    chosenEntry = static_cast<uint32_t>(index);
    hasChosen = 1;
    SpecificChallengeMenu_FillRandomEntries(this);
    chosenChallenge = shownChallenges->at(static_cast<size_t>(index));
    Close(kSelectSound);
    menu->mainMenu->Refill();
    Player_NoteProgressTime(g_session.players[0]);
}

// 0x82580508. Without a current item it goes to the choice.
bool MultiPlayerMenu_SpecificChallengeMenu_c::Refill()
{
    int32_t current = XuiList_GetCurrentItem(object);
    DeleteItems(this);
    itemCount = static_cast<int32_t>(shownChallenges->size());
    if (itemCount > 0)
    {
        XuiClassList_InsertItemsAtTop(this, itemCount);
        if (current < 0)
            current = static_cast<int32_t>(chosenEntry);
        if (XuiList_GetItemControl(object, current))
            XuiList_SetCurrentItem(object, current);
        else
            XuiList_SetCurrentItemInView(object, current);
    }
    return true;
}

// 0x82580838
const char* MultiPlayerMenu_SpecificChallengeMenu_c::GetTipKey()
{
    return XuiList_GetCurrentItem(object) >= 0 ? "TipSpecificChallenge" : "";
}

// 0x82580878
const char* MultiPlayerMenu_SpecificChallengeMenu_c::GetTitleKey()
{
    return showsRaces ? "TitleSpecificChallengeRace" : "TitleSpecificChallengeTask";
}

// 0x825808A0
const char16_t* MultiPlayerMenu_SpecificChallengeMenu_c::GetChoiceText()
{
    if (chosenChallenge.isRandom)
        return MultiPlayerMenu_c_GetMenuText(menu, RandomKey(chosenChallenge.category), 1);
    return Challenge(chosenChallenge)->gameName.c_str();
}

// 0x82580900
const AssetId* MultiPlayerMenu_SpecificChallengeMenu_c::GetChoiceImage()
{
    if (!chosenChallenge.isRandom)
        return &Challenge(chosenChallenge)->image;
    return static_cast<int32_t>(chosenChallenge.category) == kRaceCategory ? &randomRaceImage : &randomSportImage;
}

// 0x82580938
int32_t MultiPlayerMenu_SpecificChallengeMenu_c::IsCurrentItemDlc()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    if (current < 0 || static_cast<size_t>(current) >= shownChallenges->size())
        return 0;
    const ChallengeEntry& entry = shownChallenges->at(static_cast<size_t>(current));
    return entry.isRandom ? 0 : Challenge(entry)->isDlc;
}

// 0x82580C30. With a current item, Y shows its info and the right shoulder the other category.
void MultiPlayerMenu_SpecificChallengeMenu_c::FillButtonBarLabels(ButtonBarLabels* labels, int32_t mode)
{
    MultiPlayerMenuList::FillButtonBarLabels(labels, mode);
    if (XuiList_GetCurrentItem(object) < 0)
        return;
    labels->y = "mpfrontend_gameinfo";
    labels->rightBumper = showsRaces ? "mpfrontend_showsports" : "mpfrontend_showraces";
}

// 0x825809D8
void MultiPlayerMenu_SpecificChallengeMenu_c_DropDlcChoice(MultiPlayerMenu_SpecificChallengeMenu_c* menu, bool keep)
{
    if (keep)
        return;
    ChallengeEntry entry = menu->chosenChallenge;
    if (!Challenge(entry)->isDlc)
        return;
    const LiveChallenge* const pick = LiveChallenges_PickRandom(entry.category, false, false);
    entry = MakeEntry(pick->id, true);
    MultiPlayerMenu_SpecificChallengeMenu_c_SelectChallenge(menu, &entry);
}

// 0x8256AB40
int32_t MultiPlayerMenu_SpecificChallengeMenu_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerMenu_SpecificChallengeMenu_c();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x82580CC0
MultiPlayerMenu_SeriesSpecificChallengeMenu_c::MultiPlayerMenu_SeriesSpecificChallengeMenu_c()
    : MultiPlayerMenu_SpecificChallengeMenu_c(true)
{
}

// 0x82580D90 is the deleting form: the base's destructor and Mem_Free.
MultiPlayerMenu_SeriesSpecificChallengeMenu_c::~MultiPlayerMenu_SeriesSpecificChallengeMenu_c() = default;

// 0x8257F928. A copy of XuiClassList_HandleMessageAndCount.
int32_t MultiPlayerMenu_SeriesSpecificChallengeMenu_c::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x8256ABC0
int32_t MultiPlayerMenu_SeriesSpecificChallengeMenu_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerMenu_SeriesSpecificChallengeMenu_c();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

namespace
{
constexpr int32_t kPanelComingIn = 0;
constexpr int32_t kPanelShown = 1;
constexpr int32_t kPanelGoingOut = 2;
constexpr int32_t kPanelHidden = 3;
// off_82D8BB2C: the game entry info panel's named frames, found into frames.
constexpr const char16_t* kPanelFrames[7] = {u"DoNothing",
                                             u"GameInfoEntryTransInStart",
                                             u"GameInfoEntryTransInEnd",
                                             u"GameInfoEntryTransInDone",
                                             u"GameInfoEntryTransOutStart",
                                             u"GameInfoEntryTransOutEnd",
                                             u"GameInfoEntryTransOutDone"};
constexpr int32_t kPanelInStart = 1;
constexpr int32_t kPanelInEnd = 2;
constexpr int32_t kPanelInDone = 3;
constexpr int32_t kPanelOutStart = 4;
constexpr int32_t kPanelOutEnd = 5;
constexpr int32_t kPanelOutDone = 6;
constexpr const char16_t* kPanelImagePath = u"tex://livegameicon";
constexpr int32_t kPanelInSound = 6;
constexpr int32_t kPanelOutSound = 7;
constexpr uint32_t kKeyB = 0x5801; // VK_PAD_B
} // namespace

// 0x82572EF0. The Xbox leaves challenge's category unset.
GameEntryInfoPanel::GameEntryInfoPanel(void* const* element, MultiPlayerMenu_c* menu)
    : element(element), challenge{0, 0, 1, {}, LiveChallenges_GetById(0)}, menu(menu)
{
    void* const panel = *this->element;
    XuiElementGetChildById(panel, u"gameEntryInfoVehicleAdviseLabel", &vehicleAdviseLabel);
    XuiElementGetChildById(panel, u"gameEntryInfoVehicleAdvise", &vehicleAdvise);
    XuiElementGetChildById(panel, u"gameEntryInfoGameNameLabel", &gameNameLabel);
    XuiElementGetChildById(panel, u"gameEntryInfoGameName", &gameName);
    XuiElementGetChildById(panel, u"gameEntryInfoWorldNameLabel", &worldNameLabel);
    XuiElementGetChildById(panel, u"gameEntryInfoWorldName", &worldName);
    XuiElementGetChildById(panel, u"gameEntryInfoTitle", &title);
    XuiElementGetChildById(panel, u"gameEntryInfoGameBlurb", &gameBlurb);
    XuiElementGetChildById(panel, u"gameEntryInfoImage", &image);
    XuiElementGetChildById(panel, u"gameEntryInfoRandomImage", &randomImage);
    XuiElementGetChildById(panel, u"defaultFocusButton", &defaultFocusButton);
    XuiTextElement_SetText(title, MultiPlayerMenu_c_GetMenuText(this->menu, u"GameEntryInfoTitle", 1));
    XuiTextElement_SetText(vehicleAdviseLabel, MultiPlayerMenu_c_GetMenuText(this->menu, u"GameEntryInfoVehicleAdviseTitle", 1));
    XuiTextElement_SetText(gameNameLabel, MultiPlayerMenu_c_GetMenuText(this->menu, u"GameEntryInfoGameName", 1));
    XuiTextElement_SetText(worldNameLabel, MultiPlayerMenu_c_GetMenuText(this->menu, u"GameEntryInfoWorldName", 1));
    NamedAssets_Find("live_randomrace", &randomRaceImage);
    NamedAssets_Find("live_randomsport", &randomSportImage);
}

// 0x82573158 is the deleting form: GameEntryInfoPanel_ReleaseImage and Mem_Free.
GameEntryInfoPanel::~GameEntryInfoPanel()
{
    GameEntryInfoPanel_ReleaseImage(this);
}

// 0x82573528
int32_t GameEntryInfoPanel::HandleKey(int32_t, uint32_t key)
{
    if (state == kPanelHidden || key != kKeyB)
        return 0;
    Audio_PlayCueFromTable(g_frontendSounds, kPanelOutSound);
    GameEntryInfoPanel_ReleaseImage(this);
    isWanted = 0;
    return 1;
}

// 0x825731B0. Without an image the Xbox drops the asset data it holds without letting it go.
void GameEntryInfoPanel_Show(GameEntryInfoPanel* info, const ChallengeEntry* challenge)
{
    info->challenge = *challenge;
    info->isWanted = 1;
    const AssetId* image;
    if (challenge->isRandom)
    {
        MultiPlayerMenu_c* const menu = info->menu;
        const bool race = static_cast<int32_t>(challenge->category) == kRaceCategory;
        XuiTextElement_SetText(info->worldName, MultiPlayerMenu_c_GetMenuText(menu, u"GameInfoUnknown", 1));
        XuiTextElement_SetText(info->gameName, MultiPlayerMenu_c_GetMenuText(menu, RandomKey(challenge->category), 1));
        XuiTextElement_SetText(info->gameBlurb, MultiPlayerMenu_c_GetMenuText(
                                              menu, race ? u"RandomRaceDescriptionText" : u"RandomTaskDescriptionText", 1));
        image = race ? &info->randomRaceImage : &info->randomSportImage;
        XuiTextElement_SetText(info->vehicleAdvise, MultiPlayerMenu_c_GetMenuText(menu, u"GameInfoUnknown", 1));
    }
    else
    {
        const LiveChallenge* const shown = Challenge(*challenge);
        XuiTextElement_SetText(info->worldName, shown->worldName.c_str());
        XuiTextElement_SetText(info->gameName, shown->gameName.c_str());
        const std::u16string advise = MultiPlayerMenu_FormatVehicleAdvise(shown);
        XuiTextElement_SetText(info->vehicleAdvise, advise.c_str());
        XuiTextElement_SetText(info->gameBlurb, shown->description.c_str());
        image = &shown->image;
    }
    if (!*image)
    {
        info->imageAsset = nullptr;
        return;
    }
    Audio_PlayCueFromTable(g_frontendSounds, kPanelInSound);
    info->imageAsset = Asset_Get(image, 0);
    XuiTextureCache_AddTextureRecord(static_cast<const TextureRecord*>(info->imageAsset), kPanelImagePath, &info->imageTexture, 0);
    XuiElementSetShow(info->randomImage, challenge->isRandom ? 1 : 0);
    XuiElementSetShow(info->image, challenge->isRandom ? 0 : 1);
    XuiFigure_SetTexture(challenge->isRandom ? info->randomImage : info->image, kPanelImagePath);
}

// 0x82573430
void GameEntryInfoPanel_Update(GameEntryInfoPanel* info)
{
    if (!info->hasFrames)
    {
        info->hasFrames = 1;
        for (size_t i = 0; i < std::size(kPanelFrames); ++i)
        {
            const int32_t result = XuiElementFindNamedFrame(*info->element, kPanelFrames[i], &info->frames[i]);
            if (result < 0 || (result == 0 && info->frames[i] == -1))
            {
                info->hasFrames = 0;
                break;
            }
        }
    }
    if (info->hasFrames)
    {
        XuiTimeline* timeline = nullptr;
        if (XuiElementGetTimeline(*info->element, &timeline) >= 0 && timeline->reachedFrame >= 0)
            GameEntryInfoPanel_HandleTimelineEvent(info, timeline->namedFrames[timeline->reachedFrame].name);
    }
    if (info->state != kPanelHidden)
        XuiElement_FocusForUser(info->defaultFocusButton, info->menu->userIndex);
}

// 0x82573598. While wanted, a hidden panel comes in; once not, a shown one goes out.
void GameEntryInfoPanel_HandleTimelineEvent(GameEntryInfoPanel* info, const char16_t* frame)
{
    switch (info->state)
    {
    case kPanelComingIn:
        if (WString_Compare(kPanelFrames[kPanelInDone], frame) == 0)
            info->state = kPanelShown;
        break;
    case kPanelShown:
        if (info->isWanted)
            break;
        if (info->hasFrames)
            XuiElementPlayTimeline(*info->element, info->frames[kPanelOutStart], info->frames[kPanelOutStart],
                                   info->frames[kPanelOutEnd], 0, 0);
        info->state = kPanelGoingOut;
        break;
    case kPanelGoingOut:
        if (WString_Compare(kPanelFrames[kPanelOutDone], frame) == 0)
            info->state = kPanelHidden;
        break;
    case kPanelHidden:
        if (!info->isWanted)
            break;
        if (info->hasFrames)
            XuiElementPlayTimeline(*info->element, info->frames[kPanelInStart], info->frames[kPanelInStart],
                                   info->frames[kPanelInEnd], 0, 0);
        info->state = kPanelComingIn;
        break;
    default:
        break;
    }
}

// 0x825736A0
void GameEntryInfoPanel_ReleaseImage(GameEntryInfoPanel* info)
{
    XuiFreeResources(info->image, 1);
    XuiFreeResources(info->randomImage, 1);
    XuiFigure_SetTexture(info->image, u"");
    XuiFigure_SetTexture(info->randomImage, u"");
    if (info->imageTexture)
    {
        XuiTextureCache_Release(info->imageTexture, 1);
        info->imageTexture = nullptr;
    }
    if (info->imageAsset)
    {
        Asset_Release(info->imageAsset);
        info->imageAsset = nullptr;
    }
}

namespace
{
constexpr uint32_t kKeyX = 0x5802; // VK_PAD_X
constexpr int32_t kMessageCategoryFull = 42;
constexpr int32_t kOptionItems = 5;
constexpr int32_t kAddRaceItem = 0;
constexpr int32_t kAddTaskItem = 1;
constexpr int32_t kLoadItem = 2;
constexpr int32_t kSaveItem = 3;
constexpr int32_t kClearItem = 4;
// off_82D8B98C and off_82D8B9A0: the custom series options menu's keys and tips.
constexpr const char16_t* kOptionKeys[kOptionItems] = {u"CustomSeriesOptionsAddRaceGame",
                                                       u"CustomSeriesOptionsAddTaskGame", u"CustomSeriesOptionsLoadList",
                                                       u"CustomSeriesOptionsSaveList", u"CustomSeriesOptionsNewList"};
constexpr const char* kOptionTips[kOptionItems] = {"TipCustomSeriesOptionsAddRaceGame", "TipCustomSeriesOptionsAddTaskGame",
                                                   "TipCustomSeriesOptionsLoadList", "TipCustomSeriesOptionsSaveList",
                                                   "TipCustomSeriesOptionsNewList"};

bool HostConnected()
{
    return g_partyParty->state == kConnected && IsHost(g_partyParty);
}

// Inlined wherever the category's games run out.
size_t CountInCategory(const MultiPlayerMenu_PrivateCustomSeriesMenu_c* menu, uint32_t category)
{
    return static_cast<size_t>(std::count_if(menu->challenges.begin(), menu->challenges.end(),
                                             [category](const ChallengeEntry& entry) { return entry.category == category; }));
}

// The Xbox reads through a null category while its hasChallenges is clear; this reads the category itself.
void ShowCategoryFull(uint32_t category)
{
    UI_ShowMessageWithArg(UIManager_Get(), kMessageCategoryFull, g_liveChallengeCategories[category].name);
}

// Inlined into the removals: the entry goes, the lists follow, and the options take the focus once none are left.
void RemoveEntry(MultiPlayerMenu_PrivateCustomSeriesMenu_c* menu, int32_t index)
{
    menu->challenges.erase(menu->challenges.begin() + index);
    menu->Refill();
    menu->menu->customSeriesOptionsMenu->UpdateSaveAndClearItems();
    if (menu->challenges.empty())
        XuiElement_FocusForUser(menu->menu->customSeriesOptionsMenu->object, menu->menu->userIndex);
}

void SelectItem(void* list, int32_t index)
{
    if (XuiList_GetItemControl(list, index))
        XuiList_SetCurrentItem(list, index);
    else
        XuiList_SetCurrentItemInView(list, index);
}

// The first player may load and save a series once made, unless its storage is skipped.
bool CanUseStorage()
{
    return g_session.hasFirstPlayer && !g_session.players[0]->isSignedOut;
}
} // namespace

// 0x8257A2D0. The Xbox keeps the challenge count in dword_82E1A84C here, for MultiPlayerMenu_PrivateCustomSeriesMenu_c_ShuffleFreeChallenges.
MultiPlayerMenu_PrivateCustomSeriesMenu_c::MultiPlayerMenu_PrivateCustomSeriesMenu_c()
{
    NamedAssets_Find("live_randomrace", &randomRaceImage);
    NamedAssets_Find("live_randomsport", &randomSportImage);
}

// 0x8257A378 is the deleting form: the members' and the base's destructors, then Mem_Free.
MultiPlayerMenu_PrivateCustomSeriesMenu_c::~MultiPlayerMenu_PrivateCustomSeriesMenu_c() = default;

// 0x8257A3F0. Column 2 holds the game's number; only the host may change them.
int32_t MultiPlayerMenu_PrivateCustomSeriesMenu_c::FillItem(int32_t index, GameListItem* item)
{
    const ChallengeEntry& entry = challenges.at(static_cast<size_t>(index));
    const LiveChallenge* const challenge = Challenge(entry);
    void* const control = XuiList_GetItemControl(object, index);
    if (entry.isRandom)
    {
        const bool race = challenge->category == kRaceCategory;
        ListItem_SetText(item, 0, MultiPlayerMenu_c_GetMenuText(menu, race ? u"RandomRaceGame" : u"RandomTaskGame", 1));
        ListItem_SetImageAsset(item, 1, race ? &randomRaceImage : &randomSportImage);
    }
    else
    {
        ListItem_SetText(item, 0, challenge->gameName.c_str());
        ListItem_SetImageAsset(item, 1, &challenge->image);
    }
    ListItem_ShowDlcIcon(&control, !entry.isRandom && challenge->isDlc);
    const std::string number = std::to_string(index + 1);
    const std::u16string text(number.begin(), number.end());
    ListItem_SetText(item, 2, text.c_str());
    if (!IsHost(g_partyParty))
        ListItem_SetEnabled(item, 0);
    return 1;
}

// 0x8257A598. Once the series' challenge list chose for entry editedEntry, the choice takes its place if its category
// has room, and the other random entries with the same challenge draw again.
bool MultiPlayerMenu_PrivateCustomSeriesMenu_c::Refill()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    DeleteItems(this);
    itemCount = static_cast<int32_t>(challenges.size());
    if (!itemCount)
        return true;
    MultiPlayerMenu_SpecificChallengeMenu_c* const series = menu->seriesChallengeMenu;
    if (editedEntry != -1 && series->hasChosen)
    {
        const ChallengeEntry chosen = series->chosenChallenge;
        const uint32_t category = chosen.category;
        if (category == challenges.at(static_cast<size_t>(editedEntry)).category ||
            CountInCategory(this, category) < g_liveChallengeCategories[category].challenges.size())
        {
            challenges.at(static_cast<size_t>(editedEntry)) = chosen;
            for (size_t i = 0; i < challenges.size(); ++i)
            {
                ChallengeEntry& entry = challenges[i];
                if (static_cast<int32_t>(i) == editedEntry || !entry.isRandom || entry.challengeId != chosen.challengeId)
                    continue;
                entry = MakeEntry(MultiPlayerMenu_PrivateCustomSeriesMenu_c_PickRandomChallenge(
                                      this, static_cast<int32_t>(entry.category)),
                                  true);
            }
        }
        else
        {
            ShowCategoryFull(category);
        }
        editedEntry = -1;
        wasEntryAdded = 0;
    }
    XuiClassList_InsertItemsAtTop(this, itemCount);
    SelectItem(object, current < 0 ? 0 : current);
    return true;
}

// 0x8257A948
void MultiPlayerMenu_PrivateCustomSeriesMenu_c_DropUnchosenEntry(MultiPlayerMenu_PrivateCustomSeriesMenu_c* menu)
{
    if (HostConnected())
    {
        if (menu->editedEntry != -1 && !menu->challenges.empty() && menu->wasEntryAdded &&
            static_cast<size_t>(menu->editedEntry) < menu->challenges.size())
            RemoveEntry(menu, menu->editedEntry);
    }
    else
    {
        menu->menu->customSeriesOptionsMenu->UpdateSaveAndClearItems();
    }
    menu->wasEntryAdded = 0;
}

// 0x8257AB18. X removes the game, for the host; Y shows it in the game entry info.
int32_t MultiPlayerMenu_PrivateCustomSeriesMenu_c::HandleKey(int32_t index, uint32_t key)
{
    if (key == kKeyX)
    {
        if (HostConnected() && index >= 0 && !challenges.empty())
            RemoveEntry(this, index);
        return 1;
    }
    if (key == kKeyY)
    {
        if (index >= 0)
        {
            const ChallengeEntry& entry = challenges.at(static_cast<size_t>(index));
            if (menu->entryInfo)
                GameEntryInfoPanel_Show(menu->entryInfo, &entry);
        }
        return 1;
    }
    return 0;
}

// 0x8257ACF0. Adding to the series also renames the main menu's series item with the new count.
void MultiPlayerMenu_PrivateCustomSeriesMenu_c_AddRandomGame(MultiPlayerMenu_PrivateCustomSeriesMenu_c* menu, int32_t category)
{
    const auto kind = static_cast<uint32_t>(category);
    if (CountInCategory(menu, kind) >= g_liveChallengeCategories[kind].challenges.size())
    {
        ShowCategoryFull(kind);
        return;
    }
    menu->challenges.push_back(MakeEntry(MultiPlayerMenu_PrivateCustomSeriesMenu_c_PickRandomChallenge(menu, category), true));
    menu->Refill();
    const auto last = static_cast<int32_t>(menu->challenges.size()) - 1;
    SelectItem(menu->object, last);
    MultiPlayerMenu_MainMenu_c* const list = menu->menu->mainMenu;
    for (int32_t i = 0; i < list->itemCount; ++i)
    {
        if (g_mainMenuItemKinds[i] == kSeriesItem)
            ListItem_SetText(list->Item(i), 1, list->menu->customSeriesMenu->GetChoiceText());
    }
    menu->ChooseItem(last);
    menu->wasEntryAdded = 1;
}

// 0x8257AEE0
void MultiPlayerMenu_ShowSeriesClearConfirm(MultiPlayerMenu_PrivateCustomSeriesMenu_c* menu)
{
    if (menu->challenges.empty())
        return;
    MultiPlayerMenu_c* const scene = menu->menu;
    Profile* const player = scene->userIndex == 255 ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
    if (!player)
        return;
    MessageBox_ShowYesNo(player, reinterpret_cast<void*>(scene->ownerWorld),
                         MultiPlayerMenu_c_GetMenuText(scene, u"SeriesClearConfirm", 1), "mpfrontend_SeriesSaveLoadYes",
                         MultiPlayerMenu_OnSeriesClearConfirmed, menu, "mpfrontend_SeriesSaveLoadNo", nullptr, nullptr,
                         nullptr, nullptr, 0);
}

// 0x8257AF98
bool MultiPlayerMenu_OnSeriesClearConfirmed(void* menu, Profile*)
{
    auto* const series = static_cast<MultiPlayerMenu_PrivateCustomSeriesMenu_c*>(menu);
    series->challenges.clear();
    series->Refill();
    series->menu->customSeriesOptionsMenu->UpdateSaveAndClearItems();
    return true;
}

// 0x8257AFF8. Opens the series' challenge list on the game, to choose another in its place.
void MultiPlayerMenu_PrivateCustomSeriesMenu_c::ChooseItem(int32_t index)
{
    MultiPlayerMenu_SpecificChallengeMenu_c* const series = menu->seriesChallengeMenu;
    editedEntry = XuiList_GetCurrentItem(object);
    MultiPlayerMenu_SpecificChallengeMenu_c_SelectChallenge(series, &challenges.at(static_cast<size_t>(index)));
    series->hasChosen = 0;
    series->Open();
}

// 0x8257B060
const char* MultiPlayerMenu_PrivateCustomSeriesMenu_c::GetTipKey()
{
    return "TipPrivateCustomSeriesGame";
}

// 0x8257B070
const char* MultiPlayerMenu_PrivateCustomSeriesMenu_c::GetTitleKey()
{
    return "TitleCustomSeries";
}

// 0x8257B080
const char16_t* MultiPlayerMenu_PrivateCustomSeriesMenu_c::GetChoiceText()
{
    const std::string count = std::to_string(challenges.size());
    gameCountText.assign(count.begin(), count.end());
    return gameCountText.c_str();
}

// 0x8257B128. With a current game, the host gets X to remove it and everyone Y for its info.
void MultiPlayerMenu_PrivateCustomSeriesMenu_c::FillButtonBarLabels(ButtonBarLabels* labels, int32_t mode)
{
    MultiPlayerMenuList::FillButtonBarLabels(labels, mode);
    if (XuiList_GetCurrentItem(object) < 0)
        return;
    if (HostConnected())
        labels->x = "mpfrontend_removegame";
    labels->y = "mpfrontend_gameinfo";
}

// 0x8257B910
uint32_t MultiPlayerMenu_PrivateCustomSeriesMenu_c_PickRandomChallenge(const MultiPlayerMenu_PrivateCustomSeriesMenu_c* menu, int32_t category)
{
    std::vector<uint32_t> ids;
    MultiPlayerMenu_PrivateCustomSeriesMenu_c_ShuffleFreeChallenges(menu, category, false, &ids);
    const uint32_t* const end = ids.data() + ids.size();
    const uint32_t* const found = LiveChallenges_FindFirstPlayable(ids.data(), end);
    if (found == end)
        std::abort();
    return *found;
}

// 0x8256A848
int32_t MultiPlayerMenu_PrivateCustomSeriesMenu_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerMenu_PrivateCustomSeriesMenu_c();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// Inlined into its CreateInstance.
MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c::MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c()
{
    NamedAssets_Find("multiplayer_customseriesoptions_addrace_icon", &itemIcons[kAddRaceItem]);
    NamedAssets_Find("multiplayer_customseriesoptions_addsport_icon", &itemIcons[kAddTaskItem]);
    NamedAssets_Find("multiplayer_customseriesoptions_load_icon", &itemIcons[kLoadItem]);
    NamedAssets_Find("multiplayer_customseriesoptions_save_icon", &itemIcons[kSaveItem]);
    NamedAssets_Find("multiplayer_customseriesoptions_clear_icon", &itemIcons[kClearItem]);
}

// 0x8257B9E8 is the deleting form: the base's destructor and Mem_Free.
MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c::~MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c() = default;

// 0x8257BA40. Adding is for the host; saving and clearing need games, and loading and saving the first player's storage.
int32_t MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c::FillItem(int32_t index, GameListItem* item)
{
    ListItem_SetText(item, 0, MultiPlayerMenu_c_GetMenuText(menu, kOptionKeys[index], 1));
    const bool host = IsHost(g_partyParty);
    const bool games = !menu->customSeriesMenu->challenges.empty();
    bool enabled = true;
    switch (index)
    {
    case kAddRaceItem:
    case kAddTaskItem:
        enabled = host;
        break;
    case kLoadItem:
        enabled = host && CanUseStorage();
        break;
    case kSaveItem:
        enabled = host && games && CanUseStorage();
        break;
    case kClearItem:
        enabled = host && games;
        break;
    default:
        break;
    }
    ListItem_SetImageAsset(item, 0, &itemIcons[index]);
    ListItem_SetEnabled(item, enabled);
    return 1;
}

// 0x8257BBD8. Once the series' challenge list chose for a game just added, the series list takes it in.
bool MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c::Refill()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    DeleteItems(this);
    itemCount = kOptionItems;
    XuiClassList_InsertItemsAtTop(this, kOptionItems);
    XuiList_SetCurrentItemInView(object, current < 0 ? 0 : current);
    if (wasGameAdded && menu->seriesChallengeMenu->hasChosen)
    {
        menu->customSeriesMenu->Refill();
        wasGameAdded = 0;
    }
    return true;
}

// 0x8257BCB0. Clearing follows the save item's test here, without the host check FillItem makes.
void MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c::UpdateSaveAndClearItems()
{
    for (int32_t i = 0; i < itemCount; ++i)
    {
        void* const control = XuiList_GetItemControl(object, i);
        if (i == kSaveItem || i == kClearItem)
            XuiSend_XM_CONTROL_SET_ENABLE(control, !menu->customSeriesMenu->challenges.empty() && CanUseStorage());
    }
}

// 0x8257BD68. Loading and saving open the load/save list with its title, once the first player's save is in.
void MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c::ChooseItem(int32_t index)
{
    switch (index)
    {
    case kAddRaceItem:
    case kAddTaskItem:
        MultiPlayerMenu_PrivateCustomSeriesMenu_c_AddRandomGame(menu->customSeriesMenu,
                                                                     index == kAddRaceItem ? kRaceCategory : kSportCategory);
        UpdateSaveAndClearItems();
        wasGameAdded = 1;
        break;
    case kLoadItem:
    case kSaveItem:
    {
        Profile* const player = g_session.players[0];
        if (!g_session.hasFirstPlayer || !player)
            break;
        if (!Profile_IsContentDeviceReady(player))
        {
            Profile_ChooseSaveDevice(player, 1, nullptr, 0, 0);
            break;
        }
        const bool load = index == kLoadItem;
        SeriesLoadSavePanel* const list = menu->loadSave;
        list->isWanted = 1;
        list->isFilled = 0;
        list->loadsSeries = load ? 1 : 0;
        XuiTextElement_SetText(list->title,
                             MultiPlayerMenu_c_GetMenuText(list->menu, load ? u"SeriesLoadTitle" : u"SeriesSaveUITitle", 1));
        break;
    }
    case kClearItem:
        MultiPlayerMenu_ShowSeriesClearConfirm(menu->customSeriesMenu);
        break;
    default:
        break;
    }
}

// 0x8257BEE0
const char* MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c::GetTipKey()
{
    const int32_t current = XuiList_GetCurrentItem(object);
    return current >= 0 ? kOptionTips[current] : "";
}

// 0x8257BF28. Its labels start empty: select on an enabled item, and back.
void MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c::FillButtonBarLabels(ButtonBarLabels* labels, int32_t)
{
    ButtonBarLabels_Clear(labels);
    const int32_t current = XuiList_GetCurrentItem(object);
    if (current >= 0 && XuiControlIsEnabled(XuiList_GetItemControl(object, current)))
        labels->a = "mpfrontend_select";
    labels->b = MultiPlayerMenu_c_GetBackButtonKey(menu);
}

// 0x8256A8C8
int32_t MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x825768E8
MultiPlayerMenu_MatchList_c::~MultiPlayerMenu_MatchList_c() = default;

// 0x82576950
int32_t MultiPlayerMenu_MatchList_c::FillItem(int32_t index, GameListItem* item)
{
    ListItem_SetText(item, 0, rows.at(index).text.c_str());
    return 1;
}

// 0x82576EE0
int32_t MultiPlayerMenu_MatchList_c::ClearMatchSearches()
{
    MatchSearchRefs_Clear(&g_slaveParty->searches);
    return 1;
}

// 0x825769B0. The Xbox widens each debug string with swprintf's "%S".
bool MultiPlayerMenu_MatchList_c::Refill()
{
    std::vector<MatchListRow> rows;
    MatchSearchRef ref;
    MultiplayerSession_GetSearch(&ref, g_slaveParty);
    if (ref.search && !ref.search->matches.empty())
    {
        rows.reserve(ref.search->matches.size());
        for (const std::shared_ptr<FoundMatch>& match : ref.search->matches)
        {
            MatchListRow row;
            row.matchNumber = match->matchNumber;
            for (const char c : FoundMatch_ToDebugString(match.get()))
                row.text.push_back(static_cast<char16_t>(static_cast<uint8_t>(c)));
            rows.push_back(row);
        }
    }
    const bool same = rows.size() == this->rows.size() &&
                      std::equal(rows.begin(), rows.end(), this->rows.begin(),
                                 [](const MatchListRow& a, const MatchListRow& b) {
                                     return a.matchNumber == b.matchNumber && a.text == b.text;
                                 });
    if (same)
        return false;
    if (itemCount)
        DeleteItems(this);
    this->rows.swap(rows);
    itemCount = static_cast<int32_t>(this->rows.size());
    if (itemCount)
    {
        XuiClassList_InsertItemsAtTop(this, itemCount);
        XuiList_SetCurrentItem(object, 0);
    }
    return true;
}

// 0x8256A678
int32_t MultiPlayerMenu_MatchList_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerMenu_MatchList_c();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

namespace
{
constexpr uint32_t kActionKey = 0x5840;
constexpr int32_t kBoxSound = 6;
constexpr int32_t kRowFound = 1; // FriendsListRow::sessionState
constexpr int32_t kRowNoStatus = 4;
constexpr int32_t kLastIcon = 7;
constexpr uint8_t kSharedSlot = 255; // UIScene::userIndex for no one player

// The Xbox widens with swprintf's "%S".
std::u16string WidenRow(const std::string& text)
{
    std::u16string wide;
    for (const char c : text)
        wide.push_back(static_cast<char16_t>(static_cast<uint8_t>(c)));
    return wide;
}

// Inlined twice: the row's session was found with our version and our Session_HasContentRestrictedPlayer flag.
bool RowJoinable(const FriendsListRow& row)
{
    return static_cast<uint32_t>(row.protocolVersion) == g_currentNetworkSettings->protocolVersion &&
           ((row.variableFlags >> 1) & 1) == (Session_HasContentRestrictedPlayer() ? 1 : 0) && row.sessionState == kRowFound;
}

Profile* MenuPlayer(int32_t slot)
{
    return slot == kSharedSlot ? g_session.players[0] : Profile_FindLocal(slot);
}
} // namespace

// 0x82571D80, inlined into its CreateInstance.
MultiPlayerMenu_FriendsList_c::MultiPlayerMenu_FriendsList_c()
{
    NamedAssets_Find("multiplayer_sentinviteicon", &sentInviteIcon);
    NamedAssets_Find("multiplayer_inviteableicon", &inviteableIcon);
    NamedAssets_Find("multiplayer_joinableicon", &joinableIcon);
    NamedAssets_Find("multiplayer_lockedicon", &lockedIcon);
    NamedAssets_Find("multiplayer_queryingicon", &queryingIcon);
    NamedAssets_Find("multiplayer_unreachableicon", &unreachableIcon);
    NamedAssets_Find("multiplayer_usercontentdifferent", &differentContentIcon);
    NamedAssets_Find("multiplayer_differentversion", &differentVersionIcon);
}

// 0x82571EB8
MultiPlayerMenu_FriendsList_c::~MultiPlayerMenu_FriendsList_c() = default;

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t MultiPlayerMenu_FriendsList_c::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x82570EC0
void MultiPlayerMenu_FriendsList_c::OnInit()
{
    menu = FindMenu(object);
}

// 0x82571F38. Column 2 has the names; a session's first row has its status too.
int32_t MultiPlayerMenu_FriendsList_c::FillItem(int32_t index, GameListItem* item)
{
    const FriendsListRow& row = rows.at(static_cast<size_t>(index));
    ListItem_SetText(item, 2, WidenRow(FriendsListRow_JoinNames(&row)).c_str());
    if (row.isFirstOfSession)
        MultiPlayerMenu_FriendsList_c_SetRowStatus(this, &row, item);
    return 1;
}

// 0x82571FD0
int32_t MultiPlayerMenu_FriendsList_c::GetItemCount()
{
    return static_cast<int32_t>(rows.size());
}

// 0x82572218. Once the top item changed, a session's other rows show the status only at the top.
void MultiPlayerMenu_FriendsList_c::OnRender()
{
    const int32_t top = XuiList_GetTopItem(object);
    if (lastTopItem != top)
    {
        for (uint32_t i = 0; i < rows.size(); ++i)
        {
            GameListItem* const item = Item(static_cast<int32_t>(i));
            const FriendsListRow& row = rows.at(i);
            if (row.isFirstOfSession)
                continue;
            if (static_cast<int32_t>(i) == top)
            {
                if (!item->columns[0].image)
                    MultiPlayerMenu_FriendsList_c_SetRowStatus(this, &row, item);
            }
            else
            {
                void* const control = XuiList_GetItemControl(object, static_cast<int32_t>(i));
                ListItem_SetText(item, 1, u"");
                ListItem_ClearImage(control, item, 0);
            }
        }
        MultiPlayerMenu_FriendsList_c_LayoutRows(this);
    }
    lastTopItem = top;
}

// 0x82571FE8
bool MultiPlayerMenu_FriendsList_c::RefreshRows()
{
    std::vector<FriendsListRow> rows = UIManager_BuildFriendsListRows(UIManager_Get());
    const bool same = rows.size() == this->rows.size() &&
                      std::equal(rows.begin(), rows.end(), this->rows.begin(), FriendsListRow_IsSame);
    if (same)
        return false;
    const int32_t current = XuiList_GetCurrentItem(object);
    if (!this->rows.empty())
        DeleteItems(this);
    this->rows.swap(rows);
    if (!this->rows.empty())
    {
        const auto count = static_cast<int32_t>(this->rows.size());
        XuiClassList_InsertItemsAtTop(this, count);
        XuiList_SetCurrentItemInView(object, std::min(std::max(current, 0), count - 1));
    }
    MultiPlayerMenu_FriendsList_c_LayoutRows(this);
    return true;
}

// 0x82572320. The press joins the row's session or match, asking first while the party's in a connected one.
int32_t MultiPlayerMenu_FriendsList_c::HandleKey(uint32_t index, uint32_t key, int32_t user)
{
    if (key != kKeyX && key != kKeyY && key != kActionKey)
        return 1;
    if (index >= rows.size())
        return 1;
    const FriendsListRow& row = rows.at(index);
    if (key == kKeyX)
    {
        if (row.isFriend && row.hasXuid && !row.wasInvited)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
            UIManager_SendInvite(UIManager_Get(), &row.xuid);
            return 1;
        }
    }
    else if (key == kKeyY)
    {
        if (row.hasXuid)
        {
            const Profile* const profile = Profile_FindLocal(user);
            if (profile && !g_isSignOutPending && !profile->profileViewingPrivilege)
            {
                Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
                XamShowGamerCardUIForXUID(static_cast<uint32_t>(user), row.xuid);
                return 1;
            }
        }
    }
    else if (!row.isFriend)
    {
        if (row.isJoinable)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
            UIManager_JoinSyslinkMatch(UIManager_Get(), static_cast<uint32_t>(row.matchNumber));
            return 1;
        }
    }
    else if (row.isJoinable)
    {
        joiningRow = row;
        if (g_partyParty->state == kConnected && !g_partyParty->links.empty())
        {
            Audio_PlayCueFromTable(g_frontendSounds, kBoxSound);
            char16_t text[256] = {};
            const std::string names = FriendsListRow_JoinNames(&row);
            WString_Printf(text, 256, MultiPlayerMenu_c_GetMenuText(menu, u"wouldyouliketojoin", 1), names.c_str());
            MessageBox_ShowYesNo(MenuPlayer(user), reinterpret_cast<void*>(menu->ownerWorld), text, "yesjoinfriend",
                                 MultiPlayerMenu_FriendsList_c_JoinPendingFriend, this, "nodontjoinfriend", nullptr,
                                 nullptr, nullptr, nullptr, 0);
        }
        else
        {
            Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
            MultiPlayerMenu_FriendsList_c_JoinPendingFriend(this, MenuPlayer(user));
        }
        return 1;
    }
    Audio_PlayCueFromTable(g_frontendSounds, kRefusedSound);
    return 1;
}

// 0x825726D8. Join for a joinable session, then back; invite and the gamer card for a friend's row.
void MultiPlayerMenu_FriendsList_c::FillButtonBarLabels(ButtonBarLabels* labels)
{
    const char* const back = menu ? MultiPlayerMenu_c_GetBackButtonKey(menu) : "";
    const int32_t current = XuiList_GetCurrentItem(object);
    if (current < 0)
    {
        ButtonBarLabels_Clear(labels);
        labels->b = back;
        return;
    }
    if (static_cast<uint32_t>(current) >= rows.size())
    {
        ButtonBarLabels_Clear(labels);
        return;
    }
    const FriendsListRow& row = rows.at(static_cast<size_t>(current));
    const Profile* const profile = MenuPlayer(menu->userIndex);
    if (RowJoinable(row))
        labels->a = "mpfrontend_join";
    labels->b = back;
    if (!row.hasXuid)
        return;
    if (!row.wasInvited)
        labels->x = "mpfrontend_invite";
    if (profile && !g_isSignOutPending && !profile->profileViewingPrivilege)
        labels->y = "mpfrontend_gamercard";
}

// 0x82572900. The text is left unset for kinds from 4, which never happen; this leaves it empty.
void MultiPlayerMenu_FriendsList_c_SetRowStatus(MultiPlayerMenu_FriendsList_c* list, const FriendsListRow* row,
                                                GameListItem* item)
{
    char text[256] = {};
    if (row->sessionState == kRowFound)
        String_Printf(text, sizeof(text), "[%i/%i]", row->slots.publicSlotsTaken, row->slots.publicSlots);
    ListItem_SetText(item, 1, WidenRow(text).c_str());
    if (row->icon > kLastIcon || row->icon < 0)
        return;
    const AssetId* const icons[kLastIcon + 1] = {&list->differentVersionIcon, &list->differentContentIcon, &list->lockedIcon, &list->joinableIcon,
                                                 &list->queryingIcon, &list->unreachableIcon, &list->inviteableIcon, &list->sentInviteIcon};
    ListItem_SetImageAsset(item, 0, icons[row->icon]);
}

// 0x82572A30. Measures a row once from the first two under the top one. Without a top item the Xbox would ask for
// row -1; this stops instead.
void MultiPlayerMenu_FriendsList_c_LayoutRows(MultiPlayerMenu_FriendsList_c* list)
{
    const int32_t top = XuiList_GetTopItem(list->object);
    if (list->rows.size() <= 1 || top < 0)
        return;
    Vec4 position;
    XuiElementGetPosition(XuiList_GetItemControl(list->object, top), &position);
    float y = position.y;
    for (auto i = static_cast<uint32_t>(top + 1); i < list->rows.size(); ++i)
    {
        const FriendsListRow& previous = list->rows.at(i - 1);
        const FriendsListRow& row = list->rows.at(i);
        void* const control = XuiList_GetItemControl(list->object, static_cast<int32_t>(i));
        Vec4 at;
        XuiElementGetPosition(control, &at);
        if (!list->hasRowSize)
        {
            void* const above = XuiList_GetItemControl(list->object, static_cast<int32_t>(i - 1));
            Vec4 from;
            XuiElementGetPosition(above, &from);
            XuiSend_XM_GET_BOUNDS(above, &list->rowWidth, &list->rowHeight);
            list->hasRowSize = 1;
            list->rowGap = at.y - from.y - list->rowHeight;
        }
        y += list->rowHeight;
        const std::array<uint8_t, 8> none{};
        if (!row.isFriend || row.sessionId != previous.sessionId || row.sessionId == none)
            y += list->rowGap;
        at.y = y;
        XuiElement_SetPositionFromHandle(control, &at);
    }
}

// 0x82572638
bool MultiPlayerMenu_FriendsList_c_JoinPendingFriend(void* list, Profile*)
{
    const FriendsListRow& row = static_cast<MultiPlayerMenu_FriendsList_c*>(list)->joiningRow;
    if (row.isJoinable)
    {
        UIManager_JoinMatch(UIManager_Get(), reinterpret_cast<const XnKid*>(row.sessionId.data()),
                                                   &row.host, &row.sessionKey, &row.slots, true, row.constantFlags, row.variableFlags,
                                                   row.protocolVersion, false, row.icon, 0, FriendsListRow_JoinNames(&row));
    }
    return true;
}

// 0x8256A188
int32_t MultiPlayerMenu_FriendsList_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerMenu_FriendsList_c();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

namespace
{
constexpr int32_t kLocalPartyMode = 3; // a party's mode for a local game
constexpr uint32_t kPlayerClass = 1;   // the party's player objects in netObjects->objectsByClass
constexpr int32_t kMessageMuteList = 30; // UI_ShowMessageId's for a player on the profile's mute list
// PartyListRow::voiceIcon.
constexpr int32_t kVoiceAllowed = 0;
constexpr int32_t kVoiceHeld = 1;
constexpr int32_t kVoiceMuted = 2;
constexpr int32_t kVoiceNone = 3;
// Profile_GetMuteStateForPad's answers.
constexpr int32_t kOnMuteList = 0;
constexpr int32_t kMuted = 1;
constexpr int32_t kNotMuted = 2;

bool Flag(NetByteField* field)
{
    return static_cast<uint8_t>(field->GetLocalValue()) != 0;
}

int32_t CountWorlds()
{
    int32_t count = 0;
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (slot.world)
            ++count;
    }
    return count;
}

int32_t VoiceIcon(MultiplayerObject* player)
{
    if (player->party->mode == kLocalPartyMode)
        return kVoiceNone;
    if (!NetObj_IsLocal(player) && NetPlayer_IsMuted(player, nullptr))
        return kVoiceMuted;
    if (!Flag(PlayerFields(player)->hasHeadset()))
        return kVoiceNone;
    return NetPlayer_IsHeardTalking(player) ? kVoiceAllowed : kVoiceHeld;
}

// Inlined into RefreshRows' loop.
PartyListRow MakePartyRow(const MultiPlayerMenu_PartyList_c* list, MultiplayerObject* player)
{
    PartyListRow row;
    row.name = NetPlayer_GetName(player);
    row.isHost = player->fields->owner->isHost;
    PartyPlayerFieldBlock* const fields = PartyPlayerFields(player);
    row.isBlueprintLocked = Flag(&fields->isBlueprintLocked);
    bool has = false;
    uint32_t games = 0;
    float mu = 0.0f;
    float sigma = 0.0f;
    TrueSkillField_Read(&fields->trueSkill, &has, &games, &mu, &sigma);
    row.skillGames = has ? static_cast<int32_t>(games) : 0;
    row.isRanked = list->menu->matchTypeMenu->matchType == kRankedType;
    row.voiceIcon = VoiceIcon(player);
    row.xuid = NetPlayer_GetXuid(player);
    row.isInGame = UIManager_IsMachineInCarpark(UIManager_Get(), player->fields->owner) ? 0 : 1;
    row.hasGamercard = Flag(fields->hasGamercard());
    return row;
}

// The element test of std::equal's 0x8257A1B0: the list is laid out again only when these change.
bool SamePartyRow(const PartyListRow& a, const PartyListRow& b)
{
    return a.xuid == b.xuid && a.skillGames == b.skillGames && a.isRanked == b.isRanked;
}

// Inlined into FillItem and RefreshRows: column 2 has the in-game icon, else the blueprint's.
void SetBlueprintIcon(MultiPlayerMenu_PartyList_c* list, int32_t index, GameListItem* item)
{
    const PartyListRow& row = list->rows.at(static_cast<size_t>(index));
    if (!item)
        item = list->Item(index);
    ListItem_ClearImage(XuiList_GetItemControl(list->object, index), item, 2);
    const AssetId* icon = &list->blueprintIcon;
    if (row.isInGame)
        icon = &list->inGameIcon;
    else if (row.isBlueprintLocked)
        icon = &list->lockedBlueprintIcon;
    ListItem_SetImageAsset(item, 2, icon);
}

// The A label for a remote player: mute or unmute, cleared for one on the mute list.
void SetMuteLabel(ButtonBarLabels* labels, MultiplayerObject* player, int32_t user)
{
    const uint64_t xuid = NetPlayer_GetXuid(player);
    switch (Profile_GetMuteStateForPad(user, &xuid))
    {
    case kOnMuteList:
        labels->a.clear();
        break;
    case kMuted:
        labels->a = "mpfrontend_unmute";
        break;
    case kNotMuted:
        labels->a = "mpfrontend_mute";
        break;
    default:
        break;
    }
}

// The action key on a remote player: mutes or unmutes it for the pad's profile.
void ToggleMute(MultiplayerObject* player, int32_t user)
{
    uint64_t xuid = NetPlayer_GetXuid(player);
    const int32_t status = Profile_GetMuteStateForPad(user, &xuid);
    if (status == kOnMuteList)
    {
        UI_ShowMessageId(UIManager_Get(), kMessageMuteList);
        return;
    }
    if (status != kMuted && status != kNotMuted)
        return;
    xuid = NetPlayer_GetXuid(player);
    Profile* const profile = Profile_FindLocal(user);
    if (profile && Profile_SetMuted(profile, &xuid, status == kNotMuted))
        g_haveVoiceRightsChanged = 1;
}
} // namespace

// 0x825787D8, inlined into its CreateInstance.
MultiPlayerMenu_PartyList_c::MultiPlayerMenu_PartyList_c()
{
    NamedAssets_Find("multiplayer_blueprinticon", &blueprintIcon);
    NamedAssets_Find("multiplayer_lockedblueprinticon", &lockedBlueprintIcon);
    NamedAssets_Find("multiplayer_guesticon", &guestIcon);
    NamedAssets_Find("multiplayer_hosticon", &hostIcon);
    NamedAssets_Find("multiplayer_voiceicon", &voiceIcon);
    NamedAssets_Find("multiplayer_voicespeakingicon", &voiceSpeakingIcon);
    NamedAssets_Find("multiplayer_muteicon", &muteIcon);
    NamedAssets_Find("multiplayer_ingameicon", &inGameIcon);
    NamedAssets_Find("multiplayer_trueskillicon", &trueSkillIcon);
}

// 0x825788E8
MultiPlayerMenu_PartyList_c::~MultiPlayerMenu_PartyList_c() = default;

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t MultiPlayerMenu_PartyList_c::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x82570EC0
void MultiPlayerMenu_PartyList_c::OnInit()
{
    menu = FindMenu(object);
}

// 0x82578950. The name, the games in a ranked match, the host or guest icon, the voice and the blueprint.
int32_t MultiPlayerMenu_PartyList_c::FillItem(int32_t index, GameListItem* item)
{
    const PartyListRow& row = rows.at(static_cast<size_t>(index));
    ListItem_SetText(item, 0, WidenRow(row.name).c_str());
    const std::u16string games = row.isRanked ? WidenRow(std::to_string(row.skillGames)) : std::u16string();
    ListItem_SetText(item, 1, games.c_str());
    ListItem_ClearImage(XuiList_GetItemControl(object, index), item, 1);
    if (row.isHost)
        ListItem_SetImageAsset(item, 3, &hostIcon);
    else if (row.isGuest)
        ListItem_SetImageAsset(item, 3, &guestIcon);
    MultiPlayerMenu_PartyList_c_SetRowStatusIcon(this, index, item);
    SetBlueprintIcon(this, index, item);
    return 1;
}

// 0x82578AF8
int32_t MultiPlayerMenu_PartyList_c::GetItemCount()
{
    return static_cast<int32_t>(rows.size());
}

// 0x82578B10. Lists the connected party's players while at most one world is up. When the rows match, only their
// icons are brought up to date and the caption follows the party's lock.
bool MultiPlayerMenu_PartyList_c::RefreshRows()
{
    MultiplayerSession* const party = g_partyParty;
    std::vector<PartyListRow> rows;
    if (party->state == kConnected && CountWorlds() <= 1)
    {
        const auto& players = party->netObjects->objectsByClass.at(kPlayerClass);
        rows.reserve(players.size());
        for (const auto& [key, player] : players)
            rows.push_back(MakePartyRow(this, player));
    }
    if (rows.size() == this->rows.size() && std::equal(rows.begin(), rows.end(), this->rows.begin(), SamePartyRow))
    {
        if (party->state == kConnected)
        {
            for (uint32_t i = 0; i < this->rows.size(); ++i)
            {
                PartyListRow& shown = this->rows.at(i);
                const PartyListRow& now = rows.at(i);
                const auto index = static_cast<int32_t>(i);
                if (shown.isInGame != now.isInGame || shown.isBlueprintLocked != now.isBlueprintLocked)
                {
                    shown.isInGame = now.isInGame;
                    shown.isBlueprintLocked = now.isBlueprintLocked;
                    SetBlueprintIcon(this, index, Item(index));
                }
                if (shown.voiceIcon != now.voiceIcon)
                {
                    shown.voiceIcon = now.voiceIcon;
                    MultiPlayerMenu_PartyList_c_SetRowStatusIcon(this, index, Item(index));
                }
            }
            MultiPlayerMenu_c_UpdateMyPartyCaption(menu, false);
        }
        return false;
    }
    const int32_t current = XuiList_GetCurrentItem(object);
    if (!this->rows.empty())
        DeleteItems(this);
    this->rows.swap(rows);
    const auto count = static_cast<int32_t>(this->rows.size());
    if (count)
        XuiClassList_InsertItemsAtTop(this, count);
    XuiList_SetCurrentItemInView(object, std::min(std::max(current, 0), count - 1));
    return true;
}

// 0x825792C8. Keys other than these three aren't taken; a press that does nothing plays the refused sound.
int32_t MultiPlayerMenu_PartyList_c::HandleKey(uint32_t index, uint32_t key, int32_t user)
{
    MultiplayerSession* const party = g_partyParty;
    if (key == kKeyX)
    {
        if (party->state == kConnected && party->mode != kLocalPartyMode)
        {
            const uint64_t* const xuid = &rows.at(index).xuid;
            MultiplayerObject* const player = MultiplayerSession_FindPlayerByXuid(party, xuid);
            if (player)
            {
                Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
                if (NetObj_IsLocal(player))
                    UIManager_TogglePartyLock(UIManager_Get());
                else
                    UIManager_AskToBootPlayer(UIManager_Get(), user, xuid);
                return 1;
            }
        }
    }
    else if (key == kKeyY)
    {
        const PartyListRow& row = rows.at(index);
        const Profile* const profile = row.hasGamercard ? Profile_FindLocal(user) : nullptr;
        if (profile && !g_isSignOutPending && !profile->profileViewingPrivilege)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
            XamShowGamerCardUIForXUID(static_cast<uint32_t>(user), row.xuid);
            return 1;
        }
    }
    else if (key == kActionKey)
    {
        MultiplayerObject* const player = MultiplayerSession_FindPlayerByXuid(party, &rows.at(index).xuid);
        if (player)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
            if (NetObj_IsLocal(player))
                NetField_SetBool(&PartyPlayerFields(player)->isBlueprintLocked, !Flag(&PartyPlayerFields(player)->isBlueprintLocked));
            else
                ToggleMute(player, user);
            return 1;
        }
    }
    else
    {
        return 0;
    }
    Audio_PlayCueFromTable(g_frontendSounds, kRefusedSound);
    return 1;
}

// 0x82579558. A local player locks its blueprint, a remote one is muted; the host's own row locks the party and
// the host may boot another machine's player.
void MultiPlayerMenu_PartyList_c::FillButtonBarLabels(ButtonBarLabels* labels)
{
    const int32_t current = XuiList_GetCurrentItem(object);
    if (current < 0)
    {
        ButtonBarLabels_Clear(labels);
        return;
    }
    const PartyListRow& row = rows.at(static_cast<size_t>(current));
    MultiplayerObject* const player = MultiplayerSession_FindPlayerByXuid(g_partyParty, &row.xuid);
    const char* const back = MultiPlayerMenu_c_GetBackButtonKey(menu);
    const Profile* const profile = MenuPlayer(menu->userIndex);
    if (!player)
        return;
    const bool local = NetObj_IsLocal(player);
    if (local)
        labels->a = row.isBlueprintLocked ? "mpfrontend_unlockblueprint" : "mpfrontend_lockblueprint";
    else
        SetMuteLabel(labels, player, menu->userIndex);
    labels->b = back;
    MultiplayerSession* const party = g_partyParty;
    if (player->fields->owner->isHost)
    {
        if (local && party->state == kConnected && party->mode != kLocalPartyMode)
        {
            const bool locked = Flag(&PartyFields(party)->isPartyLocked);
            labels->x = locked ? "mpfrontend_unlockparty" : "mpfrontend_lockparty";
        }
    }
    else if (!local && IsHost(party))
    {
        labels->x = "mpfrontend_boot";
    }
    if (profile && !g_isSignOutPending && !profile->profileViewingPrivilege && Flag(PlayerFields(player)->hasGamercard()))
        labels->y = "mpfrontend_gamercard";
}

// 0x82579230
void MultiPlayerMenu_PartyList_c_SetRowStatusIcon(MultiPlayerMenu_PartyList_c* list, int32_t index, GameListItem* item)
{
    const PartyListRow& row = list->rows.at(static_cast<size_t>(index));
    if (!item)
        item = list->Item(index);
    ListItem_ClearImage(XuiList_GetItemControl(list->object, index), item, 0);
    const AssetId* const icons[kVoiceNone] = {&list->voiceSpeakingIcon, &list->voiceIcon, &list->muteIcon};
    if (row.voiceIcon >= kVoiceAllowed && row.voiceIcon < kVoiceNone)
        ListItem_SetImageAsset(item, 0, icons[row.voiceIcon]);
}

// 0x8256A208
int32_t MultiPlayerMenu_PartyList_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerMenu_PartyList_c();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}
