#include "game/replays.h"

#include <algorithm>
#include <cstring>
#include <string>

#include "core/array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/io/io_command.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/asset_handlers.h"
#include "game/content_service.h"
#include "game/display.h"
#include "game/engine.h"
#include "game/frontend.h"
#include "game/ingame_view.h"
#include "game/level_load.h"
#include "game/loading_screen.h"
#include "game/named_assets.h"
#include "game/pause.h"
#include "game/profiles.h"
#include "game/replay_controls.h"
#include "game/session.h"
#include "game/system_ui.h"
#include "game/ui.h"
#include "libraries/d3d.h"
#include "libraries/xam.h"
#include "libraries/xnet.h"
#include "libraries/xui.h"
#include "platform/platform.h"

namespace
{
constexpr int32_t kReplayAlbumScene = 31;
constexpr uint8_t kAnyUser = 255;
constexpr int32_t kTextSize = 256;
constexpr int32_t kLongTextSize = 2048;
constexpr size_t kKeySize = 64;
constexpr size_t kTimeSize = 32;
constexpr uint32_t kNameSize = 16;
constexpr uint32_t kTitleSize = 128;
constexpr int32_t kAlbumPageSize = 6;
constexpr int32_t kFriendsPageSize = 3;
constexpr uint32_t kThumbnailCapacity = 96800;
constexpr int32_t kCorruptResult = static_cast<int32_t>(0x88760B59u);
constexpr int32_t kButtonBarKind = 4;
constexpr int32_t kAllButtonMenus = 4094;
constexpr uint32_t kOutboxSlots = 10;
constexpr uint32_t kTransferDone = 4;        // Class82157F48_util_82BF7320's info[2] once a download is in
constexpr int32_t kNoDlcError = 4;           // Replay_ValidateHeader's for a replay of content the player lacks
constexpr uint32_t kSentReplayAchievement = 0x2C;
constexpr uint32_t kFlagFriendsReplaysSeen = 1454;
constexpr int32_t kSystemUIMarketplace = 6;

// Where the outbox listing's entries keep the sender's name and XUID; the port's SharedContentEntry names other
// fields there.
constexpr size_t kOutboxNameOffset = 0x132;
constexpr size_t kOutboxXuidOffset = 0x238;

// The loads ReplayAlbumItem::infoLoadState and thumbnailLoadState track.
constexpr int32_t kLoadRunning = 1;
constexpr int32_t kLoadFailed = 2;
constexpr int32_t kLoadDone = 3;

// The frontend sounds.
constexpr int32_t kSelectSound = 0;
constexpr int32_t kBackSound = 1;
constexpr int32_t kMoveSound = 2;
constexpr int32_t kCantSound = 5;
constexpr int32_t kOpenSound = 6;

// The scene's states, as UsesStr_replays moves between them.
constexpr int32_t kStateMenu = 1;
constexpr int32_t kStateMyReplays = 2;
constexpr int32_t kStateUpload = 3;
constexpr int32_t kStateUploading = 4;
constexpr int32_t kStateFriends = 5;
constexpr int32_t kStateDownloading = 6;
constexpr int32_t kStateDeleting = 7;
constexpr int32_t kStateSaving = 8;
constexpr int32_t kStateSearchOutbox = 9;
constexpr int32_t kStateVerify = 10;
constexpr int32_t kStateProfane = 11;
constexpr int32_t kStateLoading = 12;
constexpr int32_t kStateChooseSlot = 13;
constexpr int32_t kStateOutboxFull = 14;
constexpr int32_t kStateCinemaFull = 15;
constexpr int32_t kStateConfirmOverwrite = 16;
constexpr int32_t kStateUploadFailed = 17;
constexpr int32_t kStateSearchOutboxFailed = 18;
constexpr int32_t kStateSearchFailed = 19;
constexpr int32_t kStatePrivilegeError = 20;
constexpr int32_t kStateNoProfile = 21;
constexpr int32_t kStateNotLiveEnabled = 22;
constexpr int32_t kStateServerUnavailable = 23;
constexpr int32_t kStateDownloadFailed = 24;
constexpr int32_t kStateNoEmptySlots = 25;
constexpr int32_t kStatePlayFailed = 26;
constexpr int32_t kStatePlayFailedNoDlc = 27;
constexpr int32_t kStateNetworkProblem = 28;
constexpr int32_t kStateDownloadSaved = 29;
constexpr int32_t kStateNoSpace = 30;
constexpr int32_t kStateNoStorage = 31;
constexpr int32_t kStateSaveFailed = 32;
constexpr int32_t kStateSendComplete = 33;
constexpr int32_t kStateSentByFriends = 34;

// ReplayAlbum_SaveFriendReplay's errors.
constexpr int32_t kSaveFailed = 1;
constexpr int32_t kSaveNoSpace = 2;
constexpr int32_t kSaveNoStorage = 3;

// What the album scenes (30 and 31) are opened with.
struct AlbumSceneParams
{
    void (*onClose)(void* data); // 0x00, called once it closes
    void* closeContext;          // 0x04, its data
    int32_t picksSaveSlot;       // 0x08, set, the scene picks an entry to save over
    int32_t* pickedEntry;        // 0x0C, where it puts the entry
};

// dword_82D8BEE0: the button bar kind for each set of labelled buttons, A as bit 0 to Y as bit 3; -1 for none.
constexpr int32_t kButtonBarKinds[16] = {-1, 0x80, 0x100, 0x40, 0x200, -1, -1, 8, -1, -1, -1, 0x10, -1, -1, 0x20, 4};

// g_verifyLocales: the profanity check's locale for each language.
const char* const kLocales[10] = {
    "en-us", "en-us", "ja-jp", "de-de", "fr-fr", "es-es", "it-it", "ko-kr", "zh-cht", "pt-pt",
};

Profile* UserProfile(uint8_t user)
{
    return user == kAnyUser ? g_session.players[0] : Profile_FindLocal(user);
}

Profile* Owner(const UIScene* scene)
{
    return UserProfile(scene->userIndex);
}

bool FlagSet(const Profile* player, uint32_t flag)
{
    return (player->flags->data[flag >> 3] & (1u << (flag & 7))) != 0;
}

void PlaySound(int32_t sound)
{
    Audio_PlayCueFromTable(g_frontendSounds, sound);
}

bool SignedIn(const Profile* player)
{
    return player->multiplayerPrivilege == 2 || player->multiplayerPrivilege == 1;
}

int32_t ItemCount(const XuiClassList* list)
{
    return static_cast<int32_t>(Array_Count(list->listItems));
}

void DeleteAllItems(XuiClassList* list)
{
    const int32_t count = ItemCount(list);
    if (count > 0)
        Common_util_823B1758(list->object, 0, count);
}

XuiClassList* ListFromHandle(void* object, void*& listClass, void*& baseClass, const char16_t* name)
{
    if (!listClass)
    {
        listClass = XuiFindClass(name);
        baseClass = XuiFindClass(u"XuiList");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<XuiClassList*>(instance);
}

template <typename T>
int32_t CreateList(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new T();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// Lets go of g_uiPauseHolds; the last one lets the worlds run again.
void ReleaseUiHold()
{
    if (g_uiPauseHolds > 0 && --g_uiPauseHolds == 0)
        Common_util_8228A1A0();
}

void CancelCount(ContentRequest* request)
{
    ContentService_CancelTask(ContentService_Get(), request->task);
    request->isRunning = 0;
}

void CancelReport(ContentDeleteRequest* request)
{
    ContentService_CancelTask(ContentService_Get(), request->deleteTask);
    request->isDeleting = 0;
    request->deleteTask = 0;
}

ReplayAlbumItem* AlbumData(const GameListItem* item)
{
    return static_cast<ReplayAlbumItem*>(item->userData);
}

// The current item's slot, while the list has a current item.
ReplayAlbumItem* CurrentAlbumItem(Replays_Album* list)
{
    if (XuiSend_XM_2007(list->object) < 0)
        return nullptr;
    GameListItem* const item = Class82156DB0_util_823B2038(list);
    return item ? AlbumData(item) : nullptr;
}

ReplayFriendsItem* FriendsData(const GameListItem* item)
{
    return static_cast<ReplayFriendsItem*>(item->userData);
}

ReplayFriendsItem* CurrentFriendsItem(Replays_Friends* list)
{
    GameListItem* const item = Class82156DB0_util_823B2038(list);
    return item ? FriendsData(item) : nullptr;
}

// The owner of the scene the list sits in.
Profile* ListOwner(const XuiClassList* list)
{
    void* parent = nullptr;
    XuiElementGetParent(list->object, &parent);
    return UserProfile(UIScene_FromObject(parent)->userIndex);
}

// The Xbox prints "replays" and the text with "%s_%ls" into 64 bytes; the texts are ASCII, narrowed here.
std::string ReplaysKey(const char16_t* text)
{
    std::string key = "replays_";
    for (; *text; ++text)
        key += static_cast<char>(*text);
    if (key.size() > kKeySize - 1)
        key.resize(kKeySize - 1);
    return key;
}

// Copies a 16-byte name as the Xbox's inlined strncpy_s does: one that fills it is cut short to keep the end.
void CopyName(char* dest, const char* src)
{
    for (uint32_t i = 0; i < kNameSize; ++i)
    {
        dest[i] = src[i];
        if (dest[i] == '\0')
            return;
    }
    dest[kNameSize - 1] = '\0';
}

// The name the upload list has for the friend with the XUID, else name stays as it was.
void FindFriendName(const Replays_Upload* upload, uint64_t xuid, char* name)
{
    if (!upload->friendNames || !upload->friendXuids)
        return;
    for (uint32_t i = 0; i < upload->friendCount; ++i)
    {
        if (upload->friendXuids[i] == xuid)
        {
            CopyName(name, upload->friendNames[i]);
            return;
        }
    }
}

// Lists the user's friends again into the upload list.
void ReenumerateFriends(Replays_Upload* upload)
{
    if (upload->friendNames)
    {
        Mem_Free(upload->friendNames);
        upload->friendNames = nullptr;
    }
    if (upload->friendXuids)
    {
        Mem_Free(upload->friendXuids);
        upload->friendXuids = nullptr;
    }
    upload->friendCount = 0;
    Friends_EnumerateAccepted(static_cast<uint32_t>(upload->userIndex), &upload->friendXuids, &upload->friendNames, &upload->friendCount);
}

void ShowGamerCard(uint8_t user, uint64_t xuid)
{
    const Profile* const profile = Profile_FindLocal(user);
    if (profile && !g_isSignOutPending && !profile->profileViewingPrivilege)
        XamShowGamerCardUIForXUID_thunk(user, xuid);
}

void GetText(Replays* scene, const char* key, char16_t* out)
{
    LocTextReader_Get(&scene->locText, key, out, kTextSize, 1);
}

void ShowYesNo(Replays* scene, Profile* owner, const char* key, MessageBoxCallback onYes, MessageBoxCallback onNo)
{
    char16_t text[kTextSize];
    GetText(scene, key, text);
    Replays_CloseButtonPrompts(scene);
    MessageBox_ShowYesNo(owner, scene, text, "confirm", onYes, scene, "cancel", onNo, scene, nullptr, nullptr, 0);
}

void ShowError(Replays* scene, const char* key, MessageBoxCallback callback, bool ingame = false,
               int32_t sound = kCantSound)
{
    Replays_CloseButtonPrompts(scene);
    PlaySound(sound);
    Replays_ShowMessageBox(scene, key, callback, ingame);
}

// The replay's date and time as "<date> <h:mm:ss>".
void FormatDateTime(const XSystemTime& date, char16_t* out)
{
    char day[kTimeSize];
    char time[kTimeSize];
    String_FormatDate(day, &date);
    String_Printf(time, kTimeSize, "%d:%02d:%02d", date.hour, date.minute, date.second);
    WString_Printf(out, kTextSize, u"%hs %hs", day, time);
}
} // namespace

void* g_replaysClass;            // 0x82E10558
void* g_replaysBaseClass;        // 0x82E10554
void* g_replaysAlbumClass;       // 0x82E10560
void* g_replaysAlbumBaseClass;   // 0x82E1055C
void* g_replaysUploadClass;      // 0x82E10570
void* g_replaysUploadBaseClass;  // 0x82E1056C
void* g_replaysFriendsClass;     // 0x82E10568
void* g_replaysFriendsBaseClass; // 0x82E10564

// 0x82599140
int32_t Replays_Album_CreateInstance(void* object, void** instance)
{
    return CreateList<Replays_Album>(object, instance);
}

// 0x825991C0
int32_t Replays_Upload_CreateInstance(void* object, void** instance)
{
    return CreateList<Replays_Upload>(object, instance);
}

// 0x82599278
int32_t Replays_Friends_CreateInstance(void* object, void** instance)
{
    return CreateList<Replays_Friends>(object, instance);
}

// 0x825992F8
int32_t Replays_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new Replays();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x82599378. Notify 4, a list's current item moving, goes to Replays_OnSelectionChanged.
int32_t Replays::ProcessMessage(XuiMessage* message)
{
    constexpr uint32_t kMessageNotify = 14;
    constexpr int32_t kNotify4 = 4;
    if (message->id == kMessageNotify)
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        if (notify->kind == kNotify4)
            return Replays_OnSelectionChanged(this, notify->source, static_cast<const int32_t*>(notify->payload));
    }
    return UIScene::ProcessMessage(message);
}

// 0x825993A8. The Xbox's results buffer is 10 bytes, with its pointer packed at 2; the port's is its own struct.
Replays::Replays() : UIScene(kReplayAlbumScene)
{
    AssetId id = 0;
    NamedAssets_Find("frontend_loctext", &id);
    LocTextReader_Open(&locText, &id, "frontend");
    skipsDisabledControls = 1;
    verifyResponseSize = sizeof(PhotosVerifyResponse);
    verifyResponse = static_cast<PhotosVerifyResponse*>(Mem_Alloc(verifyResponseSize));
    verifyResponse->results = &verifyResponse->firstResult;
    g_isReplayAlbumOpen = 1;
}

// 0x825994F8. Closes the outbox's list box and cancels what the album and the share have in flight.
Replays::~Replays()
{
    Profile* const owner = Owner(this);
    ReplayShare* const share = ReplayShare_Get();
    ReplayAlbum* const album = ReplayAlbum_Get();
    App_50* const views = g_app->layoutStack;
    if (const UIScene* const box = IngameView_GetListMsgBoxScene(views, owner); box && box->transitionState == 0)
    {
        IngameView_HideButtonMenu(owner, kAllButtonMenus, 1);
        Class82157E70_util(views, owner, 0);
    }
    if (share)
    {
        if (share->countRequest.isRunning)
            CancelCount(&share->countRequest);
        if (share->isListing || share->isFetching)
            ContentListing_CancelQuery(share);
        if (share->ReplayDeleteRequest::isDeleting)
            CancelReport(static_cast<ReplayDeleteRequest*>(share));
    }
    if (album)
    {
        ContentListing* const outbox = album;
        if (album->ReplayDeleteRequest::isDeleting)
            CancelReport(static_cast<ReplayDeleteRequest*>(album));
        if (outbox->isListing || outbox->isFetching)
            ContentListing_CancelQuery(outbox);
        if (album->ContentUpload::isUploading)
            ContentUpload_CancelUpload(album);
        if (outbox->countRequest.isRunning)
            CancelCount(&outbox->countRequest);
    }
    if (isVerifying)
    {
        XCancelOverlapped(&verifyOverlapped);
        isVerifying = 0;
    }
    Mem_Free(verifyResponse);
    if (buttonBarScene != kNoScene)
    {
        const uint32_t bar = buttonBarScene;
        App_CloseScene(g_app, &bar, 1);
    }
    SceneTable_ForEach(g_app->sceneTable, UIScene_CloseIfId, this);
    if (holdsUiPause)
    {
        ReleaseUiHold();
        holdsUiPause = 0;
    }
    if (onClose)
        onClose(closeContext);
    g_isReplayAlbumOpen = 0;
}
// 0x825994A8, the deleting destructor: the body above, then Mem_Free

// 0x82599768
void Replays::vf5()
{
    friendsList->locText = nullptr;
    friendsList->uploadList = nullptr;
    if (locText.data)
    {
        Asset_Release(locText.data);
        locText.data = nullptr;
    }
}

// 0x825997C0. Picking an entry to save over starts hidden, at the "cinema full" question.
int32_t Replays::OnInit(const void* data)
{
    XuiElementGetChildById(object, u"title", &titleText);
    XuiElementGetChildById(object, u"subTitle1", &subtitleText);
    XuiElementGetChildById(object, u"subTitle2", &secondSubtitleText);
    XuiElementGetChildById(object, u"replayAlbum", &replayAlbumElement);
    XuiElementGetChildById(object, u"replayUpload", &replayUploadElement);
    XuiElementGetChildById(object, u"backButton", &backButton);
    XuiElementGetChildById(object, u"xButton", &xButton);
    XuiElementGetChildById(object, u"yButton", &yButton);
    XuiElementGetChildById(object, u"myReplaysButton", &myReplaysButton);
    XuiElementGetChildById(object, u"friendsReplaysButton", &friendsReplaysButton);
    XuiElementGetChildById(object, u"myReplaysIcon", &myReplaysIcon);
    XuiElementGetChildById(object, u"friendsReplayIcon", &friendsReplaysIcon);
    XuiElementGetChildById(object, u"friendsReplays", &friendsReplaysElement);
    XuiElementGetChildById(object, u"rBumperIcon", &rBumperIcon);
    XuiElementGetChildById(object, u"rBumper", &rBumper);
    XuiElementGetChildById(object, u"showGamerCardText", &showGamerCardText);

    if (const auto* const params = static_cast<const AlbumSceneParams*>(data))
    {
        onClose = params->onClose;
        closeContext = params->closeContext;
        picksSaveSlot = params->picksSaveSlot;
        pickedEntry = params->pickedEntry;
    }
    else
    {
        onClose = nullptr;
        picksSaveSlot = 0;
        pickedEntry = nullptr;
    }

    char16_t text[kLongTextSize] = {};
    LocTextReader_Get(&locText, ReplaysKey(XuiSend_XM_CONTROL_GET_TEXT(myReplaysButton)).c_str(), text, kLongTextSize, 1);
    XuiControlSetText_Inline(myReplaysButton, text);
    GameText_GetButtonMenu("mpfrontend_gamercard", text, kLongTextSize, 1);
    Common_util_82A25780(showGamerCardText, text);
    Replays_UpdateFriendsReplaysLabel(this);

    replayAlbum = static_cast<Replays_Album*>(ListFromHandle(replayAlbumElement, g_replaysAlbumClass, g_replaysAlbumBaseClass, u"Replays_Album"));
    uploadList = static_cast<Replays_Upload*>(ListFromHandle(replayUploadElement, g_replaysUploadClass, g_replaysUploadBaseClass, u"Replays_Upload"));
    friendsList = static_cast<Replays_Friends*>(ListFromHandle(friendsReplaysElement, g_replaysFriendsClass, g_replaysFriendsBaseClass, u"Replays_Friends"));
    friendsList->locText = &locText;
    friendsList->uploadList = uploadList;

    buttonBarScene = Common_util_825553C8(Owner(this), kButtonBarKind, 0);
    this->state = 0;
    int32_t state = kStateMenu;
    if (picksSaveSlot)
    {
        XuiElementSetShow(object, 0);
        state = kStateCinemaFull;
    }
    UsesStr_replays(this, state, 0);
    return 1;
}

// 0x82599B68. Refreshes the labels, follows the friends' list's work and polls the profanity check.
void Replays::vf6(float)
{
    Replays_Album_Update(replayAlbum);
    Replays_Friends* const friends = friendsList;
    char16_t text[kTextSize];
    switch (this->state)
    {
    case kStateMyReplays:
    {
        if (!refreshAlbumLabels)
            return;
        XuiElementSetShow(showGamerCardText, 0);
        XuiElementSetShow(rBumperIcon, 0);
        Replays_UpdateAlbumPrompts(this, this->state, slotSelectMode);
        if (replayAlbum->loadsInFlight.load() > 0)
        {
            Replays_SetLocTextLabel(this, &subtitleText, u"loading");
            Replays_SetLocTextLabel(this, &secondSubtitleText, u"");
            return;
        }
        const ReplayAlbumItem* const data = CurrentAlbumItem(replayAlbum);
        if (data && data->thumbnailMade)
        {
            FormatDateTime(data->date, text);
            Common_util_82A25780(subtitleText, text);
            Common_util_82A25780(secondSubtitleText, data->title);
            refreshAlbumLabels = 0;
        }
        else
        {
            GetText(this, data && data->isCorrupt ? "replays_corrupt" : "replays_emptyslot", text);
            Common_util_82A25780(subtitleText, text);
            Common_util_82A25780(secondSubtitleText, u"");
        }
        return;
    }

    case kStateFriends:
        Replays_Friends_RefreshItemText(friends);
        if (refreshFriendsLabels)
        {
            const GameListItem* const item = Class82156DB0_util_823B2038(friends);
            if (!friends->pageListed)
            {
                Replays_SetLocTextLabel(this, &subtitleText, u"searching");
                Replays_SetLocTextLabel(this, &secondSubtitleText, u"");
                XuiElementSetShow(showGamerCardText, 0);
                XuiElementSetShow(rBumperIcon, 0);
            }
            else if (friends->itemFilled && item && item->isFilled)
            {
                if (Class82157E70_util_8259E8A0(friends))
                    Replays_SetButtonPrompts(this, "view", "back", "delete", "saveinmyalbum");
                else
                    Replays_SetButtonPrompts(this, "download", "back", "delete", nullptr);
                Replays_SetLocTextLabel(this, &subtitleText, u"");
                Replays_SetLocTextLabel(this, &secondSubtitleText, u"");
                XuiElementSetShow(showGamerCardText, 1);
                XuiElementSetShow(rBumperIcon, 1);
                refreshFriendsLabels = 0;
            }
            else if (friends->vf12() == 0)
            {
                Replays_SetButtonPrompts(this, "", "back", "", nullptr);
                Replays_SetLocTextLabel(this, &subtitleText, u"noreplaysfound");
                Replays_SetLocTextLabel(this, &secondSubtitleText, u"");
                XuiElementSetShow(showGamerCardText, 0);
                XuiElementSetShow(rBumperIcon, 0);
            }
        }
        if (friends->listingFailed)
            UsesStr_replays(this, kStateSearchFailed, 0);
        return;

    case kStateDownloading:
        if (friends->downloadFailed)
            UsesStr_replays(this, kStateDownloadFailed, 0);
        else if (friends->downloadingItem < 0)
            UsesStr_replays(this, kStateFriends, 0);
        return;

    case kStateDeleting:
        if (friends->deletingItem < 0)
            UsesStr_replays(this, kStateFriends, 0);
        return;

    case kStateSaving:
    {
        if (friends->savingEntry >= 0)
            return;
        int32_t state = kStateDownloadSaved;
        if (friends->saveError == kSaveNoSpace)
            state = kStateNoSpace;
        else if (friends->saveError == kSaveNoStorage)
            state = kStateNoStorage;
        else if (friends->saveError == kSaveFailed)
            state = kStateSaveFailed;
        UsesStr_replays(this, state, 0);
        return;
    }

    case kStateVerify:
    {
        if (verifyOverlapped.state == kErrorIoPending)
            return;
        const uint32_t result = XGetOverlappedResult(&verifyOverlapped, nullptr, false);
        isVerifying = 0;
        if (result)
        {
            UsesStr_replays(this, kStateUploadFailed, 0);
        }
        else if (*verifyResponse->results)
        {
            UsesStr_replays(this, kStateProfane, 0);
        }
        else
        {
            WString_CopyN(sentTitle, 64, keyboardText, 63);
            UsesStr_replays(this, kStateSearchOutbox, 0);
            CloseHandle(verifyOverlapped.event);
        }
        return;
    }

    default:
        return;
    }
}

// 0x8259A020. Holds the worlds while it's up and counts the replays friends sent.
void Replays::OnTransitionIn()
{
    Profile* const owner = Owner(this);
    if (!holdsUiPause)
    {
        Common_util_823AE8A0();
        holdsUiPause = 1;
    }
    if (usesSceneStacks)
        UIScene_RegisterFocus(this);
    friendsReplayCount = -1;
    friendsList->userIndex = userIndex;
    uploadList->userIndex = userIndex;
    ReplayShare* const share = ReplayShare_Get();
    if (share->countRequest.isRunning)
        CancelCount(&share->countRequest);
    Class82157E70_util_824A71D0(share, owner, this);
}

// 0x8259A0E8
void Replays::vf9()
{
    if (holdsUiPause)
    {
        ReleaseUiHold();
        holdsUiPause = 0;
    }
}

// 0x8259A140. Presses wait for the album's loads.
int32_t Replays::vf13(void* source, int32_t, uint8_t user)
{
    if (replayAlbum->loadsInFlight.load() > 0)
        return 1;
    switch (state)
    {
    case kStateMenu: return Replays_HandleMainMenuPress(this, source);
    case kStateMyReplays: return Replays_HandleMyReplaysPress(this, source);
    case kStateUpload: return Class82157E70_vf13_helper_8259B8D8(this, source);
    case kStateUploading: return Replays_ConfirmCancelOnBack(this, source, user);
    case kStateFriends: return UsesStr_replays_confirmdelete_8259BAC8(this, source);
    case kStateSearchOutbox: return Replays_ConfirmCancelOnBack(this, source, user);
    default: return 0;
    }
}

// 0x8259A210. Reopens the button bar when the set of labelled buttons changes.
void Replays_SetButtonPrompts(Replays* scene, const char* a, const char* b, const char* x, const char* y)
{
    const int32_t mask = (a ? 1 : 0) | (b ? 2 : 0) | (x ? 4 : 0) | (y ? 8 : 0);
    int32_t kind = kButtonBarKinds[mask];
    if (kind == -1)
        kind = kButtonBarKind;
    if (scene->buttonBarKind != kind && scene->buttonBarScene != kNoScene)
    {
        App_CloseScene(g_app, &scene->buttonBarScene, 1);
        scene->buttonBarScene = kNoScene;
    }
    if (scene->buttonBarScene == kNoScene)
    {
        scene->buttonBarScene = Common_util_825553C8(Owner(scene), kind, 0);
        scene->buttonBarKind = kind;
    }
    if (a)
        Class8214D060_util_82555490(scene->buttonBarScene, a);
    if (b)
        Class8214D060_util_82555500(scene->buttonBarScene, b);
    if (x)
        Class8214D060_util_82555570(scene->buttonBarScene, x);
    if (y)
        Class8214D060_util_825555E0(scene->buttonBarScene, y);
}

// 0x8259A360
void Replays_CloseButtonPrompts(Replays* scene)
{
    if (scene->buttonBarScene != kNoScene)
    {
        App_CloseScene(g_app, &scene->buttonBarScene, 1);
        scene->buttonBarScene = kNoScene;
    }
}

// 0x8259A3B8. The album pages along; the friends' list asks for the next page.
int32_t Replays_OnSelectionChanged(Replays* scene, void* source, const int32_t* data)
{
    if (source == scene->replayAlbumElement && scene->state == kStateMyReplays)
    {
        Replays_Album_ScrollPage(scene->replayAlbum, data[0]);
        scene->refreshAlbumLabels = 1;
    }
    else if (source == scene->friendsReplaysElement && (scene->state == kStateFriends || scene->state == kStateDownloading))
    {
        Replays_Friends_ScrollPage(scene->friendsList, data[0], data[1]);
        scene->refreshFriendsLabels = 1;
    }
    if (!scene->isChangingState && data[0] > -1 && data[1] > -1)
        PlaySound(kMoveSound);
    return 0;
}

// 0x8259A490. Leaves the state, hiding its elements, then enters the new one; slotSelectMode is 1 to pick a slot
// to save over.
void UsesStr_replays(Replays* scene, int32_t state, int32_t slotSelectMode)
{
    const int32_t old = scene->state;
    scene->isChangingState = 1;
    switch (old)
    {
    case kStateMenu:
        XuiElementSetShow(scene->myReplaysButton, 0);
        XuiElementSetShow(scene->friendsReplaysButton, 0);
        XuiElementSetShow(scene->myReplaysIcon, 0);
        XuiElementSetShow(scene->friendsReplaysIcon, 0);
        break;
    case kStateMyReplays:
        XuiElementSetShow(scene->replayAlbumElement, 0);
        break;
    case kStateUpload:
        XuiElementSetShow(scene->replayUploadElement, 0);
        break;
    case kStateFriends:
        if (state != kStateDownloading)
            XuiElementSetShow(scene->friendsReplaysElement, 0);
        break;
    default:
        break;
    }

    Replays_Album* const album = scene->replayAlbum;
    Replays_Upload* const upload = scene->uploadList;
    Replays_Friends* const friends = scene->friendsList;
    char16_t text[kTextSize];
    switch (state)
    {
    case kStateMenu:
        Replays_SetLocTextLabel(scene, &scene->titleText, u"replays");
        Replays_SetLocTextLabel(scene, &scene->subtitleText, u"");
        Replays_SetLocTextLabel(scene, &scene->secondSubtitleText, u"");
        XuiElementSetShow(scene->myReplaysButton, 1);
        XuiElementSetShow(scene->friendsReplaysButton, 1);
        XuiElementSetShow(scene->myReplaysIcon, 1);
        XuiElementSetShow(scene->friendsReplaysIcon, 1);
        XuiElementSetShow(scene->rBumperIcon, 0);
        XuiElementSetShow(scene->showGamerCardText, 0);
        j_XuiElementSetUserFocus(scene->friendsReplaysButton, scene->userIndex);
        j_XuiElementSetUserFocus(scene->myReplaysButton, scene->userIndex);
        Replays_SetButtonPrompts(scene, "select", "back", nullptr, nullptr);
        break;

    case kStateMyReplays:
    {
        const bool keep = old == kStateUpload || old == kStateUploading || old == kStateChooseSlot ||
                          old == kStateUploadFailed || old == kStateSendComplete || old == kStateProfane;
        if (!keep)
            Replays_Album_Refresh(album);
        Replays_SetLocTextLabel(scene, &scene->titleText, u"myreplays");
        if (album->vf12() > 0)
            XuiSend_XM_CONTROL_SET_ENABLE(scene->replayAlbumElement, 1);
        XuiElementSetShow(scene->replayAlbumElement, 1);
        j_XuiElementSetUserFocus(scene->replayAlbumElement, scene->userIndex);
        if (!keep)
            Common_util_82570CA0(scene->replayAlbumElement, 0);
        scene->refreshAlbumLabels = 1;
        Replays_UpdateAlbumPrompts(scene, state, slotSelectMode);
        break;
    }

    case kStateUpload:
        UsesStr_replays_helper_8259EF38(upload);
        Replays_SetLocTextLabel(scene, &scene->titleText, u"uploadreplay");
        Replays_SetLocTextLabel(scene, &scene->subtitleText, u"");
        if (upload->vf12() > 0)
            XuiSend_XM_CONTROL_SET_ENABLE(scene->replayUploadElement, 1);
        XuiElementSetShow(scene->replayUploadElement, 1);
        j_XuiElementSetUserFocus(scene->replayUploadElement, scene->userIndex);
        Common_util_82570CA0(scene->replayUploadElement, 0);
        XuiList_util(scene->replayUploadElement, 0);
        Replays_SetButtonPrompts(scene, "send", "back", "mpfrontend_gamercard", nullptr);
        break;

    case kStateUploading:
    {
        Replays_SetLocTextLabel(scene, &scene->subtitleText, u"uploading");
        Replays_SetLocTextLabel(scene, &scene->secondSubtitleText, u"");
        scene->state = state;
        Replays_SetSlotSelectMode(scene, slotSelectMode);
        scene->isChangingState = 0;
        ReplayUploadParams params{};
        params.entryIndex = static_cast<uint32_t>(scene->sentEntry);
        params.recipientXuid = scene->recipientXuid;
        CopyName(params.recipientName, scene->recipientName);
        params.description = scene->sentTitle;
        Profile* const owner = Owner(scene);
        Player_AwardAchievement(owner, kSentReplayAchievement);
        Class82156DB0_util_824A7C50(ReplayAlbum_Get(), owner, &params, UsesStr_replays_callback_8259B3D8, scene, true);
        return;
    }

    case kStateFriends:
    {
        const bool back = old == kStateDownloading || old == kStateSaving || old == kStateDownloadFailed ||
                          old == kStateNoEmptySlots || old == kStateDownloadSaved || old == kStateNoSpace ||
                          old == kStateNoStorage || old == kStateSaveFailed || old == kStateCinemaFull;
        if (back && scene->slotSelectMode != 1)
        {
            Replays_SetLocTextLabel(scene, &scene->subtitleText, u"");
            Replays_SetLocTextLabel(scene, &scene->secondSubtitleText, u"");
            XuiElementSetShow(scene->friendsReplaysElement, 1);
            j_XuiElementSetUserFocus(scene->friendsReplaysElement, scene->userIndex);
        }
        else
        {
            Replays_SetLocTextLabel(scene, &scene->titleText, u"friendsreplays");
            Profile* const player = g_session.players[0];
            if (!FlagSet(player, kFlagFriendsReplaysSeen))
            {
                Player_SetFlag(player, 0, kFlagFriendsReplaysSeen, true);
                UsesStr_replays(scene, kStateSentByFriends, 0);
                return;
            }
            Replays_Friends_BeginQuery(friends, 1);
        }
        scene->refreshFriendsLabels = 1;
        break;
    }

    case kStateDownloading:
        Replays_SetLocTextLabel(scene, &scene->subtitleText, u"downloading");
        Replays_SetLocTextLabel(scene, &scene->secondSubtitleText, u"");
        XuiElementSetShow(scene->rBumperIcon, 0);
        XuiElementSetShow(scene->showGamerCardText, 0);
        UsesStr_replays_helper_8259E9F8(friends);
        break;

    case kStateDeleting:
    {
        Profile* const owner = UserProfile(static_cast<uint8_t>(friends->userIndex));
        friends->deletingItem = XuiSend_XM_2007(friends->object);
        ReplayShare* const share = friends->share;
        const uint32_t task = share->vf3(static_cast<uint32_t>(CurrentFriendsItem(friends)->entry));
        Group824A79A0(static_cast<ReplayDeleteRequest*>(share), owner, task, Replays_Friends_OnDeleteDone, friends);
        break;
    }

    case kStateSaving:
    {
        Replays_SetLocTextLabel(scene, &scene->subtitleText, u"saving");
        Replays_SetLocTextLabel(scene, &scene->secondSubtitleText, u"");
        XuiElementSetShow(scene->showGamerCardText, 0);
        XuiElementSetShow(scene->rBumperIcon, 0);
        const int32_t entry = slotSelectMode == 1 ? AlbumData(Class82156DB0_util_823B2038(album))->entry : -1;
        const int32_t shared = CurrentFriendsItem(friends)->entry;
        friends->savingEntry = shared;
        ReplayAlbum_SaveFriendReplay(friends->album, entry, shared, friends);
        break;
    }

    case kStateSearchOutbox:
        Replays_SetLocTextLabel(scene, &scene->subtitleText, u"searchingoutbox");
        scene->state = state;
        Replays_SetSlotSelectMode(scene, slotSelectMode);
        scene->isChangingState = 0;
        Class8215BD30_util(ReplayAlbum_Get(), Owner(scene), nullptr, 0, kOutboxSlots, UsesStr_replays_callback_8259C500,
                           scene);
        return;

    case kStateVerify:
    {
        scene->verifyText = scene->keyboardText;
        scene->verifyTextLength = static_cast<uint16_t>(WString_Length(scene->keyboardText));
        std::memset(scene->verifyResponse, 0, scene->verifyResponseSize);
        scene->verifyResponse->results = &scene->verifyResponse->firstResult;
        std::memset(&scene->verifyOverlapped, 0, sizeof(scene->verifyOverlapped));
        const uint32_t language = platform::GetLanguage();
        Group82A04C88(0, kLocales[language < 10 ? language : 0], 1, &scene->verifyTextLength, scene->verifyResponseSize, scene->verifyResponse,
                      &scene->verifyOverlapped);
        scene->isVerifying = 1;
        break;
    }

    case kStateProfane:
        GetText(scene, "profanelanguagewarning", text);
        PlaySound(kCantSound);
        Replays_CloseButtonPrompts(scene);
        MessageBox_ShowYesNo(Owner(scene), scene, text, "rename", Replays_ShowReplayTitleKeyboard, scene, "cancel",
                             UsesStr_replays_callback_8259C830, scene, nullptr, nullptr, 0);
        break;

    case kStateLoading:
        Replays_SetLocTextLabel(scene, &scene->subtitleText, u"loading");
        break;

    case kStateChooseSlot:
    {
        ReenumerateFriends(upload);
        char16_t title[kLongTextSize];
        LocTextReader_Get(&scene->locText, "replays_chooseoutboxslottitle", title, kLongTextSize, 1);
        const ReplayAlbum* const outbox = ReplayAlbum_Get();
        const int32_t count = outbox->ContentListing::isListing ? 0 : static_cast<int32_t>(outbox->ContentListing::totalEntries);
        IngameView_ShowListMsgBox(Owner(scene), title, "select", "cancel", nullptr, nullptr,
                                  UsesStr_replays_callback_8259C5D0, scene, count, UsesStr_replays_callback_8259C680);
        break;
    }

    case kStateOutboxFull:
        Replays_CloseButtonPrompts(scene);
        XuiElementSetShow(scene->object, 0);
        PlaySound(kCantSound);
        Replays_ShowMessageBox(scene, "replays_chooseoutboxslotmessage", UsesStr_replays_callback_8259C5A0, false);
        break;

    case kStateCinemaFull:
        ShowYesNo(scene, Owner(scene), "replays_cinemafull", UsesStr_replays_callback_8259C378,
                  UsesStr_replays_callback_8259C400);
        break;
    case kStateConfirmOverwrite:
        ShowYesNo(scene, Owner(scene), "replays_confirmoverwriteslot", UsesStr_replays_callback_8259C458,
                  UsesStr_replays_callback_8259C4D0);
        break;

    case kStateUploadFailed:
        ShowError(scene, "replays_uploadfailed", UsesStr_replays_callback_8259C830);
        break;
    case kStateSearchOutboxFailed:
        ShowError(scene, "replays_searchoutboxfailed", UsesStr_replays_callback_8259C830);
        break;
    case kStateSearchFailed:
        ShowError(scene, "replays_searchfailed", UsesStr_replays_callback_8259C860);
        break;
    case kStatePrivilegeError:
        ShowError(scene, "replays_privilegeerror", UsesStr_replays_callback_8259C860);
        break;
    case kStateNoProfile:
        ShowError(scene, "noprofile", UsesStr_replays_callback_8259C860, true);
        break;
    case kStateNotLiveEnabled:
        ShowError(scene, "photos_notliveenablederror", UsesStr_replays_callback_8259C860);
        break;
    case kStateServerUnavailable:
        ShowError(scene, "server_unavailable", UsesStr_replays_callback_8259C860);
        break;
    case kStateDownloadFailed:
        ShowError(scene, "replays_downloadfailed", UsesStr_replays_callback_8259C920);
        break;
    case kStateNoEmptySlots:
        ShowError(scene, "replays_noemptyslots", UsesStr_replays_callback_8259C920);
        break;
    case kStatePlayFailed:
        ShowError(scene, "replays_playreplayfailed", UsesStr_replays_callback_8259C860);
        break;

    case kStatePlayFailedNoDlc:
        PlaySound(kCantSound);
        GameText_GetIngame("replays_playreplayfailed_nodlc", text, kTextSize, 1);
        MessageBox_ShowWithContext(g_session.players[0], scene, text, "continue", UsesStr_replays_callback_8259C860,
                                   scene, "continue", UsesStr_replays_callback_8259C860, scene, "getthedlc",
                                   UsesStr_replays_callback_8259C890, scene, 0);
        break;

    case kStateNetworkProblem:
        Replays_CloseButtonPrompts(scene);
        PlaySound(kCantSound);
        GameText_GetIngame("networkproblem", text, kTextSize, 1);
        MessageBox_ShowOneButton(g_session.players[0], scene, text, "continue", UsesStr_replays_callback_8259C860,
                                 scene);
        break;

    case kStateDownloadSaved:
        ShowError(scene, "replays_dlreplaysaved", UsesStr_replays_callback_8259C920, false, kOpenSound);
        break;
    case kStateNoSpace:
        ShowError(scene, "storage_nospace", UsesStr_replays_callback_8259C920, false, kOpenSound);
        break;
    case kStateSaveFailed:
        ShowError(scene, "saving_failed_title", UsesStr_replays_callback_8259C920, true, kOpenSound);
        break;
    case kStateSendComplete:
        ShowError(scene, "sendcomplete", UsesStr_replays_callback_8259C830, false, kOpenSound);
        break;
    case kStateSentByFriends:
        ShowError(scene, "replays_sentbyfriends", UsesStr_replays_callback_8259C920, false, kOpenSound);
        break;

    case kStateNoStorage:
        GameText_GetIngame("nostorage", text, kTextSize, 1);
        Replays_CloseButtonPrompts(scene);
        MessageBox_ShowYesNo(Owner(scene), scene, text, "ChooseStorageDevice", Player_LoadSave_wrapper_8259C038, scene,
                             "cancel", UsesStr_replays_callback, scene, nullptr, nullptr, 0);
        break;

    default:
        break;
    }

    scene->state = state;
    Replays_SetSlotSelectMode(scene, slotSelectMode);
    scene->isChangingState = 0;
}

// 0x8259B378
void Replays_SetSlotSelectMode(Replays* scene, int32_t slotSelectMode)
{
    if (scene->state == kStateMyReplays && slotSelectMode == 1)
        Replays_SetLocTextLabel(scene, &scene->subtitleText, u"selectslot");
    scene->slotSelectMode = slotSelectMode;
}

// 0x8259B3D8
void UsesStr_replays_callback_8259B3D8(bool ok, void* scene, int32_t)
{
    UsesStr_replays(static_cast<Replays*>(scene), ok ? kStateSendComplete : kStateUploadFailed, 0);
}

// 0x8259B400. My replays need a full profile; friends' replays need the content privilege and Live.
int32_t Replays_HandleMainMenuPress(Replays* scene, void* source)
{
    if (source == scene->backButton)
    {
        PlaySound(kBackSound);
        Common_util_823B36D0(scene);
        return 1;
    }
    int32_t state = kStateNoProfile;
    if (source == scene->myReplaysButton)
    {
        const Profile* const owner = Owner(scene);
        if (!owner->isGuest && !owner->isSignedOut)
        {
            PlaySound(kSelectSound);
            state = kStateMyReplays;
        }
    }
    else if (source == scene->friendsReplaysButton)
    {
        const Profile* const owner = Owner(scene);
        if (!owner->isSignedOut)
        {
            if (owner->userContentPrivilege != 0 && owner->userContentPrivilege != 1)
            {
                state = kStatePrivilegeError;
            }
            else if (!SignedIn(owner))
            {
                state = kStateNotLiveEnabled;
            }
            else if (!ContentService_Get()->isRunning)
            {
                state = kStateServerUnavailable;
            }
            else
            {
                PlaySound(kSelectSound);
                state = kStateFriends;
            }
        }
    }
    else
    {
        return 0;
    }
    UsesStr_replays(scene, state, 0);
    return 1;
}

// 0x8259B598. Browsing the album; while picking a slot to save over, only pressing a filled one does anything.
int32_t Replays_HandleMyReplaysPress(Replays* scene, void* source)
{
    Profile* const owner = Owner(scene);
    if (scene->slotSelectMode == 2)
        return 1;
    if (source == scene->backButton)
    {
        PlaySound(kBackSound);
        if (scene->picksSaveSlot)
        {
            if (scene->pickedEntry)
                *scene->pickedEntry = -1;
            Common_util_823B36D0(scene);
            return 1;
        }
        UsesStr_replays(scene, kStateMenu, 0);
        return 1;
    }
    Replays_Album* const album = scene->replayAlbum;
    if (album->vf12() <= 0)
        return 0;
    const ReplayAlbumItem* const data = CurrentAlbumItem(album);
    const bool made = data && data->thumbnailMade;
    const bool corrupt = data && data->isCorrupt;
    if (scene->slotSelectMode == 1)
    {
        if ((made || corrupt) && source == scene->replayAlbumElement)
        {
            PlaySound(kSelectSound);
            UsesStr_replays(scene, kStateConfirmOverwrite, 0);
        }
        return 0;
    }
    if (source == scene->yButton && made)
    {
        int32_t state = kStateNotLiveEnabled;
        if (owner && SignedIn(owner))
        {
            state = kStateServerUnavailable;
            if (ContentService_Get()->isRunning)
            {
                PlaySound(kSelectSound);
                scene->sentEntry = data->entry;
                WString_CopyS(scene->keyboardText, kTextSize, data->title);
                state = kStateVerify;
            }
        }
        UsesStr_replays(scene, state, 0);
        return 0;
    }
    if (source == scene->xButton && (made || corrupt))
    {
        scene->slotSelectMode = 2;
        ShowYesNo(scene, owner, "replays_confirmdelete", Replays_OnConfirmDeleteYes, Replays_OnConfirmDeleteNo);
        PlaySound(kSelectSound);
        return 1;
    }
    if (source == scene->replayAlbumElement && made)
    {
        UsesStr_replays(scene, Replays_Album_LoadSelectedForPlayback(album, scene) ? kStateLoading : kStatePlayFailed,
                        0);
        return 1;
    }
    return 0;
}

// 0x8259B8D8. The upload screen: A sends to the friend, X shows their gamer card.
int32_t Class82157E70_vf13_helper_8259B8D8(Replays* scene, void* source)
{
    if (source == scene->backButton)
    {
        PlaySound(kBackSound);
        UsesStr_replays(scene, kStateMyReplays, 0);
        return 1;
    }
    if (source == scene->replayUploadElement)
    {
        if (Class82157E70_vf13_helper_8259F050(scene->uploadList, &scene->recipientXuid, scene->recipientName))
        {
            PlaySound(kSelectSound);
            UsesStr_replays(scene, kStateUploading, 0);
        }
    }
    else if (source == scene->xButton)
    {
        uint64_t xuid = 0;
        char name[kNameSize];
        if (Class82157E70_vf13_helper_8259F050(scene->uploadList, &xuid, name))
            ShowGamerCard(scene->userIndex, xuid);
    }
    return 0;
}

// 0x8259B9F0. Back asks to cancel the upload or the outbox search.
int32_t Replays_ConfirmCancelOnBack(Replays* scene, void* source, uint8_t user)
{
    Profile* const owner = UserProfile(user);
    if (source != scene->backButton)
        return 0;
    ShowYesNo(scene, owner, scene->state == kStateSearchOutbox ? "replays_searchingoutboxcancel" : "uploadbusy",
              Replays_OnCancelUploadConfirmed, Replays_RestoreUploadPrompts);
    return 1;
}

// 0x8259BAC8. The friends' replays: A downloads or plays, X deletes, Y saves and RB shows the sender's gamer card.
int32_t UsesStr_replays_confirmdelete_8259BAC8(Replays* scene, void* source)
{
    Profile* const owner = Owner(scene);
    ReplayShare* const share = ReplayShare_Get();
    Replays_Friends* const friends = scene->friendsList;
    if (friends->deletingItem >= 0 || friends->savingEntry >= 0)
    {
        PlaySound(kCantSound);
        return 1;
    }
    if (source == scene->backButton)
    {
        if (share->isListing || share->isFetching)
        {
            ContentListing_CancelQuery(share);
            friends->downloadingItem = -1;
            friends->pageListed = 0;
        }
        if (share->countRequest.isRunning)
            CancelCount(&share->countRequest);
        Class82157E70_util_824A71D0(share, owner, scene);
        PlaySound(kBackSound);
        UsesStr_replays(scene, kStateMenu, 0);
        return 1;
    }
    const ReplayFriendsItem* data = nullptr;
    if (friends->vf12() > 0 && friends->downloadingItem < 0 && friends->pageListed)
        data = CurrentFriendsItem(friends);
    if (!data || !data->thumbnailMade)
    {
        PlaySound(kCantSound);
        return 1;
    }
    if (source == scene->xButton)
    {
        ShowYesNo(scene, owner, "replays_confirmdelete", Replays_OnConfirmDeleteYes, Replays_OnConfirmDeleteNo);
        PlaySound(kSelectSound);
        return 1;
    }
    if (source == scene->yButton)
    {
        if (Class82157E70_util_8259E8A0(friends))
        {
            PlaySound(kSelectSound);
            Player_util_8259BE68(scene);
        }
    }
    else if (source == scene->friendsReplaysElement)
    {
        if (Class82157E70_util_8259E8A0(friends))
        {
            const int32_t error = Replays_Friends_PlaySelected(friends);
            if (error)
                UsesStr_replays(scene, error == kNoDlcError ? kStatePlayFailedNoDlc : kStatePlayFailed, 0);
        }
        else if (friends->downloadedItem >= 0)
        {
            ShowYesNo(scene, owner, "replays_confirmdownload", Replays_OnConfirmDownloadYes,
                      Replays_OnConfirmDownloadNo);
            PlaySound(kSelectSound);
        }
        else
        {
            PlaySound(kSelectSound);
            UsesStr_replays(scene, kStateDownloading, 0);
        }
    }
    else if (source == scene->rBumper)
    {
        ShowGamerCard(scene->userIndex, data->senderXuid);
    }
    return 0;
}

// 0x8259BE68. Saves the friend's replay into a free slot, else asks for one to save over.
void Player_util_8259BE68(Replays* scene)
{
    Profile* const owner = Owner(scene);
    ReplayAlbum* const album = ReplayAlbum_Get();
    int32_t state = kStateNoStorage;
    if (Profile_FindLocal_wrapper(owner))
    {
        ReplayAlbum_FindSaved(album);
        state = Array_Count(album->SaveSlotAlbum::usedSlots) >= album->SaveSlotAlbum::slotCount ? kStateCinemaFull
                                                                                        : kStateSaving;
    }
    UsesStr_replays(scene, state, 0);
}

// 0x8259BF28. Delete confirmed: a friend's replay goes from the service, the player's own from the album.
bool Replays_OnConfirmDeleteYes(void* context, Profile*)
{
    auto* const scene = static_cast<Replays*>(context);
    if (scene->state == kStateFriends)
    {
        UsesStr_replays(scene, kStateDeleting, 0);
    }
    else if (scene->state == kStateMyReplays)
    {
        Replays_Album_RemoveSelected(scene->replayAlbum);
        Replays_SetButtonPrompts(scene, "view", "back", "delete", "upload");
        scene->slotSelectMode = 0;
        scene->refreshAlbumLabels = 1;
    }
    return true;
}

// 0x8259BFB8
bool Replays_OnConfirmDeleteNo(void* context, Profile*)
{
    auto* const scene = static_cast<Replays*>(context);
    if (scene->state == kStateFriends)
        scene->refreshFriendsLabels = 1;
    else if (scene->state == kStateMyReplays)
        Replays_SetButtonPrompts(scene, "view", "back", "delete", "upload");
    scene->slotSelectMode = 0;
    return true;
}

// 0x8259C038. Asks for a storage device, while the scene is up.
bool Player_LoadSave_wrapper_8259C038(void* scene, Profile* owner)
{
    if (g_isReplayAlbumOpen)
        Player_LoadSave(owner, 1, Player_LoadSave_wrapper_callback_8259C088, reinterpret_cast<uintptr_t>(scene), 0);
    return true;
}

// 0x8259C088
void Player_LoadSave_wrapper_callback_8259C088(uintptr_t context, Profile* profile)
{
    if (!g_isReplayAlbumOpen)
        return;
    auto* const scene = reinterpret_cast<Replays*>(context);
    if (Profile_FindLocal_wrapper(profile))
        Player_util_8259BE68(scene);
    else
        UsesStr_replays(scene, kStateFriends, 0);
}

// 0x8259C0E8
bool UsesStr_replays_callback(void* scene, Profile*)
{
    if (g_isReplayAlbumOpen)
        UsesStr_replays(static_cast<Replays*>(scene), kStateFriends, 0);
    return true;
}

// 0x8259C128
void Replays_OnReplayTitleEntered(bool ok, void* scene)
{
    UsesStr_replays(static_cast<Replays*>(scene), ok ? kStateVerify : kStateMyReplays, 0);
}

// 0x8259C188
bool Replays_ShowReplayTitleKeyboard(void* context, Profile*)
{
    auto* const scene = static_cast<Replays*>(context);
    Profile* const owner = Owner(scene);
    char16_t title[kTextSize];
    char16_t description[kTextSize];
    LocTextReader_Get(&scene->locText, "pause_inputreplaytitle", title, kTextSize, 0);
    LocTextReader_Get(&scene->locText, "pause_inputreplayboxtitle", description, kTextSize, 0);
    SystemUI_ShowKeyboard(owner, scene->keyboardText, title, description, scene->keyboardText, kTextSize,
                          Replays_OnReplayTitleEntered, scene);
    return true;
}

// 0x8259C230
bool Replays_OnConfirmDownloadYes(void* scene, Profile*)
{
    UsesStr_replays(static_cast<Replays*>(scene), kStateDownloading, 0);
    return true;
}

// 0x8259C260
bool Replays_OnConfirmDownloadNo(void* scene, Profile*)
{
    static_cast<Replays*>(scene)->refreshFriendsLabels = 1;
    return true;
}

// 0x8259C278
bool Replays_OnCancelUploadConfirmed(void* scene, Profile*)
{
    ReplayAlbum* const album = ReplayAlbum_Get();
    if (album->ContentUpload::isUploading)
        ContentUpload_CancelUpload(album);
    if (album->ContentListing::isListing)
        ContentListing_CancelQuery(album);
    PlaySound(kBackSound);
    UsesStr_replays(static_cast<Replays*>(scene), kStateMyReplays, 0);
    return true;
}

// 0x8259C300
bool Replays_RestoreUploadPrompts(void* context, Profile*)
{
    auto* const scene = static_cast<Replays*>(context);
    if (scene->state == kStateUploading)
        Replays_SetButtonPrompts(scene, "upload", "back", "mpfrontend_gamercard", nullptr);
    else if (scene->state == kStateSearchOutbox)
        Replays_SetButtonPrompts(scene, "view", "back", "delete", "send");
    return true;
}

// 0x8259C378. The cinema is full: pick a slot to save over.
bool UsesStr_replays_callback_8259C378(void* context, Profile*)
{
    auto* const scene = static_cast<Replays*>(context);
    if (scene->picksSaveSlot)
    {
        XuiElementSetShow(scene->object, 1);
        Replays_SetLocTextLabel(scene, &scene->subtitleText, u"");
        Replays_SetLocTextLabel(scene, &scene->secondSubtitleText, u"");
    }
    UsesStr_replays(scene, kStateMyReplays, 1);
    return true;
}

// 0x8259C400
bool UsesStr_replays_callback_8259C400(void* context, Profile*)
{
    auto* const scene = static_cast<Replays*>(context);
    if (scene->picksSaveSlot)
    {
        if (scene->pickedEntry)
            *scene->pickedEntry = -1;
        Common_util_823B36D0(scene);
    }
    else
    {
        UsesStr_replays(scene, kStateFriends, 0);
    }
    return true;
}

// 0x8259C458. Overwrite confirmed: the picked entry goes back to the opener, else the save goes over it.
bool UsesStr_replays_callback_8259C458(void* context, Profile*)
{
    auto* const scene = static_cast<Replays*>(context);
    if (scene->picksSaveSlot)
    {
        if (scene->pickedEntry)
            *scene->pickedEntry = AlbumData(Class82156DB0_util_823B2038(scene->replayAlbum))->entry;
        Common_util_823B36D0(scene);
    }
    else
    {
        UsesStr_replays(scene, kStateSaving, 1);
    }
    return true;
}

// 0x8259C4D0
bool UsesStr_replays_callback_8259C4D0(void* scene, Profile*)
{
    UsesStr_replays(static_cast<Replays*>(scene), kStateMyReplays, 1);
    return true;
}

// 0x8259C500. The outbox is listed: with a free slot the friends are offered, else a slot to replace.
void UsesStr_replays_callback_8259C500(bool ok, void* scene, int32_t)
{
    int32_t state = kStateSearchOutboxFailed;
    if (ok)
    {
        const ReplayAlbum* const outbox = ReplayAlbum_Get();
        const bool room = outbox->ContentListing::isListing ||
                          static_cast<int32_t>(outbox->ContentListing::totalEntries) < static_cast<int32_t>(kOutboxSlots);
        state = room ? kStateUpload : kStateOutboxFull;
    }
    UsesStr_replays(static_cast<Replays*>(scene), state, 0);
}

// 0x8259C570
void UsesStr_replays_confirmdelete_callback_8259C570(bool ok, void* scene, int32_t error)
{
    if (!ok)
        UsesStr_replays(static_cast<Replays*>(scene), error == kNoDlcError ? kStatePlayFailedNoDlc : kStatePlayFailed,
                        0);
}

// 0x8259C5A0
bool UsesStr_replays_callback_8259C5A0(void* scene, Profile*)
{
    UsesStr_replays(static_cast<Replays*>(scene), kStateChooseSlot, 0);
    return true;
}

// 0x8259C5D0. The outbox slot picked is emptied before the upload; cancel goes back to the album.
int32_t UsesStr_replays_callback_8259C5D0(void* context, int32_t button, int32_t index, Profile* player)
{
    auto* const scene = static_cast<Replays*>(context);
    if (button == 0)
    {
        XuiElementSetShow(scene->object, 1);
        ReplayAlbum* const outbox = ReplayAlbum_Get();
        const uint32_t task = static_cast<ContentListing*>(outbox)->vf3(static_cast<uint32_t>(index));
        if (!Group824A79A0(static_cast<ReplayDeleteRequest*>(outbox), player, task, UsesStr_replays_callback_8259C808,
                           scene))
            UsesStr_replays(scene, kStateUploadFailed, 0);
        return 1;
    }
    if (button == 1)
    {
        XuiElementSetShow(scene->object, 1);
        UsesStr_replays(scene, kStateMyReplays, 0);
        return 1;
    }
    return 0;
}

// 0x8259C680. An outbox slot's line: the friend it went to, then its date. The Xbox leaves the date unset while listing.
int32_t UsesStr_replays_callback_8259C680(void* context, int32_t index, Profile*, char16_t* out, int32_t capacity)
{
    auto* const scene = static_cast<Replays*>(context);
    const ReplayAlbum* const outbox = ReplayAlbum_Get();
    char name[kNameSize] = "?";
    XSystemTime date{};
    uint64_t xuid = 0;
    if (!outbox->ContentListing::isListing)
    {
        const auto* const entry = reinterpret_cast<const uint8_t*>(&outbox->outboxEntries[index]);
        WString_ToAscii(name, reinterpret_cast<const char16_t*>(entry + kOutboxNameOffset), kNameSize);
        date = outbox->outboxEntries[index].date;
        std::memcpy(&xuid, entry + kOutboxXuidOffset, sizeof(xuid));
    }
    FindFriendName(scene->uploadList, xuid, name);
    WString_Printf(out, static_cast<size_t>(capacity), u"%hs - %d/%d/%d %d:%d:%d\n", name, date.day, date.month,
                   date.year, date.hour, date.minute, date.second);
    return 1;
}

// 0x8259C808
void UsesStr_replays_callback_8259C808(bool ok, void* scene, int32_t)
{
    UsesStr_replays(static_cast<Replays*>(scene), ok ? kStateUpload : kStateUploadFailed, 0);
}

// 0x8259C830
bool UsesStr_replays_callback_8259C830(void* scene, Profile*)
{
    UsesStr_replays(static_cast<Replays*>(scene), kStateMyReplays, 0);
    return true;
}

// 0x8259C860
bool UsesStr_replays_callback_8259C860(void* scene, Profile*)
{
    UsesStr_replays(static_cast<Replays*>(scene), kStateMenu, 0);
    return true;
}

// 0x8259C890. Opens the marketplace for the missing content, unless a sign-out is pending.
bool UsesStr_replays_callback_8259C890(void* scene, Profile* owner)
{
    if (!g_isSignOutPending && owner->isAlive)
    {
        g_marketplaceRequest = MarketplaceRequest{owner, 0, -1, 0, -1};
        if (g_systemUIState != kSystemUIMarketplace)
            SystemUI_SetState(kSystemUIMarketplace);
    }
    UsesStr_replays(static_cast<Replays*>(scene), kStateMenu, 0);
    return true;
}

// 0x8259C920
bool UsesStr_replays_callback_8259C920(void* scene, Profile*)
{
    UsesStr_replays(static_cast<Replays*>(scene), kStateFriends, 0);
    return true;
}

// 0x8259C950. The box is the first player's, with the text from the in-game or the frontend loctext.
void Replays_ShowMessageBox(Replays* scene, const char* key, MessageBoxCallback callback, bool ingame)
{
    char16_t text[kTextSize];
    if (ingame)
        GameText_GetIngame(key, text, kTextSize, 1);
    else
        GetText(scene, key, text);
    MessageBox_ShowOneButton(g_session.players[0], scene, text, "continue", callback, scene);
}

// 0x8259C9E8. The album's buttons for the current slot; while it loads, or out of the album, they're blank.
void Replays_UpdateAlbumPrompts(Replays* scene, int32_t state, int32_t slotSelectMode)
{
    if (state != kStateMyReplays)
        return;
    if (scene->replayAlbum->loadsInFlight.load() > 0 || scene->state != kStateMyReplays)
    {
        Replays_SetButtonPrompts(scene, "", "", "", "");
        return;
    }
    if (slotSelectMode == 1)
    {
        Replays_SetButtonPrompts(scene, "select", "back", nullptr, nullptr);
        return;
    }
    const ReplayAlbumItem* const data = CurrentAlbumItem(scene->replayAlbum);
    if (data && data->thumbnailMade)
        Replays_SetButtonPrompts(scene, "view", "back", "delete", "send");
    else if (data && data->isCorrupt)
        Replays_SetButtonPrompts(scene, "", "back", "delete", "");
    else
        Replays_SetButtonPrompts(scene, "", "back", "", "");
}

// 0x8259CB60. "Friends' replays (n)", with "--" until they're counted.
void Replays_UpdateFriendsReplaysLabel(Replays* scene)
{
    char16_t name[kTextSize] = {};
    char16_t text[kTextSize] = {};
    GetText(scene, "replays_friendsreplays", name);
    if (scene->friendsReplayCount == -1)
        WString_Printf(text, kTextSize, u"%s (--)", name);
    else
        WString_Printf(text, kTextSize, u"%s (%d)", name, scene->friendsReplayCount);
    XuiControlSetText_Inline(scene->friendsReplaysButton, text);
}

// 0x8259CC30
void Replays_SetLocTextLabel(Replays* scene, void** element, const char16_t* key)
{
    char16_t text[kTextSize];
    const char16_t* shown = u"";
    if (WString_Length(key))
    {
        LocTextReader_Get(&scene->locText, ReplaysKey(key).c_str(), text, kTextSize, 1);
        shown = text;
    }
    Common_util_82A25780(*element, shown);
}

// 0x8259CCB8
void Replays_OnFriendReplayCount(bool ok, void* context, uint32_t count, int32_t)
{
    auto* const scene = static_cast<Replays*>(context);
    scene->friendsReplayCount = ok ? static_cast<int32_t>(count) : 0;
    Replays_UpdateFriendsReplaysLabel(scene);
}

// 0x8259CCD8
void Replays_RegisterClasses()
{
    struct ClassEntry
    {
        const char16_t* name;
        const char16_t* base;
        int32_t (*create)(void* object, void** instance);
        int32_t (*destroy)(void* instance);
        void** listClass;
        void** baseClass;
    };
    const ClassEntry entries[] = {
        {u"Replays", u"XuiScene", Replays_CreateInstance, XuiCppScene_DestroyInstance, &g_replaysClass,
         &g_replaysBaseClass},
        {u"Replays_Album", u"XuiList", Replays_Album_CreateInstance, XuiCppList_DestroyInstance, &g_replaysAlbumClass,
         &g_replaysAlbumBaseClass},
        {u"Replays_Upload", u"XuiList", Replays_Upload_CreateInstance, XuiCppList_DestroyInstance, &g_replaysUploadClass,
         &g_replaysUploadBaseClass},
        {u"Replays_Friends", u"XuiList", Replays_Friends_CreateInstance, XuiCppList_DestroyInstance, &g_replaysFriendsClass,
         &g_replaysFriendsBaseClass},
    };
    for (const ClassEntry& entry : entries)
    {
        XuiClassInfo info{};
        info.name = entry.name;
        info.baseName = entry.base;
        info.objectProc = XuiCpp_ObjectProc;
        info.create = entry.create;
        info.destroy = entry.destroy;
        void* handle = nullptr;
        XuiRegisterClass(&info, &handle);
        *entry.listClass = XuiFindClass(entry.name);
        *entry.baseClass = XuiFindClass(entry.base);
    }
}

// 0x8259CF10
Replays_Album::Replays_Album()
{
    album = ReplayAlbum_Get();
    items = Array_Create(sizeof(ReplayAlbumItem*), 30);
    AssetId id = 0;
    corruptTexture = NamedAssets_Find("photosandvideostex_corrupt", &id) ? Asset_Get(&id, 0) : nullptr;
}

// 0x8259CFF0 is the deleting form. Waits for the album's loads, then frees the items.
Replays_Album::~Replays_Album()
{
    while (loadsInFlight.load() > 0)
        LoadingScreen_KeepAlive();
    ReplayAlbum_Update(album, true);
    if (replayAsset)
    {
        Asset_Release(replayAsset);
        replayAsset = nullptr;
    }
    if (items)
    {
        Replays_Album_ClearItems(this);
        Mem_Free(items);
        items = nullptr;
    }
    savedCount = 0;
    filledCount = 0;
    itemCount = 0;
    pageStart = 0;
    if (corruptTexture)
        Asset_Release(corruptTexture);
}

// The vtable holds XuiClassList_vf1_wrapper itself here.
int32_t Replays_Album::HandleMessage(XuiMessage* message)
{
    return XuiClassList_vf1_wrapper(this, message);
}

// 0x8259D0B8
void Replays_Album_ClearItems(Replays_Album* list)
{
    const int32_t count = ItemCount(list);
    for (int32_t i = 0; i < count; ++i)
    {
        GameListItem* const item = list->Item(i);
        if (item->columns[0].image)
            ListItem_ClearImage(XuiSend_XM_2009(list->object, i), item, 0);
        item->userData = nullptr;
    }
    DeleteAllItems(list);
    for (uint32_t i = 0; i < Array_Count(list->items); ++i)
    {
        auto** const slot = static_cast<ReplayAlbumItem**>(Array_At(list->items, i));
        if (ReplayAlbumItem* const data = *slot)
        {
            if (data->thumbnail)
            {
                Resource_UnbindAndRelease(&data->thumbnail);
                data->thumbnail = nullptr;
            }
            if (data->thumbnailData)
            {
                Mem_Free(data->thumbnailData);
                data->thumbnailData = nullptr;
            }
            delete data;
            *slot = nullptr;
        }
    }
    list->items->end = list->items->begin;
}

// 0x8259D1F8. Starts over from the album's saved replays; every slot gets an item.
int32_t Replays_Album_Refresh(Replays_Album* list)
{
    list->thumbnailsPending = 0;
    if (Array_Count(list->items))
        Replays_Album_ClearItems(list);
    list->pageStart = 0;
    ReplayAlbum_FindSaved(list->album);
    list->savedCount = static_cast<int32_t>(Array_Count(list->album->SaveSlotAlbum::usedSlots));
    list->filledCount = list->savedCount;
    list->itemCount = static_cast<int32_t>(list->album->SaveSlotAlbum::slotCount);
    if (list->itemCount > 0)
    {
        Common_util_823B2130(list, list->itemCount);
        return 1;
    }
    return 0;
}

// 0x8259D2A0. Starts a picked replay once the album's loads are in, else hands the page's items their thumbnails.
void Replays_Album_Update(Replays_Album* list)
{
    if (list->loadsInFlight.load() > 0)
    {
        if (!list->blocksInput)
            list->blocksInput = 1;
        return;
    }
    if (!list->blocksInput)
        return;
    if (list->isLoadingReplay)
    {
        if (list->replayAsset)
        {
            int32_t error = 0;
            if (!Replay_StartPlayback(g_uiWorld, list->replayAsset, Asset_GetSize(list->replayAsset), nullptr, 0, list->onPlaybackEnd,
                                      list->playbackEndContext, &error))
                list->onPlayFailed(false, list->playFailedContext, error);
            Asset_Release(list->replayAsset);
            list->replayAsset = nullptr;
        }
        else
        {
            list->onPlayFailed(false, list->playFailedContext, 0);
        }
        list->isLoadingReplay = 0;
        list->blocksInput = 0;
        return;
    }
    if (!list->thumbnailsRequested)
    {
        const int32_t end = std::min(list->pageStart + kAlbumPageSize, list->itemCount);
        for (int32_t i = list->pageStart; i < end; ++i)
        {
            GameListItem* const item = list->Item(i);
            ReplayAlbumItem* const data = AlbumData(item);
            if (data->thumbnailMade || (data->infoLoadState != kLoadDone && data->infoLoadState != kLoadFailed) ||
                (data->thumbnailLoadState != kLoadDone && data->thumbnailLoadState != kLoadFailed))
                continue;
            if (item->columns[0].image)
                ListItem_ClearImage(XuiSend_XM_2009(list->object, i), item, 0);
            ++list->thumbnailsPending;
            ListItem_SetImageCallback(item, 0, ReplayAlbumItem_GetTexture, data, ReplayAlbumItem_ReleaseTexture);
        }
        list->thumbnailsRequested = 1;
    }
    if (list->thumbnailsRequested && list->thumbnailsPending <= 0)
    {
        list->thumbnailsPending = 0;
        list->thumbnailsRequested = 0;
        list->blocksInput = 0;
    }
}

// 0x8259D4A0. The page is 6 items; leaving it loads the next page's slots.
int32_t Replays_Album_ScrollPage(Replays_Album* list, int32_t index)
{
    const int32_t first = list->pageStart;
    if (index >= first && index < first + kAlbumPageSize)
        return 0;
    list->pageStart = index < first ? first - kAlbumPageSize : first + kAlbumPageSize;
    XuiList_util(list->object, list->pageStart);
    const int32_t end = std::min(list->pageStart + kAlbumPageSize, list->itemCount);
    for (int32_t i = list->pageStart; i < end; ++i)
        Replays_Album_LoadItem(list, list->Item(i));
    return 0;
}

// 0x8259D560. Slots past the saved replays name no entry.
int32_t Replays_Album::vf10(int32_t index, GameListItem* item)
{
    auto* const data = new ReplayAlbumItem();
    *static_cast<ReplayAlbumItem**>(Array_Push(&items)) = data;
    data->entry = index >= filledCount ? -1 : index;
    data->isCorrupt = 0;
    data->thumbnailMade = 0;
    data->infoLoadState = 0;
    data->thumbnailLoadState = 0;
    data->thumbnailSize = kThumbnailCapacity;
    data->thumbnailData = nullptr;
    data->thumbnail = nullptr;
    data->list = this;
    item->userData = data;
    Replays_Album_LoadItem(this, item);
    return 1;
}

// The vtable holds Get32_28 itself here.
int32_t Replays_Album::vf12()
{
    return itemCount;
}

// 0x8259D608. Deletes the replay's slot and closes the gap, loading the slot that moves onto the page.
void Replays_Album_RemoveSelected(Replays_Album* list)
{
    GameListItem* const item = Class82156DB0_util_823B2038(list);
    const int32_t index = XuiSend_XM_2007(list->object);
    ReplayAlbumItem* const data = AlbumData(item);
    const int32_t entry = data->entry;
    ListItem_ClearImage(XuiSend_XM_2009(list->object, index), item, 0);
    item->userData = nullptr;
    list->isInserting = 1;
    Common_util_823B1758(list->object, index, 1);
    list->isInserting = 0;
    list->itemCount = ItemCount(list);
    for (uint32_t i = 0; i < Array_Count(list->items);)
    {
        void* const slot = Array_At(list->items, i);
        if (*static_cast<ReplayAlbumItem**>(slot) == data)
            Array_RemoveElement(list->items, slot);
        else
            ++i;
    }
    delete data;

    ReplayAlbum* const album = list->album;
    AssetId id = 0;
    if (SaveSlotAlbum_GetEntryAssetId(album, static_cast<uint32_t>(entry), &id, nullptr, 0))
        Group8228F978(&id, g_session.players[0]);
    ReplayAlbum_FindSaved(album);
    list->savedCount = static_cast<int32_t>(Array_Count(album->SaveSlotAlbum::usedSlots));
    list->filledCount = list->savedCount;
    for (int32_t i = index; i < list->itemCount; ++i)
    {
        if (ReplayAlbumItem* const moved = AlbumData(list->Item(i)); moved && moved->entry > -1)
            --moved->entry;
    }
    list->isInserting = 1;
    XuiCommonList_util(list->object, ItemCount(list), 1);
    list->isInserting = 0;
    list->itemCount = ItemCount(list);
    Common_util_82570CA0(list->object, list->pageStart);
    XuiList_util(list->object, list->pageStart);
    if (list->pageStart + 5 < list->itemCount)
        Replays_Album_LoadItem(list, list->Item(list->pageStart + 5));
}

// 0x8259D828. Loads the replay on the album's worker; Replays_Album_Update starts it once it's in.
bool Replays_Album_LoadSelectedForPlayback(Replays_Album* list, Replays* scene)
{
    Profile* const owner = ListOwner(list);
    GameListItem* const item = Class82156DB0_util_823B2038(list);
    if (!item)
        return false;
    const ReplayAlbumItem* const data = AlbumData(item);
    if (!data || data->entry < 0)
        return false;
    AssetId id = 0;
    if (!SaveSlotAlbum_GetEntryAssetId(data->list->album, static_cast<uint32_t>(data->entry), &id, nullptr, 0))
        return false;
    list->onPlaybackEnd = Level_LoadScene_g_unknownWorldState;
    list->onPlayFailed = UsesStr_replays_confirmdelete_callback_8259C570;
    list->playbackEndContext = nullptr;
    list->playFailedContext = scene;
    ++list->loadsInFlight;
    list->isLoadingReplay = 1;
    if (!list->blocksInput)
        list->blocksInput = 1;
    return Storage_LoadAssetAsync(&id, nullptr, Replays_Album_OnReplayAssetLoaded, list, owner, false);
}

// 0x8259D948. Reads the slot's title and date, then loads its info and thumbnail on the album's worker.
void Replays_Album_LoadItem(Replays_Album* list, GameListItem* item)
{
    ReplayAlbumItem* const data = AlbumData(item);
    if (!data || data->entry < 0)
        return;
    if (data->thumbnailData)
    {
        std::memset(data->thumbnailData, 0, kThumbnailCapacity);
    }
    else
    {
        data->thumbnailData = Mem_Alloc(kThumbnailCapacity);
        data->thumbnailSize = kThumbnailCapacity;
    }
    const auto entry = static_cast<uint32_t>(data->entry);
    ReplayAlbum_GetEntryInfo(list->album, entry, nullptr, 0, data->title, kTitleSize, &data->date, nullptr, nullptr);
    // Port only: a load can be in before the next update, which on the Xbox always sees it run and then sets this.
    list->blocksInput = 1;
    data->infoLoadState = kLoadRunning;
    ++list->loadsInFlight;
    if (!list->album->vf2(entry, ReplayAlbumItem_OnInfoLoaded, data))
        data->infoLoadState = kLoadFailed;
    data->thumbnailLoadState = kLoadRunning;
    ++list->loadsInFlight;
    if (!Class82157E70_util_824A3200(list->album, entry, data->thumbnailData, &data->thumbnailSize, ReplayAlbumItem_OnDataLoaded, data))
    {
        data->thumbnailLoadState = kLoadFailed;
        if (data->thumbnailData)
        {
            Mem_Free(data->thumbnailData);
            data->thumbnailData = nullptr;
        }
    }
}

// 0x8259DAA0. Makes the thumbnail once both loads are in; a failed one shows the corrupt picture.
D3DTexture* ReplayAlbumItem_GetTexture(void* context)
{
    auto* const data = static_cast<ReplayAlbumItem*>(context);
    Replays_Album* const list = data->list;
    D3DTexture* texture = nullptr;
    if (list->loadsInFlight.load() > 0 || data->entry < 0)
        return nullptr;
    --list->thumbnailsPending;
    int32_t result = 0;
    if (data->infoLoadState == kLoadDone && data->thumbnailLoadState == kLoadDone)
    {
        if (!data->thumbnailData)
            return nullptr;
        result = Class82157F48_util_827018E0(g_device, data->thumbnailData, kThumbnailCapacity, &texture);
        data->isCorrupt = 0;
        data->thumbnailMade = 1;
        data->thumbnail = texture;
        if (!texture)
        {
            Mem_Free(data->thumbnailData);
            data->thumbnailData = nullptr;
        }
    }
    else if (data->infoLoadState == kLoadFailed || data->thumbnailLoadState == kLoadFailed)
    {
        result = kCorruptResult;
    }
    else
    {
        return nullptr;
    }
    if (result < 0)
    {
        if (list->corruptTexture)
            TextureResource_D3DTexture(static_cast<const TextureAsset*>(list->corruptTexture), &texture);
        data->isCorrupt = 1;
        data->thumbnailMade = 0;
        data->infoLoadState = 0;
        data->thumbnailLoadState = 0;
    }
    return texture;
}

// 0x8259DBC8
void ReplayAlbumItem_ReleaseTexture(void* context)
{
    auto* const data = static_cast<ReplayAlbumItem*>(context);
    if (data->thumbnail)
    {
        Resource_UnbindAndRelease(&data->thumbnail);
        data->thumbnail = nullptr;
    }
    if (data->thumbnailData)
    {
        Mem_Free(data->thumbnailData);
        data->thumbnailData = nullptr;
    }
    data->thumbnailMade = 0;
    data->infoLoadState = 0;
    data->thumbnailLoadState = 0;
}

// 0x8259DC20
void ReplayAlbumItem_OnInfoLoaded(void* context, ReplayAlbum_FB8B8_04* result)
{
    auto* const data = static_cast<ReplayAlbumItem*>(context);
    if (result->succeeded)
    {
        data->gameAsset = result->gameAsset;
        data->result = result->gameResult;
        data->isOwnReplay = result->isOwnReplay;
        data->isGameReplay = result->isGameReplay;
        data->rating = result->place;
        data->infoLoadState = kLoadDone;
    }
    else
    {
        data->infoLoadState = kLoadFailed;
    }
    --data->list->loadsInFlight;
}

// 0x8259DC98
void ReplayAlbumItem_OnDataLoaded(IoResult* result, void* context)
{
    auto* const data = static_cast<ReplayAlbumItem*>(context);
    data->thumbnailLoadState = result->status.load() == 0 ? kLoadDone : kLoadFailed;
    --data->list->loadsInFlight;
}

// 0x8259DCE0
void Replays_Album_OnReplayAssetLoaded(IoResult* result, void* context)
{
    auto* const list = static_cast<Replays_Album*>(context);
    list->replayAsset = result->status.load() ? nullptr : result->buffer.load();
    --list->loadsInFlight;
}

// 0x8259DD28
Replays_Friends::Replays_Friends()
{
    NamedAssets_Find("downloaded_indicator", &downloadedIcon);
    share = ReplayShare_Get();
    album = ReplayAlbum_Get();
    items = Array_Create(sizeof(ReplayFriendsItem*), 20);
    AssetId id = 0;
    corruptTexture = NamedAssets_Find("photosandvideostex_corrupt", &id) ? Asset_Get(&id, 0) : nullptr;
}

// 0x8259DE20 is the deleting form. Waits out a save, then frees the items.
Replays_Friends::~Replays_Friends()
{
    while (savingEntry > -1)
    {
        LoadingScreen_KeepAlive();
        ReplayAlbum_Update(album, false);
    }
    totalCount = 0;
    listedCount = 0;
    itemCount = 0;
    pageStart = 0;
    firstRequested = 0;
    pageListed = 0;
    if (items)
    {
        Replays_Friends_ClearItems(this);
        Mem_Free(items);
        items = nullptr;
    }
    if (corruptTexture)
        Asset_Release(corruptTexture);
}

// The vtable holds XuiClassList_vf1_wrapper itself here.
int32_t Replays_Friends::HandleMessage(XuiMessage* message)
{
    return XuiClassList_vf1_wrapper(this, message);
}

// 0x8259DED8. Only the downloaded mark's column is let go of; the thumbnails go with their items.
void Replays_Friends_ClearItems(Replays_Friends* list)
{
    list->blocksInput = 0;
    const int32_t count = ItemCount(list);
    for (int32_t i = 0; i < count; ++i)
    {
        GameListItem* const item = list->Item(i);
        if (item->columns[3].image)
            ListItem_ClearImage(XuiSend_XM_2009(list->object, i), item, 3);
        item->userData = nullptr;
    }
    DeleteAllItems(list);
    for (uint32_t i = 0; i < Array_Count(list->items); ++i)
    {
        auto** const slot = static_cast<ReplayFriendsItem**>(Array_At(list->items, i));
        if (ReplayFriendsItem* const data = *slot)
        {
            if (data->thumbnail)
            {
                Resource_UnbindAndRelease(&data->thumbnail);
                data->thumbnail = nullptr;
            }
            if (data->thumbnailData)
            {
                Mem_Free(data->thumbnailData);
                data->thumbnailData = nullptr;
            }
            delete data;
            *slot = nullptr;
        }
    }
    list->items->end = list->items->begin;
}

// 0x8259E020. Asks the service for a page; reset starts the list over and lists the friends again.
bool Replays_Friends_BeginQuery(Replays_Friends* list, int32_t reset)
{
    Profile* const owner = UserProfile(static_cast<uint8_t>(list->userIndex));
    list->restartsList = reset;
    list->itemFilled = 0;
    list->pageListed = 0;
    list->listingFailed = 0;
    list->downloadFailed = 0;
    list->replayPlayed = 0;
    if (reset)
    {
        if (Array_Count(list->items))
            Replays_Friends_ClearItems(list);
        list->totalCount = 0;
        list->downloadedItem = -1;
        list->listedCount = 0;
        list->itemCount = 0;
        list->pageStart = 0;
        list->firstRequested = 0;
        if (list->uploadList)
            ReenumerateFriends(list->uploadList);
    }
    else
    {
        Replays_Friends_ClearPageText(list);
    }
    list->blocksInput = 1;
    return Class8215BD30_util(list->share, owner, nullptr, static_cast<uint32_t>(list->firstRequested), kFriendsPageSize,
                              Replays_Friends_OnQueryDone, list);
}

// 0x8259E150. A fresh listing refills the list; a page's refills its items.
void Replays_Friends_OnQueryDone(bool ok, void* context, int32_t)
{
    auto* const list = static_cast<Replays_Friends*>(context);
    list->blocksInput = 0;
    if (!ok)
    {
        list->listingFailed = 1;
        return;
    }
    list->pageListed = 1;
    list->textsDirty = 1;
    const ReplayShare* const share = list->share;
    if (list->restartsList)
    {
        list->restartsList = 0;
        if (Array_Count(list->items))
            Replays_Friends_ClearItems(list);
        list->pageStart = 0;
        list->totalCount = share->isListing ? 0 : static_cast<int32_t>(share->ContentListing::totalEntries);
        list->listedCount = static_cast<int32_t>(share->listedEnd);
        list->itemCount = list->listedCount;
        if (list->itemCount > 0)
            Common_util_823B2130(list, list->itemCount);
        if (list->vf12() > 0)
            XuiSend_XM_CONTROL_SET_ENABLE(list->object, 1);
        XuiElementSetShow(list->object, 1);
        Common_util_82570CA0(list->object, 0);
        j_XuiElementSetUserFocus(list->object, static_cast<uint8_t>(list->userIndex));
        return;
    }
    list->totalCount = share->isListing ? 0 : static_cast<int32_t>(share->ContentListing::totalEntries);
    for (int32_t i = list->pageStart; i < list->pageStart + kFriendsPageSize; ++i)
        list->vf10(i, list->Item(i));
}

// 0x8259E2D8. The page is 3 items; it moves only once its items are in, then asks for the new page.
int32_t Replays_Friends_ScrollPage(Replays_Friends* list, int32_t index, int32_t old)
{
    const int32_t first = list->pageStart;
    if (index >= first && index < first + kFriendsPageSize)
        return 0;
    bool ready = list->pageListed && list->downloadingItem < 0;
    const int32_t end = first + std::min(list->totalCount, kFriendsPageSize);
    for (int32_t i = first; ready && i < end; ++i)
    {
        const ReplayFriendsItem* const data = FriendsData(list->Item(i));
        ready = data && (data->thumbnailMade || data->isCorrupt);
    }
    if (!ready)
    {
        Common_util_82570CA0(list->object, old);
        return 0;
    }
    const int32_t last = list->listedCount - kFriendsPageSize;
    if (index < first)
        list->pageStart = std::max(std::min(first - kFriendsPageSize, last), 0);
    else
        list->pageStart = std::max(std::min(first + kFriendsPageSize, last), 0);
    XuiList_util(list->object, list->pageStart);
    list->firstRequested = list->pageStart;

    Profile* const owner = UserProfile(static_cast<uint8_t>(list->userIndex));
    list->restartsList = 0;
    list->itemFilled = 0;
    list->pageListed = 0;
    list->listingFailed = 0;
    list->downloadFailed = 0;
    list->replayPlayed = 0;
    Replays_Friends_ClearPageText(list);
    list->blocksInput = 1;
    Class8215BD30_util(list->share, owner, nullptr, static_cast<uint32_t>(list->firstRequested), kFriendsPageSize,
                       Replays_Friends_OnQueryDone, list);
    return 0;
}

// 0x8259E4A8. Once the page's items are in: each sender's name, its date and the downloaded mark.
void Replays_Friends_RefreshItemText(Replays_Friends* list)
{
    if (!list->textsDirty)
        return;
    const int32_t first = list->pageStart;
    const int32_t end = first + std::min(list->totalCount, kFriendsPageSize);
    for (int32_t i = first; i < end; ++i)
    {
        const ReplayFriendsItem* const data = FriendsData(list->Item(i));
        if (!data || (!data->thumbnailMade && !data->isCorrupt))
            return;
    }
    char16_t text[kTextSize];
    for (int32_t i = first; i < end; ++i)
    {
        GameListItem* const item = list->Item(i);
        const ReplayFriendsItem* const data = FriendsData(item);
        if (data->thumbnailMade)
        {
            if (list->uploadList && data->senderXuid)
            {
                char name[kNameSize] = "?";
                name[0] = '\0';
                FindFriendName(list->uploadList, data->senderXuid, name);
                WString_Printf(text, 32, u"%hs", name);
                ListItem_SetText(item, 1, text);
            }
            FormatDateTime(data->date, text);
            ListItem_SetText(item, 2, text);
            if (data->isDownloaded && !item->columns[3].image)
            {
                if (list->downloadedItem < 0)
                    list->downloadedItem = i;
                ListItem_SetImageAsset(item, 3, &list->downloadedIcon);
            }
        }
        else if (data->isCorrupt && list->locText)
        {
            LocTextReader_Get(list->locText, "replays_corrupt", text, kTextSize, 1);
            ListItem_SetText(item, 2, text);
        }
    }
    list->textsDirty = 0;
}

// 0x8259E778. Only the listed page's items name an entry; an item keeps its data, dropping its pictures.
int32_t Replays_Friends::vf10(int32_t index, GameListItem* item)
{
    ReplayFriendsItem* data = FriendsData(item);
    if (data)
    {
        ListItem_ClearImage(XuiSend_XM_2009(object, index), item, 0);
        if (item->columns[3].image)
            ListItem_ClearImage(XuiSend_XM_2009(object, index), item, 3);
    }
    else
    {
        data = new ReplayFriendsItem();
        *static_cast<ReplayFriendsItem**>(Array_Push(&items)) = data;
    }
    data->entry = -1;
    data->isCorrupt = 0;
    data->thumbnailMade = 0;
    data->thumbnailData = nullptr;
    data->thumbnail = nullptr;
    data->list = this;
    if (pageListed && index >= pageStart && index < pageStart + std::min(totalCount, kFriendsPageSize))
        data->entry = index - pageStart;
    item->userData = data;
    ListItem_SetImageCallback(item, 0, ReplayFriendsItem_GetTexture, data, ReplayFriendsItem_ReleaseTexture);
    itemFilled = 1;
    return 1;
}

// The vtable holds Get32_28 itself here.
int32_t Replays_Friends::vf12()
{
    return itemCount;
}

// 0x8259E8A0
bool Class82157E70_util_8259E8A0(Replays_Friends* list)
{
    GameListItem* const item = Class82156DB0_util_823B2038(list);
    if (!item)
        return false;
    const ReplayFriendsItem* const data = FriendsData(item);
    if (!data || data->entry < 0)
        return false;
    uint32_t info[8] = {};
    const uint32_t task = list->share->vf3(static_cast<uint32_t>(data->entry));
    return Class82157F48_util_82BF7320(task, info) >= 0 && info[2] == kTransferDone;
}

// 0x8259E938. The Xbox keeps the size and the error in one slot, so a replay that starts gives back its size.
int32_t Replays_Friends_PlaySelected(Replays_Friends* list)
{
    const ReplayFriendsItem* const data = CurrentFriendsItem(list);
    list->replayPlayed = 1;
    ReplayShare* const share = list->share;
    void* replay = nullptr;
    uint32_t size = 0;
    if (!Class82156DB0_util_824A76B8(share, static_cast<uint32_t>(data->entry), &replay, &size))
        return 2;
    int32_t error = static_cast<int32_t>(size);
    share->onPlaybackEnd = Level_LoadScene_g_unknownWorldState;
    Replay_StartPlayback(g_uiWorld, replay, size, nullptr, 0, Level_LoadScene_g_unknownWorldState,
                         share->playbackEndData, &error);
    if (replay)
        Mem_Free(replay);
    return error;
}

// 0x8259E9F8. Downloads the current replay, taking the downloaded mark off the last one.
bool UsesStr_replays_helper_8259E9F8(Replays_Friends* list)
{
    const uint32_t count = Class82156DB0_util_82BF7258();
    for (uint32_t i = 0; i < count; ++i)
        Class82156DB0_util_82BF74D8(i);
    if (list->downloadedItem >= 0)
    {
        GameListItem* const item = list->Item(list->downloadedItem);
        if (item->columns[3].image)
            ListItem_ClearImage(XuiSend_XM_2009(list->object, list->downloadedItem), item, 3);
        FriendsData(item)->isDownloaded = 0;
    }
    const ReplayFriendsItem* const data = CurrentFriendsItem(list);
    list->downloadFailed = 0;
    list->downloadedItem = -1;
    list->downloadingItem = XuiSend_XM_2007(list->object);
    return Class82125114_util_824A74C8(list->share, static_cast<uint32_t>(data->entry), UsesStr_replays_callback_8259ECA8,
                                       list);
}

// 0x8259EAC0
void Replays_Friends_ClearPageText(Replays_Friends* list)
{
    for (int32_t i = list->pageStart; i < std::min(list->totalCount, kFriendsPageSize) + list->pageStart; ++i)
    {
        if (i >= list->itemCount)
            continue;
        GameListItem* const item = list->Item(i);
        ListItem_SetText(item, 1, u"");
        ListItem_SetText(item, 2, u"");
        if (item->columns[3].image)
            ListItem_ClearImage(XuiSend_XM_2009(list->object, i), item, 3);
    }
}

// 0x8259EB78. Drops the deleted replay's item.
void Replays_Friends_RemoveItem(Replays_Friends* list)
{
    const int32_t index = list->deletingItem;
    GameListItem* const item = list->Item(index);
    ReplayFriendsItem* const data = FriendsData(item);
    ListItem_ClearImage(XuiSend_XM_2009(list->object, index), item, 0);
    if (item->columns[3].image)
        ListItem_ClearImage(XuiSend_XM_2009(list->object, index), item, 3);
    item->userData = nullptr;
    list->isInserting = 1;
    Common_util_823B1758(list->object, index, 1);
    list->isInserting = 0;
    if (list->downloadedItem == index)
        list->downloadedItem = -1;
    for (uint32_t i = 0; i < Array_Count(list->items);)
    {
        void* const slot = Array_At(list->items, i);
        if (*static_cast<ReplayFriendsItem**>(slot) == data)
            Array_RemoveElement(list->items, slot);
        else
            ++i;
    }
    delete data;
}

// 0x8259EC68
void Replays_Friends_OnDeleteDone(bool ok, void* context, int32_t)
{
    auto* const list = static_cast<Replays_Friends*>(context);
    if (ok)
        Replays_Friends_RemoveItem(list);
    list->deletingItem = -1;
}

// 0x8259ECA8. A downloaded replay gets the mark.
void UsesStr_replays_callback_8259ECA8(bool ok, void* context, int32_t)
{
    auto* const list = static_cast<Replays_Friends*>(context);
    if (ok)
    {
        GameListItem* const item = list->Item(list->downloadingItem);
        FriendsData(item)->isDownloaded = 1;
        ListItem_SetImageAsset(item, 3, &list->downloadedIcon);
        list->downloadedItem = list->downloadingItem;
    }
    else
    {
        list->downloadedItem = -1;
        list->downloadFailed = 1;
    }
    list->downloadingItem = -1;
}

// 0x8259ED30
void UsesStr_Friend_Replay_callback_8259ED30(int32_t error, void* context)
{
    auto* const list = static_cast<Replays_Friends*>(context);
    list->saveError = error;
    list->savingEntry = -1;
}

// 0x8259ED40. Makes the thumbnail from the listing's entry; a bad one shows the corrupt picture and drops the entry.
D3DTexture* ReplayFriendsItem_GetTexture(void* context)
{
    auto* const data = static_cast<ReplayFriendsItem*>(context);
    Replays_Friends* const list = data->list;
    D3DTexture* texture = nullptr;
    uint32_t size = kThumbnailCapacity;
    int32_t result = 0;
    data->thumbnailData = Mem_Alloc(kThumbnailCapacity);
    if (data->entry >= 0 && data->entry < std::min(list->totalCount, kFriendsPageSize) &&
        Class82157F48_vf10_callback_helper(list->share, static_cast<uint32_t>(data->entry), &data->date, data->thumbnailData,
                                           &size, &data->isDownloaded, &data->senderXuid))
    {
        result = Class82157F48_util_827018E0(g_device, data->thumbnailData, kThumbnailCapacity, &texture);
        data->isCorrupt = 0;
        data->thumbnailMade = 1;
    }
    data->thumbnail = texture;
    if (!texture && data->thumbnailData)
    {
        Mem_Free(data->thumbnailData);
        data->thumbnailData = nullptr;
    }
    if (result < 0)
    {
        if (list->corruptTexture)
            TextureResource_D3DTexture(static_cast<const TextureAsset*>(list->corruptTexture), &texture);
        data->isCorrupt = 1;
        data->thumbnailMade = 0;
        data->entry = -1;
    }
    return texture;
}

// 0x8259EE58
void ReplayFriendsItem_ReleaseTexture(void* context)
{
    auto* const data = static_cast<ReplayFriendsItem*>(context);
    if (data->thumbnail)
    {
        Resource_UnbindAndRelease(&data->thumbnail);
        data->thumbnail = nullptr;
    }
    if (data->thumbnailData)
    {
        Mem_Free(data->thumbnailData);
        data->thumbnailData = nullptr;
    }
    data->thumbnailMade = 0;
    data->entry = -1;
}

Replays_Upload::Replays_Upload()
{
    AssetId id = 0;
    NamedAssets_Find("frontend_loctext", &id);
    LocTextReader_Open(&locText, &id, "frontend");
}

// 0x8259EEB0 is the deleting form: it releases the text and the friends, then the base's destructor and Mem_Free.
Replays_Upload::~Replays_Upload()
{
    if (locText.data)
    {
        Asset_Release(locText.data);
        locText.data = nullptr;
    }
    if (friendNames)
    {
        Mem_Free(friendNames);
        friendNames = nullptr;
    }
    if (friendXuids)
    {
        Mem_Free(friendXuids);
        friendXuids = nullptr;
    }
}

// The vtable holds XuiClassList_vf1_wrapper itself here.
int32_t Replays_Upload::HandleMessage(XuiMessage* message)
{
    return XuiClassList_vf1_wrapper(this, message);
}

// 0x8259EF38. One item for each friend.
int32_t UsesStr_replays_helper_8259EF38(Replays_Upload* list)
{
    DeleteAllItems(list);
    ReenumerateFriends(list);
    list->itemCount = static_cast<int32_t>(list->friendCount);
    if (list->itemCount > 0)
    {
        Common_util_823B2130(list, list->itemCount);
        return 1;
    }
    return 0;
}

// 0x8259EFE8
int32_t Replays_Upload::vf10(int32_t index, GameListItem* item)
{
    char16_t text[kTextSize];
    WString_Printf(text, kTextSize, u"%hs", friendNames[index]);
    ListItem_SetText(item, 0, text);
    return 1;
}

// The vtable holds Get32_28 itself here.
int32_t Replays_Upload::vf12()
{
    return itemCount;
}

// 0x8259F050
bool Class82157E70_vf13_helper_8259F050(Replays_Upload* list, uint64_t* xuid, char* name)
{
    if (XuiSend_XM_2007(list->object) < 0)
        return false;
    *xuid = list->friendXuids[XuiSend_XM_2007(list->object)];
    CopyName(name, list->friendNames[XuiSend_XM_2007(list->object)]);
    return true;
}
