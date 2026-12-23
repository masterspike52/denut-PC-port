#pragma once

#include <atomic>
#include <cstdint>

#include "core/asset_id.h"
#include "game/achievements.h"
#include "game/app.h"
#include "game/content_albums.h"
#include "game/localization.h"
#include "game/ui.h"
#include "game/xui_list.h"

struct D3DTexture;
struct Profile;
struct Photos_PhotoAlbum;

// One slot of the photo album list, 336 bytes on the Xbox; offsets in comments are the Xbox's.
struct PhotoAlbumItem
{
    int32_t entry;          // 0x00, the album or listing entry, -1 for none
    uint32_t thumbnailSize; // 0x04, thumbnailFile's size
    void* thumbnailFile;    // 0x08, the thumbnail's file data
    D3DTexture* thumbnail;  // 0x0C, the thumbnail made from it
    uint32_t worldIndex;    // 0x10, the header word: an index into g_worldChallenges, 0 for none
    uint8_t unk14[4];
    uint64_t authorXuid; // 0x18, the author's XUID
    uint8_t isOwnPhoto;  // 0x20, set for the player's own photos, the only ones that can be uploaded
    float rating;        // 0x24, its rating
    XSystemTime date;    // 0x28, its date
    char16_t title[129]; // 0x38, its title
    Photos_PhotoAlbum* list; // 0x13C, its list
    int32_t isCorrupt;     // 0x140, set when its data is corrupt
    int32_t hasThumbnail;  // 0x144, set once its thumbnail is made
    int32_t infoLoad;      // 0x148, its info's load: 1 running, 2 failed, 3 done
    int32_t thumbnailLoad; // 0x14C, its thumbnail data's load, the same
};

// The "Photos_PhotoAlbum" list (vtable 0x821574A8), 640 bytes on the Xbox: a page of 6 photos at a time.
struct Photos_PhotoAlbum : XuiClassList
{
    Photos_PhotoAlbum();            // 0x82597510
    ~Photos_PhotoAlbum() override;  // 0x82597618, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x82597EF0
    int32_t vf12() override;                                         // 0x8259F048

    int32_t unk1C = 0;
    int32_t entryCount = 0; // 0x20, the entries: the album's photos, the listing's or the concept art's
    int32_t totalCount = 0; // 0x24, the listing's total
    int32_t itemCount = 0;  // 0x28, the items
    int32_t firstItem = 0;  // 0x2C, the page's first item
    std::atomic<int32_t> loadsInFlight{0}; // 0x30, the album loads in flight
    int32_t pendingThumbnails = 0;  // 0x34, the thumbnails asked for and not yet given
    int32_t askedForThumbnails = 0; // 0x38, set once the page's thumbnails were asked for
    Array* albumItems;              // 0x3C, the PhotoAlbumItem pointers
    PhotoAlbum* album;          // 0x40
    ContentShare* contentShare; // 0x44
    char16_t searchText[256] = {}; // 0x48, the search's description
    int32_t searchPictureType = 0; // 0x248, the search's picture type
    int32_t searchVehicleType = 0; // 0x24C, its vehicle type
    int32_t searchAge = 0;         // 0x250, its age
    int32_t searchRating = 0;      // 0x254, its rating
    int32_t searchWho = 0;         // 0x258, whose photos
    int32_t searchLevel = 0;       // 0x25C, its level
    int32_t firstEntry = 0;        // 0x260, the listing's first entry
    int32_t isListed = 0;          // 0x264, set once the page's listing is in
    int32_t listingFailed = 0;     // 0x268, set once a listing failed
    void* corruptTexture;          // 0x26C, the "photosandvideostex_corrupt" texture asset
    int32_t source = 0;            // 0x270, the source: 0 the album, 1 the listing, 2 the concept art
    int32_t isRenaming = 0;        // 0x274, set while a rename waits for the album
    ContentCallback onRenamed = nullptr; // 0x278, called once it's done
    void* renameContext = nullptr;       // 0x27C
};

// The base the port gives the scene's option lists, 68 bytes on the Xbox each: their texts are "frontend" keys.
struct PhotosOptionList : XuiClassList
{
    PhotosOptionList(); // inlined into each CreateInstance
    int32_t HandleMessage(XuiMessage* message) override; // 0x825CD220
    int32_t vf12() override;                               // 0x82CC58A8
    void ReleaseText();

    int32_t itemCount = 0;    // 0x1C, the item count
    LocTextReader textReader; // 0x20, "frontend_loctext"'s "frontend" section
};

struct VehicleTypeList : PhotosOptionList // vtable 0x82156CF0
{
    ~VehicleTypeList() override; // 0x825963A0, its deleting form
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x82596418
};

struct PictureTypeList : PhotosOptionList // vtable 0x82156D50
{
    ~PictureTypeList() override; // 0x82596478, its deleting form
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x825964F0
};

struct PhotoDownload_LevelList : PhotosOptionList // vtable 0x82157770
{
    ~PhotoDownload_LevelList() override; // 0x82598AA0, its deleting form
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x82598B18
};

struct PhotoDownload_SearchWho : PhotosOptionList // vtable 0x821577D0
{
    ~PhotoDownload_SearchWho() override; // 0x82598B78, its deleting form
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x82598BF0
};

struct PhotoDownload_Age : PhotosOptionList // vtable 0x82157830
{
    ~PhotoDownload_Age() override; // 0x82598C50, its deleting form
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x82598CC8
};

struct PhotoDownload_Rating : PhotosOptionList // vtable 0x82157890
{
    ~PhotoDownload_Rating() override; // 0x82598D28, its deleting form
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x82598DA0
};

// The "Photo_Rating" list (vtable 0x82157228), 40 bytes on the Xbox: item N shows N of 5 stars.
struct Photo_Rating : XuiClassList
{
    Photo_Rating(); // inlined into Photo_Rating_CreateInstance
    ~Photo_Rating() override; // 0x82597458, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x825974B0
    int32_t vf12() override;                                         // 0x82CC58A8

    int32_t itemCount = 0;   // 0x1C, the item count
    AssetId fullStarId = 0;  // 0x20, "photo_fullratingstar"
    AssetId emptyStarId = 0; // 0x24, "photo_emptyratingstar"
};

// The photo shown full size, 148 bytes on the Xbox, with its rating stars; viewState steps through its timeline.
struct PhotoImage
{
    PhotoImage(void* element, uint8_t user); // 0x82596A20

    void* element;          // 0x00, the "photoDisplay" element
    void* ratingElement = nullptr; // 0x04, "rating"
    void* imageElement = nullptr;  // 0x08, "photoImage"
    void* ratingCaption = nullptr; // 0x0C, "ratingCaption"
    int32_t viewState = 3;    // 0x10, the view state: 0 coming in, 1 shown, 2 going out, 3 hidden, 4 to 6 the rating's
    int32_t isWanted = 0;     // 0x14, set while a photo is to be shown
    int32_t isBeingRated = 0; // 0x18, set while it's rated
    PhotoImage** loadCell = nullptr;     // 0x1C, the album load's cell
    std::atomic<int32_t> loadArrived{0}; // 0x20, set once the album load is in
    int32_t loadWorked = 0;    // 0x24, it worked
    void* loadedPhoto = nullptr; // 0x28, the photo it gave
    uint32_t loadedSize = 0; // 0x2C, its size
    int32_t foundFrames = 0; // 0x30, set once the named frames were found
    int32_t namedFrames[13]; // 0x34, the named frames, as the kFrames table
    void* xuiTexture = nullptr; // 0x68, XUI's texture
    void* unk6C = nullptr;      // 0x6C
    D3DTexture* texture = nullptr; // 0x70, the photo's texture
    int32_t isLoading = 0;    // 0x74, set while a load is pending
    int32_t user;             // 0x78, the user
    XuiClassList* ratingList; // 0x7C, the rating list
    ContentCallback onRated = nullptr;  // 0x80, called once a rating is picked
    void* ratedContext = nullptr;       // 0x84
    ContentCallback onLoaded = nullptr; // 0x88, called once a load is done
    void* loadedContext = nullptr;      // 0x8C
    void* heldAsset = nullptr;          // 0x90, an asset released with it
};

// What STRING_VERIFY_RESPONSE the profanity check fills: the count, then each string's HRESULT.
struct PhotosVerifyResponse
{
    uint16_t stringCount; // 0x00
    int32_t* results;     // 0x04, its results: firstResult alone
    int32_t firstResult;  // 0x08
};

// The profanity check's locale for each language.
extern const char* const g_verifyLocales[10];

// The photo album scene (scene 30, vtable 0x82156DB0), 16960 bytes on the Xbox; offsets in comments are the Xbox's.
struct Photos : UIScene
{
    Photos();           // 0x82591A18
    ~Photos() override; // 0x82591B98, its deleting form
    int32_t ProcessMessage(XuiMessage* message) override;           // 0x825918A8
    int32_t OnInit(const void* data) override;                      // 0x82591ED8, data is the AlbumSceneParams
    void vf5() override;                                            // 0x82591E98
    void vf6(float frameTime) override;                             // 0x82592678
    int32_t vf13(void* source, int32_t unk, uint8_t user) override; // 0x82592B20

    uint8_t unkB1[0xF];
    void* title = nullptr;                    // 0xC0, "title"
    void* subTitle1 = nullptr;                // 0xC4, "subTitle1"
    void* subTitle2 = nullptr;                // 0xC8, "subTitle2"
    void* uploadVehicleType = nullptr;        // 0xCC, "uploadVehicleType"
    void* uploadPictureType = nullptr;        // 0xD0, "uploadPictureType"
    void* uploadPictureDescription = nullptr; // 0xD4, "uploadPictureDescription"
    void* backButton = nullptr;               // 0xD8, "backButton"
    void* xButton = nullptr;                  // 0xDC, "xButton"
    void* yButton = nullptr;                  // 0xE0, "yButton"
    void* uploadButton = nullptr;             // 0xE4, "uploadButton"
    void* xboxLivePhotosButton = nullptr;     // 0xE8, "xboxLivePhotosButton"
    void* conceptArtButton = nullptr;         // 0xEC, "conceptArtButton"
    void* myPhotosButton = nullptr;           // 0xF0, "myPhotosButton"
    void* myPhotosIcon = nullptr;             // 0xF4, "myPhotosIcon"
    void* xboxLivePhotosIcon = nullptr;       // 0xF8, "xboxLivePhotosIcon"
    void* conceptArtIcon = nullptr;           // 0xFC, "conceptArtIcon"
    int32_t hasSixPictures;                   // 0x100, the first player's flag 1255: six concept art pictures
    int32_t hasTwelvePictures;                // 0x104, flag 1256: twelve
    int32_t hasAllPictures;                   // 0x108, flag 1423: all thirteen
    int32_t offersConceptArt;                 // 0x10C, the concept art is offered
    char16_t keyboardText[256];               // 0x110, the keyboard's text
    void* photoAlbum = nullptr;                // 0x310, "photoAlbum"
    void* pictureDescription = nullptr;        // 0x314, "pictureDescription"
    void* vehicleClass = nullptr;              // 0x318, "vehicleClass"
    void* pictureType = nullptr;               // 0x31C, "pictureType"
    void* downloadLevelTitle = nullptr;        // 0x320, "downloadLevelTitle"
    void* downloadRatingTitle = nullptr;       // 0x324, "downloadRatingTitle"
    void* downloadAgeTitle = nullptr;          // 0x328, "downloadAgeTitle"
    void* downloadSearchWhoTitle = nullptr;    // 0x32C, "downloadSearchWhoTitle"
    void* downloadDescriptionTitle = nullptr;  // 0x330, "downloadDescriptionTitle"
    void* downloadVehicleClassTitle = nullptr; // 0x334, "downloadVehicleClassTitle"
    void* downloadPhotoTypeTitle = nullptr;    // 0x338, "downloadPhotoTypeTitle"
    void* downloadLevel = nullptr;             // 0x33C, "downloadLevel"
    void* downloadRating = nullptr;            // 0x340, "downloadRating"
    void* downloadAge = nullptr;               // 0x344, "downloadAge"
    void* downloadSearchWho = nullptr;         // 0x348, "downloadSearchWho"
    void* downloadDescription = nullptr;       // 0x34C, "downloadDescription"
    void* downloadVehicleClass = nullptr;      // 0x350, "downloadVehicleClass"
    void* downloadPhotoType = nullptr;         // 0x354, "downloadPhotoType"
    void* downloadSearchButton = nullptr;      // 0x358, "downloadSearchButton"
    Photos_PhotoAlbum* albumList; // 0x35C, photoAlbum's instance
    PhotoImage* photoImage = nullptr; // 0x360
    XuiClassList* vehicleClassList;         // 0x364, vehicleClass's instance
    XuiClassList* pictureTypeList;          // 0x368, pictureType's
    XuiClassList* downloadLevelList;        // 0x36C, downloadLevel's
    XuiClassList* downloadSearchWhoList;    // 0x370, downloadSearchWho's
    XuiClassList* downloadAgeList;          // 0x374, downloadAge's
    XuiClassList* downloadRatingList;       // 0x378, downloadRating's
    XuiClassList* downloadVehicleClassList; // 0x37C, downloadVehicleClass's
    XuiClassList* downloadPhotoTypeList;    // 0x380, downloadPhotoType's
    int32_t state;                          // 0x384, the state UsesStr_photoalbum last moved to
    int32_t pickMode;                       // 0x388, its second argument then
    int32_t isChangingState = 0;            // 0x38C, set while UsesStr_photoalbum runs
    LocTextReader textReader;               // 0x390, "frontend_loctext"'s "frontend" section
    int32_t refreshesLabels = 0;            // 0x3B4, set to refresh the browse labels
    uint32_t buttonBarScene = kNoScene; // 0x3B8, the button bar scene
    int32_t buttonBarKind = 1;    // 0x3BC, its kind
    void (*onClosed)(void* data); // 0x3C0, the params' close callback
    void* closeContext;      // 0x3C4, its data
    int32_t picksEntry;      // 0x3C8, set to pick an entry to save over
    int32_t* pickedEntry;    // 0x3CC, where it puts the entry
    uint16_t verifiedLength; // 0x3D0, STRING_DATA: the length of keyboardText
    const char16_t* verifiedText; // 0x3D2, and keyboardText
    PhotosVerifyResponse* verifyResponse; // 0x3D8, the profanity check's results
    uint32_t verifyResponseSize;       // 0x3DC, their size
    XOverlapped verifyOverlapped = {}; // 0x3E0, the profanity check's
    int32_t isVerifying = 0;      // 0x3FC, set while it runs
    uint32_t savedWorldIndex = 0; // 0x400, the photo being saved: its header word
    XSystemTime savedDate = {}; // 0x404, its date
    char16_t savedTitle[129] = {}; // 0x414, its title
    int32_t savedListingEntry = -1; // 0x518, its listing entry
    uint64_t savedAuthorXuid = 1;   // 0x520, its author
    int32_t overwrittenEntry = -1;  // 0x528, the album entry it's saved over, -1 for a new one
    uint8_t savedThumbnail[0x3D00] = {}; // 0x530, its thumbnail
    int32_t isSaving = 0;        // 0x4230, set while the save runs
    int32_t showsConceptArt = 0; // 0x4234, set while the concept art is browsed
    float pressDelay = 0.0f;     // 0x4238, seconds the presses are held off
};

extern void* g_photosClass;                // the Photos class
extern void* g_photosBaseClass;            // the XuiScene class, with it
extern void* g_photoAlbumListClass;        // the Photos_PhotoAlbum class
extern void* g_photoAlbumListBaseClass;    // the XuiList class, with it
extern void* g_vehicleTypeListClass;       // the VehicleTypeList class
extern void* g_vehicleTypeListBaseClass;   // the XuiList class, with it
extern void* g_pictureTypeListClass;       // the PictureTypeList class
extern void* g_pictureTypeListBaseClass;   // the XuiList class, with it
extern void* g_photoLevelListClass;        // the PhotoDownload_LevelList class
extern void* g_photoLevelListBaseClass;    // the XuiList class, with it
extern void* g_photoSearchWhoClass;        // the PhotoDownload_SearchWho class
extern void* g_photoSearchWhoBaseClass;    // the XuiList class, with it
extern void* g_photoAgeListClass;          // the PhotoDownload_Age class
extern void* g_photoAgeListBaseClass;      // the XuiList class, with it
extern void* g_photoRatingFilterClass;     // the PhotoDownload_Rating class
extern void* g_photoRatingFilterBaseClass; // the XuiList class, with it
extern void* g_photoRatingClass;           // the Photo_Rating class
extern void* g_photoRatingBaseClass;       // the XuiList class, with it
extern AssetId g_conceptArtPictureIds[13];   // the concept art pictures
extern AssetId g_conceptArtThumbnailIds[13]; // and their thumbnails

int32_t Photos_CreateInstance(void* object, void** instance);                   // 0x82591828
int32_t Photos_PhotoAlbum_CreateInstance(void* object, void** instance);        // 0x82591490
int32_t Photo_Rating_CreateInstance(void* object, void** instance);             // 0x82591510
int32_t PhotoDownload_LevelList_CreateInstance(void* object, void** instance);  // 0x825915A8
int32_t PhotoDownload_SearchWho_CreateInstance(void* object, void** instance);  // 0x82591648
int32_t PhotoDownload_Age_CreateInstance(void* object, void** instance);        // 0x825916E8
int32_t PhotoDownload_Rating_CreateInstance(void* object, void** instance);     // 0x82591788
int32_t VehicleTypeList_CreateInstance(void* object, void** instance);          // 0x825918D8
int32_t PictureTypeList_CreateInstance(void* object, void** instance);          // 0x82591978
void Photos_RegisterClasses();                                                  // 0x82596550

// The scene's states and presses.
void UsesStr_photoalbum(Photos* scene, int32_t state, int32_t pickMode); // 0x825944F0
int32_t Class82156DB0_vf13_helper(Photos* scene, void* source);          // 0x82592C00, the main menu
int32_t Class82156DB0_vf13_helper_82592DC0(Photos* scene, void* source, uint8_t user); // 0x82592DC0, browsing
int32_t UsesStr_rate(Photos* scene, void* source);                               // 0x82593090, viewing
int32_t Photos_HandleUploadScreenPress(Photos* scene, void* source, uint8_t user); // 0x82593390
int32_t Photos_HandleSearchScreenPress(Photos* scene, void* source, uint8_t user); // 0x825935B8
int32_t Class82156DB0_vf13_helper_825938B8(Photos* scene, void* source);         // 0x825938B8, the found photos
// Whether a press waits for the work in flight; back cancels what it can.
int32_t Class82156DB0_vf13_helper_825940D0(Photos* scene, void* source);         // 0x825940D0
int32_t UsesStr_photos_searching_82594310(Photos* scene, void* source, const int32_t* data); // 0x82594310
void Photos_SetButtonPrompts(Photos* scene, const char* a, const char* b, const char* x, const char* y); // 0x82593AC0
void Photos_CloseButtonPrompts(Photos* scene);                                   // 0x82593C10
void Photos_SetLocTextLabel(Photos* scene, void** element, const char16_t* key); // 0x82595898
void UsesStr_photos_82595920(Photos* scene);                                     // 0x82595920
void Photos_UpdateBrowsePrompts(Photos* scene, int32_t state, int32_t pickMode);       // 0x82595D98
void Photos_ShowMessageBox(Photos* scene, const char* key, const char* label, MessageBoxCallback callback,
                           bool ingame);                                         // 0x825956C0
void Photos_SaveDownloadedPhoto(Photos* scene, int32_t entry);                   // 0x82593F00
void Class82156DB0_vf3_helper_82591DA8(PhotoImage* image);                       // 0x82591DA8, destroys it

// The scene's callbacks.
void Class82156DB0_vf6_callback(bool ok, void* scene, int32_t result);           // 0x82593C68
void Photos_OnRatingSubmitted(bool ok, void* scene, int32_t result);             // 0x82593C90
void UsesStr_photoalbum_callback_callback_82593CD0(bool ok, void* scene, int32_t result); // 0x82593CD0
void Photos_OnPhotoSearchDone(bool ok, void* scene, int32_t result);             // 0x82593D10
void Class82156DB0_callback(bool ok, void* scene, int32_t result);               // 0x82593DD0
void Class82156DB0_vf13_callback(bool ok, void* scene, int32_t result);          // 0x82593DF0
void MultiRef_callback_callback_82593E10(bool ok, void* scene, int32_t result);  // 0x82593E10
void Photos_OnPhotoSaved(int32_t error, void* scene);                            // 0x82593E30
void Photos_OnKeyboardDone(bool ok, void* scene);                                // 0x82594260
bool UsesStr_photoalbum_callback(void* scene, Profile* owner);                   // 0x82595760
bool UsesStr_photoalbum_callback_825957A8(void* scene, Profile* owner);          // 0x825957A8
bool UsesStr_photoalbum_callback_825957D8(void* scene, Profile* owner);          // 0x825957D8
bool UsesStr_photoalbum_callback_82595808(void* scene, Profile* owner);          // 0x82595808
bool UsesStr_photoalbum_callback_82595838(void* scene, Profile* owner);          // 0x82595838
bool UsesStr_photoalbum_callback_82595868(void* scene, Profile* owner);          // 0x82595868
bool UsesStr_photoalbum_callback_82595F88(void* scene, Profile* owner);          // 0x82595F88
bool UsesStr_photoalbum_callback_82595FD8(void* scene, Profile* owner);          // 0x82595FD8
bool Player_LoadSave_wrapper(void* scene, Profile* owner);                       // 0x82596018
void Player_LoadSave_wrapper_callback(uintptr_t scene, Profile* profile);        // 0x82596068
bool UsesStr_photoalbum_callback_825960C0(void* scene, Profile* owner);          // 0x825960C0
bool Photos_OnCancelUploadConfirmed(void* scene, Profile* owner);                // 0x82596120
bool Photos_RestoreUploadPrompts(void* scene, Profile* owner);                   // 0x82596180
bool UsesStr_photoalbum_callback_825961C0(void* scene, Profile* owner);          // 0x825961C0
bool UsesStr_photoalbum_callback_82596218(void* scene, Profile* owner);          // 0x82596218
bool UsesStr_photoalbum_callback_82596270(void* scene, Profile* owner);          // 0x82596270
bool UsesStr_photoalbum_callback_825962E0(void* scene, Profile* owner);          // 0x825962E0
bool Photos_FlagSelectedForInvestigation(void* scene, Profile* owner);           // 0x82596310
bool UsesStr_photoalbum_callback_82596358(void* scene, Profile* owner);          // 0x82596358

// PhotoImage's functions.
void PhotoImage_OnDownloaded(bool ok, void* data, uint32_t size, void* image);   // 0x82596BD8
void PhotoImage_SetTexture(PhotoImage* image);                                   // 0x82596C68
// Loads entry id from the source as Photos_PhotoAlbum::source numbers them; the callback hears once it's in.
int32_t PhotoImage_Load(PhotoImage* image, int32_t id, int32_t source, ContentCallback callback,
                        void* data);                                             // 0x82596D20
void PhotoImage_Update(PhotoImage* image);                                       // 0x82596EF0
int32_t PhotoImage_PlayFrameRange(PhotoImage* image, int32_t start, int32_t end); // 0x82597088
void PhotoImage_HandleTimelineFrame(PhotoImage* image, const char16_t* frame);    // 0x825970F0
void PhotoImage_SetViewState(PhotoImage* image, int32_t state);                  // 0x82597270
void PhotoImage_OnAlbumPhotoLoaded(void* cell, PhotoAlbum_140_04* result);       // 0x82597370

// Photos_PhotoAlbum's functions.
int32_t UsesStr_photoalbum_helper_825976E0(Photos_PhotoAlbum* list, int32_t source, int32_t hasSixPictures, int32_t hasTwelvePictures,
                                           int32_t hasAllPictures);                       // 0x825976E0, starts over
void Photos_PhotoAlbum_ClearItems(Photos_PhotoAlbum* list);                      // 0x82597828
void Photos_PhotoAlbum_Update(Photos_PhotoAlbum* list);                          // 0x82597970
// Moves the page along when the current item leaves it; true once a listing was asked for.
int32_t UsesStr_photos_searching_helper_82597B00(Photos_PhotoAlbum* list, int32_t index, int32_t old); // 0x82597B00
void Photos_PhotoAlbum_ApplySearchResults(Photos_PhotoAlbum* list);              // 0x82597D28
int32_t Photos_PhotoAlbum_GetSelectedId(Photos_PhotoAlbum* list);                // 0x82598060
void Photos_PhotoAlbum_RenameSelected(Photos_PhotoAlbum* list, const char16_t* name, void* data); // 0x825980B0
void Photos_PhotoAlbum_RemoveSelected(Photos_PhotoAlbum* list);                  // 0x825981F0
void Class821574A8_util_82598408(Photos_PhotoAlbum* list, int32_t index, GameListItem* item); // 0x82598408
void Photos_PhotoAlbum_LoadLocalItem(Photos_PhotoAlbum* list, GameListItem* item); // 0x825984A8
void Photos_PhotoAlbum_RemovePage(Photos_PhotoAlbum* list, int32_t index);       // 0x82598648
void Photos_PhotoAlbum_OnSearchDone(bool ok, void* list, int32_t result);        // 0x82598738
D3DTexture* PhotoAlbumItem_GetTexture(void* item);                               // 0x82598760
void PhotoAlbumItem_ReleaseTexture(void* item);                                  // 0x82598958
void PhotoAlbumItem_OnInfoLoaded(void* item, PhotoAlbum_140_04* result);         // 0x825989D0
void PhotoAlbumItem_OnDataLoaded(IoResult* result, void* item);                  // 0x82598A30
void MultiRef_callback_callback_82598A78(int32_t ok, void* list);                // 0x82598A78
