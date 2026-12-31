#pragma once

#include <cstdint>
#include <list>
#include <string>

#include "game/achievements.h"

#pragma pack(push, 1)
// The XDK's XSTORAGE_FILE_INFO, packed; 65 bytes on the Xbox.
struct XStorageFileInfo
{
    uint8_t unk00[0x21];
    uint32_t installedSize; // 0x21, the installed size
    uint8_t unk25[0x14];
    const char16_t* path; // 0x39, the file's path
    uint8_t* unk3D;       // 0x3D
};
#pragma pack(pop)

// The XDK's XSTORAGE_ENUMERATE_RESULTS.
struct XStorageEnumerateResults
{
    uint32_t totalCount;     // 0x00, the items in total
    uint32_t returnedCount;  // 0x04, the items returned
    XStorageFileInfo* files; // 0x08, the items
};

// vtable 0x82143458: a title file listing, 0x60 bytes on the Xbox; offsets in comments are the Xbox's.
struct OnlineTitleFile
{
    OnlineTitleFile(const char16_t* pattern, uint32_t player); // 0x824C35C8
    virtual ~OnlineTitleFile();                                 // 0x824C36D0; 0x824C3678 deletes

    uint32_t unk04 = 0;
    XStorageEnumerateResults* results = nullptr; // 0x08, kTitleFileResultsSize bytes
    uint32_t resultsSize = 0;                    // 0x0C, results's size
    XOverlapped overlapped = {};                 // 0x10
    uint32_t unk2C = 0;
    uint64_t ownerXuid = 0;   // 0x30, the title file state counts the file as done while it's nonzero
    uint8_t isListed = 0;     // 0x38, set once its files are listed
    std::u16string namePattern; // 0x3C, the name pattern
    uint32_t startTime = 0;     // 0x58, when the listing started, in milliseconds
    uint32_t playerIndex = 0;   // 0x5C, the player index
};

// vtable 0x8214345C: a user file download, 0x98 bytes on the Xbox; offsets in comments are the Xbox's.
struct OnlineUserFile
{
    OnlineUserFile(const std::u16string& name, uint64_t owner, uint32_t size, uint32_t player); // 0x824C3270
    virtual ~OnlineUserFile(); // 0x824C33A0; 0x824C3348 deletes

    uint32_t unk04 = 0;
    uint32_t totalBytes = 0;     // 0x08, the download results' total bytes; 20 bytes of results start here
    uint8_t ownerAndCreationTime[0x10];         // 0x0C
    XOverlapped overlapped = {}; // 0x1C
    std::u16string path;         // 0x38, OnlineServices_GetFile matches the name against its end
    std::u16string name;         // 0x54, the name past its fourth backslash; matched whole while it isn't empty
    uint32_t unk70 = 0;
    uint8_t unk74 = 0;
    uint8_t isDownloaded = 0;    // 0x75, set once contents holds the file
    uint32_t playerIndex = 0;    // 0x78, the player index
    uint32_t size = 0;           // 0x7C, the file's size
    void* contents = nullptr;    // 0x80, the file's data, one byte longer
    uint32_t downloadedSize = 0; // 0x84, the bytes downloaded
    uint64_t ownerXuid = 0;      // 0x88
    uint32_t startTime = 0;      // 0x90, when the download started, in milliseconds
};

// The 0x98-byte object at 0x82E2DBC4, vtable 0x82143454; offsets in comments are the Xbox's.
struct OnlineServices
{
    OnlineServices();  // 0x824C2568
    ~OnlineServices(); // 0x824C30D0

    int32_t state = 0;                             // 0x04, the state; at 8 every file state is 4, the destructor sets 9
    uint32_t failedResult = 0;                     // 0x08, the failed call's result
    uint32_t failedError = 0;                      // 0x0C, GetLastError when it failed
    uint32_t failedStep = 0;                       // 0x10, which step failed
    std::list<OnlineTitleFile*> pendingTitleFiles; // 0x14
    OnlineTitleFile* currentListing = nullptr;    // 0x30, the listing in progress
    std::list<OnlineTitleFile*> listedTitleFiles; // 0x34
    std::list<OnlineUserFile*> pendingUserFiles;  // 0x50
    OnlineUserFile* currentDownload = nullptr;    // 0x6C, the download in progress
    std::list<OnlineUserFile*> finishedUserFiles; // 0x70
    int32_t unk8C = 0;            // 0x8C
    int32_t failureCount = 0;     // 0x90, the failures so far
    float lastFailureTime = 0.0f; // 0x94, when the last failure was, in seconds
};

OnlineServices* OnlineServices_Get();                               // 0x8226C8B8, made on first use
uint32_t OnlineServices_GetTitleFileState(OnlineServices* online); // 0x8226C908
uint32_t OnlineServices_GetUserFileState(OnlineServices* online);  // 0x824C3728
bool OnlineServices_GetFile(OnlineServices* online, const char16_t* name, void** data, uint32_t* size); // 0x824C38E0
void OnlineServices_Update(OnlineServices* online);                          // 0x824C2798, steps the state machine
bool OnlineServices_StartDownload(OnlineServices* online);                   // 0x824C2D88, starts currentDownload
void OnlineServices_Fail(OnlineServices* online, uint32_t step, uint32_t error); // 0x824C2EE0, fails and drops every file
bool OnlineServices_StartListing(OnlineServices* online);          // 0x824C3408, starts currentListing
void OnlineUserFile_MarkDownloaded(OnlineUserFile* file);            // 0x824C3AB8, marks the download done
bool OnlineServices_IsSignedInToLive(uint32_t player); // 0x824C3C58, signed in to Live with the link up
