#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/content_service.h"

struct Array;
struct IoResult;
struct Profile;

// SYSTEMTIME, 16 bytes.
struct XSystemTime
{
    uint16_t year;
    uint16_t month;
    uint16_t dayOfWeek;
    uint16_t day;
    uint16_t hour;
    uint16_t minute;
    uint16_t second;
    uint16_t milliseconds;
};

// How every content request reports back: whether it worked, the caller's value and the HRESULT.
using ContentCallback = void (*)(bool ok, void* userData, int32_t result);
using AlbumCompare = int (*)(const void* a, const void* b);

extern int32_t g_uploadsInFlight; // uploads in flight

// Base vtable 0x82125034, 272 bytes on the Xbox. Numbered save slots named "<slotNamePrefix>_<slot>" on the storage
// device.
class SaveSlotAlbum
{
public:
    SaveSlotAlbum(uint32_t count, const char* name); // inlined into PhotoAlbum and ReplayAlbum's constructors
    virtual ~SaveSlotAlbum(); // 0x824A3040, slot 0: the deleting destructor
    virtual AlbumCompare GetCompareFunction() = 0; // orders usedSlots for ReplayAlbum_FindSaved

    uint32_t slotCount; // 0x04, the slot count
    Array* usedSlots;   // 0x08, the slots in use (int32_t), sorted with GetCompareFunction's function
    char slotNamePrefix[260]; // 0x0C, the slot name prefix
};

bool SaveSlotAlbum_GetEntryAssetId(const SaveSlotAlbum* album, uint32_t index, AssetId* id, char* name,
                                   uint32_t size); // 0x824A31A8
bool SaveSlotAlbum_GetSlotAssetId(const SaveSlotAlbum* album, int32_t slot, AssetId* id, char* name,
                                  uint32_t size); // 0x824A32B0
// Fetches the entry's thumbnail into thumbnail from the first player's storage.
bool SaveSlotAlbum_FetchEntryThumbnail(const SaveSlotAlbum* album, uint32_t index, void* thumbnail,
                                 uint32_t* thumbnailSize, void (*callback)(IoResult* result, void* userData),
                                 void* userData); // 0x824A3200
void ReplayAlbum_FindSaved(SaveSlotAlbum* album); // 0x824A30A0

// vtable 0x82124FC4, 44 bytes on the Xbox: an upload. Its task handler is vtable 0x821250C0 at 0x04.
class ContentUpload : public ContentTaskListener, public ContentTaskHandler
{
public:
    ContentUpload(); // 0x824A7AB8
    bool OnDownloadFinished(uint32_t* task, int32_t result, uint32_t unk) override; // 0x826B9BC8, never keeps a task
    bool OnUploadFinished(uint32_t* task, int32_t result, uint32_t unk) override; // 0x824A8060
    virtual ~ContentUpload(); // 0x824A7B48, slot 2: the deleting destructor
    virtual bool HasTransfer();       // 0x826B9BD0, true: whether a finished upload goes on to its transfer
    // Loads uploadData and starts the upload: returns its task and the transfer's.
    virtual int32_t BeginUpload(Profile* profile, const void* params, uint32_t* transfer, uint32_t* task) = 0;
    virtual void ReleaseUploadData(void* data) = 0; // releases what BeginUpload loaded
    void OnTaskFinished(int32_t result, void* userData) override; // 0x824A7E08, through the 0x04 base
    static void operator delete(void* block);

    void* uploadData;    // 0x08, the data being uploaded
    uint32_t uploadSize; // 0x0C, its size
    uint8_t isUploading; // 0x10, set while an upload runs
    uint32_t createTask; // 0x14, the task that creates the upload
    ContentCallback onUploaded; // 0x18
    void* uploadUserData;       // 0x1C
    uint32_t transferTask;     // 0x20, the transfer task, -1 for none
    float transferMovedTime;   // 0x24, when transferProgress last moved, or -1
    uint32_t transferProgress; // 0x28, the transfer's progress
};

bool ContentUpload_StartUpload(ContentUpload* upload, Profile* profile, const void* params, ContentCallback callback,
                                 void* userData, bool unk); // 0x824A7C50
void ContentUpload_GiveUpIfStalled(ContentUpload* upload); // 0x824A7F18
void ContentUpload_CancelUpload(ContentUpload* upload); // 0x824A7B98

// vtable 0x82124FF8, 24 bytes on the Xbox: a count request's handler.
class ContentRequest : public ContentTaskHandler
{
public:
    void OnTaskFinished(int32_t result, void* userData) override; // 0x824A6AA0

    ContentCallback onFinished; // 0x04
    void* callerCallback;       // 0x08
    void* callerData;           // 0x0C
    uint8_t isRunning;          // 0x10, set while it runs
    uint32_t task;              // 0x14, the task
};

// vtable 0x82124FDC, 104 bytes on the Xbox: a content listing. Its task handler is vtable 0x82124FF4 at 0x04.
class ContentListing : public ContentTaskListener, public ContentTaskHandler
{
public:
    ContentListing(); // 0x824A70B8
    bool OnDownloadFinished(uint32_t* task, int32_t result, uint32_t unk) override; // 0x824A78F0
    bool OnUploadFinished(uint32_t* task, int32_t result, uint32_t unk) override; // 0x826B9BD0
    virtual ~ContentListing(); // 0x824A7180, slot 2: the deleting destructor
    virtual uint32_t GetEntryTask(uint32_t index) = 0; // the entry's task
    virtual int32_t BeginListing(Profile* profile, const void* unk, uint32_t unk2, uint32_t unk3, uint32_t* task) = 0;
    virtual int32_t BeginCount(Profile* profile, uint32_t* task) = 0; // counts what BeginListing would list
    void OnTaskFinished(int32_t result, void* userData) override; // 0x824A7770, through the 0x04 base
    static void operator delete(void* block);

    uint32_t firstEntry;     // 0x08, the first entry asked for
    uint32_t totalEntries;   // 0x0C, the total the service reports
    uint32_t listedCount;    // 0x10, the entries listed
    uint32_t countedTotal;   // 0x14
    uint32_t countedEntries; // 0x18
    uint8_t isFetching;      // 0x1C, set while an entry's data is fetched
    uint32_t listedEnd;      // 0x20, firstEntry + listedCount once the listing is in
    uint32_t fetchTask;      // 0x24, the fetch task, -1 for none
    uint8_t isListing;       // 0x28, set while a listing runs
    uint32_t listingTask;    // 0x2C, the listing task
    ContentCallback onListed;  // 0x30, the listing's callback
    void* listedUserData;      // 0x34
    ContentCallback onFetched; // 0x38, the fetch's callback
    void* fetchedUserData;     // 0x3C
    void (*onDataRead)(bool ok, void* userData, void* data, uint32_t size, int32_t result); // 0x40, given the data
    void* dataReadUserData;      // 0x44
    ContentRequest countRequest; // 0x48
    float fetchMovedTime;   // 0x60, when fetchProgress last moved, or -1
    uint32_t fetchProgress; // 0x64, the fetch's progress
};

bool ContentListing_StartQuery(ContentListing* listing, Profile* profile, const void* queryParams, uint32_t first, uint32_t maxCount,
                        ContentCallback callback, void* userData); // 0x824A7320
bool ContentListing_FetchEntryData(ContentListing* listing, uint32_t index, ContentCallback callback,
                                 void* userData); // 0x824A74C8
void ContentListing_CancelQuery(ContentListing* listing); // 0x824A7438
// Reads entry index's fetched data into a new buffer; the caller frees it.
bool ContentListing_ReadEntryData(ContentListing* listing, uint32_t index, void** data, uint32_t* size); // 0x824A76B8
void ContentListing_OnEntryDataFetched(bool ok, void* userData, int32_t result); // 0x824A75D0
void ContentListing_GiveUpIfStalled(ContentListing* listing); // 0x824A77B8

// vtable 0x8212502C, 20 bytes on the Xbox: a request that only reports back.
class ContentDeleteRequest : public ContentTaskHandler
{
public:
    void OnTaskFinished(int32_t result, void* unk) override; // 0x824A7970
    virtual int32_t BeginDelete(Profile* profile, uint32_t unk, uint32_t* task) = 0;

    uint8_t isDeleting = 0;  // 0x04, set while it runs
    uint32_t deleteTask = 0; // 0x08, the task
    ContentCallback onDeleted = nullptr; // 0x0C
    void* deletedUserData = nullptr;     // 0x10
};

bool ContentDeleteRequest_DeleteEntry(ContentDeleteRequest* request, Profile* profile, uint32_t entryTask, ContentCallback callback,
                   void* userData); // 0x824A79A0

class ReplayDeleteRequest : public ContentDeleteRequest // vtable 0x821250A0
{
public:
    int32_t BeginDelete(Profile* profile, uint32_t entryTask, uint32_t* task) override; // 0x824A5E48
};

class BlueprintDeleteRequest : public ContentDeleteRequest // vtable 0x8212510C
{
public:
    int32_t BeginDelete(Profile* profile, uint32_t entryTask, uint32_t* task) override; // 0x824A8460
};

class AlbumEntryCounter // vtable 0x82125048, base 0x82168554
{
public:
    virtual uint32_t GetEntryCount() = 0;
};

class ShareEntryCounter // vtable 0x82125130, base 0x82168554
{
public:
    virtual uint32_t GetEntryCount() = 0;
};

// One listed entry, 102984 bytes on the Xbox.
struct SharedContentEntry // 0x824A5DB8
{
    uint32_t fetchTask; // 0x00, the task that fetches its data
    uint8_t unk04[0x4];
    uint64_t authorXuid; // 0x08, the author's XUID
    XSystemTime date;    // 0x10, its date
    uint8_t unk20[0x8];
    float rating;        // 0x28, its rating
    uint8_t unk2C[0xC];
    uint32_t worldIndex;     // 0x38, the header word
    uint8_t unk3C[0x102];
    char16_t title[129]; // 0x13E, its title
    uint32_t thumbnailSize;    // 0x240, the size of thumbnail
    uint8_t thumbnail[0x4000]; // 0x244
    uint8_t unk4244[0x15004];
};

// What PhotoAlbum_LoadEntryAsync hands its callback, from 0x04 of PhotoLoad.
struct PhotoLoadResult
{
    uint8_t succeeded;   // 0x00, the load worked
    void* photo;         // 0x04, the photo, after its 24-byte header
    uint32_t photoSize;  // 0x08, its size
    uint32_t worldIndex; // 0x0C, the header's first word
    uint8_t isOwnPhoto;  // 0x10, the header's byte at 0x10
};

// A load PhotoAlbum_LoadEntryAsync started, 48 bytes on the Xbox.
struct PhotoLoad
{
    uint8_t isFinished;       // 0x00, set once it has finished
    PhotoLoadResult result; // 0x04
    void* asset; // 0x18, the loaded asset
    void (*callback)(void* userData, PhotoLoadResult* result); // 0x1C
    void* userData;     // 0x20
    int64_t finishTime; // 0x28, counter ticks since boot when it finished
};

// A copy of a photo, which PhotoAlbum_CopyPhotoForSave hands to the save.
struct PhotoCopy
{
    void* bytes;   // 0x00, the data
    uint32_t size; // 0x04, its size
};

// What PhotoAlbum_SavePhoto keeps for its save, at 0x148 of the album; Storage_SaveAssetAsync is handed it.
struct PendingPhotoSave
{
    class D3DXBuffer* photo;     // 0x00, the photo
    class D3DXBuffer* thumbnail; // 0x04, its thumbnail
    uint32_t worldIndex;         // 0x08, the save header's first word: the caller's value, else the world's levelNumber
    uint8_t unk0C[4];
    uint64_t authorXuid; // 0x10, the header's XUID: the author's, else the first player's
    uint8_t unk18[0x14];
    uint8_t isOwnPhoto; // 0x2C, the header's byte at 0x10, the caller's flag
    uint8_t unk2D[3];
};

// The 24 bytes before a saved photo.
struct PhotoHeader
{
    uint32_t worldIndex; // 0x00
    uint8_t unk04[4];
    uint64_t authorXuid; // 0x08, the XUID
    uint8_t isOwnPhoto;  // 0x10
    uint8_t unk11[7];
};
static_assert(sizeof(PhotoHeader) == 24);

// Base vtable 0x8212503C. Bases: 0x82125048 at 0x110, ContentUpload at 0x114 (vtables 0x8212504C, 0x821250C0).
class PhotoAlbum : public SaveSlotAlbum, public AlbumEntryCounter, public ContentUpload
{
public:
    PhotoAlbum(); // 0x824A3428
    ~PhotoAlbum() override; // 0x824A3530, the deleting destructor (body 0x824A3588)
    AlbumCompare GetCompareFunction() override; // 0x824A4768
    virtual bool LoadEntryAsync(uint32_t index, void (*callback)(void* userData, PhotoLoadResult* result),
                     void* userData); // 0x824A3FF0
    uint32_t GetEntryCount() override; // 0x824A3408, through the 0x110 base: the photos saved
    int32_t BeginUpload(Profile* profile, const void* params, uint32_t* transfer, uint32_t* task) override; // 0x824A4958
    void ReleaseUploadData(void* data) override; // 0x824A4AF0
    static void operator delete(void* block);

    Array* loads;  // 0x140, the PhotoLoad loads
    AssetId savedSlot;  // 0x144, the slot PhotoAlbum_SavePhoto writes
    PendingPhotoSave pendingSave; // 0x148
    uint32_t saveState;    // 0x178, PhotoAlbum_SavePhoto's state: 1 while it runs, 2 once done
    uint8_t saveSucceeded; // 0x17C, set when the save worked
    void (*onSaved)(int32_t error, void* userData); // 0x180, PhotoAlbum_SavePhoto's callback
    void* savedUserData;                            // 0x184
    void (*onRetagged)(int32_t ok, void* userData); // 0x188, the retag's callback
    void* retaggedUserData;                         // 0x18C
    PhotoCopy retaggedPhoto; // 0x190, the photo being retagged
    void* retagAsset;     // 0x198, the loaded asset it's copied from
    uint8_t retagThumbnail[0x4268]; // 0x19C, its thumbnail
    uint32_t retagThumbnailSize; // 0x4404, the thumbnail's size
    AssetId retagSlot;           // 0x4408, the slot being retagged
    uint32_t retagEntry;         // 0x440C, its entry index
    char16_t retagName[256]; // 0x4410, its new name
    uint32_t retagState; // 0x4610, the retag's state, PhotoAlbum_Update's switch
    uint32_t unk4614;
};

// What PhotoAlbum::BeginUpload uploads, built by PhotoAlbum_UploadEntry.
struct PhotoUploadParams // 0x824A4958
{
    uint32_t entryIndex;         // 0x00, the entry index
    uint32_t pictureType;        // 0x04
    uint32_t vehicleType;        // 0x08
    const char16_t* description; // 0x0C, the description
    uint32_t descriptionLength;  // 0x10
    void* entryName;             // 0x14
};

// Uploads entry index with its picture and vehicle types and description.
bool PhotoAlbum_UploadEntry(PhotoAlbum* album, Profile* profile, uint32_t index, uint32_t pictureType,
                              uint32_t vehicleType, const char16_t* description, uint32_t length,
                              ContentCallback callback, void* userData); // 0x824A4878

// The photo's tag: "D/M/Y h:m - title", or year first.
bool PhotoAlbum_ParsePhotoTag(const char16_t* tag, char16_t* title, uint32_t size, XSystemTime* date); // 0x824A3620
bool PhotoAlbum_GetEntryInfo(const SaveSlotAlbum* album, uint32_t index, uint32_t* header, char* name,
                             uint32_t nameSize, char16_t* title, uint32_t titleSize, XSystemTime* date, void* thumbnail,
                             uint32_t* thumbnailSize); // 0x824A3A08
int PhotoAlbum_CompareEntriesByDate(const void* a, const void* b); // 0x824A4778
void PhotoAlbum_OnEntryLoaded(IoResult* result, void* userData);  // 0x824A4598
bool Storage_GetAssetTitle(const AssetId* id, char16_t* name, uint32_t size, Profile* profile); // 0x8228E090
bool Storage_SetAssetThumbnail(const AssetId* id, const void* thumbnail, uint32_t size, Profile* profile); // 0x8228E1C8
bool PhotoAlbum_FormatPhotoTag(char16_t* tag, const char16_t* name, const XSystemTime* date,
                               bool mine); // 0x824A37C0, 128 characters
void PhotoAlbum_Update(PhotoAlbum* album, bool flush); // 0x824A40B0
// The first slot no entry uses, while the album has room.
bool SaveSlotAlbum_FindFreeSlotAssetId(const SaveSlotAlbum* album, AssetId* id, char* name,
                                       uint32_t size); // 0x824A3338
// Saves copies of the photo and thumbnail into the entry's slot, or the first free one for a negative entry. 0 once
// the save is on its way, else 2 without room or 1, which the callback is told too.
int32_t PhotoAlbum_SavePhoto(PhotoAlbum* album, int32_t entry, const uint32_t* header, const char16_t* name,
                             const XSystemTime* date, const uint64_t* xuid, bool flag, class D3DXBuffer* photo,
                             class D3DXBuffer* thumbnail, void (*callback)(int32_t error, void* userData),
                             void* userData); // 0x824A3BE8
bool PhotoAlbum_BuildSaveBuffer(uintptr_t saveAddress, void** data, uint32_t* size); // 0x824A4660, of a PendingPhotoSave
void PhotoAlbum_OnSaveComplete(IoResult* result, void* userData);           // 0x824A44A8
void PhotoAlbum_OnRetagThumbnailFetched(IoResult* result, void* userData);     // 0x824A4448
void PhotoAlbum_OnRetagPhotoLoaded(IoResult* result, void* userData);     // 0x824A4468
void PhotoAlbum_OnRetagPhotoSaved(IoResult* result, void* userData); // 0x824A4488
bool PhotoAlbum_CopyPhotoForSave(uintptr_t photoAddress, void** data, uint32_t* size); // 0x824A4720

// What ReplayAlbum_LoadEntryAsync hands its callback, from 0x04 of ReplayAlbumEntryLoad.
struct ReplayAlbumEntryInfo
{
    uint8_t succeeded;    // 0x00, the load worked
    uint32_t gameAsset;   // 0x04, the header's word at 0x0C
    int32_t gameResult;   // 0x08, the header's 0x10, a float
    uint8_t isOwnReplay;  // 0x0C, the replay is the first player's
    uint8_t isGameReplay; // 0x0D, the header's byte at 0x18
    uint32_t place;       // 0x10, the header's word at 0x14
};

// A load ReplayAlbum_LoadEntryAsync started, 48 bytes on the Xbox.
struct ReplayAlbumEntryLoad
{
    uint8_t isFinished;          // 0x00, set once it has finished
    ReplayAlbumEntryInfo result; // 0x04
    void* asset; // 0x18, the loaded asset
    void (*callback)(void* userData, ReplayAlbumEntryInfo* result); // 0x1C
    void* userData;     // 0x20
    int64_t finishTime; // 0x28, counter ticks since boot when it finished
};

// Base vtable 0x82125064. Bases: ContentUpload at 0x110 (vtables 0x82125070, 0x821250C0), ContentListing at 0x13C
// (vtables 0x82125088, 0x82124FF4) and ReplayDeleteRequest at 0x1A4.
class ReplayAlbum : public SaveSlotAlbum, public ContentUpload, public ContentListing, public ReplayDeleteRequest
{
public:
    ReplayAlbum(); // 0x824A4B08
    ~ReplayAlbum() override; // 0x824A4C90, the deleting destructor (body 0x824A4CE8)
    AlbumCompare GetCompareFunction() override; // 0x824A5E60
    virtual bool LoadEntryAsync(uint32_t index, void (*callback)(void* userData, ReplayAlbumEntryInfo* result),
                     void* userData); // 0x824A5190
    int32_t BeginUpload(Profile* profile, const void* params, uint32_t* transfer, uint32_t* task) override; // 0x824A5F70
    void ReleaseUploadData(void* data) override;          // 0x824A6118
    uint32_t GetEntryTask(uint32_t index) override;   // 0x824A5DB8, the ContentListing slot
    int32_t BeginListing(Profile* profile, const void* unk, uint32_t first, uint32_t maxCount, uint32_t* task) override; // 0x824A5DD0
    int32_t BeginCount(Profile* profile, uint32_t* task) override; // 0x824A5D58
    static void operator delete(void* block);

    SharedContentEntry outboxEntries[10]; // 0x1B8
    uint8_t countResult[0x30];            // 0xFB888, what BeginCount counts into
    Array* loads;  // 0xFB8B8, the ReplayAlbumEntryLoad loads
    uint32_t friendSaveState;  // 0xFB8BC, the friend replay save's state: 2 once saved, 3 once failed
    void* friendReplay;        // 0xFB8C0, the replay being saved
    uint32_t friendReplaySize; // 0xFB8C4
    int32_t friendReplayIndex; // 0xFB8C8, its ReplayShare entry, whose thumbnail it takes
    AssetId friendReplaySlot;  // 0xFB8CC, the slot it's saved to
    void (*onFriendReplaySaved)(int32_t error, void* userData); // 0xFB8D0
    void* friendSavedUserData;                                  // 0xFB8D4
};

// What ReplayAlbum::BeginUpload uploads.
struct ReplayUploadParams // 0x824A5F70
{
    uint32_t entryIndex;       // 0x00, the entry index
    uint32_t unk04;
    uint64_t recipientXuid;     // 0x08
    char recipientName[16];     // 0x10, the replay's name
    const char16_t* description; // 0x20, written into the replay at 0x30 when set
};

bool ReplayAlbum_ParseReplayTag(const char16_t* tag, char16_t* title, uint32_t size, XSystemTime* date); // 0x824A5A18
void ReplayAlbum_FormatReplayTag(char16_t* tag, uint32_t size, const char16_t* name, const XSystemTime* date,
                                 bool mine); // 0x824A5808
// Saves the current recording; gameResult goes in as a float. 0 once on its way, else 1, which the callback is told
// too.
int32_t ReplayAlbum_SaveReplay(ReplayAlbum* album, int32_t entry, const char16_t* name, uint8_t isGameReplay,
                               const uint32_t* gameAsset, int32_t gameResult, uint32_t place,
                               void (*callback)(bool succeeded, void* arg), void* arg); // 0x824A5B98
bool ReplayAlbum_GetEntryInfo(const SaveSlotAlbum* album, uint32_t index, char* name, uint32_t nameSize,
                              char16_t* title, uint32_t titleSize, XSystemTime* date, void* thumbnail,
                              uint32_t* thumbnailSize); // 0x824A4DA8
int ReplayAlbum_CompareEntriesByDate(const void* a, const void* b); // 0x824A5E70
void ReplayAlbum_OnEntryLoaded(IoResult* result, void* userData);  // 0x824A5260
void ReplayAlbum_Update(ReplayAlbum* album, bool flush);           // 0x824A4F08
// Saves replay data that's already built: 0 once saved, 2 without room, 3 without storage, else 1.
int32_t ReplayAlbum_SaveReplayData(ReplayAlbum* album, int32_t entry, const char16_t* name,
                                    const XSystemTime* date, const void* thumbnail, uint32_t thumbnailSize,
                                    const void* data, uint32_t size); // 0x824A53C0
// Saves ReplayShare entry shareIndex; friends is the Replays_Friends list told the result.
void ReplayAlbum_SaveFriendReplay(ReplayAlbum* album, int32_t entry, int32_t shareIndex, void* friends); // 0x824A5500
bool ReplayAlbum_BuildFriendReplaySaveBuffer(uintptr_t unk, void** data, uint32_t* size); // 0x824A5758
void ReplayAlbum_OnFriendReplaySaved(IoResult* result, void* userData);                   // 0x824A57B8

// vtable 0x82125114; ShareEntryCounter at 0x68.
class ContentShare : public ContentListing, public ShareEntryCounter
{
public:
    ContentShare(); // 0x824A61A0
    ~ContentShare() override; // 0x824A6248, the deleting destructor
    uint32_t GetEntryTask(uint32_t index) override; // 0x824A65B0
    int32_t BeginListing(Profile* profile, const void* queryParams, uint32_t first, uint32_t maxCount, uint32_t* task) override; // 0x824A65C8
    int32_t BeginCount(Profile* profile, uint32_t* task) override; // 0x8276EA28, always E_FAIL
    virtual bool ReadEntryAsync(uint32_t index, void (*callback)(bool ok, void* data, uint32_t size, void* userData),
                     void* userData); // 0x824A6A48
    uint32_t GetEntryCount() override; // 0x824A6898, through the 0x68 base: the entries listed
    static void operator delete(void* block);

    uint8_t unk6C[0x4];
    SharedContentEntry entries[6]; // 0x70
    void (*onEntryRead)(bool ok, void* data, uint32_t size, void* userData); // 0x96E20, ReadEntryAsync's callback
    void* entryReadUserData;      // 0x96E24
    ContentRequest ratingRequest; // 0x96E28
    ContentRequest flagRequest;   // 0x96E40
    uint8_t ratingBuffer[0x38];   // 0x96E58
};

// The query ContentShare::BeginListing reads.
struct ContentShareQuery // 0x824A65C8
{
    uint32_t pictureType;      // 0x00
    uint32_t vehicleType;      // 0x04
    uint32_t level;            // 0x08
    const char16_t* searchText; // 0x0C, a name to match
    uint32_t ownerFilter;      // 0x10, 2 for the first player's own, another non-zero value for their friends'
    uint32_t recentOnly;       // 0x14, set for the last four days only
    uint32_t ratingBand;       // 0x18, a rating band, 1 to 3
    uint8_t filtersByLevel;    // 0x1C
};

void ContentShare_OnEntryDataRead(bool ok, void* userData, void* data, uint32_t size, int32_t result); // 0x824A69D8
bool ContentShare_SubmitRating(ContentShare* share, Profile* profile, uint32_t index, int16_t rating,
                               ContentCallback callback, void* userData); // 0x824A62A8
bool ContentShare_FlagForAdminInvestigation(ContentShare* share, Profile* profile, uint32_t index,
                                            ContentCallback callback, void* userData); // 0x824A63F0
void ContentShare_OnRatingSubmitted(bool ok, void* userData, int32_t result); // 0x824A6530
void ContentShare_OnFlagSubmitted(bool ok, void* userData, int32_t result);   // 0x824A6570
// Listed entry index's details, for each out pointer given; false while a listing runs.
bool ContentShare_GetEntryInfo(const ContentShare* share, uint32_t index, uint32_t* header, uint64_t* xuid,
                                   char16_t* title, XSystemTime* date, void* thumbnail, uint32_t* thumbnailSize,
                                   uint8_t* flag, float* rating); // 0x824A68B8
void Friends_EnumerateAccepted(uint32_t userIndex, uint64_t** xuids, char (**names)[16],
                               uint32_t* count); // 0x824A26A0

// vtable 0x821250DC; ReplayDeleteRequest at 0x68.
class ReplayShare : public ContentListing, public ReplayDeleteRequest
{
public:
    ~ReplayShare() override; // 0x824A6BB0, the deleting destructor
    uint32_t GetEntryTask(uint32_t index) override; // 0x824A6D60
    int32_t BeginListing(Profile* profile, const void* unk, uint32_t first, uint32_t maxCount, uint32_t* task) override; // 0x824A6D78
    int32_t BeginCount(Profile* profile, uint32_t* task) override; // 0x824A6C10
    static void operator delete(void* block);

    uint8_t unk7C[0x4];
    SharedContentEntry entries[6]; // 0x80
    void (*onPlaybackEnd)(void* data); // 0x96E30, the onEnd Replays_Friends_PlaySelected last gave Replay_StartPlayback
    void* playbackEndData;             // 0x96E34, its data
    uint8_t countResult[0x30];  // 0x96E38, what BeginCount counts into
};

// What ReplayShare's count reports to, from its countRequest.callerCallback.
using FriendReplayCountCallback = void (*)(bool ok, void* userData, uint32_t count, int32_t result);

bool ReplayShare_CountReplays(ReplayShare* share, Profile* profile, void* scene); // 0x824A71D0
void ReplayShare_OnReplaysCounted(bool ok, void* userData, int32_t result);         // 0x824A72D0
bool ReplayShare_GetEntryInfo(const ReplayShare* share, uint32_t index, XSystemTime* date, void* thumbnail,
                                        const uint32_t* thumbnailSize, uint8_t* downloaded,
                                        uint64_t* xuid); // 0x824A6C70

// A BlueprintInbox entry: how its listing lays out a SharedContentEntry's 102984 bytes.
struct BlueprintInboxEntry
{
    uint32_t fetchTask; // 0x00, the task that fetches its data
    uint8_t unk04[0x4];
    uint64_t senderXuid; // 0x08, the XUID the list's gamer card button shows
    uint8_t unk10[0x20];
    char16_t senderName[0x10A]; // 0x30, the name the list shows first
    uint32_t blueprintSize;     // 0x244, the size of blueprint
    uint8_t blueprint[0x19248 - 0x248]; // 0x248, the blueprint
};
static_assert(sizeof(BlueprintInboxEntry) == sizeof(SharedContentEntry));

// vtable 0x821250F4; BlueprintDeleteRequest at 0x68.
class BlueprintInbox : public ContentListing, public BlueprintDeleteRequest
{
public:
    ~BlueprintInbox() override; // 0x824A6EB8, the deleting destructor
    uint32_t GetEntryTask(uint32_t index) override; // 0x824A6D60
    int32_t BeginListing(Profile* profile, const void* unk, uint32_t first, uint32_t maxCount, uint32_t* task) override; // 0x824A7038
    int32_t BeginCount(Profile* profile, uint32_t* task) override; // 0x824A6F18
    static void operator delete(void* block);

    uint8_t unk7C[0x4];
    BlueprintInboxEntry entries[15]; // 0x80
    uint8_t countResult[0x30];   // 0x1792B8, what BeginCount counts into
};

// Entry index's name (narrowed), blueprint (size bytes of it) or else its size, and XUID, for each pointer given;
// false while a listing runs.
bool BlueprintInbox_GetEntryInfo(const BlueprintInbox* inbox, uint32_t index, char* name, uint32_t nameSize,
                            uint64_t* xuid, void* data, uint32_t* size); // 0x824A6F78

// A BlueprintOutbox entry: how its listing lays out a SharedContentEntry's 102984 bytes.
struct BlueprintOutboxEntry
{
    uint32_t fetchTask; // 0x00, the task that fetches its data
    uint8_t unk04[0xC];
    XSystemTime date; // 0x10, its date
    uint8_t unk20[0x112];
    char16_t recipientName[0x83]; // 0x132, its name
    uint64_t recipientXuid;       // 0x238, the XUID the list's gamer card button shows
    uint8_t unk240[0x19248 - 0x240];
};
static_assert(sizeof(BlueprintOutboxEntry) == sizeof(SharedContentEntry));

// vtable 0x821250A8; ContentListing at 0x2C (vtables 0x821250C4, 0x82124FF4) and BlueprintDeleteRequest at 0x94.
class BlueprintOutbox : public ContentUpload, public ContentListing, public BlueprintDeleteRequest
{
public:
    ~BlueprintOutbox() override; // 0x824A81F0, the deleting destructor
    bool HasTransfer() override; // 0x826B9BC8, false: an outbox upload ends when it's created
    int32_t BeginUpload(Profile* profile, const void* params, uint32_t* transfer, uint32_t* task) override; // 0x824A8280
    void ReleaseUploadData(void*) override; // 0x824E3AD0, nothing to release
    uint32_t GetEntryTask(uint32_t index) override; // 0x824A5DB8, the ContentListing slot
    int32_t BeginListing(Profile* profile, const void* unk, uint32_t first, uint32_t maxCount, uint32_t* task) override; // 0x824A83E8
    int32_t BeginCount(Profile* profile, uint32_t* task) override; // 0x824A8388
    static void operator delete(void* block);

    BlueprintOutboxEntry entries[15]; // 0xA8
    uint8_t countResult[0x30];  // 0x1792E0, what BeginCount counts into
};

// What BlueprintOutbox::BeginUpload uploads, built by GarageBlueprintsDisplay_c_UploadBlueprint.
struct BlueprintUploadParams // 0x824A8280
{
    void* blueprint;        // 0x00, the blueprint
    uint32_t blueprintSize; // 0x04, its size
    uint64_t recipientXuid; // 0x08
    char recipientName[16]; // 0x10, its name
};

PhotoAlbum* PhotoAlbum_Get();           // 0x821BCDA8
ReplayAlbum* ReplayAlbum_Get();         // 0x8226CC68
ContentShare* ContentShare_Get();       // 0x824A6130
ReplayShare* ReplayShare_Get();         // 0x824A6AD0
BlueprintInbox* BlueprintInbox_Get();   // 0x824A6DF8
BlueprintOutbox* BlueprintOutbox_Get(); // 0x824A8110
