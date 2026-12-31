#include "game/mp_menu.h"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>
#include <utility>

#include "core/array.h"
#include "core/asset_id_list.h"
#include "core/asset_names.h"
#include "core/bit_stream.h"
#include "core/io/file_streamer.h"
#include "core/io/io_command.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "core/system_clock.h"
#include "game/app.h"
#include "game/content_albums.h"
#include "game/engine.h"
#include "game/ingame_view.h"
#include "game/live_challenges.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/party_party.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/system_ui.h"
#include "game/ui.h"
#include "libraries/xui.h"
#include "platform/platform.h"

namespace
{
constexpr const char* kMenuSection = "mpmenus"; // off_82D8C070[0]
constexpr int32_t kKeySize = 64;
constexpr int32_t kNoMessageBox = -1;
constexpr int32_t kDlcSound = 6;
constexpr int32_t kSystemUIMarketplace = 6;
constexpr int32_t kConnected = 5;
constexpr int32_t kPushSound = 6;
} // namespace

// 0x8256CBF8. The Xbox prints the name with "%s_%ls" into 64 bytes; the keys are ASCII, narrowed one by one here.
const char16_t* MultiPlayerMenu_c_GetMenuText(MultiPlayerMenu_c* menu, const char16_t* key, uint8_t unk)
{
    std::string name = std::string(kMenuSection) + "_";
    for (const char16_t* c = key; *c; ++c)
        name += static_cast<char>(*c);
    if (name.size() > kKeySize - 1)
        name.resize(kKeySize - 1);
    if (!LocTextReader_Get(&menu->texts, name.c_str(), menu->menuText, 0x100, unk))
    {
        const std::string prefixed = "frontend__" + name;
        LocTextReader_Get(&g_liveChallengeText, prefixed.c_str(), menu->menuText, 0x100, unk);
    }
    return menu->menuText;
}

// 0x8256CCD8. The connected party's map at 0x11C4 is its links; the Xbox reads its size at 0x11E0.
const char* MultiPlayerMenu_c_GetBackButtonKey(const MultiPlayerMenu_c* menu)
{
    const MultiplayerSession* const party = g_partyParty;
    const bool alone = party->state == kConnected && party->links.empty();
    if (menu->menuCount > 1)
        return "mpfrontend_back";
    if (alone)
        return "mpfrontend_exit";
    return "mpfrontend_leaveparty";
}

// 0x8256F100
void MultiPlayerMenu_c_PushMenu(MultiPlayerMenu_c* menu, MultiPlayerMenuList* list, int32_t startFrame, int32_t endFrame, int32_t doneFrame)
{
    MultiPlayerMenuStackEntry& entry = menu->menus[menu->menuCount++];
    entry.list = list;
    entry.startFrame = startFrame;
    entry.endFrame = endFrame;
    entry.doneFrame = doneFrame;
    entry.isPopped = 0;
    Audio_PlayCueFromTable(g_frontendSounds, kPushSound);
}

// 0x8256DB38
void MultiPlayerMenu_c_AskToBuyDlc(MultiPlayerMenu_c* menu, Profile* player, const std::u16string& text)
{
    if (menu->dlcMessageBox != kNoMessageBox)
        return;
    Audio_PlayCueFromTable(g_frontendSounds, kDlcSound);
    void* const world = reinterpret_cast<void*>(menu->ownerWorld);
    if (player->isSignedOut)
        menu->dlcMessageBox = MessageBox_ShowOneButton(player, world, text.c_str(), "ok", MultiPlayerMenu_c_OnBuyDlcDismissed, menu);
    else
        menu->dlcMessageBox = MessageBox_ShowYesNo(player, world, text.c_str(), "mpfrontend_yes", MultiPlayerMenu_c_OnBuyDlcConfirmed,
                                            menu, "mpfrontend_no", MultiPlayerMenu_c_OnBuyDlcDismissed, menu,
                                            MultiPlayerMenu_c_OnBuyDlcDismissed, menu, 0);
}

// 0x8256DD10. Not while a sign-out waits out its grace period, nor for a player being let go.
bool MultiPlayerMenu_c_OnBuyDlcConfirmed(void* menu, Profile* player)
{
    static_cast<MultiPlayerMenu_c*>(menu)->dlcMessageBox = kNoMessageBox;
    if (!g_isSignOutPending && player->isAlive)
    {
        g_marketplaceRequest.profile = player;
        g_marketplaceRequest.entryPoint = 0;
        g_marketplaceRequest.offerIdHigh = -1;
        g_marketplaceRequest.offerIdLow = 0;
        g_marketplaceRequest.contentCategories = -1;
        if (g_systemUIState != kSystemUIMarketplace)
            SystemUI_SetState(kSystemUIMarketplace);
    }
    return true;
}

// 0x8256DD90
bool MultiPlayerMenu_c_OnBuyDlcDismissed(void* menu, Profile*)
{
    static_cast<MultiPlayerMenu_c*>(menu)->dlcMessageBox = kNoMessageBox;
    return true;
}

// 0x8256FDE8. Mode 2 hides the friends list twice, as the Xbox does.
void MultiPlayerMenu_c_SetPartyListMode(MultiPlayerMenu_c* menu, uint32_t mode)
{
    void* const focus = XuiElementGetUserFocus(menu->userIndex);
    menu->partyListMode = mode;
    const char16_t* nav = nullptr;
    if (mode == 0)
    {
        XuiElementSetShow(menu->friendsList, 1);
        XuiElementSetShow(menu->partyList, 0);
        XuiElementSetShow(menu->friendsCaption, 1);
        XuiElementSetShow(menu->partyCaption, 0);
        nav = u"..\\partyAndFriendsGroup\\friendsList";
        if (XuiElement_HasDescendant(menu->partyList, focus))
        {
            XuiElement_FocusForUser(menu->friendsList, menu->userIndex);
            menu->focusedElement = menu->friendsList;
        }
    }
    else if (mode == 1)
    {
        XuiElementSetShow(menu->friendsList, 0);
        XuiElementSetShow(menu->partyList, 1);
        XuiElementSetShow(menu->friendsCaption, 0);
        XuiElementSetShow(menu->partyCaption, 1);
        nav = u"..\\partyAndFriendsGroup\\partyList";
        if (XuiElement_HasDescendant(menu->friendsList, focus))
        {
            XuiElement_FocusForUser(menu->partyList, menu->userIndex);
            menu->focusedElement = menu->partyList;
        }
    }
    else if (mode == 2)
    {
        XuiElementSetShow(menu->friendsList, 0);
        XuiElementSetShow(menu->friendsList, 0);
        XuiElementSetShow(menu->partyList, 0);
        XuiElementSetShow(menu->friendsCaption, 0);
        XuiElementSetShow(menu->partyCaption, 0);
        return;
    }
    else
    {
        return;
    }
    uint32_t id = 0;
    XUIElementPropVal value;
    XUIElementPropVal_Init(&value);
    XUIElementPropVal_SetString(&value, nav);
    XuiObjectGetPropertyId(menu->mainMenuList, u"NavRight", &id);
    XuiObjectSetProperty(menu->mainMenuList, id, 0, &value);
    XUIElementPropVal_Clear(&value);
}

RecursiveLock g_seriesSlotsLock;                                         // 0x82E103D0
MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c* g_seriesLoadSaveList; // 0x82E1A858
std::atomic<int32_t> g_seriesLoadsLeft;                                  // 0x82E1A850
platform::Event* g_seriesLoadsDoneEvent;                                 // 0x82E1A854
void* g_frontendLoadVehicleDisplayBaseClass;
void* g_frontendLoadVehicleDisplayClass;

namespace
{
constexpr int32_t kSeriesListBusy = 3; // SeriesLoadSavePanel::state at which FrontEnd_RebuildMenus leaves it alone
constexpr uint32_t kSeriesAssetTypes[] = {85, 86};
constexpr uint32_t kSeriesSaveSize = 1024;
constexpr uint32_t kSlotTextLength = 256;
constexpr uint32_t kSlotNameLength = 32;
constexpr uint32_t kHeaderMarker = 31; // a first 5 bits of 31 means the 8-bit header follows
constexpr uint32_t kOldChallengeBits = 5;
constexpr uint32_t kByCategory = 0; // a chosen challenge's bits: bit 0 picks category 2 or 3, the rest the index
constexpr uint32_t kById = 1;
constexpr uint32_t kNoDatabase = 255;

uint32_t LockTag()
{
    return platform::CurrentThreadId() + 1;
}

bool HasAsset(const AssetIdList* list, AssetId id)
{
    const Array* const array = list->array;
    const auto* const ids = reinterpret_cast<const AssetId*>(array->begin);
    for (uint32_t i = 0; i < Array_Count(array); ++i)
    {
        if (ids[i] == id)
            return true;
    }
    return false;
}

// What MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_ReloadSlots hands each slot load, 8 bytes on the Xbox.
struct SeriesSlotRequest
{
    uint32_t slot;    // 0x00, the slot
    Profile* profile; // 0x04, its player
};
} // namespace

// 0x82559F08
void FrontEnd_Get()
{
    for (uint32_t slot = 0; slot < static_cast<uint32_t>(g_session.playerCount); ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (UIScene* const scene = IngameView_GetLoadVehicleScene(g_app->layoutStack, player))
            static_cast<IngameLoadVehicleDisplay*>(scene)->needsRefill = 1;
    }
    if (g_loadVehicleScene == kNoScene)
        return;
    void* const object = App_FindScene(g_app, g_loadVehicleScene);
    if (!object)
        return;
    if (!g_frontendLoadVehicleDisplayClass)
    {
        g_frontendLoadVehicleDisplayClass = XuiFindClass(u"FrontendLoadVehicleDisplay_c");
        g_frontendLoadVehicleDisplayBaseClass = XuiFindClass(u"XuiScene");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    if (instance)
        static_cast<IngameLoadVehicleDisplay*>(instance)->needsRefill = 1;
}

// 0x82570B90
void MultiPlayerMenu_c_UpdateMyPartyCaption(MultiPlayerMenu_c* menu, bool force)
{
    MultiplayerSession* const party = UIManager_Get()->party;
    const uint8_t locked =
        party->state == kConnected ? static_cast<uint8_t>(PartyFields(party)->isPartyLocked.GetLocalValue()) : uint8_t{0};
    if (force || locked != menu->partyWasLocked)
    {
        const char16_t* const key = locked ? u"MyPartyCaptionLocked" : u"MyPartyCaption";
        XuiTextElement_SetText(menu->partyCaption, MultiPlayerMenu_c_GetMenuText(menu, key, 1));
    }
    menu->partyWasLocked = locked;
}

// 0x8256DC20
void FrontEnd_RebuildMenus()
{
    if (g_isOnline)
    {
        if (MultiPlayerMenu_c* const menu = UIManager_Get()->menu)
            menu->needsRebuild = 1;
    }
    if (!g_isOnline || !UIManager_Get()->isMenuOpen)
        return;
    MultiPlayerMenu_c* const menu = UIManager_Get()->menu;
    if (!menu)
        return;
    SeriesLoadSavePanel* const series = menu->loadSave;
    if (!series || series->state == kSeriesListBusy)
        return;
    Profile* const first = g_session.players[0];
    const bool ready = g_session.hasFirstPlayer && first;
    series->isFilled = 0;
    if (!ready)
        return;
    if (Profile_IsContentDeviceReady(first))
        MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_ReloadSlots(series->slotList);
    else
        series->isWanted = 0;
}

// 0x8257C768. A slot takes its versioned asset over the old one; a slot with neither is cleared.
void MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_ReloadSlots(MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c* list)
{
    RecursiveLock_Enter(&g_seriesSlotsLock, 0, LockTag());
    const uint8_t owner = list->menu->userIndex;
    Profile* const profile = owner == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(owner);
    if (profile && Profile_GetContentDatabase(profile) != kNoDatabase)
    {
        for (uint32_t type : kSeriesAssetTypes)
            Storage_FindAssetsByType(list->storedAssets, type, profile);
    }
    for (uint32_t i = 0; i < list->slots.size(); ++i)
    {
        SeriesSlot& slot = list->slots[i];
        slot.storedAsset = 0;
        if (HasAsset(list->storedAssets, slot.versionedAsset))
            slot.storedAsset = slot.versionedAsset;
        else if (HasAsset(list->storedAssets, slot.unversionedAsset))
            slot.storedAsset = slot.unversionedAsset;
        if (slot.storedAsset)
        {
            auto* const request = static_cast<SeriesSlotRequest*>(Mem_Alloc(sizeof(SeriesSlotRequest)));
            request->slot = i;
            request->profile = profile;
            list->slotData[i].wasRead = 0;
            if (Storage_LoadAssetAsync(&slot.storedAsset, &list->slotData[i].buffer,
                                       MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_OnSlotLoaded, request, profile,
                                       false))
            {
                ++g_seriesLoadsLeft;
                continue;
            }
            Mem_Free(request);
        }
        slot.isSettled = 0;
        slot.wasRead = 0;
        slot.challenges.clear();
    }
    RecursiveLock_Leave(&g_seriesSlotsLock);
}

// 0x8257CC70. Reads the slot from its loaded data, or marks it corrupt; the last load sets g_seriesLoadsDoneEvent.
void MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_OnSlotLoaded(IoResult* result, void* userData)
{
    auto* const request = static_cast<SeriesSlotRequest*>(userData);
    const int32_t left = --g_seriesLoadsLeft;
    RecursiveLock_Enter(&g_seriesSlotsLock, 0, LockTag());
    if (MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c* const list = g_seriesLoadSaveList)
    {
        SeriesSlot& slot = list->slots.at(request->slot);
        SeriesSlotData& data = list->slotData[request->slot];
        if (result->status)
        {
            data.wasRead = 0;
            slot.challenges.clear();
            char16_t text[kSlotTextLength] = {};
            LocTextReader_Get(&g_multiplayerText, "mpmenus_SeriesSaveFileCorrupt", text, kSlotTextLength, 1);
            slot.name = text;
            slot.wasRead = 0;
            slot.isSettled = 1;
        }
        else
        {
            auto* const bytes = static_cast<uint8_t*>(data.buffer);
            BitStream stream = {0, 0, bytes, kSeriesSaveSize, bytes, kSeriesSaveSize};
            MultiPlayerMenu_DeserializeSeriesSlot(request->profile, &stream, &slot);
            data.wasRead = 1;
        }
    }
    RecursiveLock_Leave(&g_seriesSlotsLock);
    if (request)
        Mem_Free(request);
    if (!left)
        platform::SetEvent(g_seriesLoadsDoneEvent);
}

// 0x8257CDF8. An old save has no header: 5 bits of count, then 5-bit challenges by category and index. A random
// challenge is picked again here.
void MultiPlayerMenu_DeserializeSeriesSlot(Profile* profile, BitStream* stream, SeriesSlot* slot)
{
    const uint32_t start = 8 * stream->byteOffset + stream->bitOffset;
    uint32_t kind = kByCategory;
    uint32_t count = 0;
    int32_t width = kOldChallengeBits;
    if (BitStream_ReadBitsOrZero(stream, 5) == kHeaderMarker)
    {
        kind = BitStream_ReadBitsOrZero(stream, 8);
        count = BitStream_ReadBitsOrZero(stream, 8);
        width = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 8));
    }
    else
    {
        stream->bitOffset = start & 7;
        stream->byteOffset = start >> 3;
        count = BitStream_ReadBitsOrZero(stream, kOldChallengeBits);
    }
    slot->format = kind;
    slot->challenges.clear();

    for (uint32_t i = count; i; --i)
    {
        const bool random = BitStream_ReadBool(stream);
        uint32_t id = 0;
        if (random)
        {
            const uint32_t category = BitStream_ReadBool(stream) + 2;
            id = LiveChallenges_PickRandom(category, false, g_loadedDlcCount > 0)->id;
        }
        else
        {
            const uint32_t value = BitStream_ReadBitsOrZero(stream, width);
            if (kind == kByCategory)
                id = LiveChallenges_GetByIndex(static_cast<int32_t>((value & 1) | 2), value >> 1, false)->id;
            else if (kind == kById)
                id = value;
        }
        LiveChallenge* const challenge = LiveChallenges_GetById(id);
        ChallengeMenuEntry entry = {};
        entry.challengeId = id;
        entry.category = static_cast<uint32_t>(challenge->category);
        entry.isRandom = random;
        entry.challenge = challenge;
        if (!random)
            slot->hasDlcChallenge = slot->hasDlcChallenge || challenge->isDlc;
        slot->challenges.push_back(entry);
    }

    char16_t name[kSlotNameLength + 1] = {};
    Storage_GetAssetTitle(&slot->storedAsset, name, kSlotNameLength, profile);
    slot->name = name;
    slot->isSettled = 1;
    slot->wasRead = 1;
}

// 0x8257B1D8. Each list is walked once, so no two random entries draw the same challenge; the Xbox traps when one
// runs out.
void MultiPlayerMenu_PrivateCustomSeriesMenu_c_RepickRandomGames(MultiPlayerMenu_PrivateCustomSeriesMenu_c* menu)
{
    constexpr int32_t kRaceCategory = 3;
    std::vector<uint32_t> races;
    std::vector<uint32_t> sports;
    MultiPlayerMenu_PrivateCustomSeriesMenu_c_ShuffleFreeChallenges(menu, kRaceCategory, true, &races);
    MultiPlayerMenu_PrivateCustomSeriesMenu_c_ShuffleFreeChallenges(menu, 2, true, &sports);
    const uint32_t* nextRace = races.data();
    const uint32_t* nextSport = sports.data();
    for (ChallengeMenuEntry& entry : menu->challenges)
    {
        if (!entry.isRandom)
            continue;
        const bool isRace = static_cast<int32_t>(entry.category) == kRaceCategory;
        const std::vector<uint32_t>& ids = isRace ? races : sports;
        const uint32_t*& next = isRace ? nextRace : nextSport;
        const uint32_t* const found = LiveChallenges_FindFirstPlayable(next, ids.data() + ids.size());
        if (found == ids.data() + ids.size())
            std::abort();
        LiveChallenge* const challenge = LiveChallenges_GetById(*found);
        entry.challengeId = *found;
        entry.category = static_cast<uint32_t>(challenge->category);
        entry.isRandom = 1;
        entry.challenge = challenge;
        next = found + 1;
    }
}

// 0x8257B578. The Xbox keeps the end id, the challenge count, in dword_82E1A84C when the series menu is made.
void MultiPlayerMenu_PrivateCustomSeriesMenu_c_ShuffleFreeChallenges(const MultiPlayerMenu_PrivateCustomSeriesMenu_c* menu, int32_t category, bool keepRandom,
                                 std::vector<uint32_t>* ids)
{
    const auto end = static_cast<uint32_t>(g_liveChallengesById.size());
    ids->resize(end);
    for (uint32_t id = 0; id < end; ++id)
        (*ids)[id] = LiveChallenges_GetById(id)->category == category ? id : end;
    uint32_t index = 0;
    for (const ChallengeMenuEntry& entry : menu->challenges)
    {
        if (!entry.isRandom || !keepRandom || static_cast<int32_t>(index) == menu->editedEntry)
            ids->at(entry.challengeId) = end;
        ++index;
    }

    std::srand(static_cast<unsigned>(SystemClock_GetInstance()->GetMicroseconds()));
    constexpr double kRandScale = 1.0 / 32767.0; // dbl_82109880
    for (size_t i = 1; i < ids->size(); ++i)
    {
        const auto count = static_cast<int32_t>(i + 1);
        const int32_t pick = static_cast<int32_t>((std::rand() & 0x7FFF) * kRandScale * count) % count;
        if (static_cast<size_t>(pick) != i)
            std::swap((*ids)[i], (*ids)[pick]);
    }
}

// 0x8257C1E8
const uint32_t* LiveChallenges_FindFirstPlayable(const uint32_t* first, const uint32_t* last)
{
    const auto end = static_cast<uint32_t>(g_liveChallengesById.size());
    for (; first != last; ++first)
    {
        if (*first != end && (g_loadedDlcCount > 0 || !LiveChallenges_GetById(*first)->isDlc))
            break;
    }
    return first;
}

void* g_seriesLoadSaveListClass;     // 0x82E103EC, the MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c class
void* g_seriesLoadSaveListBaseClass; // 0x82E103E8, the XuiList class, with it
void* g_seriesPreviewListClass;      // 0x82E103E4, the MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c class
void* g_seriesPreviewListBaseClass;  // 0x82E103E0, the XuiList class, with it

namespace
{
using LoadSaveList = MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c;
using PreviewList = MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c;

constexpr int32_t kNoMessage = 65; // the load/save list's resultMessage with nothing to show
constexpr int32_t kMessageSaved = 35;
constexpr int32_t kMessageSaveFailed = 36;
constexpr int32_t kKeyboardTextSize = 128;
constexpr int32_t kNoSpaceTextSize = 2048;
constexpr int32_t kHeaderBits = 5;
constexpr int32_t kFieldBits = 8;
constexpr int32_t kOtherPanelIdle = 3; // BusyScreen::state at which the panel takes presses
constexpr uint32_t kRaceCategory = 3;
constexpr uint32_t kKeyB = 0x5801; // VK_PAD_B
constexpr uint32_t kKeyX = 0x5802; // VK_PAD_X
constexpr uint32_t kKeyY = 0x5803; // VK_PAD_Y
constexpr int32_t kPreviewFocus = 0;
constexpr int32_t kSlotFocus = 1;
constexpr int32_t kPanelComingIn = 0;
constexpr int32_t kPanelShown = 1;
constexpr int32_t kPanelGoingOut = 2;
constexpr int32_t kPanelHidden = 3;
// off_82D8B960: the load/save panel's named frames, found into frames.
constexpr const char16_t* kPanelFrames[7] = {u"DoNothing",
                                             u"SeriesLoadSaveTransInStart",
                                             u"SeriesLoadSaveTransInEnd",
                                             u"SeriesLoadSaveTransInDone",
                                             u"SeriesLoadSaveTransOutStart",
                                             u"SeriesLoadSaveTransOutEnd",
                                             u"SeriesLoadSaveTransOutDone"};
constexpr int32_t kPanelInStart = 1;
constexpr int32_t kPanelInEnd = 2;
constexpr int32_t kPanelInDone = 3;
constexpr int32_t kPanelOutStart = 4;
constexpr int32_t kPanelOutEnd = 5;
constexpr int32_t kPanelOutDone = 6;

Profile* MenuPlayer(uint8_t slot)
{
    return slot == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(slot);
}

bool IsHost()
{
    const MultiplayerSession* const party = g_partyParty;
    return party->localMachine && party->localMachine->isHost;
}

void DeleteItems(XuiClassList* list)
{
    const auto count = static_cast<int32_t>(Array_Count(list->listItems));
    if (count > 0)
        XuiList_DeleteItems(list->object, 0, count);
}

// The series written into the buffer; its size in bytes.
uint32_t WriteSeries(const LoadSaveList* list, uint8_t (&buffer)[kSeriesSaveSize])
{
    std::fill(std::begin(buffer), std::end(buffer), uint8_t{0});
    BitStream stream = {0, 0, buffer, kSeriesSaveSize, buffer, kSeriesSaveSize};
    MultiPlayerMenu_SerializeSeries(list, &stream);
    return stream.byteOffset + (stream.bitOffset != 0 ? 1 : 0);
}

void CloseBox(LoadSaveList* list)
{
    if (list->messageBox == -1)
        return;
    const auto box = static_cast<uint32_t>(list->messageBox);
    App_CloseScene(g_app, &box, 1);
    list->messageBox = -1;
}

void PlayPanel(const SeriesLoadSavePanel* panel, int32_t start, int32_t end)
{
    if (panel->hasFrames)
        XuiElementPlayTimeline(panel->element, panel->frames[start], panel->frames[start], panel->frames[end], 0, 0);
}
} // namespace

// 0x8257C2B0
MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c::MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c()
{
    RecursiveLock_Enter(&g_seriesSlotsLock, 0, LockTag());
    g_seriesLoadsDoneEvent = platform::CreateAutoResetEvent();
    slots.resize(kSeriesSlots);
    for (int i = 0; i < kSeriesSlots; ++i)
    {
        SeriesSlot& slot = slots.at(static_cast<size_t>(i));
        slot.format = 2;
        slot.hasDlcChallenge = 0;
        slot.wasRead = 0;
        slot.isSettled = 0;
        const std::string name = "aid_multiplayerseries_" + std::to_string(i);
        slot.versionedName = "aid_versionedmultiplayerseries_" + std::to_string(i);
        slot.unversionedAsset = AssetId_FromName(name.c_str(), 0);
        slot.versionedAsset = AssetId_FromName(slot.versionedName.c_str(), 0);
    }
    storedAssets = AssetIdList_Create(32);
    g_seriesLoadSaveList = this;
    RecursiveLock_Leave(&g_seriesSlotsLock);
}

// 0x8257C578 is the deleting form: it waits for the slot loads and lets go of their data first.
MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c::~MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c()
{
    MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_ReleaseSlotAssets(this, true);
    RecursiveLock_Enter(&g_seriesSlotsLock, 0, LockTag());
    Mem_Free(storedAssets->array);
    Mem_Free(storedAssets);
    storedAssets = nullptr;
    platform::DestroyEvent(g_seriesLoadsDoneEvent);
    g_seriesLoadsDoneEvent = nullptr;
    g_seriesLoadSaveList = nullptr;
    RecursiveLock_Leave(&g_seriesSlotsLock);
}

// 0x8257C760
void MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c::OnUpdate()
{
    MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_ReleaseSlotAssets(this, false);
}

// 0x8257C670. Loading takes only the slots read whole; saving takes any.
int32_t MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c::FillItem(int32_t index, GameListItem* item)
{
    const SeriesSlot& slot = slots.at(static_cast<size_t>(index));
    void* const control = XuiList_GetItemControl(object, index);
    ListItem_ShowDlcIcon(&control, false);
    if (slot.isSettled)
    {
        ListItem_SetText(item, 0, slot.name.c_str());
        ListItem_SetEnabled(item, slot.wasRead || !loadsSeries);
    }
    else
    {
        ListItem_SetText(item, 0, MultiPlayerMenu_c_GetMenuText(menu, u"Empty", 1));
        if (loadsSeries)
            ListItem_SetEnabled(item, 0);
    }
    return 1;
}

// 0x82CC58A8, shared
int32_t MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c::GetItemCount()
{
    return itemCount;
}

// 0x8256A998
int32_t MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x8257CBB8
void MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_ReleaseSlotAssets(LoadSaveList* list, bool wait)
{
    if (wait)
    {
        while (g_seriesLoadsLeft > 0)
            platform::WaitEvent(g_seriesLoadsDoneEvent);
        platform::ResetEvent(g_seriesLoadsDoneEvent);
    }
    RecursiveLock_Enter(&g_seriesSlotsLock, 0, LockTag());
    for (SeriesSlotData& data : list->slotData)
    {
        if (!data.wasRead)
            continue;
        Asset_Release(data.buffer);
        data.buffer = nullptr;
        data.wasRead = 0;
    }
    RecursiveLock_Leave(&g_seriesSlotsLock);
}

// 0x8257D0E8. A slot holding DLC games loads only while g_loadedDlcCount is above 0; else the player is asked to buy.
void MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_ChooseSlot(LoadSaveList* list)
{
    const int32_t current = XuiList_GetCurrentItem(list->object);
    if (current < 0)
        return;
    MultiPlayerMenu_c* const menu = list->menu;
    Profile* const player = MenuPlayer(menu->userIndex);
    if (!player)
        return;
    list->chosenSlot = current;
    void* const world = reinterpret_cast<void*>(menu->ownerWorld);
    const SeriesSlot& slot = list->slots.at(static_cast<size_t>(current));
    if (list->loadsSeries)
    {
        if (slot.hasDlcChallenge && g_loadedDlcCount <= 0)
        {
            if (MultiPlayerMenu_c* const scene = UIManager_Get()->menu)
            {
                const std::u16string purchase = MultiPlayerMenu_c_GetMenuText(menu, u"PurchaseDLCQuery", 1);
                const std::u16string invalid = MultiPlayerMenu_c_GetMenuText(menu, u"InvalidDLCSelection", 1);
                MultiPlayerMenu_c_AskToBuyDlc(scene, player, invalid + purchase);
            }
            return;
        }
        list->hasChosenSlot = 1;
        if (menu->customSeriesMenu->challenges.empty())
        {
            MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_LoadSelectedSeries(list, player);
            return;
        }
        list->messageBox = MessageBox_ShowYesNo(
            player, world, MultiPlayerMenu_c_GetMenuText(menu, u"SeriesLoadConfirm", 1), "mpfrontend_SeriesSaveLoadYes",
            MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_LoadSelectedSeries, list, "mpfrontend_SeriesSaveLoadNo",
            MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_OnLoadConfirmNo, list,
            MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_OnLoadConfirmNo, list, 0);
        return;
    }

    uint8_t buffer[kSeriesSaveSize];
    if (!Storage_HasFreeSpace(player, WriteSeries(list, buffer), 0))
    {
        char16_t text[kNoSpaceTextSize] = {};
        GameText_GetFrontEnd("storage_nospace", text, kNoSpaceTextSize, 1);
        list->messageBox = MessageBox_ShowOneButton(player, world, text, "confirm", nullptr, nullptr);
        return;
    }
    list->isSaving = 1;
    std::atomic_thread_fence(std::memory_order_release);
    if (!slot.isSettled)
    {
        MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_ShowSaveNameKeyboard(list, player);
        return;
    }
    list->messageBox = MessageBox_ShowYesNo(
        player, world, MultiPlayerMenu_c_GetMenuText(menu, u"SeriesSaveConfirm", 1), "mpfrontend_SeriesSaveLoadYes",
        MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_ShowSaveNameKeyboard, list, "mpfrontend_SeriesSaveLoadNo",
        MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_OnSaveConfirmNo, list,
        MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_OnSaveConfirmNo, list, 0);
}

// 0x8257D428. The name offered is the default text and the slot's index.
bool MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_ShowSaveNameKeyboard(void*, Profile* player)
{
    LoadSaveList* const list = g_seriesLoadSaveList;
    if (!player || !list)
        return true;
    const std::string index = std::to_string(XuiList_GetCurrentItem(list->object));
    std::u16string name = MultiPlayerMenu_c_GetMenuText(list->menu, u"NewSeriesSaveDefault", 1);
    name += u' ';
    name.append(index.begin(), index.end());
    char16_t title[kKeyboardTextSize] = {};
    char16_t description[kKeyboardTextSize] = {};
    LocTextReader_Get(&g_multiplayerText, "mpmenus_SeriesSaveTitle", title, kKeyboardTextSize, 0);
    LocTextReader_Get(&g_multiplayerText, "mpmenus_SeriesSaveDescription", description, kKeyboardTextSize, 0);
    SystemUI_ShowKeyboard(player, name.c_str(), title, description, list->typedName, static_cast<int32_t>(kSlotNameLength),
                          MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_OnSaveNameEntered, list);
    return true;
}

// 0x8257D578
bool MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_OnSaveConfirmNo(void*, Profile*)
{
    if (g_seriesLoadSaveList)
        g_seriesLoadSaveList->isSaving = 0;
    return true;
}

// 0x8257D598. The slot takes the name and the series is written to its versioned asset.
void MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_OnSaveNameEntered(bool success, void*)
{
    LoadSaveList* const list = g_seriesLoadSaveList;
    if (!list)
        return;
    if (success)
    {
        SeriesSlot& slot = list->slots.at(static_cast<size_t>(list->chosenSlot));
        slot.name.assign(list->typedName, std::find(std::begin(list->typedName), std::end(list->typedName), u'\0'));
        AssetNames_Register(slot.versionedName.c_str());
        if (Storage_SaveAssetAsync(&slot.versionedAsset, slot.name.c_str(), reinterpret_cast<uintptr_t>(list),
                                   MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_GetSaveData,
                                   MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_OnSaveComplete, list,
                                   g_session.players[0], false))
            return;
        UI_ShowMessageId(UIManager_Get(), kMessageSaveFailed);
    }
    list->isSaving = 0;
}

// 0x8257D680
void MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_OnSaveComplete(IoResult* result, void*)
{
    RecursiveLock_Enter(&g_seriesSlotsLock, 0, LockTag());
    if (LoadSaveList* const list = g_seriesLoadSaveList)
    {
        list->resultMessage = result->status != 0 ? kMessageSaveFailed : kMessageSaved;
        list->isSaving = 0;
        std::atomic_thread_fence(std::memory_order_release);
        list->hasFinished = 1;
    }
    RecursiveLock_Leave(&g_seriesSlotsLock);
}

// 0x8257D718
bool MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_GetSaveData(uintptr_t, void** data, uint32_t* size)
{
    RecursiveLock_Enter(&g_seriesSlotsLock, 0, LockTag());
    if (const LoadSaveList* const list = g_seriesLoadSaveList)
    {
        uint8_t buffer[kSeriesSaveSize];
        const uint32_t bytes = WriteSeries(list, buffer);
        *data = Mem_Alloc(bytes);
        *size = bytes;
        std::memcpy(*data, buffer, bytes);
    }
    RecursiveLock_Leave(&g_seriesSlotsLock);
    return true;
}

// 0x8257D7F0. The id width is what the challenges loaded need.
void MultiPlayerMenu_SerializeSeries(const LoadSaveList* list, BitStream* stream)
{
    const std::vector<ChallengeMenuEntry>& games = list->menu->customSeriesMenu->challenges;
    const auto width = static_cast<int32_t>(std::bit_width(g_liveChallengeCount - 1u));
    BitStream_WriteBits(stream, kHeaderMarker, kHeaderBits);
    BitStream_WriteBits(stream, kById, kFieldBits);
    BitStream_WriteBits(stream, static_cast<uint32_t>(games.size()), kFieldBits);
    BitStream_WriteBits(stream, static_cast<uint32_t>(width), kFieldBits);
    for (const ChallengeMenuEntry& game : games)
    {
        BitStream_WriteBits(stream, game.isRandom ? 1 : 0, 1);
        if (game.isRandom)
            BitStream_WriteBits(stream, game.category == kRaceCategory ? 1 : 0, 1);
        else
            BitStream_WriteBits(stream, game.challengeId, width);
    }
}

// 0x8257D900. The slot's games replace the series', its random ones drawn again.
bool MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_LoadSelectedSeries(void*, Profile*)
{
    if (LoadSaveList* const list = g_seriesLoadSaveList)
    {
        MultiPlayerMenu_c* const menu = list->menu;
        menu->customSeriesMenu->challenges = list->slots.at(static_cast<size_t>(list->chosenSlot)).challenges;
        MultiPlayerMenu_PrivateCustomSeriesMenu_c_RepickRandomGames(menu->customSeriesMenu);
        menu->customSeriesMenu->Refill();
        menu->customSeriesOptionsMenu->UpdateSaveAndClearItems();
        list->hasFinished = 1;
    }
    return true;
}

// 0x8257D9B0
bool MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_OnLoadConfirmNo(void*, Profile*)
{
    if (g_seriesLoadSaveList)
        g_seriesLoadSaveList->hasChosenSlot = 0;
    return true;
}

// Inlined into its CreateInstance.
MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c::MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c()
{
    NamedAssets_Find("live_randomrace", &randomRaceImage);
    NamedAssets_Find("live_randomsport", &randomSportImage);
}

// 0x8257D9D0 is the deleting form: the base's destructor and Mem_Free.
MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c::~MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c() =
    default;

// 0x8257DA28. Made again whenever the current slot or its game count changes.
void MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c::OnUpdate()
{
    const int32_t current = XuiList_GetCurrentItem(slotList->object);
    if (current < 0)
        return;
    const auto count = static_cast<int32_t>(slotList->slots.at(static_cast<size_t>(current)).challenges.size());
    if (current == shownSlot && count == itemCount)
        return;
    DeleteItems(this);
    itemCount = count;
    if (count)
        XuiClassList_InsertItemsAtTop(this, count);
    shownSlot = current;
}

// 0x8257DAE8. Column 2 holds the game's number; only the host's items are enabled.
int32_t MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c::FillItem(int32_t index, GameListItem* item)
{
    const SeriesSlot& slot = slotList->slots.at(static_cast<size_t>(XuiList_GetCurrentItem(slotList->object)));
    const ChallengeMenuEntry& game = slot.challenges.at(static_cast<size_t>(index));
    const auto* const challenge = static_cast<const LiveChallenge*>(game.challenge);
    void* const control = XuiList_GetItemControl(object, index);
    if (game.isRandom)
    {
        const bool race = challenge->category == static_cast<int32_t>(kRaceCategory);
        ListItem_SetText(item, 0, MultiPlayerMenu_c_GetMenuText(menu, race ? u"RandomRaceGame" : u"RandomTaskGame", 1));
        ListItem_SetImageAsset(item, 1, race ? &randomRaceImage : &randomSportImage);
    }
    else
    {
        ListItem_SetText(item, 0, challenge->gameName.c_str());
        ListItem_SetImageAsset(item, 1, &challenge->image);
    }
    ListItem_ShowDlcIcon(&control, !game.isRandom && challenge->isDlc);
    const std::string number = std::to_string(index + 1);
    const std::u16string text(number.begin(), number.end());
    ListItem_SetText(item, 2, text.c_str());
    if (!IsHost())
        ListItem_SetEnabled(item, 0);
    return 1;
}

// 0x82CC58A8, shared
int32_t MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c::GetItemCount()
{
    return itemCount;
}

// 0x8257DCA0
void MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c::FillButtonBarLabels(ButtonBarLabels* labels, int32_t)
{
    const int32_t current = XuiList_GetCurrentItem(object);
    const int32_t slot = XuiList_GetCurrentItem(slotList->object);
    if (current >= 0 && slot >= 0 &&
        static_cast<size_t>(current) < slotList->slots.at(static_cast<size_t>(slot)).challenges.size())
    {
        labels->a = "";
        labels->y = "mpfrontend_gameinfo";
    }
    labels->b = MultiPlayerMenu_c_GetBackButtonKey(menu);
}

// 0x8256AA18
int32_t MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x8257DD70. The two lists are made by XUI with the panel; it links them to the menu and to each other.
SeriesLoadSavePanel::SeriesLoadSavePanel(void* const* element, MultiPlayerMenu_c* menu) : menu(menu), element(*element)
{
    XuiElementGetChildById(this->element, u"seriesLoadSaveList", &slotListElement);
    XuiElementGetChildById(this->element, u"seriesLoadSaveTitle", &title);
    XuiElementGetChildById(this->element, u"seriesLoadSavePreviewList", &previewListElement);
    XuiTextElement_SetText(title, MultiPlayerMenu_c_GetMenuText(this->menu, u"SeriesSaveUITitle", 1));
    if (!g_seriesLoadSaveListClass)
    {
        g_seriesLoadSaveListClass = XuiFindClass(u"MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c");
        g_seriesLoadSaveListBaseClass = XuiFindClass(u"XuiList");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(slotListElement, &instance);
    slotList = static_cast<LoadSaveList*>(instance);
    if (!g_seriesPreviewListClass)
    {
        g_seriesPreviewListClass = XuiFindClass(u"MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c");
        g_seriesPreviewListBaseClass = XuiFindClass(u"XuiList");
    }
    XuiCpp_InstanceFromHandle(previewListElement, &instance);
    previewList = static_cast<PreviewList*>(instance);
    slotList->menu = this->menu;
    previewList->menu = this->menu;
    previewList->slotList = slotList;
}

// 0x8257DF08 is the deleting form: Mem_Free alone.
SeriesLoadSavePanel::~SeriesLoadSavePanel() = default;

// 0x8257E130. Nothing gets through while the menu's busyScreen is busy.
int32_t SeriesLoadSavePanel::HandleKey(void* source, uint32_t key, uint8_t user)
{
    if (MultiPlayerMenu_c* const scene = UIManager_Get()->menu)
    {
        const BusyScreen* const other = scene->busyScreen;
        if (other && (other->isWanted || other->state != kOtherPanelIdle))
            return 1;
    }
    if (state == kPanelHidden)
        return 0;
    if (source == slotListElement)
    {
        MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_ChooseSlot(slotList);
        return 1;
    }
    switch (key)
    {
    case kKeyB:
        isWanted = 0;
        isFilled = 0;
        return 1;
    case kKeyY:
    {
        const PreviewList* const preview = previewList;
        const int32_t current = XuiList_GetCurrentItem(preview->object);
        const int32_t slot = XuiList_GetCurrentItem(preview->slotList->object);
        if (current >= 0 && slot >= 0)
        {
            const auto& games = preview->slotList->slots.at(static_cast<size_t>(slot)).challenges;
            if (static_cast<size_t>(current) < games.size() && preview->menu->entryInfo)
                GameEntryInfoPanel_Show(preview->menu->entryInfo, &games[static_cast<size_t>(current)]);
        }
        return 1;
    }
    case kKeyX:
        // The Xbox hands Profile_ChooseSaveDevice its shared no-op as the callback.
        if (Profile* const player = MenuPlayer(user))
        {
            Profile_ChooseSaveDevice(player, 1, [](uintptr_t, Profile*) {}, 0, 0);
            return 1;
        }
        break;
    default:
        break;
    }
    return 0;
}

// 0x8257E2D0
const char* SeriesLoadSavePanel::GetTipKey()
{
    return loadsSeries ? "TipCustomSeriesLoad" : "TipCustomSeriesSave";
}

// 0x8257E2F8. X always chooses the storage device; the focused list gives the rest.
void SeriesLoadSavePanel::FillButtonBarLabels(ButtonBarLabels* labels, int32_t mode)
{
    ButtonBarLabels_Clear(labels);
    if (focusedList == kPreviewFocus)
    {
        previewList->FillButtonBarLabels(labels, mode);
    }
    else if (focusedList == kSlotFocus)
    {
        const LoadSaveList* const list = slotList;
        const int32_t current = XuiList_GetCurrentItem(list->object);
        if (current >= 0)
        {
            bool select = false;
            if (static_cast<size_t>(current) < list->slots.size())
            {
                const SeriesSlot& slot = list->slots[static_cast<size_t>(current)];
                select = !list->loadsSeries || (slot.isSettled && slot.wasRead);
            }
            if (select)
                labels->a = "mpfrontend_select";
        }
        labels->b = MultiPlayerMenu_c_GetBackButtonKey(menu);
    }
    labels->x = "ChooseStorageDevice";
}

// 0x8257DF50. The slot list is filled once for each showing, after every load and save is done.
void SeriesLoadSavePanel_Update(SeriesLoadSavePanel* panel)
{
    if (!g_session.hasFirstPlayer)
        return;
    LoadSaveList* const list = panel->slotList;
    if (panel->state != kPanelHidden && panel->isWanted)
    {
        if (!panel->isFilled && !list->hasChosenSlot && !list->isSaving && g_seriesLoadsLeft == 0)
        {
            DeleteItems(list);
            list->hasFinished = 0;
            list->loadsSeries = panel->loadsSeries;
            list->itemCount = kSeriesSlots;
            XuiClassList_InsertItemsAtTop(list, kSeriesSlots);
            panel->isFilled = 1;
        }
        if (list->hasFinished)
        {
            if (list->resultMessage != kNoMessage)
            {
                UI_ShowMessageId(UIManager_Get(), list->resultMessage);
                list->resultMessage = kNoMessage;
            }
            panel->isWanted = 0;
            panel->isFilled = 0;
        }
    }
    if (!panel->hasFrames)
    {
        panel->hasFrames = 1;
        for (size_t i = 0; i < std::size(kPanelFrames); ++i)
        {
            const int32_t result = XuiElementFindNamedFrame(panel->element, kPanelFrames[i], &panel->frames[i]);
            if (result < 0 || (result == 0 && panel->frames[i] == -1))
            {
                panel->hasFrames = 0;
                break;
            }
        }
    }
    if (panel->hasFrames)
    {
        XuiTimeline* timeline = nullptr;
        if (XuiElementGetTimeline(panel->element, &timeline) >= 0 && timeline->reachedFrame >= 0)
            SeriesLoadSavePanel_HandleTimelineEvent(panel, timeline->namedFrames[timeline->reachedFrame].name);
    }
}

// 0x8257E430
void SeriesLoadSavePanel_UpdateFocus(SeriesLoadSavePanel* panel)
{
    const auto focused = [](void* list) {
        const int32_t current = XuiList_GetCurrentItem(list);
        return current >= 0 && XuiElementHasFocus(XuiList_GetItemControl(list, current));
    };
    void* const slots = panel->slotList->object;
    if (focused(slots))
    {
        panel->focusedList = kSlotFocus;
    }
    else if (focused(panel->previewList->object))
    {
        panel->focusedList = kPreviewFocus;
    }
    else
    {
        const uint8_t user = panel->menu->userIndex;
        XuiElement_FocusForUser(slots, user);
        XuiList_SetCurrentItemInView(slots, 0);
        XuiElement_FocusForUser(XuiList_GetItemControl(slots, 0), user);
        panel->focusedList = kSlotFocus;
    }
}

// 0x8257E508. Wanted, a hidden panel comes in; once not, a shown one goes out. The Xbox inlines the helper's states.
void SeriesLoadSavePanel_HandleTimelineEvent(SeriesLoadSavePanel* panel, const char16_t* frame)
{
    switch (panel->state)
    {
    case kPanelComingIn:
        if (WString_Compare(kPanelFrames[kPanelInDone], frame) == 0)
            panel->state = kPanelShown;
        break;
    case kPanelShown:
        if (!panel->isWanted)
            SeriesLoadSavePanel_EnterState(panel, kPanelGoingOut);
        break;
    case kPanelGoingOut:
        if (WString_Compare(kPanelFrames[kPanelOutDone], frame) == 0)
            SeriesLoadSavePanel_EnterState(panel, kPanelHidden);
        break;
    case kPanelHidden:
        if (panel->isWanted)
            SeriesLoadSavePanel_EnterState(panel, kPanelComingIn);
        break;
    default:
        break;
    }
}

// 0x8257E650
void SeriesLoadSavePanel_EnterState(SeriesLoadSavePanel* panel, int32_t state)
{
    LoadSaveList* const list = panel->slotList;
    switch (state)
    {
    case kPanelComingIn:
        MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_ReloadSlots(list);
        PlayPanel(panel, kPanelInStart, kPanelInEnd);
        break;
    case kPanelGoingOut:
        CloseBox(list);
        PlayPanel(panel, kPanelOutStart, kPanelOutEnd);
        break;
    case kPanelHidden:
        list->hasFinished = 0;
        list->hasChosenSlot = 0;
        list->isSaving = 0;
        DeleteItems(panel->previewList);
        panel->previewList->itemCount = 0;
        break;
    default:
        break;
    }
    panel->state = state;
}
