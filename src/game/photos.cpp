#include "game/photos.h"

#include <algorithm>
#include <cstring>
#include <mutex>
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
#include "game/loading_screen.h"
#include "game/named_assets.h"
#include "game/photo_mode.h"
#include "game/post_process.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/system_ui.h"
#include "game/ui.h"
#include "game/world_challenges.h"
#include "libraries/d3d.h"
#include "libraries/xam.h"
#include "libraries/xnet.h"
#include "libraries/xui.h"
#include "platform/platform.h"

namespace
{
constexpr int32_t kPhotoAlbumScene = 30;
constexpr uint8_t kSharedSlot = 255;
constexpr uint8_t kAnyUser = 255;
constexpr int32_t kTextSize = 256;
constexpr int32_t kLongTextSize = 2048;
constexpr size_t kKeySize = 64;
constexpr size_t kTimeSize = 32;
constexpr int32_t kTitleSize = 129;
constexpr int32_t kPageSize = 6;
constexpr uint32_t kThumbnailCapacity = 96800;
constexpr uint32_t kSavedThumbnailSize = 0x3D00;
constexpr uint32_t kRetagThumbnailSize = 0x4268;
constexpr int32_t kCorruptResult = static_cast<int32_t>(0x88760B59u);
constexpr int32_t kButtonBarKind = 4;
constexpr int32_t kAnyLevel = 9;
constexpr int32_t kSceneryPicture = 4;
constexpr int32_t kNoVehicle = 6;
constexpr int32_t kConceptArtCount = 13;

// The list sources, Photos_PhotoAlbum::source.
constexpr int32_t kSourceAlbum = 0;
constexpr int32_t kSourceListing = 1;
constexpr int32_t kSourceConceptArt = 2;

// The loads PhotoAlbumItem::infoLoad and thumbnailLoad track.
constexpr int32_t kLoadRunning = 1;
constexpr int32_t kLoadFailed = 2;
constexpr int32_t kLoadDone = 3;

// The first player's flags.
constexpr uint32_t kFlagConceptArt6 = 1255;
constexpr uint32_t kFlagConceptArt12 = 1256;
constexpr uint32_t kFlagConceptArt13 = 1423;
constexpr uint32_t kFlagUploadMenuSeen = 1448;

// The frontend sounds.
constexpr int32_t kSelectSound = 0;
constexpr int32_t kBackSound = 1;
constexpr int32_t kMoveSound = 2;
constexpr int32_t kCantSound = 5;
constexpr int32_t kOpenSound = 6;

// The scene's states, as UsesStr_photoalbum moves between them.
constexpr int32_t kStateMenu = 1;
constexpr int32_t kStateBrowse = 2;
constexpr int32_t kStateView = 3;
constexpr int32_t kStateConfirmDelete = 4;
constexpr int32_t kStateRename = 5;
constexpr int32_t kStateUpload = 6;
constexpr int32_t kStateSearch = 7;
constexpr int32_t kStateFound = 8;
constexpr int32_t kStateSave = 9;
constexpr int32_t kStateSaving = 10;
constexpr int32_t kStateVerify = 11;
constexpr int32_t kStateProfane = 12;
constexpr int32_t kStateNameTooShort = 13;
constexpr int32_t kStateNotOwnPhoto = 14;
constexpr int32_t kStateUploadError = 15;
constexpr int32_t kStateSearchExpired = 16;
constexpr int32_t kStateRatingFailed = 17;
constexpr int32_t kStatePrivilegeError = 18;
constexpr int32_t kStateNoProfile = 19;
constexpr int32_t kStateNotLiveEnabled = 20;
constexpr int32_t kStateServerUnavailable = 21;
constexpr int32_t kStateSaveFailed = 22;
constexpr int32_t kStateLoadCorrupt = 23;
constexpr int32_t kStateNoSpace = 24;
constexpr int32_t kStateNoStorage = 25;
constexpr int32_t kStateNoEmptySlots = 26;
constexpr int32_t kStateAlbumFull = 27;
constexpr int32_t kStateConfirmOverwrite = 28;
constexpr int32_t kStateReport = 29;
constexpr int32_t kStateDownloadSaved = 30;
constexpr int32_t kStateUploadComplete = 31;
constexpr int32_t kStateUploadMenuDesc = 32;
constexpr int32_t kStateUploadLimit = 33;

// What the album scenes (30 and 31) are opened with.
struct AlbumSceneParams
{
    void (*onClosed)(void* data); // 0x00, called once it closes
    void* closeContext;           // 0x04, its data
    int32_t picksEntry;           // 0x08, set, the scene picks an entry to save over
    int32_t* pickedEntry;         // 0x0C, where it puts the entry
};

// off_82D8B710: VehicleTypeList's keys, ContentShare's vehicle types.
const char* const kVehicleTypes[7] = {
    "photoalbum_vehicletype_all",         "photoalbum_vehicletype_racer",   "photoalbum_vehicletype_fighter",
    "photoalbum_vehicletype_transporter", "photoalbum_vehicletype_replica", "photoalbum_vehicletype_weird",
    "photoalbum_vehicletype_non",
};

// off_82D8B72C: PictureTypeList's keys.
const char* const kPictureTypes[5] = {
    "photoalbum_picturetype_all",          "photoalbum_picturetype_landvehicle",
    "photoalbum_picturetype_airvehicle",   "photoalbum_picturetype_watervehicle",
    "photoalbum_picturetype_scenery",
};

// off_82D8B678: PhotoDownload_LevelList's keys and the level the search asks for; 9 is any.
struct LevelOption
{
    const char* key;
    int32_t level;
};
const LevelOption kLevels[8] = {
    {"photodownload_leveloption_all", 9},          {"photodownload_leveloption_spiralmountain", 7},
    {"photodownload_leveloption_showdowntown", 1}, {"photodownload_leveloption_nuttyacres", 2},
    {"photodownload_leveloption_banjoland", 3},    {"photodownload_leveloption_cpu", 4},
    {"photodownload_leveloption_worldofsport", 5}, {"photodownload_leveloption_terrorium", 6},
};

// off_82D8B6B8: PhotoDownload_SearchWho's keys.
const char* const kSearchWho[3] = {
    "photodownload_searchwhooption_everyone",
    "photodownload_searchwhooption_friends",
    "photos_myphotosbutton",
};

// off_82D8B6C4: PhotoDownload_Age's keys.
const char* const kAges[2] = {"photodownload_ageoptions_allages", "photodownload_ageoptions_mostrecent"};

// off_82D8B6CC: PhotoDownload_Rating's keys.
const char* const kRatings[4] = {
    "photodownload_ratingoptions_all",
    "photodownload_ratingoptions_5star",
    "photodownload_ratingoptions_4star",
    "photodownload_ratingoptions_3star",
};

// off_82D8B6DC: PhotoImage's named frames, in PhotoImage::namedFrames's order.
const char16_t* const kFrames[13] = {
    u"DoNothing",         u"TransInStart",      u"TransInEnd",         u"TransInDone",      u"TransOutStart",
    u"TransOutEnd",       u"TransOutDone",      u"ShrinkToRateStart",  u"ShrinkToRateEnd",  u"ShrinkToRateDone",
    u"ExpandFromRateStart", u"ExpandFromRateEnd", u"ExpandFromRateDone",
};
constexpr int32_t kFrameTransInStart = 1;
constexpr int32_t kFrameTransInEnd = 2;
constexpr int32_t kFrameTransInDone = 3;
constexpr int32_t kFrameTransOutStart = 4;
constexpr int32_t kFrameTransOutEnd = 5;
constexpr int32_t kFrameTransOutDone = 6;
constexpr int32_t kFrameShrinkStart = 7;
constexpr int32_t kFrameShrinkEnd = 8;
constexpr int32_t kFrameShrinkDone = 9;
constexpr int32_t kFrameExpandStart = 10;
constexpr int32_t kFrameExpandEnd = 11;
constexpr int32_t kFrameExpandDone = 12;

// dword_82D8BEE0: the button bar kind for each set of labelled buttons, A as bit 0 to Y as bit 3; -1 for none.
constexpr int32_t kButtonBarKinds[16] = {-1, 0x80, 0x100, 0x40, 0x200, -1, -1, 8, -1, -1, -1, 0x10, -1, -1, 0x20, 4};

// g_photoLoadMutex: guards PhotoImage's album loads against their callback.
std::mutex g_photoLoadMutex;

Profile* Owner(const UIScene* scene)
{
    return scene->userIndex == kSharedSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

Profile* UserProfile(uint8_t user)
{
    return user == kAnyUser ? g_session.players[0] : Profile_FindLocal(user);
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

// The state Live work moves to: ready once signed in and the content service is up.
int32_t LiveState(const Profile* player, int32_t ready)
{
    if (!player || !SignedIn(player))
        return kStateNotLiveEnabled;
    return ContentService_Get()->isRunning ? ready : kStateServerUnavailable;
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

PhotoAlbumItem* ItemData(const GameListItem* item)
{
    return static_cast<PhotoAlbumItem*>(item->userData);
}

// The current item's photo, or nullptr.
PhotoAlbumItem* CurrentData(Photos_PhotoAlbum* list)
{
    GameListItem* const item = Class82156DB0_util_823B2038(list);
    return item ? ItemData(item) : nullptr;
}

// Whether the list waits for loads: the album's, else a listing's.
bool ListBusy(const Photos_PhotoAlbum* list)
{
    if (list->source)
        return list->blocksInput != 0;
    return list->loadsInFlight.load() > 0;
}

// The owner of the scene the list sits in.
Profile* ListOwner(const Photos_PhotoAlbum* list)
{
    void* parent = nullptr;
    XuiElementGetParent(list->object, &parent);
    const uint8_t slot = UIScene_FromObject(parent)->userIndex;
    return slot == kSharedSlot ? g_session.players[0] : Profile_FindLocal(slot);
}

// The Xbox prints "photos_" and the text with "%s_%ls" into 64 bytes; the texts are ASCII, narrowed here.
std::string PhotosKey(const char16_t* text)
{
    std::string key = "photos_";
    for (; *text; ++text)
        key += static_cast<char>(*text);
    if (key.size() > kKeySize - 1)
        key.resize(kKeySize - 1);
    return key;
}

std::string NarrowText(const char16_t* text)
{
    std::string key;
    for (; *text; ++text)
        key += static_cast<char>(*text);
    if (key.size() > kKeySize - 1)
        key.resize(kKeySize - 1);
    return key;
}

void GetText(Photos* scene, const char* key, char16_t* out)
{
    LocTextReader_Get(&scene->textReader, key, out, kTextSize, 1);
}

void SetElementText(Photos* scene, void* element, const char* key)
{
    char16_t text[kTextSize];
    GetText(scene, key, text);
    Common_util_82A25780(element, text);
}

void ShowYesNo(Photos* scene, Profile* owner, const char* key, MessageBoxCallback onYes, MessageBoxCallback onNo)
{
    char16_t text[kTextSize];
    GetText(scene, key, text);
    Photos_CloseButtonPrompts(scene);
    MessageBox_ShowYesNo(owner, scene, text, "confirm", onYes, scene, "cancel", onNo, scene, nullptr, nullptr, 0);
}

void ShowKeyboard(Photos* scene, Profile* owner)
{
    char16_t title[kTextSize];
    char16_t description[kTextSize];
    LocTextReader_Get(&scene->textReader, "photos_photokeyboardtitle", title, kTextSize, 0);
    LocTextReader_Get(&scene->textReader, "photos_photokeyboardsubtitle", description, kTextSize, 0);
    SystemUI_ShowKeyboard(owner, scene->keyboardText, title, description, scene->keyboardText, kTextSize, Photos_OnKeyboardDone,
                          scene);
}

void ShowError(Photos* scene, const char* key, MessageBoxCallback callback, const char* label = "continue",
               bool ingame = false, int32_t sound = kCantSound)
{
    Photos_CloseButtonPrompts(scene);
    PlaySound(sound);
    Photos_ShowMessageBox(scene, key, label, callback, ingame);
}

// Copies the photo's thumbnail for the save.
void KeepThumbnail(Photos* scene, const PhotoAlbumItem* data)
{
    if (data->thumbnailFile)
        std::memcpy(scene->savedThumbnail, data->thumbnailFile, std::min<uint32_t>(data->thumbnailSize, kSavedThumbnailSize));
    else
        std::memset(scene->savedThumbnail, 0, kSavedThumbnailSize);
}

void CancelRequest(ContentRequest* request, bool clearTask)
{
    ContentService_CancelTask(ContentService_Get(), request->task);
    if (clearTask)
        request->task = 0;
    request->isRunning = 0;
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

// Fills one of the option lists with count items.
XuiClassList* FillOptions(void* object, void*& listClass, void*& baseClass, const char16_t* name, int32_t count)
{
    auto* const list = static_cast<PhotosOptionList*>(ListFromHandle(object, listClass, baseClass, name));
    list->itemCount = count;
    Common_util_823B2130(list, count);
    return list;
}

int32_t SetOptionText(PhotosOptionList* list, const char* key, GameListItem* item)
{
    char16_t text[kTextSize];
    LocTextReader_Get(&list->textReader, key, text, kTextSize, 1);
    ListItem_SetText(item, 0, text);
    return 1;
}
} // namespace

const char* const g_verifyLocales[10] = { // 0x82D9A06C
    "en-us", "en-us", "ja-jp", "de-de", "fr-fr", "es-es", "it-it", "ko-kr", "zh-cht", "pt-pt",
};

void* g_photosClass;                // 0x82E104FC
void* g_photosBaseClass;            // 0x82E104F8
void* g_photoAlbumListClass;        // 0x82E10528
void* g_photoAlbumListBaseClass;    // 0x82E10524
void* g_vehicleTypeListClass;       // 0x82E104F4
void* g_vehicleTypeListBaseClass;   // 0x82E104F0
void* g_pictureTypeListClass;       // 0x82E104EC
void* g_pictureTypeListBaseClass;   // 0x82E104E8
void* g_photoLevelListClass;        // 0x82E10548
void* g_photoLevelListBaseClass;    // 0x82E10544
void* g_photoSearchWhoClass;        // 0x82E10540
void* g_photoSearchWhoBaseClass;    // 0x82E1053C
void* g_photoAgeListClass;          // 0x82E10538
void* g_photoAgeListBaseClass;      // 0x82E10534
void* g_photoRatingFilterClass;     // 0x82E10530
void* g_photoRatingFilterBaseClass; // 0x82E1052C
void* g_photoRatingClass;           // 0x82E10520
void* g_photoRatingBaseClass;       // 0x82E1051C

// 0x82CF1B88, its static initializer
AssetId g_conceptArtPictureIds[13] = { // 0x82E291B4
    AssetId_FromName("aid_texture_banjoxdlc_concept_concept1", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_concept2", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_concept3", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_concept4", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_concept5", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_concept6", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_concept7", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_concept8", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_concept9", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_concept10", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_concept11", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_concept12", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_concept13", 0),
};

// 0x82CF1CC0, its static initializer
AssetId g_conceptArtThumbnailIds[13] = { // 0x82E291E8
    AssetId_FromName("aid_texture_banjoxdlc_concept_thumb1", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_thumb2", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_thumb3", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_thumb4", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_thumb5", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_thumb6", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_thumb7", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_thumb8", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_thumb9", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_thumb10", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_thumb11", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_thumb12", 0),
    AssetId_FromName("aid_texture_banjoxdlc_concept_thumb13", 0),
};

// 0x82591490
int32_t Photos_PhotoAlbum_CreateInstance(void* object, void** instance)
{
    return CreateList<Photos_PhotoAlbum>(object, instance);
}

// 0x82591510
int32_t Photo_Rating_CreateInstance(void* object, void** instance)
{
    return CreateList<Photo_Rating>(object, instance);
}

// 0x825915A8
int32_t PhotoDownload_LevelList_CreateInstance(void* object, void** instance)
{
    return CreateList<PhotoDownload_LevelList>(object, instance);
}

// 0x82591648
int32_t PhotoDownload_SearchWho_CreateInstance(void* object, void** instance)
{
    return CreateList<PhotoDownload_SearchWho>(object, instance);
}

// 0x825916E8
int32_t PhotoDownload_Age_CreateInstance(void* object, void** instance)
{
    return CreateList<PhotoDownload_Age>(object, instance);
}

// 0x82591788
int32_t PhotoDownload_Rating_CreateInstance(void* object, void** instance)
{
    return CreateList<PhotoDownload_Rating>(object, instance);
}

// 0x82591828
int32_t Photos_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new Photos();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825918A8. Notify 4, a list's current item moving, goes to UsesStr_photos_searching_82594310.
int32_t Photos::ProcessMessage(XuiMessage* message)
{
    constexpr uint32_t kMessageNotify = 14;
    constexpr int32_t kNotify4 = 4;
    if (message->id == kMessageNotify)
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        if (notify->kind == kNotify4)
            return UsesStr_photos_searching_82594310(this, notify->source, static_cast<const int32_t*>(notify->payload));
    }
    return UIScene::ProcessMessage(message);
}

// 0x825918D8
int32_t VehicleTypeList_CreateInstance(void* object, void** instance)
{
    return CreateList<VehicleTypeList>(object, instance);
}

// 0x82591978
int32_t PictureTypeList_CreateInstance(void* object, void** instance)
{
    return CreateList<PictureTypeList>(object, instance);
}

// 0x82591A18. The Xbox's results buffer is 10 bytes, with its pointer packed at 2; the port's is its own struct.
Photos::Photos() : UIScene(kPhotoAlbumScene)
{
    AssetId id = 0;
    NamedAssets_Find("frontend_loctext", &id);
    LocTextReader_Open(&textReader, &id, "frontend");
    skipsDisabledControls = 1;
    verifyResponseSize = sizeof(PhotosVerifyResponse);
    verifyResponse = static_cast<PhotosVerifyResponse*>(Mem_Alloc(verifyResponseSize));
    verifyResponse->results = &verifyResponse->firstResult;
    g_isPhotoAlbumOpen = 1;
}

// 0x82591BE8. Waits out a save, cancels what's in flight and closes the boxes it opened.
Photos::~Photos()
{
    ContentShare* const share = ContentShare_Get();
    PhotoAlbum* const album = PhotoAlbum_Get();
    while (isSaving)
    {
        LoadingScreen_KeepAlive();
        LocalAlbum_Update(album, false);
    }
    if (photoImage)
        Class82156DB0_vf3_helper_82591DA8(photoImage);
    if (share)
    {
        if (share->countRequest.isRunning)
        {
            ContentService_CancelTask(ContentService_Get(), share->countRequest.task);
            share->countRequest.isRunning = 0;
        }
        if (share->isListing || share->isFetching)
            ContentListing_CancelQuery(share);
        if (share->ratingRequest.isRunning)
            CancelRequest(&share->ratingRequest, true);
        if (share->flagRequest.isRunning)
            CancelRequest(&share->flagRequest, true);
    }
    if (album && album->ContentUpload::isUploading)
        ContentUpload_CancelUpload(album);
    if (isVerifying)
    {
        XCancelOverlapped(&verifyOverlapped);
        isVerifying = 0;
    }
    if (buttonBarScene != kNoScene)
    {
        App_CloseScene(g_app, &buttonBarScene, 1);
        buttonBarScene = kNoScene;
    }
    Mem_Free(verifyResponse);
    SceneTable_ForEach(g_app->sceneTable, UIScene_CloseIfId, this);
    if (onClosed)
        onClosed(closeContext);
    g_isPhotoAlbumOpen = 0;
}
// 0x82591B98, the deleting destructor: the body above, then Mem_Free

// 0x82591DA8. Drops the album load's cell under the lock, then everything the image holds.
void Class82156DB0_vf3_helper_82591DA8(PhotoImage* image)
{
    ContentShare* const share = ContentShare_Get();
    {
        std::lock_guard<std::mutex> lock(g_photoLoadMutex);
        if (image->loadCell)
            *image->loadCell = nullptr;
        if (image->loadedPhoto)
        {
            Mem_Free(image->loadedPhoto);
            image->loadedPhoto = nullptr;
        }
    }
    image->texture = nullptr;
    if (image->unk6C)
    {
        Mem_Free(image->unk6C);
        image->unk6C = nullptr;
    }
    if (image->xuiTexture)
    {
        Common_util_82A53258(image->xuiTexture, 1);
        image->xuiTexture = nullptr;
    }
    if (image->heldAsset)
    {
        Asset_Release(image->heldAsset);
        image->heldAsset = nullptr;
    }
    if (share->isFetching)
        ContentListing_CancelQuery(share);
    const uint32_t count = Class82156DB0_util_82BF7258();
    for (uint32_t i = 0; i < count; ++i)
        Class82156DB0_util_82BF74D8(i);
    delete image;
}

// 0x82591E98
void Photos::vf5()
{
    if (textReader.data)
    {
        Asset_Release(textReader.data);
        textReader.data = nullptr;
    }
}

// 0x82591ED8. Picking an entry to save over starts hidden, at the "album full" question.
int32_t Photos::OnInit(const void* data)
{
    XuiElementGetChildById(object, u"title", &title);
    XuiElementGetChildById(object, u"subTitle1", &subTitle1);
    XuiElementGetChildById(object, u"subTitle2", &subTitle2);
    XuiElementGetChildById(object, u"photoAlbum", &photoAlbum);
    XuiElementGetChildById(object, u"backButton", &backButton);
    XuiElementGetChildById(object, u"xButton", &xButton);
    XuiElementGetChildById(object, u"yButton", &yButton);
    void* display = nullptr;
    XuiElementGetChildById(object, u"photoDisplay", &display);
    XuiElementGetChildById(object, u"pictureDescription", &pictureDescription);
    XuiElementGetChildById(object, u"vehicleClass", &vehicleClass);
    XuiElementGetChildById(object, u"pictureType", &pictureType);
    XuiElementGetChildById(object, u"uploadVehicleType", &uploadVehicleType);
    XuiElementGetChildById(object, u"uploadPictureType", &uploadPictureType);
    XuiElementGetChildById(object, u"uploadPictureDescription", &uploadPictureDescription);
    XuiElementGetChildById(object, u"uploadButton", &uploadButton);
    XuiElementGetChildById(object, u"downloadLevelTitle", &downloadLevelTitle);
    XuiElementGetChildById(object, u"downloadLevel", &downloadLevel);
    XuiElementGetChildById(object, u"downloadRatingTitle", &downloadRatingTitle);
    XuiElementGetChildById(object, u"downloadAgeTitle", &downloadAgeTitle);
    XuiElementGetChildById(object, u"downloadSearchWhoTitle", &downloadSearchWhoTitle);
    XuiElementGetChildById(object, u"downloadDescriptionTitle", &downloadDescriptionTitle);
    XuiElementGetChildById(object, u"downloadVehicleClassTitle", &downloadVehicleClassTitle);
    XuiElementGetChildById(object, u"downloadPhotoTypeTitle", &downloadPhotoTypeTitle);
    XuiElementGetChildById(object, u"downloadRating", &downloadRating);
    XuiElementGetChildById(object, u"downloadAge", &downloadAge);
    XuiElementGetChildById(object, u"downloadSearchWho", &downloadSearchWho);
    XuiElementGetChildById(object, u"downloadDescription", &downloadDescription);
    XuiElementGetChildById(object, u"downloadVehicleClass", &downloadVehicleClass);
    XuiElementGetChildById(object, u"downloadPhotoType", &downloadPhotoType);
    XuiElementGetChildById(object, u"downloadSearchButton", &downloadSearchButton);
    XuiElementGetChildById(object, u"xboxLivePhotosButton", &xboxLivePhotosButton);
    XuiElementGetChildById(object, u"conceptArtButton", &conceptArtButton);
    XuiElementGetChildById(object, u"myPhotosButton", &myPhotosButton);
    XuiElementGetChildById(object, u"xboxLivePhotosIcon", &xboxLivePhotosIcon);
    XuiElementGetChildById(object, u"conceptArtIcon", &conceptArtIcon);
    XuiElementGetChildById(object, u"myPhotosIcon", &myPhotosIcon);

    Profile* const player = g_session.players[0];
    hasSixPictures = FlagSet(player, kFlagConceptArt6);
    hasTwelvePictures = FlagSet(player, kFlagConceptArt12);
    hasAllPictures = FlagSet(player, kFlagConceptArt13);
    offersConceptArt = (hasSixPictures || hasTwelvePictures || hasAllPictures) && g_loadedDlcCount > 0 && Movie_SameAsset(&g_dlcTestTrackLevelId, g_uiWorld);

    if (const auto* const params = static_cast<const AlbumSceneParams*>(data))
    {
        onClosed = params->onClosed;
        closeContext = params->closeContext;
        picksEntry = params->picksEntry;
        pickedEntry = params->pickedEntry;
    }
    else
    {
        onClosed = nullptr;
        picksEntry = 0;
        pickedEntry = nullptr;
    }
    savedAuthorXuid = player->xuid;
    UsesStr_photos_82595920(this);

    albumList = static_cast<Photos_PhotoAlbum*>(
        ListFromHandle(photoAlbum, g_photoAlbumListClass, g_photoAlbumListBaseClass, u"Photos_PhotoAlbum"));
    photoImage = new PhotoImage(display, userIndex);
    vehicleClassList = FillOptions(vehicleClass, g_vehicleTypeListClass, g_vehicleTypeListBaseClass, u"VehicleTypeList", 7);
    pictureTypeList = FillOptions(pictureType, g_pictureTypeListClass, g_pictureTypeListBaseClass, u"PictureTypeList", 5);
    downloadLevelList = FillOptions(downloadLevel, g_photoLevelListClass, g_photoLevelListBaseClass, u"PhotoDownload_LevelList", 8);
    downloadSearchWhoList = FillOptions(downloadSearchWho, g_photoSearchWhoClass, g_photoSearchWhoBaseClass, u"PhotoDownload_SearchWho", 3);
    downloadAgeList = FillOptions(downloadAge, g_photoAgeListClass, g_photoAgeListBaseClass, u"PhotoDownload_Age", 2);
    downloadRatingList = FillOptions(downloadRating, g_photoRatingFilterClass, g_photoRatingFilterBaseClass, u"PhotoDownload_Rating", 4);
    downloadVehicleClassList = FillOptions(downloadVehicleClass, g_vehicleTypeListClass, g_vehicleTypeListBaseClass, u"VehicleTypeList", 7);
    downloadPhotoTypeList = FillOptions(downloadPhotoType, g_pictureTypeListClass, g_pictureTypeListBaseClass, u"PictureTypeList", 5);

    buttonBarScene = Common_util_825553C8(player, kButtonBarKind, 0);
    this->state = 0;
    int32_t state = kStateMenu;
    if (picksEntry)
    {
        XuiElementSetShow(object, 0);
        state = kStateAlbumFull;
    }
    UsesStr_photoalbum(this, state, 0);
    return 1;
}

// 0x82592678. Refreshes the browse labels, polls the profanity check and saves a downloaded photo once it's in.
void Photos::vf6(float frameTime)
{
    if (pressDelay > 0.0f)
        pressDelay -= frameTime;
    if (photoImage)
        PhotoImage_Update(photoImage);
    Photos_PhotoAlbum_Update(albumList);

    if (state == kStateBrowse || state == kStateFound)
    {
        if (refreshesLabels)
        {
            Photos_UpdateBrowsePrompts(this, state, pickMode);
            if (ListBusy(albumList))
            {
                Photos_SetLocTextLabel(this, &subTitle1, state == kStateBrowse ? u"loading" : u"searching");
                Photos_SetLocTextLabel(this, &subTitle2, u"");
            }
            else if (const PhotoAlbumItem* const data = CurrentData(albumList); data && data->hasThumbnail)
            {
                const char16_t* subtitle = u"";
                char16_t text[kTextSize];
                if (showsConceptArt)
                {
                    Common_util_82A25780(subTitle1, u"");
                }
                else
                {
                    char date[kTimeSize];
                    char time[kTimeSize];
                    String_FormatDate(date, &data->date);
                    String_Printf(time, kTimeSize, "%d:%02d:%02d", data->date.hour, data->date.minute,
                                  data->date.second);
                    WString_Printf(text, kTextSize, u"%hs %hs", date, time);
                    Common_util_82A25780(subTitle1, text);
                    if (data->worldIndex)
                    {
                        WString_CopyS(text, kTextSize, g_worldChallenges[data->worldIndex]->worldName);
                        WString_AppendS(text, kTextSize, u" ");
                        WString_AppendS(text, kTextSize, data->title);
                        subtitle = text;
                    }
                    else
                    {
                        subtitle = data->title;
                    }
                }
                Common_util_82A25780(subTitle2, subtitle);
                refreshesLabels = 0;
            }
            else
            {
                const bool corrupt = data && data->isCorrupt;
                char16_t text[kTextSize];
                GetText(this, corrupt ? "photos_corrupt" : "photos_emptyslot", text);
                if (state == kStateBrowse || (state == kStateFound && !ContentShare_Get()->isListing))
                {
                    Common_util_82A25780(subTitle1, text);
                    Common_util_82A25780(subTitle2, u"");
                }
            }
        }
        if (state == kStateFound && albumList->listingFailed)
        {
            Profile* const player = g_session.players[0];
            UsesStr_photoalbum(this, LiveState(player, kStateSearchExpired), 0);
        }
    }

    if (state == kStateVerify && verifyOverlapped.state != kErrorIoPending)
    {
        const uint32_t result = XGetOverlappedResult(&verifyOverlapped, nullptr, false);
        isVerifying = 0;
        if (result)
        {
            UsesStr_photoalbum(this, kStateUploadError, 0);
        }
        else if (*verifyResponse->results)
        {
            UsesStr_photoalbum(this, kStateProfane, 0);
        }
        else
        {
            Profile* const player = g_session.players[0];
            const int32_t pictureType = XuiSend_XM_2007(this->pictureType);
            const int32_t vehicleType = XuiSend_XM_2007(vehicleClass);
            PhotoAlbum* const album = PhotoAlbum_Get();
            const char16_t* const description = XuiSend_XM_CONTROL_GET_TEXT(pictureDescription);
            UsesStr_photoalbum(this, kStateUpload, 0);
            SetElementText(this, subTitle1, "photos_uploading");
            Common_util_82A25780(subTitle2, u"");
            CloseHandle(verifyOverlapped.event);
            const auto length = static_cast<uint32_t>(WString_Length(description));
            Class82156DB0_vf6_helper(album, player, Photos_PhotoAlbum_GetSelectedId(albumList), pictureType, vehicleType,
                                     description, length, Class82156DB0_vf6_callback, this);
        }
    }

    if (state == kStateSave && photoImage->texture)
        Photos_SaveDownloadedPhoto(this, pickMode == 1 ? Photos_PhotoAlbum_GetSelectedId(albumList) : -1);
}

// 0x82592B20
int32_t Photos::vf13(void* source, int32_t, uint8_t user)
{
    if (Class82156DB0_vf13_helper_825940D0(this, source))
        return 1;
    switch (state)
    {
    case kStateMenu: return Class82156DB0_vf13_helper(this, source);
    case kStateBrowse: return Class82156DB0_vf13_helper_82592DC0(this, source, user);
    case kStateView: return UsesStr_rate(this, source);
    case kStateUpload: return Photos_HandleUploadScreenPress(this, source, user);
    case kStateSearch: return Photos_HandleSearchScreenPress(this, source, user);
    case kStateFound: return Class82156DB0_vf13_helper_825938B8(this, source);
    default: return 0;
    }
}

// 0x82592C00. My photos and the concept art need a full profile; Live photos need the content privilege.
int32_t Class82156DB0_vf13_helper(Photos* scene, void* source)
{
    if (source == scene->backButton)
    {
        PlaySound(kBackSound);
        Common_util_823B36D0(scene);
        return 1;
    }
    int32_t state = 0;
    if (source == scene->myPhotosButton || source == scene->conceptArtButton)
    {
        if (source == scene->conceptArtButton && !scene->offersConceptArt)
        {
            PlaySound(kSelectSound);
            return 1;
        }
        const Profile* const owner = Owner(scene);
        scene->showsConceptArt = source == scene->conceptArtButton;
        state = owner->isGuest || owner->isSignedOut ? kStateNoProfile : kStateBrowse;
    }
    else if (source == scene->xboxLivePhotosButton)
    {
        scene->showsConceptArt = 0;
        const Profile* const owner = Owner(scene);
        if (owner->isSignedOut)
            state = kStateNoProfile;
        else if (owner->userContentPrivilege)
            state = kStatePrivilegeError;
        else
            state = LiveState(owner, kStateSearch);
    }
    else
    {
        return 0;
    }
    UsesStr_photoalbum(scene, state, 0);
    PlaySound(kSelectSound);
    return 1;
}

// 0x82592DC0. Browsing the album; while picking an entry to save over, only pressing a filled one does anything.
int32_t Class82156DB0_vf13_helper_82592DC0(Photos* scene, void* source, uint8_t user)
{
    const Profile* const owner = UserProfile(user);
    if (source == scene->backButton)
    {
        PlaySound(kBackSound);
        if (scene->picksEntry)
        {
            if (scene->pickedEntry)
                *scene->pickedEntry = -1;
            Common_util_823B36D0(scene);
            return 1;
        }
        UsesStr_photoalbum(scene, kStateMenu, 0);
        return 1;
    }
    if (scene->albumList->vf12() <= 0)
        return 0;

    const PhotoAlbumItem* const data = CurrentData(scene->albumList);
    const int32_t loaded = data ? data->hasThumbnail : 0;
    const int32_t corrupt = data ? data->isCorrupt : 0;
    if (!loaded || scene->picksEntry == 1)
    {
        if (scene->picksEntry != 1)
        {
            if (corrupt && source == scene->xButton)
            {
                UsesStr_photoalbum(scene, kStateConfirmDelete, 0);
                return 1;
            }
            PlaySound(kCantSound);
            return 1;
        }
        if ((loaded || corrupt) && source == scene->photoAlbum)
        {
            PlaySound(kSelectSound);
            UsesStr_photoalbum(scene, kStateConfirmOverwrite, 0);
        }
        return 0;
    }
    if (source == scene->xButton && !scene->showsConceptArt)
    {
        UsesStr_photoalbum(scene, kStateRename, 0);
        return 0;
    }
    if (source == scene->yButton && !scene->showsConceptArt)
    {
        int32_t state = LiveState(owner, kStateUpload);
        if (state == kStateUpload)
        {
            if (data->isOwnPhoto)
                PlaySound(kSelectSound);
            else
                state = kStateNotOwnPhoto;
        }
        UsesStr_photoalbum(scene, state, 0);
        return 1;
    }
    if (source == scene->photoAlbum)
    {
        PlaySound(kSelectSound);
        if (PhotoImage_Load(scene->photoImage, Photos_PhotoAlbum_GetSelectedId(scene->albumList), scene->albumList->source,
                            Class82156DB0_vf13_callback, scene))
        {
            UsesStr_photoalbum(scene, kStateView, 0);
            return 1;
        }
        PlaySound(kCantSound);
        return 1;
    }
    return 0;
}

// 0x82593090. Viewing a photo; a listed one can be rated, reported or saved, the player's own deleted.
int32_t UsesStr_rate(Photos* scene, void* source)
{
    PhotoImage* const image = scene->photoImage;
    const int32_t from = scene->albumList->source;
    if (source == scene->backButton)
    {
        PlaySound(kBackSound);
        if (image->isBeingRated && image->viewState == 5)
        {
            image->isBeingRated = 0;
            image->onRated = nullptr;
            image->ratedContext = nullptr;
            Photos_SetButtonPrompts(scene, nullptr, "back", "rate", "save");
            return 1;
        }
        if (image->viewState != 1)
            return 1;
        image->isWanted = 0;
        if (from == kSourceListing)
            UsesStr_photoalbum(scene, kStateFound, 0);
        else if (from == kSourceAlbum || from == kSourceConceptArt)
            UsesStr_photoalbum(scene, kStateBrowse, 0);
        return 1;
    }

    ContentShare* const share = ContentShare_Get();
    if (image->viewState == 1)
    {
        if (from == kSourceListing)
        {
            if (source == scene->xButton)
            {
                PlaySound(kSelectSound);
                image->isBeingRated = 1;
                image->onRated = Photos_OnRatingSubmitted;
                image->ratedContext = scene;
                Photos_SetButtonPrompts(scene, "uploadrating", "back", "reportasoffensive", nullptr);
                return 0;
            }
            if (source == scene->yButton)
            {
                PlaySound(kSelectSound);
                KeepThumbnail(scene, CurrentData(scene->albumList));
                UsesStr_photoalbum(scene, kStateSave, 0);
                return 0;
            }
        }
        else if (source == scene->xButton && !scene->showsConceptArt)
        {
            PlaySound(kSelectSound);
            UsesStr_photoalbum(scene, kStateConfirmDelete, 0);
            return 1;
        }
    }
    else if (image->isBeingRated && image->viewState == 5 && !share->ratingRequest.isRunning && !share->flagRequest.isRunning)
    {
        if (source == scene->xButton)
        {
            PlaySound(kSelectSound);
            UsesStr_photoalbum(scene, kStateReport, 0);
        }
        else if (source == image->ratingElement)
        {
            PlaySound(kSelectSound);
            const auto rating = static_cast<int16_t>(XuiSend_XM_2007(image->ratingList->object));
            ContentShare_SubmitRating(share, UserProfile(static_cast<uint8_t>(image->user)),
                                      Photos_PhotoAlbum_GetSelectedId(scene->albumList), rating, image->onRated,
                                      image->ratedContext);
        }
    }
    return 0;
}

// 0x82593390. The upload screen; leaving it while an upload runs asks to cancel it.
int32_t Photos_HandleUploadScreenPress(Photos* scene, void* source, uint8_t user)
{
    Profile* const owner = UserProfile(user);
    PhotoAlbum* const album = PhotoAlbum_Get();
    const bool uploading = album->ContentUpload::isUploading != 0;
    if (source == scene->backButton)
    {
        if (uploading)
        {
            char16_t text[kTextSize];
            GetText(scene, "uploadbusy", text);
            Photos_CloseButtonPrompts(scene);
            MessageBox_ShowYesNo(owner, scene, text, "confirm", Photos_OnCancelUploadConfirmed, scene, "cancel",
                                 Photos_RestoreUploadPrompts, scene, nullptr, nullptr, 0);
            PlaySound(kSelectSound);
            return 1;
        }
        PlaySound(kBackSound);
        UsesStr_photoalbum(scene, kStateBrowse, 0);
        return 1;
    }
    if (uploading)
        return 0;
    if (source == scene->pictureDescription)
    {
        ShowKeyboard(scene, owner);
    }
    else if (source == scene->uploadButton)
    {
        const char16_t* const text = XuiSend_XM_CONTROL_GET_TEXT(scene->pictureDescription);
        const int32_t state = text && WString_Length(text) >= 1 ? LiveState(owner, kStateVerify) : kStateNameTooShort;
        UsesStr_photoalbum(scene, state, 0);
    }
    return 0;
}

// 0x825935B8. The search screen: its options make the listing's query, and X resets them.
int32_t Photos_HandleSearchScreenPress(Photos* scene, void* source, uint8_t user)
{
    Profile* const owner = UserProfile(user);
    ContentShare* const share = ContentShare_Get();
    if (source == scene->backButton)
    {
        PlaySound(kBackSound);
        UsesStr_photoalbum(scene, kStateMenu, 0);
        if (share->isListing)
            ContentListing_CancelQuery(share);
    }
    else if (share->isListing)
    {
        PlaySound(kCantSound);
        return 1;
    }
    else if (source == scene->downloadDescription)
    {
        ShowKeyboard(scene, owner);
    }
    else if (source == scene->downloadSearchButton)
    {
        SetElementText(scene, scene->subTitle1, "photos_searching");
        Common_util_82A25780(scene->subTitle2, u"");
        const int32_t pictureType = XuiSend_XM_2007(scene->downloadPhotoType);
        const int32_t vehicleType = XuiSend_XM_2007(scene->downloadVehicleClass);
        const int32_t age = XuiSend_XM_2007(scene->downloadAge);
        const int32_t rating = XuiSend_XM_2007(scene->downloadRating);
        const int32_t who = XuiSend_XM_2007(scene->downloadSearchWho);
        const int32_t level = kLevels[XuiSend_XM_2007(scene->downloadLevelList->object)].level;
        Photos_PhotoAlbum* const list = scene->albumList;
        WString_CopyS(list->searchText, kTextSize, scene->keyboardText);
        list->searchPictureType = pictureType;
        list->searchVehicleType = vehicleType;
        list->searchAge = age;
        list->searchRating = rating;
        list->searchWho = who;
        list->searchLevel = level;
        PlaySound(kSelectSound);
        ContentShareQuery query{};
        query.pictureType = static_cast<uint32_t>(pictureType);
        query.vehicleType = static_cast<uint32_t>(vehicleType);
        query.level = static_cast<uint32_t>(level);
        query.searchText = scene->keyboardText;
        query.ownerFilter = static_cast<uint32_t>(who);
        query.recentOnly = static_cast<uint32_t>(age);
        query.ratingBand = static_cast<uint32_t>(rating);
        query.filtersByLevel = level != kAnyLevel;
        Class8215BD30_util(share, owner, &query, 0, kPageSize, Photos_OnPhotoSearchDone, scene);
    }
    else if (source == scene->xButton)
    {
        scene->keyboardText[0] = u'\0';
        XuiControlSetText_Inline(scene->downloadDescription, scene->keyboardText);
        Common_util_82570DF8(scene->downloadPhotoType, 0);
        Common_util_82570DF8(scene->downloadVehicleClass, 0);
        Common_util_82570DF8(scene->downloadAge, 0);
        Common_util_82570DF8(scene->downloadRating, 0);
        Common_util_82570DF8(scene->downloadSearchWho, 0);
        Common_util_82570DF8(scene->downloadLevelList->object, 0);
        PlaySound(kSelectSound);
    }
    return 0;
}

// 0x825938B8. The photos a search found; X shows the author's gamer card.
int32_t Class82156DB0_vf13_helper_825938B8(Photos* scene, void* source)
{
    ContentShare* const share = ContentShare_Get();
    const bool busy = share->isListing || share->isFetching;
    if (source == scene->backButton)
    {
        PlaySound(kBackSound);
        UsesStr_photoalbum(scene, kStateMenu, 0);
        if (busy)
            ContentListing_CancelQuery(share);
        return 0;
    }
    const PhotoAlbumItem* const data = CurrentData(scene->albumList);
    if (busy || !data || !data->hasThumbnail)
    {
        PlaySound(kCantSound);
        return 1;
    }
    if (source == scene->yButton)
    {
        PlaySound(kSelectSound);
        KeepThumbnail(scene, data);
        UsesStr_photoalbum(scene, kStateSave, 0);
        return 0;
    }
    if (source == scene->xButton)
    {
        const Profile* const player = Profile_FindLocal(scene->userIndex);
        if (player && !g_isSignOutPending && !player->profileViewingPrivilege)
            XamShowGamerCardUIForXUID_thunk(scene->userIndex, data->authorXuid);
        return 0;
    }
    if (source == scene->photoAlbum)
    {
        PlaySound(kSelectSound);
        PhotoImage_Load(scene->photoImage, Photos_PhotoAlbum_GetSelectedId(scene->albumList), scene->albumList->source,
                        Class82156DB0_callback, scene);
        UsesStr_photoalbum(scene, kStateView, 0);
        return 1;
    }
    return 0;
}

// 0x82593AC0. Reopens the button bar when the set of labelled buttons changes.
void Photos_SetButtonPrompts(Photos* scene, const char* a, const char* b, const char* x, const char* y)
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

// 0x82593C10
void Photos_CloseButtonPrompts(Photos* scene)
{
    if (scene->buttonBarScene != kNoScene)
    {
        App_CloseScene(g_app, &scene->buttonBarScene, 1);
        scene->buttonBarScene = kNoScene;
    }
}

// 0x82593C68
void Class82156DB0_vf6_callback(bool ok, void* scene, int32_t)
{
    UsesStr_photoalbum(static_cast<Photos*>(scene), ok ? kStateUploadComplete : kStateUploadError, 0);
}

// 0x82593C90
void Photos_OnRatingSubmitted(bool ok, void* context, int32_t)
{
    auto* const scene = static_cast<Photos*>(context);
    PhotoImage* const image = scene->photoImage;
    image->isBeingRated = 0;
    image->onRated = nullptr;
    image->ratedContext = nullptr;
    image->isWanted = 0;
    UsesStr_photoalbum(scene, ok ? kStateFound : kStateRatingFailed, 0);
}

// 0x82593CD0. The report's answer; it goes back to the found photos either way.
void UsesStr_photoalbum_callback_callback_82593CD0(bool, void* context, int32_t)
{
    auto* const scene = static_cast<Photos*>(context);
    PhotoImage* const image = scene->photoImage;
    image->isBeingRated = 0;
    image->onRated = nullptr;
    image->ratedContext = nullptr;
    image->isWanted = 0;
    UsesStr_photoalbum(scene, kStateFound, 0);
}

// 0x82593D10
void Photos_OnPhotoSearchDone(bool ok, void* context, int32_t)
{
    auto* const scene = static_cast<Photos*>(context);
    UsesStr_photoalbum(scene, ok ? kStateFound : LiveState(Owner(scene), kStateSearchExpired), 0);
}

// 0x82593DD0
void Class82156DB0_callback(bool ok, void* scene, int32_t)
{
    if (!ok)
        UsesStr_photoalbum(static_cast<Photos*>(scene), kStateSaveFailed, 0);
}

// 0x82593DF0
void Class82156DB0_vf13_callback(bool ok, void* scene, int32_t)
{
    if (!ok)
        UsesStr_photoalbum(static_cast<Photos*>(scene), kStateLoadCorrupt, 0);
}

// 0x82593E10. A rename is done.
void MultiRef_callback_callback_82593E10(bool, void* context, int32_t)
{
    auto* const scene = static_cast<Photos*>(context);
    scene->refreshesLabels = 1;
    UsesStr_photoalbum(scene, kStateBrowse, 0);
}

// 0x82593E30. Errors 2 and 3 are PhotoAlbum_SavePhoto's no room and no storage.
void Photos_OnPhotoSaved(int32_t error, void* context)
{
    auto* const scene = static_cast<Photos*>(context);
    PhotoImage* const image = scene->photoImage;
    if (image->viewState == 1)
    {
        image->isWanted = 0;
    }
    else
    {
        image->texture = nullptr;
        if (image->unk6C)
        {
            Mem_Free(image->unk6C);
            image->unk6C = nullptr;
        }
        if (image->xuiTexture)
        {
            Common_util_82A53258(image->xuiTexture, 1);
            image->xuiTexture = nullptr;
        }
    }
    int32_t state = kStateSaveFailed;
    if (error == 0)
        state = kStateDownloadSaved;
    else if (error == 2)
        state = kStateNoSpace;
    else if (error == 3)
        state = kStateNoStorage;
    UsesStr_photoalbum(scene, state, scene->overwrittenEntry >= 0);
    scene->isSaving = 0;
}

// 0x82593F00. Saves the listed photo with the thumbnail kept for it, over the entry or into a free slot.
void Photos_SaveDownloadedPhoto(Photos* scene, int32_t entry)
{
    UsesStr_photoalbum(scene, kStateSaving, 0);
    scene->overwrittenEntry = entry;
    ContentShare* const share = ContentShare_Get();
    PhotoAlbum* const album = PhotoAlbum_Get();
    void* data = nullptr;
    uint32_t size = 0;
    if (!Class82156DB0_util_824A76B8(share, static_cast<uint32_t>(scene->savedListingEntry), &data, &size))
    {
        UsesStr_photoalbum(scene, kStateSaveFailed, entry >= 0);
        return;
    }
    bool saved = false;
    D3DXBuffer* photo = nullptr;
    if (D3DXCreateBuffer(size, &photo) >= 0)
    {
        std::memcpy(photo->GetBufferPointer(), data, photo->GetBufferSize());
        D3DXBuffer* thumbnail = nullptr;
        if (D3DXCreateBuffer(kSavedThumbnailSize, &thumbnail) >= 0)
        {
            std::memcpy(thumbnail->GetBufferPointer(), scene->savedThumbnail, thumbnail->GetBufferSize());
            XSystemTime date{};
            GetLocalTime(&date);
            scene->isSaving = 1;
            PhotoAlbum_SavePhoto(album, entry, &scene->savedWorldIndex, scene->savedTitle, &date, &scene->savedAuthorXuid, false, photo,
                                 thumbnail, Photos_OnPhotoSaved, scene);
            saved = true;
            thumbnail->Release();
        }
        photo->Release();
    }
    Mem_Free(data);
    if (!saved)
        UsesStr_photoalbum(scene, kStateSaveFailed, entry >= 0);
}

// 0x825940D0. Back cancels the work it can; other presses wait for it.
int32_t Class82156DB0_vf13_helper_825940D0(Photos* scene, void* source)
{
    const bool back = source == scene->backButton;
    if (scene->pressDelay > 0.0f)
        return 1;
    const Photos_PhotoAlbum* const list = scene->albumList;
    if (list->source == kSourceConceptArt)
        return 0;
    if (list->source == kSourceAlbum && list->loadsInFlight.load() > 0)
        return 1;
    if (ContentShare* const share = ContentShare_Get())
    {
        if (share->countRequest.isRunning && back)
            CancelRequest(&share->countRequest, false);
        if (share->isListing)
        {
            if (!back)
                return 1;
            ContentListing_CancelQuery(share);
        }
        if (share->isFetching)
            return 1;
        if (share->ratingRequest.isRunning)
        {
            if (!back)
                return 1;
            CancelRequest(&share->ratingRequest, true);
        }
        if (share->flagRequest.isRunning)
        {
            if (!back)
                return 1;
            CancelRequest(&share->flagRequest, true);
        }
    }
    PhotoAlbum* const album = PhotoAlbum_Get();
    if (!album || !album->ContentUpload::isUploading)
        return 0;
    return !back;
}

// 0x82594260. A rename goes to the album; the upload and search screens take the text.
void Photos_OnKeyboardDone(bool ok, void* context)
{
    auto* const scene = static_cast<Photos*>(context);
    if (ok)
    {
        if (scene->state == kStateRename)
        {
            const PhotoAlbumItem* const data = CurrentData(scene->albumList);
            if (data && data->hasThumbnail)
                Photos_PhotoAlbum_RenameSelected(scene->albumList, scene->keyboardText, scene);
        }
        else if (scene->state == kStateUpload)
        {
            XuiControlSetText_Inline(scene->pictureDescription, scene->keyboardText);
        }
        else if (scene->state == kStateSearch)
        {
            XuiControlSetText_Inline(scene->downloadDescription, scene->keyboardText);
        }
    }
    else if (scene->state == kStateRename)
    {
        UsesStr_photoalbum(scene, kStateBrowse, 0);
    }
}

// 0x82594310. The current item moved: the album pages along, the other screens relabel their buttons.
int32_t UsesStr_photos_searching_82594310(Photos* scene, void* source, const int32_t* data)
{
    if (source == scene->photoAlbum && (scene->state == kStateBrowse || scene->state == kStateFound))
    {
        if (UsesStr_photos_searching_helper_82597B00(scene->albumList, data[0], data[1]))
        {
            SetElementText(scene, scene->subTitle1, "photos_searching");
            Common_util_82A25780(scene->subTitle2, u"");
        }
        scene->refreshesLabels = 1;
    }
    else if (scene->state == kStateSearch)
    {
        const char* a = "";
        if (XuiElementHasFocus(scene->downloadSearchButton))
            a = "PhotoSearchExecute";
        else if (XuiElementHasFocus(scene->downloadDescription))
            a = "PhotoSearchEdit";
        Photos_SetButtonPrompts(scene, a, "back", "PhotoSearchReset", nullptr);
    }
    else if (scene->state == kStateUpload)
    {
        const char* a = "";
        if (XuiElementHasFocus(scene->uploadButton))
            a = "upload";
        else if (XuiElementHasFocus(scene->pictureDescription))
            a = "mpfrontend_edit";
        Photos_SetButtonPrompts(scene, a, "back", nullptr, nullptr);
        if (source == scene->pictureType && data[0] == kSceneryPicture)
            Common_util_82570DF8(scene->vehicleClass, kNoVehicle);
    }
    if (!scene->isChangingState && data[0] > -1 && data[1] > -1)
        PlaySound(kMoveSound);
    return 0;
}

// 0x825944F0. Leaves the state, hiding its elements, then enters the new one; pickMode 1 picks a slot to save over.
void UsesStr_photoalbum(Photos* scene, int32_t state, int32_t pickMode)
{
    const int32_t old = scene->state;
    scene->isChangingState = 1;
    switch (old)
    {
    case kStateMenu:
        XuiElementSetShow(scene->xboxLivePhotosButton, 0);
        XuiElementSetShow(scene->conceptArtButton, 0);
        XuiElementSetShow(scene->myPhotosButton, 0);
        XuiElementSetShow(scene->xboxLivePhotosIcon, 0);
        XuiElementSetShow(scene->conceptArtIcon, 0);
        XuiElementSetShow(scene->myPhotosIcon, 0);
        break;
    case kStateBrowse:
    case kStateFound:
        XuiSend_XM_CONTROL_SET_ENABLE(scene->photoAlbum, 0);
        XuiElementSetShow(scene->photoAlbum, 0);
        break;
    case kStateUpload:
        XuiElementSetShow(scene->uploadVehicleType, 0);
        XuiElementSetShow(scene->uploadPictureType, 0);
        XuiElementSetShow(scene->uploadPictureDescription, 0);
        XuiElementSetShow(scene->pictureDescription, 0);
        XuiElementSetShow(scene->vehicleClass, 0);
        XuiElementSetShow(scene->pictureType, 0);
        XuiElementSetShow(scene->uploadButton, 0);
        break;
    case kStateSearch:
        XuiElementSetShow(scene->downloadLevelTitle, 0);
        XuiElementSetShow(scene->downloadRatingTitle, 0);
        XuiElementSetShow(scene->downloadAgeTitle, 0);
        XuiElementSetShow(scene->downloadSearchWhoTitle, 0);
        XuiElementSetShow(scene->downloadVehicleClassTitle, 0);
        XuiElementSetShow(scene->downloadPhotoTypeTitle, 0);
        XuiElementSetShow(scene->downloadDescriptionTitle, 0);
        XuiElementSetShow(scene->downloadLevel, 0);
        XuiElementSetShow(scene->downloadRating, 0);
        XuiElementSetShow(scene->downloadAge, 0);
        XuiElementSetShow(scene->downloadSearchWho, 0);
        XuiElementSetShow(scene->downloadVehicleClass, 0);
        XuiElementSetShow(scene->downloadPhotoType, 0);
        XuiElementSetShow(scene->downloadSearchButton, 0);
        XuiElementSetShow(scene->downloadDescription, 0);
        break;
    default:
        break;
    }

    Photos_PhotoAlbum* const list = scene->albumList;
    PhotoImage* const image = scene->photoImage;
    char16_t text[kTextSize];
    switch (state)
    {
    case kStateMenu:
        XuiElementSetShow(scene->myPhotosButton, 1);
        XuiElementSetShow(scene->xboxLivePhotosButton, 1);
        XuiElementSetShow(scene->conceptArtButton, scene->offersConceptArt);
        XuiElementSetShow(scene->xboxLivePhotosIcon, 1);
        XuiElementSetShow(scene->conceptArtIcon, scene->offersConceptArt);
        XuiElementSetShow(scene->myPhotosIcon, 1);
        j_XuiElementSetUserFocus(scene->xboxLivePhotosButton, scene->userIndex);
        j_XuiElementSetUserFocus(scene->conceptArtButton, scene->userIndex);
        j_XuiElementSetUserFocus(scene->myPhotosButton, scene->userIndex);
        Photos_SetLocTextLabel(scene, &scene->title, u"photoalbum");
        Photos_SetLocTextLabel(scene, &scene->subTitle1, u"");
        Photos_SetLocTextLabel(scene, &scene->subTitle2, u"");
        Photos_SetButtonPrompts(scene, "select", "back", nullptr, nullptr);
        break;

    case kStateBrowse:
    {
        const bool keep = (old == kStateView && pickMode != 1) || old == kStateConfirmOverwrite ||
                          old == kStateUploadError || old == kStateUpload || old == kStateUploadComplete ||
                          old == kStateProfane || old == kStateNameTooShort || old == kStateNotOwnPhoto ||
                          old == kStateRename || old == kStateConfirmDelete;
        if (!keep)
            UsesStr_photoalbum_helper_825976E0(list, scene->showsConceptArt ? kSourceConceptArt : kSourceAlbum,
                                               scene->hasSixPictures, scene->hasTwelvePictures, scene->hasAllPictures);
        if (list->vf12() > 0)
            XuiSend_XM_CONTROL_SET_ENABLE(scene->photoAlbum, 1);
        XuiElementSetShow(scene->photoAlbum, 1);
        j_XuiElementSetUserFocus(scene->photoAlbum, scene->userIndex);
        if (!keep)
            Common_util_82570CA0(scene->photoAlbum, 0);
        scene->refreshesLabels = 1;
        Photos_SetLocTextLabel(scene, &scene->title, u"photoalbum");
        Photos_UpdateBrowsePrompts(scene, state, pickMode);
        break;
    }

    case kStateView:
        Photos_SetLocTextLabel(scene, &scene->title, u"viewphoto");
        Photos_SetLocTextLabel(scene, &scene->subTitle1, u"loading");
        if (list->source == kSourceListing)
            Photos_SetButtonPrompts(scene, nullptr, "back", "rate", "save");
        else if (scene->showsConceptArt)
            Photos_SetButtonPrompts(scene, "", "back", "", "");
        else
            Photos_SetButtonPrompts(scene, "", "back", "delete", "");
        break;

    case kStateConfirmDelete:
        ShowYesNo(scene, Owner(scene), "photoalbum_confirmdelete", UsesStr_photoalbum_callback_82595F88,
                  UsesStr_photoalbum_callback_82595FD8);
        break;

    case kStateRename:
    {
        Profile* const owner = Owner(scene);
        char16_t title[kTextSize];
        LocTextReader_Get(&scene->textReader, "photos_photokeyboardtitle", title, kTextSize, 0);
        LocTextReader_Get(&scene->textReader, "photos_photokeyboardsubtitle", text, kTextSize, 0);
        WString_CopyS(scene->keyboardText, kTextSize, CurrentData(list)->title);
        SystemUI_ShowKeyboard(owner, scene->keyboardText, title, text, scene->keyboardText, kTextSize, Photos_OnKeyboardDone,
                              scene);
        break;
    }

    case kStateUpload:
    {
        XuiElementSetShow(scene->pictureDescription, 1);
        XuiElementSetShow(scene->vehicleClass, 1);
        XuiElementSetShow(scene->pictureType, 1);
        XuiElementSetShow(scene->uploadVehicleType, 1);
        XuiElementSetShow(scene->uploadPictureType, 1);
        XuiElementSetShow(scene->uploadPictureDescription, 1);
        XuiElementSetShow(scene->uploadButton, 1);
        const char* a = "";
        if (old == kStateProfane || old == kStateVerify)
        {
            Photos_SetLocTextLabel(scene, &scene->title, u"uploadphoto");
            j_XuiElementSetUserFocus(scene->uploadButton, scene->userIndex);
            j_XuiElementSetUserFocus(scene->pictureDescription, scene->userIndex);
            a = "mpfrontend_edit";
        }
        else
        {
            WString_CopyS(scene->keyboardText, kTextSize, CurrentData(list)->title);
            XuiControlSetText_Inline(scene->pictureDescription, scene->keyboardText);
            j_XuiElementSetUserFocus(scene->pictureType, scene->userIndex);
        }
        Photos_SetButtonPrompts(scene, a, "back", nullptr, nullptr);
        Profile* const player = g_session.players[0];
        if (!FlagSet(player, kFlagUploadMenuSeen))
        {
            Player_SetFlag(player, 0, kFlagUploadMenuSeen, true);
            UsesStr_photoalbum(scene, kStateUploadMenuDesc, 0);
            return;
        }
        break;
    }

    case kStateSearch:
        XuiElementSetShow(scene->downloadRatingTitle, 1);
        XuiElementSetShow(scene->downloadAgeTitle, 1);
        XuiElementSetShow(scene->downloadSearchWhoTitle, 1);
        XuiElementSetShow(scene->downloadDescriptionTitle, 1);
        XuiElementSetShow(scene->downloadVehicleClassTitle, 1);
        XuiElementSetShow(scene->downloadPhotoTypeTitle, 1);
        XuiElementSetShow(scene->downloadRating, 1);
        XuiElementSetShow(scene->downloadAge, 1);
        XuiElementSetShow(scene->downloadSearchWho, 1);
        XuiElementSetShow(scene->downloadDescription, 1);
        XuiElementSetShow(scene->downloadVehicleClass, 1);
        XuiElementSetShow(scene->downloadPhotoType, 1);
        j_XuiElementSetUserFocus(scene->downloadPhotoType, scene->userIndex);
        XuiElementSetShow(scene->downloadSearchButton, 1);
        scene->keyboardText[0] = u'\0';
        XuiControlSetText_Inline(scene->downloadDescription, scene->keyboardText);
        Photos_SetLocTextLabel(scene, &scene->title, u"downloadphoto");
        Photos_SetButtonPrompts(scene, "", "back", "PhotoSearchReset", nullptr);
        break;

    case kStateFound:
    {
        const bool keep = (old == kStateView || old == kStateReport || old == kStateRatingFailed ||
                           old == kStateSave || old == kStateSaving || old == kStateDownloadSaved ||
                           old == kStateSaveFailed || old == kStateNoSpace || old == kStateNoStorage ||
                           old == kStateNoEmptySlots || old == kStateAlbumFull) &&
                          scene->pickMode != 1;
        if (!keep)
            UsesStr_photoalbum_helper_825976E0(list, kSourceListing, scene->hasSixPictures, scene->hasTwelvePictures, scene->hasAllPictures);
        if (list->vf12() > 0)
            XuiSend_XM_CONTROL_SET_ENABLE(scene->photoAlbum, 1);
        XuiElementSetShow(scene->photoAlbum, 1);
        j_XuiElementSetUserFocus(scene->photoAlbum, scene->userIndex);
        if (!keep)
            Common_util_82570CA0(scene->photoAlbum, 0);
        scene->refreshesLabels = 1;
        Photos_SetButtonPrompts(scene, "view", "back", "mpfrontend_gamercard", "save");
        Photos_SetLocTextLabel(scene, &scene->title, u"foundphotos");
        break;
    }

    case kStateSave:
    {
        Profile* const owner = Owner(scene);
        PhotoAlbum* const album = PhotoAlbum_Get();
        if (old == kStateFound || old == kStateView)
        {
            scene->savedListingEntry = Photos_PhotoAlbum_GetSelectedId(list);
            const PhotoAlbumItem* const data = CurrentData(list);
            scene->savedWorldIndex = data->worldIndex;
            scene->savedAuthorXuid = data->authorXuid;
            scene->savedDate = data->date;
            WString_CopyN(scene->savedTitle, kTitleSize, data->title, kTitleSize - 1);
        }
        if (!Profile_FindLocal_wrapper(owner))
        {
            scene->state = state;
            scene->pickMode = pickMode;
            scene->isChangingState = 0;
            UsesStr_photoalbum(scene, kStateNoStorage, 0);
            return;
        }
        ReplayAlbum_FindSaved(album);
        if (pickMode != 1 && Array_Count(album->SaveSlotAlbum::usedSlots) >= album->slotCount)
        {
            if (old == kStateView)
                image->isWanted = 0;
            UsesStr_photoalbum(scene, kStateAlbumFull, 0);
            return;
        }
        GetText(scene, "photos_saving", text);
        Common_util_82A25780(scene->subTitle1, text);
        if (old == kStateView)
            break;
        // The photo isn't loaded yet: fetch it, and Photos::vf6 saves it once it's in.
        scene->state = state;
        scene->pickMode = pickMode;
        scene->isChangingState = 0;
        ContentShare* const share = ContentShare_Get();
        image->loadedContext = scene;
        image->onLoaded = Class82156DB0_callback;
        image->texture = nullptr;
        const uint32_t count = Class82156DB0_util_82BF7258();
        for (uint32_t i = 0; i < count; ++i)
            Class82156DB0_util_82BF74D8(i);
        share->vf6(static_cast<uint32_t>(scene->savedListingEntry), PhotoImage_OnDownloaded, image);
        image->isLoading = 0;
        return;
    }

    case kStateSaving:
        break;

    case kStateVerify:
    {
        const size_t length = std::min<size_t>(WString_Length(XuiSend_XM_CONTROL_GET_TEXT(scene->pictureDescription)), 255);
        WString_CopyN(scene->keyboardText, kTextSize, XuiSend_XM_CONTROL_GET_TEXT(scene->pictureDescription), length);
        scene->verifiedText = scene->keyboardText;
        scene->verifiedLength = static_cast<uint16_t>(WString_Length(scene->keyboardText));
        std::memset(scene->verifyResponse, 0, scene->verifyResponseSize);
        scene->verifyResponse->results = &scene->verifyResponse->firstResult;
        std::memset(&scene->verifyOverlapped, 0, sizeof(scene->verifyOverlapped));
        const uint32_t language = platform::GetLanguage();
        Group82A04C88(0, g_verifyLocales[language < 10 ? language : 0], 1, &scene->verifiedLength, scene->verifyResponseSize,
                      scene->verifyResponse, &scene->verifyOverlapped);
        scene->isVerifying = 1;
        break;
    }

    case kStateProfane:
        ShowError(scene, "profanelanguagewarning", UsesStr_photoalbum_callback, "profanelanguageconfirm");
        break;
    case kStateNameTooShort:
        ShowError(scene, "photonametooshort", UsesStr_photoalbum_callback, "profanelanguageconfirm");
        break;
    case kStateNotOwnPhoto:
        ShowError(scene, "photos_notOwnPhoto", UsesStr_photoalbum_callback, "profanelanguageconfirm");
        break;
    case kStateUploadError:
        ShowError(scene, "uploaderror", UsesStr_photoalbum_callback, "profanelanguageconfirm");
        break;
    case kStateSearchExpired:
        ShowError(scene, "photos_searchexpired", UsesStr_photoalbum_callback_825957A8);
        break;
    case kStateRatingFailed:
        ShowError(scene, "photos_ratingfailed", UsesStr_photoalbum_callback_825957D8);
        break;
    case kStatePrivilegeError:
        ShowError(scene, "photos_privilegeerror", UsesStr_photoalbum_callback_825957A8);
        break;
    case kStateNoProfile:
        ShowError(scene, "noprofile", UsesStr_photoalbum_callback_825957A8, "continue", true);
        break;
    case kStateNotLiveEnabled:
        ShowError(scene, "photos_notliveenablederror", UsesStr_photoalbum_callback_825957A8);
        break;
    case kStateServerUnavailable:
        ShowError(scene, "server_unavailable", UsesStr_photoalbum_callback_825957A8);
        break;
    case kStateSaveFailed:
        ShowError(scene, "photos_savefailed", UsesStr_photoalbum_callback_825957A8);
        break;
    case kStateLoadCorrupt:
        ShowError(scene, "loading_corrupt", UsesStr_photoalbum_callback_82595808);
        break;
    case kStateNoSpace:
        ShowError(scene, "storage_nospace", UsesStr_photoalbum_callback_825957D8);
        break;
    case kStateNoEmptySlots:
        ShowError(scene, "photos_noemptyslots", UsesStr_photoalbum_callback_825957D8);
        break;

    case kStateNoStorage:
        GameText_GetIngame("nostorage", text, kTextSize, 1);
        Photos_CloseButtonPrompts(scene);
        MessageBox_ShowYesNo(Owner(scene), scene, text, "ChooseStorageDevice", Player_LoadSave_wrapper, scene,
                             "cancel", UsesStr_photoalbum_callback_825960C0, scene, nullptr, nullptr, 0);
        break;

    case kStateAlbumFull:
        ShowYesNo(scene, Owner(scene), "photos_photoalbumfull", UsesStr_photoalbum_callback_825961C0,
                  UsesStr_photoalbum_callback_82596218);
        break;
    case kStateConfirmOverwrite:
        ShowYesNo(scene, Owner(scene), "photos_confirmoverwriteslot", UsesStr_photoalbum_callback_82596270,
                  UsesStr_photoalbum_callback_825962E0);
        break;
    case kStateReport:
        ShowYesNo(scene, Owner(scene), "photos_report", Photos_FlagSelectedForInvestigation,
                  UsesStr_photoalbum_callback_82596358);
        break;

    case kStateDownloadSaved:
        ShowError(scene, "photos_dlphotosaved", UsesStr_photoalbum_callback_825957D8, "continue", false, kOpenSound);
        break;
    case kStateUploadComplete:
        ShowError(scene, "uploadcomplete", UsesStr_photoalbum_callback_82595808, "continue", false, kOpenSound);
        break;
    case kStateUploadMenuDesc:
        ShowError(scene, "photos_uploadmenudesc", UsesStr_photoalbum_callback_82595838, "continue", false,
                  kOpenSound);
        break;
    case kStateUploadLimit:
        ShowError(scene, "photos_uploadlimit", UsesStr_photoalbum_callback_82595868, "continue", false, kOpenSound);
        break;

    default:
        break;
    }

    scene->state = state;
    if (state == kStateBrowse && pickMode == 1)
        Photos_SetLocTextLabel(scene, &scene->subTitle1, u"selectslot");
    scene->pickMode = pickMode;
    scene->isChangingState = 0;
}

// 0x825956C0
void Photos_ShowMessageBox(Photos* scene, const char* key, const char* label, MessageBoxCallback callback,
                           bool ingame)
{
    Profile* const owner = Owner(scene);
    char16_t text[kTextSize];
    if (ingame)
        GameText_GetIngame(key, text, kTextSize, 1);
    else
        GetText(scene, key, text);
    MessageBox_ShowOneButton(owner, scene, text, label, callback, scene);
}

// 0x82595760. Back to the upload screen after a failed check, else to browsing.
bool UsesStr_photoalbum_callback(void* context, Profile*)
{
    auto* const scene = static_cast<Photos*>(context);
    const bool checking = scene->state == kStateVerify || scene->state == kStateProfane;
    UsesStr_photoalbum(scene, checking ? kStateUpload : kStateBrowse, 0);
    return true;
}

// 0x825957A8
bool UsesStr_photoalbum_callback_825957A8(void* scene, Profile*)
{
    UsesStr_photoalbum(static_cast<Photos*>(scene), kStateMenu, 0);
    return true;
}

// 0x825957D8
bool UsesStr_photoalbum_callback_825957D8(void* scene, Profile*)
{
    UsesStr_photoalbum(static_cast<Photos*>(scene), kStateFound, 0);
    return true;
}

// 0x82595808
bool UsesStr_photoalbum_callback_82595808(void* scene, Profile*)
{
    UsesStr_photoalbum(static_cast<Photos*>(scene), kStateBrowse, 0);
    return true;
}

// 0x82595838
bool UsesStr_photoalbum_callback_82595838(void* scene, Profile*)
{
    UsesStr_photoalbum(static_cast<Photos*>(scene), kStateUploadLimit, 0);
    return true;
}

// 0x82595868
bool UsesStr_photoalbum_callback_82595868(void* scene, Profile*)
{
    UsesStr_photoalbum(static_cast<Photos*>(scene), kStateUpload, 0);
    return true;
}

// 0x82595898
void Photos_SetLocTextLabel(Photos* scene, void** element, const char16_t* key)
{
    char16_t text[kTextSize];
    const char16_t* shown = u"";
    if (WString_Length(key))
    {
        LocTextReader_Get(&scene->textReader, PhotosKey(key).c_str(), text, kTextSize, 1);
        shown = text;
    }
    Common_util_82A25780(*element, shown);
}

// 0x82595920. Each label's own text names its key under "photos_"; the concept art button's is a button menu key.
void UsesStr_photos_82595920(Photos* scene)
{
    char16_t text[kLongTextSize];
    const auto relabel = [scene, &text](void* element) {
        text[0] = u'\0';
        LocTextReader_Get(&scene->textReader, PhotosKey(Common_util_82A257D0(element)).c_str(), text, kLongTextSize, 1);
        Common_util_82A25780(element, text);
    };
    const auto relabelControl = [scene, &text](void* control) {
        text[0] = u'\0';
        LocTextReader_Get(&scene->textReader, PhotosKey(XuiSend_XM_CONTROL_GET_TEXT(control)).c_str(), text,
                          kLongTextSize, 1);
        XuiControlSetText_Inline(control, text);
    };
    relabel(scene->uploadVehicleType);
    relabel(scene->uploadPictureType);
    relabel(scene->uploadPictureDescription);
    relabelControl(scene->uploadButton);
    relabelControl(scene->myPhotosButton);
    relabelControl(scene->xboxLivePhotosButton);
    relabel(scene->downloadLevelTitle);
    relabel(scene->downloadRatingTitle);
    relabel(scene->downloadAgeTitle);
    relabel(scene->downloadSearchWhoTitle);
    relabel(scene->downloadVehicleClassTitle);
    relabel(scene->downloadPhotoTypeTitle);
    relabelControl(scene->downloadSearchButton);
    relabel(scene->downloadDescriptionTitle);
    GameText_GetButtonMenu(NarrowText(XuiSend_XM_CONTROL_GET_TEXT(scene->conceptArtButton)).c_str(), text, kLongTextSize, 1);
    XuiControlSetText_Inline(scene->conceptArtButton, text);
}

// 0x82595D98. The browse buttons for the current item; while it loads they're blank.
void Photos_UpdateBrowsePrompts(Photos* scene, int32_t state, int32_t pickMode)
{
    const PhotoAlbumItem* const data = CurrentData(scene->albumList);
    const bool loaded = data && data->hasThumbnail;
    if (state == kStateFound)
    {
        if (loaded)
            Photos_SetButtonPrompts(scene, "view", "back", "mpfrontend_gamercard", "save");
        else
            Photos_SetButtonPrompts(scene, "", "back", "", "");
    }
    else if (state == kStateBrowse)
    {
        if (ListBusy(scene->albumList) || scene->state != kStateBrowse)
            Photos_SetButtonPrompts(scene, "", "", "", "");
        else if (pickMode == 1)
            Photos_SetButtonPrompts(scene, "select", "back", nullptr, nullptr);
        else if (loaded)
            Photos_SetButtonPrompts(scene, "view", "back", scene->showsConceptArt ? "" : "rename",
                                    scene->showsConceptArt ? "" : "upload");
        else if (data && data->isCorrupt)
            Photos_SetButtonPrompts(scene, "", "back", "delete", "");
        else
            Photos_SetButtonPrompts(scene, "", "back", "", "");
    }
}

// 0x82595F88. Delete confirmed.
bool UsesStr_photoalbum_callback_82595F88(void* context, Profile*)
{
    auto* const scene = static_cast<Photos*>(context);
    scene->photoImage->isWanted = 0;
    UsesStr_photoalbum(scene, kStateBrowse, 0);
    Photos_PhotoAlbum_RemoveSelected(scene->albumList);
    return true;
}

// 0x82595FD8. Delete cancelled: back to the photo if it's shown.
bool UsesStr_photoalbum_callback_82595FD8(void* context, Profile*)
{
    auto* const scene = static_cast<Photos*>(context);
    UsesStr_photoalbum(scene, scene->photoImage->viewState == 1 ? kStateView : kStateBrowse, 0);
    return true;
}

// 0x82596018. Asks for a storage device, while the scene is up.
bool Player_LoadSave_wrapper(void* scene, Profile* owner)
{
    if (g_isPhotoAlbumOpen)
        Player_LoadSave(owner, 1, Player_LoadSave_wrapper_callback, reinterpret_cast<uintptr_t>(scene), 0);
    return true;
}

// 0x82596068
void Player_LoadSave_wrapper_callback(uintptr_t context, Profile* profile)
{
    if (!g_isPhotoAlbumOpen)
        return;
    Profile_FindLocal_wrapper(profile);
    UsesStr_photoalbum(reinterpret_cast<Photos*>(context), kStateFound, 0);
}

// 0x825960C0. No storage picked: presses wait a second.
bool UsesStr_photoalbum_callback_825960C0(void* context, Profile*)
{
    if (!g_isPhotoAlbumOpen)
        return true;
    auto* const scene = static_cast<Photos*>(context);
    scene->pressDelay = 1.0f;
    if (scene->photoImage)
        scene->photoImage->isWanted = 0;
    UsesStr_photoalbum(scene, kStateFound, 0);
    return true;
}

// 0x82596120
bool Photos_OnCancelUploadConfirmed(void* scene, Profile*)
{
    ContentUpload_CancelUpload(PhotoAlbum_Get());
    PlaySound(kBackSound);
    UsesStr_photoalbum(static_cast<Photos*>(scene), kStateBrowse, 0);
    return true;
}

// 0x82596180
bool Photos_RestoreUploadPrompts(void* scene, Profile*)
{
    Photos_SetButtonPrompts(static_cast<Photos*>(scene), "upload", "back", nullptr, nullptr);
    return true;
}

// 0x825961C0. The album is full: pick a photo to save over.
bool UsesStr_photoalbum_callback_825961C0(void* context, Profile*)
{
    auto* const scene = static_cast<Photos*>(context);
    if (scene->picksEntry)
        XuiElementSetShow(scene->object, 1);
    UsesStr_photoalbum(scene, kStateBrowse, 1);
    return true;
}

// 0x82596218
bool UsesStr_photoalbum_callback_82596218(void* context, Profile*)
{
    auto* const scene = static_cast<Photos*>(context);
    if (scene->picksEntry)
    {
        if (scene->pickedEntry)
            *scene->pickedEntry = -1;
        Common_util_823B36D0(scene);
    }
    else
    {
        UsesStr_photoalbum(scene, kStateFound, 0);
    }
    return true;
}

// 0x82596270. Overwrite confirmed: the picked entry goes back to the opener, else the save goes over it.
bool UsesStr_photoalbum_callback_82596270(void* context, Profile*)
{
    auto* const scene = static_cast<Photos*>(context);
    if (scene->picksEntry)
    {
        if (scene->pickedEntry)
            *scene->pickedEntry = Photos_PhotoAlbum_GetSelectedId(scene->albumList);
        Common_util_823B36D0(scene);
    }
    else
    {
        UsesStr_photoalbum(scene, kStateSave, 1);
    }
    return true;
}

// 0x825962E0
bool UsesStr_photoalbum_callback_825962E0(void* scene, Profile*)
{
    UsesStr_photoalbum(static_cast<Photos*>(scene), kStateBrowse, 1);
    return true;
}

// 0x82596310
bool Photos_FlagSelectedForInvestigation(void* context, Profile* owner)
{
    auto* const scene = static_cast<Photos*>(context);
    ContentShare_FlagForAdminInvestigation(ContentShare_Get(), owner, Photos_PhotoAlbum_GetSelectedId(scene->albumList),
                                           UsesStr_photoalbum_callback_callback_82593CD0, scene);
    return true;
}

// 0x82596358. Report cancelled.
bool UsesStr_photoalbum_callback_82596358(void* context, Profile*)
{
    auto* const scene = static_cast<Photos*>(context);
    PhotoImage* const image = scene->photoImage;
    image->isBeingRated = 0;
    image->onRated = nullptr;
    image->ratedContext = nullptr;
    image->isWanted = 0;
    UsesStr_photoalbum(scene, kStateFound, 0);
    return true;
}

PhotosOptionList::PhotosOptionList()
{
    AssetId id = 0;
    NamedAssets_Find("frontend_loctext", &id);
    LocTextReader_Open(&textReader, &id, "frontend");
}

// The vtables hold XuiClassList_vf1_wrapper itself here.
int32_t PhotosOptionList::HandleMessage(XuiMessage* message)
{
    return XuiClassList_vf1_wrapper(this, message);
}

// The vtables hold Get32_1C_82CC58A8 itself here.
int32_t PhotosOptionList::vf12()
{
    return itemCount;
}

void PhotosOptionList::ReleaseText()
{
    if (textReader.data)
    {
        Asset_Release(textReader.data);
        textReader.data = nullptr;
    }
}

// 0x825963A0 is the deleting form: it releases the text, then the base's destructor and Mem_Free.
VehicleTypeList::~VehicleTypeList()
{
    ReleaseText();
}

// 0x82596418
int32_t VehicleTypeList::vf10(int32_t index, GameListItem* item)
{
    return SetOptionText(this, kVehicleTypes[index], item);
}

// 0x82596478 is the deleting form: it releases the text, then the base's destructor and Mem_Free.
PictureTypeList::~PictureTypeList()
{
    ReleaseText();
}

// 0x825964F0
int32_t PictureTypeList::vf10(int32_t index, GameListItem* item)
{
    return SetOptionText(this, kPictureTypes[index], item);
}

// 0x82596550
void Photos_RegisterClasses()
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
        {u"Photos", u"XuiScene", Photos_CreateInstance, XuiCppScene_DestroyInstance, &g_photosClass,
         &g_photosBaseClass},
        {u"Photos_PhotoAlbum", u"XuiList", Photos_PhotoAlbum_CreateInstance, XuiCppList_DestroyInstance,
         &g_photoAlbumListClass, &g_photoAlbumListBaseClass},
        {u"VehicleTypeList", u"XuiList", VehicleTypeList_CreateInstance, XuiCppList_DestroyInstance, &g_vehicleTypeListClass,
         &g_vehicleTypeListBaseClass},
        {u"PictureTypeList", u"XuiList", PictureTypeList_CreateInstance, XuiCppList_DestroyInstance, &g_pictureTypeListClass,
         &g_pictureTypeListBaseClass},
        {u"PhotoDownload_LevelList", u"XuiList", PhotoDownload_LevelList_CreateInstance, XuiCppList_DestroyInstance,
         &g_photoLevelListClass, &g_photoLevelListBaseClass},
        {u"PhotoDownload_SearchWho", u"XuiList", PhotoDownload_SearchWho_CreateInstance, XuiCppList_DestroyInstance,
         &g_photoSearchWhoClass, &g_photoSearchWhoBaseClass},
        {u"PhotoDownload_Age", u"XuiList", PhotoDownload_Age_CreateInstance, XuiCppList_DestroyInstance,
         &g_photoAgeListClass, &g_photoAgeListBaseClass},
        {u"PhotoDownload_Rating", u"XuiList", PhotoDownload_Rating_CreateInstance, XuiCppList_DestroyInstance,
         &g_photoRatingFilterClass, &g_photoRatingFilterBaseClass},
        {u"Photo_Rating", u"XuiList", Photo_Rating_CreateInstance, XuiCppList_DestroyInstance, &g_photoRatingClass,
         &g_photoRatingBaseClass},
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

// 0x82596A20. The rating list starts with 6 items, 0 to 5 stars.
PhotoImage::PhotoImage(void* element, uint8_t user) : element(element), user(user)
{
    XuiElementGetChildById(this->element, u"photoImage", &imageElement);
    XuiElementGetChildById(this->element, u"rating", &ratingElement);
    XuiElementGetChildById(this->element, u"ratingCaption", &ratingCaption);
    ratingList = ListFromHandle(ratingElement, g_photoRatingClass, g_photoRatingBaseClass, u"Photo_Rating");
    DeleteAllItems(ratingList);
    static_cast<Photo_Rating*>(ratingList)->itemCount = kPageSize;
    Common_util_823B2130(ratingList, kPageSize);

    LocTextReader reader{};
    AssetId id = 0;
    NamedAssets_Find("frontend_loctext", &id);
    LocTextReader_Open(&reader, &id, "frontend");
    char16_t text[kTextSize];
    LocTextReader_Get(&reader, "photos_rating", text, kTextSize, 1);
    Common_util_82A25780(ratingCaption, text);
    if (reader.data)
    {
        Asset_Release(reader.data);
        reader.data = nullptr;
    }
}

// 0x82596BD8. The listed photo arrived: it goes into the shared screen texture.
void PhotoImage_OnDownloaded(bool ok, void* data, uint32_t size, void* context)
{
    auto* const image = static_cast<PhotoImage*>(context);
    if (!ok)
    {
        image->isLoading = 0;
    }
    else
    {
        image->texture = Class82156DB0_util(data, size, &g_photoTexture) >= 0 ? &g_photoTexture : nullptr;
        ok = image->texture != nullptr;
    }
    if (image->onLoaded)
        image->onLoaded(ok, image->loadedContext, 0);
}

// 0x82596C68. Hands XUI the texture by a name made from its address, and shows it in "photoImage".
void PhotoImage_SetTexture(PhotoImage* image)
{
    constexpr uint32_t kTextureInfo08 = 24;
    if (image->xuiTexture)
        Common_util_82A53258(image->xuiTexture, 1);
    char16_t name[32];
    WString_Printf(name, 32, u"tex://%x", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(image->texture)));
    D3DSurfaceDesc desc{};
    D3DTexture_GetLevelDesc(image->texture, 0, &desc);
    XuiTextureInfo info{};
    info.width = desc.width;
    info.height = desc.height;
    info.unk08 = kTextureInfo08;
    info.unk0C = 1;
    info.unk10 = 0;
    info.format = desc.format;
    info.unk18 = 3;
    StatusDial_util(name, image->texture, &info, &image->xuiTexture);
    Common_util_82A25808(image->imageElement, name);
    image->isWanted = 1;
}

// 0x82596D20. The album's photo loads on a worker; a concept art picture is copied through a DDS file at once.
int32_t PhotoImage_Load(PhotoImage* image, int32_t id, int32_t source, ContentCallback callback, void* data)
{
    constexpr uint32_t kDds = 4;
    image->onLoaded = callback;
    image->loadedContext = data;
    if (source == kSourceAlbum)
    {
        image->texture = nullptr;
        image->isLoading = 1;
        image->loadCell = static_cast<PhotoImage**>(Mem_Alloc(sizeof(PhotoImage*)));
        *image->loadCell = image;
        PhotoAlbum_Get()->vf2(static_cast<uint32_t>(id), PhotoImage_OnAlbumPhotoLoaded, image->loadCell);
    }
    else if (source == kSourceListing)
    {
        ContentShare* const share = ContentShare_Get();
        image->isLoading = 1;
        const uint32_t count = Class82156DB0_util_82BF7258();
        for (uint32_t i = 0; i < count; ++i)
            Class82156DB0_util_82BF74D8(i);
        share->vf6(static_cast<uint32_t>(id), PhotoImage_OnDownloaded, image);
    }
    else if (source == kSourceConceptArt)
    {
        if (image->xuiTexture)
            return 0;
        image->isLoading = 1;
        if (void* const asset = Asset_Get(&g_conceptArtPictureIds[id], 1))
        {
            D3DTexture* texture = nullptr;
            TextureResource_D3DTexture(static_cast<const TextureAsset*>(asset), &texture);
            D3DXBuffer* buffer = nullptr;
            if (Class82156DB0_util_82700B38(&buffer, kDds, texture, nullptr) >= 0)
            {
                Class82156DB0_util(buffer->GetBufferPointer(), buffer->GetBufferSize(), &g_photoTexture);
                buffer->Release();
            }
            Asset_Release(asset);
        }
        image->texture = &g_photoTexture;
        if (callback)
            callback(true, data, 0);
    }
    return 1;
}

// 0x82596EF0. Steps the timeline's state, and shows a photo once its load is in.
void PhotoImage_Update(PhotoImage* image)
{
    if (!image->foundFrames)
    {
        image->foundFrames = 1;
        for (int32_t i = 0; i < 13; ++i)
        {
            if (XuiElementFindNamedFrame(image->element, kFrames[i], &image->namedFrames[i]) < 0)
            {
                image->foundFrames = 0;
                break;
            }
        }
    }
    if (image->foundFrames)
    {
        XuiTimeline* timeline = nullptr;
        if (Common_util_821CC990(image->element, &timeline) >= 0 && timeline->reachedFrame >= 0)
            PhotoImage_HandleTimelineFrame(image, timeline->namedFrames[timeline->reachedFrame].name);
    }
    if (!image->isLoading)
        return;
    if (image->loadArrived.load(std::memory_order_acquire))
    {
        if (image->loadWorked && image->loadedPhoto && image->loadedSize &&
            Class82156DB0_util(image->loadedPhoto, image->loadedSize, &g_photoTexture) >= 0)
        {
            image->texture = &g_photoTexture;
            PhotoImage_SetTexture(image);
        }
        else
        {
            image->texture = nullptr;
        }
        image->isLoading = 0;
        if (image->onLoaded)
            image->onLoaded(image->texture != nullptr, image->loadedContext, 0);
        if (image->loadedPhoto)
        {
            Mem_Free(image->loadedPhoto);
            image->loadedPhoto = nullptr;
        }
        image->loadedSize = 0;
        image->loadWorked = 0;
        image->loadArrived.store(0);
    }
    else if (image->texture)
    {
        image->isLoading = 0;
        PhotoImage_SetTexture(image);
    }
}

// 0x82597088
int32_t PhotoImage_PlayFrameRange(PhotoImage* image, int32_t start, int32_t end)
{
    if (!image->foundFrames)
        return 0;
    XuiElementPlayTimeline(image->element, image->namedFrames[start], image->namedFrames[start], image->namedFrames[end], 0, 0);
    return 1;
}

// 0x825970F0. Moves viewState on once the timeline reaches the state's named frame.
void PhotoImage_HandleTimelineFrame(PhotoImage* image, const char16_t* frame)
{
    switch (image->viewState)
    {
    case 0:
        if (WString_Compare(kFrames[kFrameTransInDone], frame) == 0)
            image->viewState = 1;
        break;
    case 1:
        if (image->isWanted)
        {
            if (!image->isBeingRated)
                return;
            PhotoImage_PlayFrameRange(image, kFrameShrinkStart, kFrameShrinkEnd);
            image->viewState = 4;
        }
        else
        {
            PhotoImage_PlayFrameRange(image, kFrameTransOutStart, kFrameTransOutEnd);
            image->viewState = 2;
        }
        break;
    case 2:
        if (WString_Compare(kFrames[kFrameTransOutDone], frame) != 0)
            return;
        if (image->xuiTexture)
        {
            Common_util_82A53258(image->xuiTexture, 1);
            image->texture = nullptr;
            image->xuiTexture = nullptr;
        }
        image->viewState = 3;
        break;
    case 3:
        if (!image->isWanted)
            return;
        PhotoImage_PlayFrameRange(image, kFrameTransInStart, kFrameTransInEnd);
        image->viewState = 0;
        break;
    case 4:
        if (WString_Compare(kFrames[kFrameShrinkDone], frame) == 0)
            PhotoImage_SetViewState(image, 5);
        break;
    case 5:
        if (image->isBeingRated)
            return;
        PhotoImage_PlayFrameRange(image, kFrameExpandStart, kFrameExpandEnd);
        image->viewState = 6;
        break;
    case 6:
        if (WString_Compare(kFrames[kFrameExpandDone], frame) == 0)
            image->viewState = 1;
        break;
    default:
        break;
    }
}

// 0x82597270. State 5 refills the rating list and hands it the user's focus.
void PhotoImage_SetViewState(PhotoImage* image, int32_t state)
{
    switch (state)
    {
    case 0: PhotoImage_PlayFrameRange(image, kFrameTransInStart, kFrameTransInEnd); break;
    case 2: PhotoImage_PlayFrameRange(image, kFrameTransOutStart, kFrameTransOutEnd); break;
    case 3:
        if (image->xuiTexture)
        {
            Common_util_82A53258(image->xuiTexture, 1);
            image->texture = nullptr;
            image->xuiTexture = nullptr;
        }
        break;
    case 4: PhotoImage_PlayFrameRange(image, kFrameShrinkStart, kFrameShrinkEnd); break;
    case 5:
        DeleteAllItems(image->ratingList);
        static_cast<Photo_Rating*>(image->ratingList)->itemCount = kPageSize;
        Common_util_823B2130(image->ratingList, kPageSize);
        j_XuiElementSetUserFocus(image->ratingElement, static_cast<uint8_t>(image->user));
        break;
    case 6: PhotoImage_PlayFrameRange(image, kFrameExpandStart, kFrameExpandEnd); break;
    default: break;
    }
    image->viewState = state;
}

// 0x82597370. The album's load is in; the image may have gone, leaving the cell cleared.
void PhotoImage_OnAlbumPhotoLoaded(void* context, PhotoAlbum_140_04* result)
{
    auto* const cell = static_cast<PhotoImage**>(context);
    std::unique_lock<std::mutex> lock(g_photoLoadMutex);
    if (PhotoImage* const image = *cell)
    {
        image->loadCell = nullptr;
        image->loadWorked = result->succeeded;
        if (result->succeeded && result->photo && result->photoSize)
        {
            image->loadedSize = result->photoSize;
            image->loadedPhoto = Mem_Alloc(result->photoSize);
            std::memcpy(image->loadedPhoto, result->photo, result->photoSize);
        }
        else
        {
            image->texture = nullptr;
        }
        image->loadArrived.store(1, std::memory_order_release);
        lock.unlock();
    }
    else
    {
        lock.unlock();
        LocalAlbum_Update(PhotoAlbum_Get(), true);
    }
    Mem_Free(cell);
}

// 0x82597458 is the deleting form: the base's destructor, then Mem_Free.
Photo_Rating::~Photo_Rating() = default;

Photo_Rating::Photo_Rating()
{
    NamedAssets_Find("photo_fullratingstar", &fullStarId);
    NamedAssets_Find("photo_emptyratingstar", &emptyStarId);
}

// The vtable holds XuiClassList_vf1_wrapper itself here.
int32_t Photo_Rating::HandleMessage(XuiMessage* message)
{
    return XuiClassList_vf1_wrapper(this, message);
}

// 0x825974B0
int32_t Photo_Rating::vf10(int32_t index, GameListItem* item)
{
    for (int32_t i = 0; i < 5; ++i)
    {
        if (index > 0)
        {
            ListItem_SetImageAsset(item, i, &fullStarId);
            --index;
        }
        else
        {
            ListItem_SetImageAsset(item, i, &emptyStarId);
        }
    }
    return 1;
}

// The vtable holds Get32_1C_82CC58A8 itself here.
int32_t Photo_Rating::vf12()
{
    return itemCount;
}

// 0x82597510
Photos_PhotoAlbum::Photos_PhotoAlbum()
{
    album = PhotoAlbum_Get();
    contentShare = ContentShare_Get();
    albumItems = Array_Create(sizeof(PhotoAlbumItem*), 30);
    AssetId id = 0;
    corruptTexture = NamedAssets_Find("photosandvideostex_corrupt", &id) ? Asset_Get(&id, 0) : nullptr;
}

// 0x82597618 is the deleting form. Waits for the album's loads, then frees the items.
Photos_PhotoAlbum::~Photos_PhotoAlbum()
{
    while (loadsInFlight.load() > 0)
    {
        LoadingScreen_KeepAlive();
        LocalAlbum_Update(album, false);
    }
    LocalAlbum_Update(album, true);
    entryCount = 0;
    totalCount = 0;
    itemCount = 0;
    firstItem = 0;
    isListed = 0;
    if (albumItems)
    {
        Photos_PhotoAlbum_ClearItems(this);
        Mem_Free(albumItems);
        albumItems = nullptr;
    }
    if (corruptTexture)
    {
        Asset_Release(corruptTexture);
        corruptTexture = nullptr;
    }
}

// The vtable holds XuiClassList_vf1_wrapper itself here.
int32_t Photos_PhotoAlbum::HandleMessage(XuiMessage* message)
{
    return XuiClassList_vf1_wrapper(this, message);
}

// 0x825976E0. Starts over from the source; the concept art count follows the flags the scene read.
int32_t UsesStr_photoalbum_helper_825976E0(Photos_PhotoAlbum* list, int32_t source, int32_t hasSixPictures, int32_t hasTwelvePictures,
                                           int32_t hasAllPictures)
{
    list->pendingThumbnails = 0;
    if (list->albumItems)
        Photos_PhotoAlbum_ClearItems(list);
    list->source = source;
    list->listingFailed = 0;
    list->isListed = 1;
    list->firstEntry = 0;
    list->firstItem = 0;
    if (source == kSourceListing)
    {
        list->entryCount = static_cast<int32_t>(list->contentShare->vf0());
        list->totalCount = static_cast<int32_t>(list->contentShare->listedEnd);
        list->itemCount = list->totalCount > kPageSize ? kPageSize * 2 : kPageSize;
    }
    else if (source == kSourceConceptArt)
    {
        const int32_t count = hasAllPictures ? kConceptArtCount : hasTwelvePictures ? kPageSize * 2 : hasSixPictures ? kPageSize : 0;
        list->entryCount = count;
        list->totalCount = count;
        list->itemCount = count;
    }
    else if (source == kSourceAlbum)
    {
        ReplayAlbum_FindSaved(list->album);
        list->entryCount = static_cast<int32_t>(list->album->vf0());
        list->totalCount = list->entryCount;
        list->itemCount = static_cast<int32_t>(list->album->slotCount);
    }
    if (list->itemCount > 0)
    {
        Common_util_823B2130(list, list->itemCount);
        return 1;
    }
    return 0;
}

// 0x82597828
void Photos_PhotoAlbum_ClearItems(Photos_PhotoAlbum* list)
{
    list->blocksInput = 0;
    const int32_t count = ItemCount(list);
    for (int32_t i = 0; i < count; ++i)
    {
        GameListItem* const item = list->Item(i);
        if (item->columns[0].image)
            ListItem_ClearImage(XuiSend_XM_2009(list->object, i), item, 0);
        item->userData = nullptr;
    }
    DeleteAllItems(list);
    for (uint32_t i = 0; i < Array_Count(list->albumItems); ++i)
    {
        auto** const slot = static_cast<PhotoAlbumItem**>(Array_At(list->albumItems, i));
        if (PhotoAlbumItem* const data = *slot)
        {
            if (data->thumbnail)
            {
                Resource_UnbindAndRelease(&data->thumbnail);
                data->thumbnail = nullptr;
            }
            if (data->thumbnailFile)
            {
                Mem_Free(data->thumbnailFile);
                data->thumbnailFile = nullptr;
            }
            delete data;
            *slot = nullptr;
        }
    }
    list->albumItems->end = list->albumItems->begin;
}

// 0x82597970. Once the album's loads for the page are in, hands each item its thumbnail callback.
void Photos_PhotoAlbum_Update(Photos_PhotoAlbum* list)
{
    if (list->source != kSourceAlbum)
        return;
    if (list->loadsInFlight.load() > 0)
    {
        if (!list->blocksInput)
            list->blocksInput = 1;
        return;
    }
    if (!list->blocksInput)
        return;
    if (list->isRenaming)
    {
        list->onRenamed(true, list->renameContext, 0);
        list->isRenaming = 0;
        list->blocksInput = 0;
        return;
    }
    if (!list->askedForThumbnails)
    {
        const int32_t end = std::min(list->firstItem + kPageSize, list->itemCount);
        for (int32_t i = list->firstItem; i < end; ++i)
        {
            GameListItem* const item = list->Item(i);
            PhotoAlbumItem* const data = ItemData(item);
            if (data->hasThumbnail || (data->infoLoad != kLoadDone && data->infoLoad != kLoadFailed) ||
                (data->thumbnailLoad != kLoadDone && data->thumbnailLoad != kLoadFailed))
                continue;
            if (item->columns[0].image)
                ListItem_ClearImage(XuiSend_XM_2009(list->object, i), item, 0);
            ++list->pendingThumbnails;
            ListItem_SetImageCallback(item, 0, PhotoAlbumItem_GetTexture, data, PhotoAlbumItem_ReleaseTexture);
        }
        list->askedForThumbnails = 1;
    }
    if (list->askedForThumbnails && list->pendingThumbnails <= 0)
    {
        list->pendingThumbnails = 0;
        list->askedForThumbnails = 0;
        list->blocksInput = 0;
    }
}

// 0x82597B00. The page is 6 items; a listing asks the service for the next page, the others load theirs.
int32_t UsesStr_photos_searching_helper_82597B00(Photos_PhotoAlbum* list, int32_t index, int32_t old)
{
    const int32_t first = list->firstItem;
    if (index >= first && index < first + kPageSize)
        return 0;
    if (!list->isListed)
    {
        Common_util_82570CA0(list->object, old);
        return 0;
    }
    if (index < first)
    {
        list->firstItem = first - kPageSize;
        XuiList_util(list->object, list->firstItem);
        if (list->source == kSourceListing)
            list->firstEntry -= kPageSize;
    }
    else
    {
        list->firstItem = first + kPageSize;
        XuiList_util(list->object, list->firstItem);
        if (list->source == kSourceListing)
            list->firstEntry += kPageSize;
    }

    if (list->source == kSourceListing)
    {
        list->isListed = 0;
        list->blocksInput = 1;
        ContentShareQuery query{};
        query.pictureType = static_cast<uint32_t>(list->searchPictureType);
        query.vehicleType = static_cast<uint32_t>(list->searchVehicleType);
        query.level = static_cast<uint32_t>(list->searchLevel);
        query.searchText = list->searchText;
        query.ownerFilter = static_cast<uint32_t>(list->searchWho);
        query.recentOnly = static_cast<uint32_t>(list->searchAge);
        query.ratingBand = static_cast<uint32_t>(list->searchRating);
        query.filtersByLevel = list->searchLevel != kAnyLevel;
        Class8215BD30_util(list->contentShare, ListOwner(list), &query, static_cast<uint32_t>(list->firstEntry), kPageSize,
                           Photos_PhotoAlbum_OnSearchDone, list);
        return 1;
    }
    const int32_t end = std::min(list->firstItem + kPageSize, list->itemCount);
    for (int32_t i = list->firstItem; i < end; ++i)
    {
        if (list->source == kSourceConceptArt)
            Class821574A8_util_82598408(list, i, list->Item(i));
        else
            Photos_PhotoAlbum_LoadLocalItem(list, list->Item(i));
    }
    return 0;
}

// 0x82597D28. The listing's page is in: refill it, keep at most a page either side and add room past it.
void Photos_PhotoAlbum_ApplySearchResults(Photos_PhotoAlbum* list)
{
    bool changed = false;
    list->entryCount = static_cast<int32_t>(list->contentShare->vf0());
    list->totalCount = static_cast<int32_t>(list->contentShare->listedEnd);
    for (int32_t i = list->firstItem; i < list->firstItem + kPageSize; ++i)
        list->vf10(i, list->Item(i));
    if (list->firstItem >= kPageSize * 2)
    {
        Photos_PhotoAlbum_RemovePage(list, 0);
        list->firstItem -= kPageSize;
        changed = true;
    }
    else if (list->firstItem + kPageSize * 2 < list->itemCount)
    {
        Photos_PhotoAlbum_RemovePage(list, list->itemCount - kPageSize);
        changed = true;
    }

    if (list->firstEntry >= kPageSize && list->firstItem < kPageSize)
    {
        Common_util_823B2130(list, kPageSize);
        list->firstItem += kPageSize;
        list->itemCount = ItemCount(list);
        changed = true;
    }
    else if (list->firstEntry + list->entryCount < list->totalCount && list->firstItem + kPageSize >= list->itemCount)
    {
        list->isInserting = 1;
        XuiCommonList_util(list->object, ItemCount(list), kPageSize);
        list->isInserting = 0;
        list->itemCount = ItemCount(list);
        changed = true;
    }
    if (changed)
    {
        Common_util_82570CA0(list->object, list->firstItem);
        XuiList_util(list->object, list->firstItem);
    }
}

// 0x82597EF0. A listing reuses the item's photo; only the page's items name an entry.
int32_t Photos_PhotoAlbum::vf10(int32_t index, GameListItem* item)
{
    PhotoAlbumItem* data = nullptr;
    if (source == kSourceListing && item->userData)
    {
        data = ItemData(item);
        ListItem_ClearImage(XuiSend_XM_2009(object, index), item, 0);
    }
    else
    {
        data = new PhotoAlbumItem();
        *static_cast<PhotoAlbumItem**>(Array_Push(&albumItems)) = data;
    }
    data->entry = -1;
    data->isCorrupt = 0;
    data->hasThumbnail = 0;
    data->infoLoad = 0;
    data->thumbnailLoad = 0;
    data->thumbnailSize = kThumbnailCapacity;
    data->thumbnailFile = nullptr;
    data->thumbnail = nullptr;
    data->list = this;
    if (source == kSourceListing)
    {
        if (isListed && index >= firstItem && index < firstItem + std::min(entryCount, kPageSize))
            data->entry = index - firstItem;
    }
    else if (index < totalCount)
    {
        data->entry = index;
    }
    item->userData = data;
    if (source == kSourceListing)
        ListItem_SetImageCallback(item, 0, PhotoAlbumItem_GetTexture, data, PhotoAlbumItem_ReleaseTexture);
    else if (source == kSourceConceptArt)
        Class821574A8_util_82598408(this, index, item);
    else
        Photos_PhotoAlbum_LoadLocalItem(this, item);
    return 1;
}

// 0x8259F048
int32_t Photos_PhotoAlbum::vf12()
{
    return itemCount;
}

// 0x82598060
int32_t Photos_PhotoAlbum_GetSelectedId(Photos_PhotoAlbum* list)
{
    if (const PhotoAlbumItem* const data = CurrentData(list))
        return data->entry;
    return XuiSend_XM_2007(list->object);
}

// 0x825980B0. Retitles the photo in the album, which rewrites its slot once the thumbnail is read back.
void Photos_PhotoAlbum_RenameSelected(Photos_PhotoAlbum* list, const char16_t* name, void* data)
{
    PhotoAlbumItem* const item = CurrentData(list);
    list->renameContext = data;
    list->onRenamed = MultiRef_callback_callback_82593E10;
    WString_CopyN(item->title, kTitleSize, name, kTitleSize - 1);
    list->isRenaming = 1;
    list->blocksInput = 1; // port only, as in Photos_PhotoAlbum_LoadLocalItem
    ++list->loadsInFlight;
    PhotoAlbum* const album = list->album;
    AssetId id = 0;
    const auto entry = static_cast<uint32_t>(item->entry);
    SaveSlotAlbum_GetEntryAssetId(album, entry, &id, nullptr, 0);
    if (album->retagState == 0 && g_session.hasFirstPlayer && Storage_ContainsAsset(&id, g_session.players[0], false, false))
    {
        album->retaggedUserData = list;
        album->retagEntry = entry;
        album->retagThumbnailSize = kRetagThumbnailSize;
        album->onRetagged = MultiRef_callback_callback_82598A78;
        album->retagSlot = id;
        WString_CopyN(album->retagName, 256, name, 255);
        album->retagState = 1;
        if (!Class82157E70_util_824A3200(album, entry, album->retagThumbnail, &album->retagThumbnailSize, MultiRef_callback_callback,
                                         album))
            album->retagState = 7;
    }
    else
    {
        album->retagState = 7;
    }
}

// 0x825981F0. Deletes the photo's slot and closes the gap, loading the photo that moves onto the page.
void Photos_PhotoAlbum_RemoveSelected(Photos_PhotoAlbum* list)
{
    GameListItem* const item = Class82156DB0_util_823B2038(list);
    const int32_t index = XuiSend_XM_2007(list->object);
    PhotoAlbumItem* const data = ItemData(item);
    const int32_t entry = data->entry;
    ListItem_ClearImage(XuiSend_XM_2009(list->object, index), item, 0);
    item->userData = nullptr;
    list->isInserting = 1;
    Common_util_823B1758(list->object, index, 1);
    list->isInserting = 0;
    list->itemCount = ItemCount(list);
    for (uint32_t i = 0; i < Array_Count(list->albumItems);)
    {
        void* const slot = Array_At(list->albumItems, i);
        if (*static_cast<PhotoAlbumItem**>(slot) == data)
            Array_RemoveElement(list->albumItems, slot);
        else
            ++i;
    }
    delete data;

    PhotoAlbum* const album = list->album;
    AssetId id = 0;
    if (SaveSlotAlbum_GetEntryAssetId(album, static_cast<uint32_t>(entry), &id, nullptr, 0))
        Group8228F978(&id, g_session.players[0]);
    ReplayAlbum_FindSaved(album);
    list->entryCount = static_cast<int32_t>(album->vf0());
    list->totalCount = list->entryCount;
    for (int32_t i = index; i < list->itemCount; ++i)
    {
        if (PhotoAlbumItem* const moved = ItemData(list->Item(i)); moved && moved->entry > -1)
            --moved->entry;
    }
    list->isInserting = 1;
    XuiCommonList_util(list->object, ItemCount(list), 1);
    list->isInserting = 0;
    list->itemCount = ItemCount(list);
    Common_util_82570CA0(list->object, list->firstItem);
    XuiList_util(list->object, list->firstItem);
    if (list->firstItem + 5 < list->itemCount)
        Photos_PhotoAlbum_LoadLocalItem(list, list->Item(list->firstItem + 5));
}

// 0x82598408. Concept art shows its thumbnail asset.
void Class821574A8_util_82598408(Photos_PhotoAlbum* list, int32_t index, GameListItem* item)
{
    PhotoAlbumItem* const data = ItemData(item);
    if (!data || data->entry < 0)
        return;
    data->hasThumbnail = 1;
    data->worldIndex = 2;
    data->title[0] = u'\0';
    if (item->columns[0].image)
        ListItem_ClearImage(XuiSend_XM_2009(list->object, index), item, 0);
    ListItem_SetImageAsset(item, 0, &g_conceptArtThumbnailIds[index]);
}

// 0x825984A8. Reads the entry's title and date, then loads its info and thumbnail on the album's worker.
void Photos_PhotoAlbum_LoadLocalItem(Photos_PhotoAlbum* list, GameListItem* item)
{
    const Profile* const owner = ListOwner(list);
    PhotoAlbumItem* const data = ItemData(item);
    if (!data || data->entry < 0)
        return;
    if (data->thumbnailFile)
    {
        std::memset(data->thumbnailFile, 0, kThumbnailCapacity);
    }
    else
    {
        data->thumbnailFile = Mem_Alloc(kThumbnailCapacity);
        data->thumbnailSize = kThumbnailCapacity;
    }
    const auto entry = static_cast<uint32_t>(data->entry);
    PhotoAlbum_GetEntryInfo(list->album, entry, nullptr, nullptr, 0, data->title, kTitleSize - 1, &data->date, nullptr,
                            nullptr);
    data->authorXuid = owner->xuid;
    // Port only: a load can be in before the next update, which on the Xbox always sees it run and then sets this.
    list->blocksInput = 1;
    data->infoLoad = kLoadRunning;
    ++list->loadsInFlight;
    if (!list->album->vf2(entry, PhotoAlbumItem_OnInfoLoaded, data))
        data->infoLoad = kLoadFailed;
    data->thumbnailLoad = kLoadRunning;
    ++list->loadsInFlight;
    if (!Class82157E70_util_824A3200(list->album, entry, data->thumbnailFile, &data->thumbnailSize, PhotoAlbumItem_OnDataLoaded, data))
    {
        data->thumbnailLoad = kLoadFailed;
        if (data->thumbnailFile)
        {
            Mem_Free(data->thumbnailFile);
            data->thumbnailFile = nullptr;
        }
    }
}

// 0x82598648. Drops the 6 items from index on.
void Photos_PhotoAlbum_RemovePage(Photos_PhotoAlbum* list, int32_t index)
{
    for (int32_t n = 0; n < kPageSize; ++n)
    {
        GameListItem* const item = list->Item(index);
        PhotoAlbumItem* const data = ItemData(item);
        if (data)
        {
            ListItem_ClearImage(XuiSend_XM_2009(list->object, index), item, 0);
            item->userData = nullptr;
        }
        list->isInserting = 1;
        Common_util_823B1758(list->object, index, 1);
        list->isInserting = 0;
        for (uint32_t i = 0; i < Array_Count(list->albumItems);)
        {
            void* const slot = Array_At(list->albumItems, i);
            if (*static_cast<PhotoAlbumItem**>(slot) == data)
                Array_RemoveElement(list->albumItems, slot);
            else
                ++i;
        }
        delete data;
    }
    list->itemCount = ItemCount(list);
}

// 0x82598738
void Photos_PhotoAlbum_OnSearchDone(bool ok, void* context, int32_t)
{
    auto* const list = static_cast<Photos_PhotoAlbum*>(context);
    list->blocksInput = 0;
    if (ok)
    {
        list->isListed = 1;
        Photos_PhotoAlbum_ApplySearchResults(list);
    }
    else
    {
        list->listingFailed = 1;
    }
}

// 0x82598760. Makes the thumbnail from the listing's or the album's data; a bad one shows the corrupt picture.
D3DTexture* PhotoAlbumItem_GetTexture(void* context)
{
    auto* const data = static_cast<PhotoAlbumItem*>(context);
    Photos_PhotoAlbum* const list = data->list;
    D3DTexture* texture = nullptr;
    int32_t result = 0;
    if (list->source)
    {
        data->thumbnailFile = Mem_Alloc(kThumbnailCapacity);
        data->thumbnailSize = kThumbnailCapacity;
        if (data->entry >= 0 && data->entry < std::min(list->entryCount, kPageSize) &&
            Class82156DB0_callback_helper(list->contentShare, static_cast<uint32_t>(data->entry), &data->worldIndex, &data->authorXuid,
                                          data->title, &data->date, data->thumbnailFile, &data->thumbnailSize, &data->isOwnPhoto,
                                          &data->rating))
        {
            result = Class82157F48_util_827018E0(g_device, data->thumbnailFile, kThumbnailCapacity, &texture);
            data->isCorrupt = 0;
            data->hasThumbnail = 1;
            data->thumbnail = texture;
        }
        if (!texture)
        {
            Mem_Free(data->thumbnailFile);
            data->thumbnailFile = nullptr;
        }
    }
    else
    {
        if (list->loadsInFlight.load() > 0 || data->entry < 0)
            return nullptr;
        --list->pendingThumbnails;
        if (data->infoLoad == kLoadDone && data->thumbnailLoad == kLoadDone)
        {
            if (!data->thumbnailFile)
                return nullptr;
            result = Class82157F48_util_827018E0(g_device, data->thumbnailFile, kThumbnailCapacity, &texture);
            data->isCorrupt = 0;
            data->hasThumbnail = 1;
            data->thumbnail = texture;
            if (!texture)
            {
                Mem_Free(data->thumbnailFile);
                data->thumbnailFile = nullptr;
            }
        }
        else if (data->infoLoad == kLoadFailed || data->thumbnailLoad == kLoadFailed)
        {
            result = kCorruptResult;
        }
        else
        {
            return nullptr;
        }
    }
    if (result < 0)
    {
        if (list->corruptTexture)
            TextureResource_D3DTexture(static_cast<const TextureAsset*>(list->corruptTexture), &texture);
        if (list->source == kSourceListing)
            data->entry = -1;
        data->isCorrupt = 1;
        data->hasThumbnail = 0;
        data->infoLoad = 0;
        data->thumbnailLoad = 0;
    }
    return texture;
}

// 0x82598958
void PhotoAlbumItem_ReleaseTexture(void* context)
{
    auto* const data = static_cast<PhotoAlbumItem*>(context);
    if (data->thumbnail)
    {
        Resource_UnbindAndRelease(&data->thumbnail);
        data->thumbnail = nullptr;
    }
    if (data->thumbnailFile)
    {
        Mem_Free(data->thumbnailFile);
        data->thumbnailFile = nullptr;
    }
    if (data->list->source == kSourceListing)
        data->entry = -1;
    data->isCorrupt = 0;
    data->hasThumbnail = 0;
    data->infoLoad = 0;
    data->thumbnailLoad = 0;
}

// 0x825989D0
void PhotoAlbumItem_OnInfoLoaded(void* context, PhotoAlbum_140_04* result)
{
    auto* const data = static_cast<PhotoAlbumItem*>(context);
    if (result->succeeded)
    {
        data->worldIndex = result->worldIndex;
        data->isOwnPhoto = result->isOwnPhoto;
        data->infoLoad = kLoadDone;
    }
    else
    {
        data->infoLoad = kLoadFailed;
    }
    --data->list->loadsInFlight;
}

// 0x82598A30
void PhotoAlbumItem_OnDataLoaded(IoResult* result, void* context)
{
    auto* const data = static_cast<PhotoAlbumItem*>(context);
    data->thumbnailLoad = result->status.load() == 0 ? kLoadDone : kLoadFailed;
    --data->list->loadsInFlight;
}

// 0x82598A78. The album's retag is done.
void MultiRef_callback_callback_82598A78(int32_t, void* list)
{
    --static_cast<Photos_PhotoAlbum*>(list)->loadsInFlight;
}

// 0x82598AA0 is the deleting form: it releases the text, then the base's destructor and Mem_Free.
PhotoDownload_LevelList::~PhotoDownload_LevelList()
{
    ReleaseText();
}

// 0x82598B18
int32_t PhotoDownload_LevelList::vf10(int32_t index, GameListItem* item)
{
    return SetOptionText(this, kLevels[index].key, item);
}

// 0x82598B78 is the deleting form: it releases the text, then the base's destructor and Mem_Free.
PhotoDownload_SearchWho::~PhotoDownload_SearchWho()
{
    ReleaseText();
}

// 0x82598BF0
int32_t PhotoDownload_SearchWho::vf10(int32_t index, GameListItem* item)
{
    return SetOptionText(this, kSearchWho[index], item);
}

// 0x82598C50 is the deleting form: it releases the text, then the base's destructor and Mem_Free.
PhotoDownload_Age::~PhotoDownload_Age()
{
    ReleaseText();
}

// 0x82598CC8
int32_t PhotoDownload_Age::vf10(int32_t index, GameListItem* item)
{
    return SetOptionText(this, kAges[index], item);
}

// 0x82598D28 is the deleting form: it releases the text, then the base's destructor and Mem_Free.
PhotoDownload_Rating::~PhotoDownload_Rating()
{
    ReleaseText();
}

// 0x82598DA0
int32_t PhotoDownload_Rating::vf10(int32_t index, GameListItem* item)
{
    return SetOptionText(this, kRatings[index], item);
}
