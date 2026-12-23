#pragma once

#include <atomic>
#include <cstdint>

#include "core/asset_id.h"
#include "game/achievements.h"
#include "game/app.h"
#include "game/content_albums.h"
#include "game/localization.h"
#include "game/photos.h"
#include "game/xui_list.h"

struct D3DTexture;
struct Profile;
struct Replays_Album;
struct Replays_Friends;
struct Replays_Upload;

// One slot of the replay album list, 324 bytes on the Xbox; offsets in comments are the Xbox's.
struct ReplayAlbumItem
{
    int32_t entry;          // 0x00, the album entry, -1 for an empty slot
    uint32_t thumbnailSize; // 0x04, thumbnailData's size
    void* thumbnailData;    // 0x08, the thumbnail's file data
    D3DTexture* thumbnail;  // 0x0C, the thumbnail made from it
    XSystemTime date;       // 0x10, its date
    char16_t title[129];    // 0x20, its title
    uint8_t isOwnReplay;    // 0x122, the replay is the first player's
    uint8_t isGameReplay;   // 0x123, the header's byte at 0x18
    uint32_t gameAsset;     // 0x124, the header's word at 0x0C
    int32_t result;         // 0x128, the header's 0x10
    uint32_t rating;        // 0x12C, the header's word at 0x14
    Replays_Album* list; // 0x130, its list
    int32_t isCorrupt;          // 0x134, set when its data is corrupt
    int32_t thumbnailMade;      // 0x138, set once its thumbnail is made
    int32_t infoLoadState;      // 0x13C, its info's load: 1 running, 2 failed, 3 done
    int32_t thumbnailLoadState; // 0x140, its thumbnail data's load, the same
};

// The "Replays_Album" list (vtable 0x82157ED0), 96 bytes on the Xbox: a page of 6 slots at a time.
struct Replays_Album : XuiClassList
{
    Replays_Album();           // 0x8259CF10
    ~Replays_Album() override; // 0x8259CFF0, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x8259D560
    int32_t vf12() override;                                         // 0x8259F048

    int32_t unk1C = 0;
    int32_t savedCount = 0;  // 0x20, the saved replays
    int32_t filledCount = 0; // 0x24, the same; slots from it on are empty
    int32_t itemCount = 0;   // 0x28, the items: all of the album's slots
    int32_t pageStart = 0;   // 0x2C, the page's first item
    std::atomic<int32_t> loadsInFlight{0}; // 0x30, the album loads in flight
    int32_t thumbnailsPending = 0;   // 0x34, the thumbnails asked for and not yet given
    int32_t thumbnailsRequested = 0; // 0x38, set once the page's thumbnails were asked for
    Array* items;                    // 0x3C, the ReplayAlbumItem pointers
    ReplayAlbum* album;   // 0x40
    void* corruptTexture; // 0x44, the "photosandvideostex_corrupt" texture asset
    void (*onPlaybackEnd)(void* data) = nullptr; // 0x48, called once the played replay ends
    void* playbackEndContext = nullptr;          // 0x4C
    ContentCallback onPlayFailed = nullptr;      // 0x50, told when the replay can't be played
    void* playFailedContext = nullptr;           // 0x54
    int32_t isLoadingReplay = 0; // 0x58, set while a replay loads to be played
    void* replayAsset = nullptr; // 0x5C, the replay asset it loaded
};

// One item of the friends' replays list, 56 bytes on the Xbox; offsets in comments are the Xbox's.
struct ReplayFriendsItem
{
    int32_t entry = -1;            // 0x00, the listing entry, -1 for none
    void* thumbnailData = nullptr; // 0x04, the thumbnail's data
    D3DTexture* thumbnail = nullptr; // 0x08, the thumbnail made from it
    int32_t isCorrupt = 0;     // 0x0C, set when its data is corrupt
    int32_t thumbnailMade = 0; // 0x10, set once its thumbnail is made
    XSystemTime date = {};     // 0x18, its date
    uint8_t isDownloaded = 0;  // 0x28, set once it's downloaded
    Replays_Friends* list = nullptr; // 0x2C, its list
    uint64_t senderXuid = 0;         // 0x30, the sender's XUID
};

// The "Replays_Friends" list (vtable 0x82157F48), 132 bytes on the Xbox: the replays friends sent, 3 at a time.
struct Replays_Friends : XuiClassList
{
    Replays_Friends();           // 0x8259DD28
    ~Replays_Friends() override; // 0x8259DE20, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x8259E778
    int32_t vf12() override;                                         // 0x8259F048

    int32_t unk1C = 0;
    int32_t totalCount = 0;     // 0x20, the total the service reports
    int32_t listedCount = 0;    // 0x24, the entries listed through
    int32_t itemCount = 0;      // 0x28, the items
    int32_t pageStart = 0;      // 0x2C, the page's first item
    int32_t restartsList = 0;   // 0x30, set when the next listing starts the list over
    int32_t firstRequested = 0; // 0x34, the first entry asked for
    int32_t pageListed = 0;     // 0x38, set once the page's listing is in
    int32_t listingFailed = 0;  // 0x3C, set once a listing failed
    int32_t textsDirty = 0;     // 0x40, set to write the page's texts
    int32_t downloadFailed = 0; // 0x44, set once a download failed
    int32_t replayPlayed = 0;   // 0x48, set once a replay was played
    Array* items;               // 0x4C, the ReplayFriendsItem pointers
    ReplayAlbum* album; // 0x50
    ReplayShare* share; // 0x54
    Replays_Upload* uploadList = nullptr; // 0x58, the upload list, whose friends name the senders
    int32_t userIndex = 0;        // 0x5C, the user
    AssetId downloadedIcon = 0;   // 0x60, "downloaded_indicator"
    int32_t downloadedItem = -1;  // 0x64, the item last downloaded
    int32_t downloadingItem = -1; // 0x68, the item downloading
    int32_t deletingItem = -1;    // 0x6C, the item being deleted
    int32_t savingEntry = -1;     // 0x70, the listing entry being saved
    int32_t saveError = 0;        // 0x74, the save's error
    int32_t itemFilled = 0;       // 0x78, set once vf10 filled an item
    LocTextReader* locText = nullptr; // 0x7C, the scene's
    void* corruptTexture;             // 0x80, the "photosandvideostex_corrupt" texture asset
};

// The "Replays_Upload" list (vtable 0x82157FA8), 96 bytes on the Xbox: the friends a replay can be sent to.
struct Replays_Upload : XuiClassList
{
    Replays_Upload(); // inlined into Replays_Upload_CreateInstance
    ~Replays_Upload() override; // 0x8259EEB0, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x8259EFE8
    int32_t vf12() override;                                         // 0x8259F048

    int32_t unk1C = 0;
    uint8_t unk20[8];
    int32_t itemCount = 0;             // 0x28, the items
    int32_t userIndex = 0;             // 0x2C, the user
    char (*friendNames)[16] = nullptr; // 0x30, the friends' names
    uint64_t* friendXuids = nullptr;   // 0x34, their XUIDs
    uint32_t friendCount = 0;          // 0x38, how many
    LocTextReader locText;             // 0x3C, "frontend_loctext"'s "frontend" section
};

// The replay album scene (scene 31, vtable 0x82157E70), 1088 bytes on the Xbox; offsets in comments are the Xbox's.
struct Replays : UIScene
{
    Replays();           // 0x825993A8
    ~Replays() override; // 0x825994F8, its deleting form 0x825994A8
    int32_t ProcessMessage(XuiMessage* message) override;           // 0x82599378
    int32_t OnInit(const void* data) override;                      // 0x825997C0, data is the album scene params
    void vf5() override;                                            // 0x82599768
    void vf6(float frameTime) override;                             // 0x82599B68
    void OnTransitionIn() override;                                 // 0x8259A020
    void vf9() override;                                            // 0x8259A0E8
    int32_t vf13(void* source, int32_t unk, uint8_t user) override; // 0x8259A140

    uint8_t unkB1[0xF];
    void* titleText = nullptr;             // 0xC0, "title"
    void* subtitleText = nullptr;          // 0xC4, "subTitle1"
    void* secondSubtitleText = nullptr;    // 0xC8, "subTitle2"
    void* showGamerCardText = nullptr;     // 0xCC, "showGamerCardText"
    void* backButton = nullptr;            // 0xD0, "backButton"
    void* xButton = nullptr;               // 0xD4, "xButton"
    void* yButton = nullptr;               // 0xD8, "yButton"
    void* myReplaysButton = nullptr;       // 0xDC, "myReplaysButton"
    void* friendsReplaysButton = nullptr;  // 0xE0, "friendsReplaysButton"
    void* rBumper = nullptr;               // 0xE4, "rBumper"
    void* myReplaysIcon = nullptr;         // 0xE8, "myReplaysIcon"
    void* friendsReplaysIcon = nullptr;    // 0xEC, "friendsReplayIcon"
    void* rBumperIcon = nullptr;           // 0xF0, "rBumperIcon"
    void* replayAlbumElement = nullptr;    // 0xF4, "replayAlbum"
    void* replayUploadElement = nullptr;   // 0xF8, "replayUpload"
    void* friendsReplaysElement = nullptr; // 0xFC, "friendsReplays"
    Replays_Album* replayAlbum;       // 0x100, replayAlbumElement's instance
    Replays_Upload* uploadList;       // 0x104, replayUploadElement's
    Replays_Friends* friendsList;     // 0x108, friendsReplaysElement's
    int32_t sentEntry;                // 0x10C, the album entry being sent
    int32_t friendsReplayCount = -1;  // 0x110, the replays friends sent, -1 until counted
    int32_t refreshAlbumLabels = 0;   // 0x114, set to refresh the album labels
    int32_t refreshFriendsLabels = 0; // 0x118, set to refresh the friends' labels
    int32_t state;                    // 0x11C, the state UsesStr_replays last moved to
    int32_t slotSelectMode;           // 0x120, its second argument then: 1 picks a slot, 2 while a delete is asked
    int32_t isChangingState = 0;      // 0x124, set while UsesStr_replays runs
    int32_t holdsUiPause = 0;         // 0x128, set while the scene holds g_uiPauseHolds up
    LocTextReader locText;            // 0x12C, "frontend_loctext"'s "frontend" section
    uint32_t buttonBarScene = kNoScene; // 0x150, the button bar scene
    int32_t buttonBarKind = 1;      // 0x154, its kind
    uint8_t unk158[8];
    uint64_t recipientXuid; // 0x160, the friend a replay is sent to
    char recipientName[16]; // 0x168, their name
    char16_t sentTitle[64] = {}; // 0x178, the sent replay's title
    void (*onClose)(void* data); // 0x1F8, the params' close callback
    void* closeContext;    // 0x1FC, its data
    int32_t picksSaveSlot; // 0x200, set to pick an entry to save over
    int32_t* pickedEntry;  // 0x204, where it puts the entry
    char16_t keyboardText[256] = {}; // 0x208, the keyboard's text
    uint16_t verifyTextLength;  // 0x408, STRING_DATA: the length of keyboardText
    const char16_t* verifyText; // 0x40A, and keyboardText
    PhotosVerifyResponse* verifyResponse; // 0x410, the profanity check's results
    uint32_t verifyResponseSize;       // 0x414, their size
    XOverlapped verifyOverlapped = {}; // 0x418, the profanity check's
    int32_t isVerifying = 0;           // 0x434, set while it runs
};

extern void* g_replaysClass;            // the Replays class
extern void* g_replaysBaseClass;        // the XuiScene class, with it
extern void* g_replaysAlbumClass;       // the Replays_Album class
extern void* g_replaysAlbumBaseClass;   // the XuiList class, with it
extern void* g_replaysUploadClass;      // the Replays_Upload class
extern void* g_replaysUploadBaseClass;  // the XuiList class, with it
extern void* g_replaysFriendsClass;     // the Replays_Friends class
extern void* g_replaysFriendsBaseClass; // the XuiList class, with it

int32_t Replays_Album_CreateInstance(void* object, void** instance);   // 0x82599140
int32_t Replays_Upload_CreateInstance(void* object, void** instance);  // 0x825991C0
int32_t Replays_Friends_CreateInstance(void* object, void** instance); // 0x82599278
int32_t Replays_CreateInstance(void* object, void** instance);         // 0x825992F8
void Replays_RegisterClasses();                                        // 0x8259CCD8

// The scene's states and presses.
void UsesStr_replays(Replays* scene, int32_t state, int32_t slotSelectMode);                  // 0x8259A490
void Replays_SetSlotSelectMode(Replays* scene, int32_t slotSelectMode);          // 0x8259B378
int32_t Replays_HandleMainMenuPress(Replays* scene, void* source);               // 0x8259B400
int32_t Replays_HandleMyReplaysPress(Replays* scene, void* source);              // 0x8259B598
int32_t Class82157E70_vf13_helper_8259B8D8(Replays* scene, void* source);        // 0x8259B8D8, the upload list
int32_t Replays_ConfirmCancelOnBack(Replays* scene, void* source, uint8_t user); // 0x8259B9F0
int32_t UsesStr_replays_confirmdelete_8259BAC8(Replays* scene, void* source);    // 0x8259BAC8, the friends' replays
void Player_util_8259BE68(Replays* scene);                                       // 0x8259BE68, saves a friend's replay
int32_t Replays_OnSelectionChanged(Replays* scene, void* source, const int32_t* data); // 0x8259A3B8
void Replays_SetButtonPrompts(Replays* scene, const char* a, const char* b, const char* x, const char* y); // 0x8259A210
void Replays_CloseButtonPrompts(Replays* scene);                                  // 0x8259A360
void Replays_ShowMessageBox(Replays* scene, const char* key, MessageBoxCallback callback, bool ingame); // 0x8259C950
void Replays_UpdateAlbumPrompts(Replays* scene, int32_t state, int32_t slotSelectMode); // 0x8259C9E8
void Replays_UpdateFriendsReplaysLabel(Replays* scene);                                 // 0x8259CB60
void Replays_SetLocTextLabel(Replays* scene, void** element, const char16_t* key); // 0x8259CC30
void Replays_OnFriendReplayCount(bool ok, void* scene, uint32_t count, int32_t result); // 0x8259CCB8

// The scene's callbacks.
void UsesStr_replays_callback_8259B3D8(bool ok, void* scene, int32_t result);     // 0x8259B3D8, the upload is done
bool Replays_OnConfirmDeleteYes(void* scene, Profile* owner);                     // 0x8259BF28
bool Replays_OnConfirmDeleteNo(void* scene, Profile* owner);                      // 0x8259BFB8
bool Player_LoadSave_wrapper_8259C038(void* scene, Profile* owner);               // 0x8259C038
void Player_LoadSave_wrapper_callback_8259C088(uintptr_t scene, Profile* profile); // 0x8259C088
bool UsesStr_replays_callback(void* scene, Profile* owner);                       // 0x8259C0E8
void Replays_OnReplayTitleEntered(bool ok, void* scene);                          // 0x8259C128
bool Replays_ShowReplayTitleKeyboard(void* scene, Profile* owner);                // 0x8259C188
bool Replays_OnConfirmDownloadYes(void* scene, Profile* owner);                   // 0x8259C230
bool Replays_OnConfirmDownloadNo(void* scene, Profile* owner);                    // 0x8259C260
bool Replays_OnCancelUploadConfirmed(void* scene, Profile* owner);                // 0x8259C278
bool Replays_RestoreUploadPrompts(void* scene, Profile* owner);                   // 0x8259C300
bool UsesStr_replays_callback_8259C378(void* scene, Profile* owner);              // 0x8259C378
bool UsesStr_replays_callback_8259C400(void* scene, Profile* owner);              // 0x8259C400
bool UsesStr_replays_callback_8259C458(void* scene, Profile* owner);              // 0x8259C458
bool UsesStr_replays_callback_8259C4D0(void* scene, Profile* owner);              // 0x8259C4D0
void UsesStr_replays_callback_8259C500(bool ok, void* scene, int32_t result);     // 0x8259C500
void UsesStr_replays_confirmdelete_callback_8259C570(bool ok, void* scene, int32_t error); // 0x8259C570
bool UsesStr_replays_callback_8259C5A0(void* scene, Profile* owner);              // 0x8259C5A0
int32_t UsesStr_replays_callback_8259C5D0(void* scene, int32_t button, int32_t index, Profile* player); // 0x8259C5D0
int32_t UsesStr_replays_callback_8259C680(void* scene, int32_t index, Profile* player, char16_t* out,
                                          int32_t capacity);                     // 0x8259C680
void UsesStr_replays_callback_8259C808(bool ok, void* scene, int32_t result);     // 0x8259C808
bool UsesStr_replays_callback_8259C830(void* scene, Profile* owner);              // 0x8259C830
bool UsesStr_replays_callback_8259C860(void* scene, Profile* owner);              // 0x8259C860
bool UsesStr_replays_callback_8259C890(void* scene, Profile* owner);              // 0x8259C890
bool UsesStr_replays_callback_8259C920(void* scene, Profile* owner);              // 0x8259C920

// Replays_Album's functions.
void Replays_Album_ClearItems(Replays_Album* list);                              // 0x8259D0B8
int32_t Replays_Album_Refresh(Replays_Album* list);                              // 0x8259D1F8
void Replays_Album_Update(Replays_Album* list);                                  // 0x8259D2A0
int32_t Replays_Album_ScrollPage(Replays_Album* list, int32_t index);            // 0x8259D4A0
void Replays_Album_RemoveSelected(Replays_Album* list);                          // 0x8259D608
bool Replays_Album_LoadSelectedForPlayback(Replays_Album* list, Replays* scene); // 0x8259D828
void Replays_Album_LoadItem(Replays_Album* list, GameListItem* item);            // 0x8259D948
D3DTexture* ReplayAlbumItem_GetTexture(void* item);                              // 0x8259DAA0
void ReplayAlbumItem_ReleaseTexture(void* item);                                 // 0x8259DBC8
void ReplayAlbumItem_OnInfoLoaded(void* item, ReplayAlbum_FB8B8_04* result);     // 0x8259DC20
void ReplayAlbumItem_OnDataLoaded(IoResult* result, void* item);                 // 0x8259DC98
void Replays_Album_OnReplayAssetLoaded(IoResult* result, void* list);            // 0x8259DCE0

// Replays_Friends' functions.
void Replays_Friends_ClearItems(Replays_Friends* list);                           // 0x8259DED8
bool Replays_Friends_BeginQuery(Replays_Friends* list, int32_t reset);            // 0x8259E020
void Replays_Friends_OnQueryDone(bool ok, void* list, int32_t result);            // 0x8259E150
int32_t Replays_Friends_ScrollPage(Replays_Friends* list, int32_t index, int32_t old); // 0x8259E2D8
void Replays_Friends_RefreshItemText(Replays_Friends* list);                      // 0x8259E4A8
bool Class82157E70_util_8259E8A0(Replays_Friends* list);                          // 0x8259E8A0, the current replay is downloaded
int32_t Replays_Friends_PlaySelected(Replays_Friends* list);                       // 0x8259E938
bool UsesStr_replays_helper_8259E9F8(Replays_Friends* list);                      // 0x8259E9F8, downloads the current replay
void Replays_Friends_ClearPageText(Replays_Friends* list);                        // 0x8259EAC0
void Replays_Friends_RemoveItem(Replays_Friends* list);                           // 0x8259EB78
void Replays_Friends_OnDeleteDone(bool ok, void* list, int32_t result);           // 0x8259EC68
void UsesStr_replays_callback_8259ECA8(bool ok, void* list, int32_t result);      // 0x8259ECA8, the download is done
void UsesStr_Friend_Replay_callback_8259ED30(int32_t error, void* list);          // 0x8259ED30, the save is done
D3DTexture* ReplayFriendsItem_GetTexture(void* item);                             // 0x8259ED40
void ReplayFriendsItem_ReleaseTexture(void* item);                                // 0x8259EE58

// Replays_Upload's functions.
int32_t UsesStr_replays_helper_8259EF38(Replays_Upload* list);                    // 0x8259EF38, lists the friends again
// The current friend's XUID and name; false without one.
bool Class82157E70_vf13_helper_8259F050(Replays_Upload* list, uint64_t* xuid, char* name); // 0x8259F050
