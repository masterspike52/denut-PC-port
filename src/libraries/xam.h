#pragma once

#include <cstdint>

// XAM and XAPI, the Xbox's system libraries: what the game calls of them, not decompiled code.

struct XOverlapped;
struct XSystemTime;

constexpr uint32_t kErrorIoPending = 997; // ERROR_IO_PENDING

// Overlapped calls and enumerators.
uint32_t XGetOverlappedResult(XOverlapped* overlapped, uint32_t* result, bool wait); // 0x826F0738
uint32_t XGetOverlappedResult_826F0620(XOverlapped* overlapped);                     // 0x826F0620
uint32_t XCancelOverlapped(XOverlapped* overlapped);                                 // 0x826F06F8
uint32_t XamEnumerate_thunk(void* handle, void* buffer, uint32_t size, uint32_t* itemsReturned,
                            XOverlapped* overlapped); // 0x826F0720
uint32_t CloseHandle(void* handle);                   // 0x826F0250
void XMsgInProcessCall_wrapper(int32_t unk);          // 0x826F06A8

// The guide's screens.
uint32_t XamShowSigninUI(uint32_t panes, uint32_t flags); // 0x826F0648
uint32_t j_XamShowKeyboardUI(int32_t userIndex, uint32_t flags, const char16_t* defaultText, const char16_t* title,
                             const char16_t* description, char16_t* result, int32_t length,
                             XOverlapped* overlapped); // 0x826F0650
uint32_t XamShowGamerCardUIForXUID_thunk(uint32_t userIndex, uint64_t xuid); // 0x826F0658
uint32_t XamShowAchievementsUI_thunk(uint32_t userIndex);                    // 0x826F0660
uint32_t j_XamShowPlayerReviewUI(uint32_t userIndex, uint64_t xuid);         // 0x826F0668
uint32_t XamShowMarketplaceUI_thunk(int32_t userIndex, int32_t type, uint64_t offerId,
                                    int32_t contentCategories); // 0x826F0670
uint32_t j_XamShowDeviceSelectorUI(int32_t userIndex, int32_t contentType, uint32_t flags, uint64_t bytesRequested,
                                   void* deviceId, XOverlapped* overlapped); // 0x826F0680

// Users.
uint32_t j_XamUserGetSigninState(uint32_t userIndex);                     // 0x821CB3A8
uint32_t j_XamUserGetName(uint32_t userIndex, char* name, uint32_t size); // 0x826EFE80
uint32_t XUserGetXUID(uint32_t userIndex, uint64_t* xuid);                // 0x826F00C0
uint32_t XamWriteGamerTile_thunk(uint32_t userIndex, uint32_t tile, uint32_t unk,
                                 XOverlapped* overlapped); // 0x826F0020
// The mute list query: 0 on success, with whether the XUID is on the user's list.
uint32_t XMsgInProcessCall_wrapper_82C523B8(uint32_t userIndex, uint64_t xuid, int32_t* onList); // 0x82C523B8
// XUserSetContext, then XUserSetPropertyEx and XUserSetContextEx.
uint32_t SharedVf0_util_826EFDE0(uint32_t userIndex, uint32_t id, uint32_t value); // 0x826EFDE0
uint32_t Presence_util_826EFDE8(uint32_t userIndex, uint32_t id, uint32_t size, const void* value,
                                XOverlapped* overlapped); // 0x826EFDE8
uint32_t Presence_util_826EFD50(uint32_t userIndex, uint32_t id, uint32_t value, XOverlapped* overlapped); // 0x826EFD50
// XUSER_PROFILE_SETTING as the Xbox lays it out, 40 bytes; the setting id's top nibble is the data type.
struct XUserProfileSetting
{
    uint32_t source;
    uint32_t unk04;
    uint64_t user;
    uint32_t settingId; // 0x10
    uint32_t unk14;
    uint8_t type; // 0x18
    uint8_t unk19[7];
    union // 0x20
    {
        int32_t i32;
        double f64;
        float f32;
        struct
        {
            uint32_t size;
            const uint32_t* data; // 32 bits on the Xbox
        } binary;
    } value;
};
struct XUserReadProfileSettingResult // the settings follow it
{
    uint32_t count;
    const XUserProfileSetting* settings;
};
uint32_t XUserReadProfileSettings(uint32_t titleId, uint32_t userIndex, uint32_t count, const uint32_t* settingIds,
                                  uint32_t* bufferSize, void* results, XOverlapped* overlapped); // 0x82A03E60

// Achievements.
uint32_t XUserCreateAchievementEnumerator(uint32_t titleId, uint32_t userIndex, uint64_t xuid, uint32_t detailFlags,
                                          uint32_t startingIndex, uint32_t items, uint32_t* bufferSize,
                                          void** handle); // 0x826F0038
uint32_t XUserWriteAchievements(uint32_t count, const void* achievements, XOverlapped* overlapped); // 0x826EFCD0

// Storage devices and content: XDEVICE_DATA, XCONTENT_DATA and XCONTENT_CROSS_TITLE_DATA as the game reads them.
struct XDeviceData
{
    uint32_t deviceId;
    uint32_t deviceType;
    uint64_t totalBytes;
    uint64_t freeBytes;
    char16_t friendlyName[27];
};
struct XContentData // 308 bytes
{
    uint32_t deviceId;
    uint32_t contentType;
    char16_t displayName[128];
    char fileName[42];
};
struct XContentCrossTitleData // 312 bytes
{
    XContentData content;
    uint32_t titleId;
};
uint32_t XamContentGetDeviceState(uint32_t deviceId, void* overlapped);     // 0x826F0940
uint32_t j_XamContentGetDeviceData(uint32_t deviceId, XDeviceData* data);   // 0x826F0948
uint32_t XContentCalculateSize(uint64_t size, uint32_t directories);        // 0x826F0950
uint32_t XContentCreate(uint32_t userIndex, const char* rootName, const XContentData* content, uint32_t flags,
                        uint32_t* disposition, uint32_t* licenseMask, XOverlapped* overlapped); // 0x826F09D0
uint32_t j_XamContentClose(const char* rootName, XOverlapped* overlapped);                      // 0x826F0918
uint32_t j_XamContentDelete(uint32_t userIndex, const void* content, XOverlapped* overlapped);  // 0x826F0910
uint32_t XamContentGetThumbnail(uint32_t userIndex, const void* content, void* thumbnail, uint32_t* thumbnailSize,
                                void* overlapped); // 0x826F0930
uint32_t j_XamContentSetThumbnail(uint32_t userIndex, const void* content, const void* thumbnail, uint32_t size,
                                  void* overlapped); // 0x826F0928
uint32_t j_XamContentCreateEnumerator(uint32_t userIndex, uint32_t deviceId, uint32_t contentType, uint32_t flags,
                                      uint32_t items, uint32_t* bufferSize, void** handle); // 0x826F0938
// XContentCreateCrossTitleEnumerator, XEnumerateCrossTitle and XContentCrossTitleCreate.
uint32_t ContentDatabase_vf2_helper_826F0D58(uint32_t userIndex, uint32_t deviceId, uint32_t contentType,
                                           uint32_t flags, uint32_t items, uint32_t* bufferSize,
                                           void** handle); // 0x826F0D58
uint32_t ContentDatabase_vf2_helper_826F1128(void* handle, XContentCrossTitleData* buffer, uint32_t size,
                                           uint32_t* items, XOverlapped* overlapped); // 0x826F1128
uint32_t ContentDatabase_vf2_helper_826F0C10(uint32_t userIndex, const char* rootName,
                                           const XContentCrossTitleData* content, uint32_t disposition,
                                           uint32_t* unk, uint32_t* unk2, uint32_t unk3, uint32_t unk4); // 0x826F0C10

// The guide's own music player.
void XMPOverrideBackgroundMusic(); // 0x82C0B648
void XMPRestoreBackgroundMusic();  // 0x82C0B720

// XAPI's files, as the Xbox declares them.
struct XFileOverlapped // OVERLAPPED, 20 bytes on the Xbox
{
    uint32_t status;           // 0x00, 259 (STATUS_PENDING) while the call runs
    uint32_t bytesTransferred; // 0x04
    uint32_t offset;           // 0x08, the file offset
    uint32_t offsetHigh;       // 0x0C
    void* event;               // 0x10, hEvent
};
struct XFindData // WIN32_FIND_DATAA
{
    uint32_t attributes;
    uint64_t creationTime;
    uint64_t lastAccessTime;
    uint64_t lastWriteTime;
    uint32_t sizeHigh;
    uint32_t sizeLow;
    uint32_t reserved[2];
    char fileName[260];
    char alternateName[14];
};
void* CreateFileA(const char* path, uint32_t access, uint32_t shareMode, void* security, uint32_t disposition,
                  uint32_t flags, void* templateFile);                                                  // 0x826F12E0
int32_t ReadFile(void* file, void* buffer, uint32_t size, uint32_t* read, XFileOverlapped* overlapped); // 0x826F1648
int32_t WriteFile(void* file, const void* buffer, uint32_t size, uint32_t* written,
                  XFileOverlapped* overlapped);                                                           // 0x826F1DA8
int32_t GetOverlappedResult(void* file, XFileOverlapped* overlapped, uint32_t* transferred, int32_t wait); // 0x826F1C58
int32_t j_SetLastError_wrapper(void* file, void* overlapped, uint32_t* transferred, int32_t wait); // 0x82274F48
uint32_t SetFilePointer(void* file, int32_t distance, int32_t* distanceHigh, uint32_t method);     // 0x826F14D8
uint32_t GetFileSize(void* file, uint32_t* sizeHigh);  // 0x826F1980
void* FindFirstFileA(const char* path, XFindData* data); // 0x826F1250
int32_t FindNextFileA(void* find, XFindData* data);      // 0x826F17C8

// The rest of XAPI: events, errors, modules and time.
void* CreateEventW(void* attributes, int32_t manualReset, int32_t initialState, const char16_t* name); // 0x826F0298
uint32_t j_GetLastError();                                              // 0x826F1A78
void* GetModuleHandleA(const char* name);                               // 0x826F4210
void GetLocalTime(XSystemTime* time);                                   // 0x826F4250
bool SystemTimeToFileTime(const XSystemTime* time, uint64_t* fileTime); // 0x826F42E8
bool FileTimeToSystemTime(const uint64_t* fileTime, XSystemTime* time); // 0x826F1AC0
int32_t Class8212503C_util_826F4388(const uint64_t* a, const uint64_t* b); // 0x826F4388; -1, 0 or 1
