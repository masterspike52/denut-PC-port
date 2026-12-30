#pragma once

#include <cstdint>
#include <deque>
#include <vector>

#include "game/achievements.h"
#include "game/stats_read.h"

// One leaderboard replay download, 96 bytes on the Xbox.
struct ReplayTransfer
{
    uint32_t transferredSize; // 0x00, the bytes the download got
    uint8_t unk04[0x10]; // the owner's XUID and the creation time
    uint32_t leaderboardId; // 0x14, the leaderboard id
    void* buffer;           // 0x18, the buffer
    uint32_t bufferSize;    // 0x1C, its size
    uint32_t pad;           // 0x20, the pad index
    uint32_t unk24;
    uint64_t ownerXuid; // 0x28, the replay owner's XUID
    XOverlapped overlapped; // 0x30
    void (*callback)(ReplayTransfer* download, void* context, bool success); // 0x4C
    void* callbackContext; // 0x50, callback's context
    int32_t state;         // 0x54, 1 while it runs, 0 when done, 2 when it failed
    uint32_t error;        // 0x58, the error the start returned
    uint8_t needsFullSize; // 0x5C, set when the whole buffer must arrive
};

// The function-local static at 0x82E2AB50: the running download and the next one asked for.
struct ReplayDownloader // 0x824E6CC8
{
    ReplayTransfer* transfer = nullptr; // 0x00
    void* buffer = nullptr; // 0x04, the buffer
    uint32_t bufferSize = 0;    // 0x08, its size
    uint32_t currentLeaderboardId = 0;    // 0x0C, the running leaderboard id
    uint64_t currentXuid = 0;    // 0x10, the running XUID
    uint32_t requestedSize = 0;    // 0x18, the size asked for
    uint64_t requestedXuid = 0;    // 0x20; ReplaySaving_util_824E6B98 runs while it's set and transfer is null
    uint32_t requestedLeaderboardId = 0;    // 0x28, the leaderboard id asked for

    ~ReplayDownloader();
};

ReplayDownloader* Network_util_824E6CC8();                   // 0x824E6CC8
void ReplaySaving_util_824E6B98(ReplayDownloader* download); // 0x824E6B98
void ReplaySaving_shared_826C5E38(ReplayTransfer* download); // 0x826C5E38
void ReplaySaving_util_helper_826C6028(ReplayTransfer* download); // 0x826C6028
int32_t Group826C60D8(ReplayTransfer* download); // 0x826C60D8, its percentage, 100 once it isn't running

// A stats property, 24 bytes on the Xbox.
struct XUserProperty
{
    uint32_t propertyId; // 0x00, the property id, 0 for an unused slot
    uint8_t unk04[4];
    XUserData propertyValue; // 0x08
};

// An entry of a stats upload's list, 12 bytes on the Xbox: a view and its properties.
struct StatsWriteEntry
{
    uint32_t viewId;           // 0x00, the view id
    uint32_t propertyCount;    // 0x04, the property count, cleared with properties
    XUserProperty* properties; // 0x08, freed through the upload's deallocate
};

// A stats upload through XSessionWriteStats, 72 bytes on the Xbox.
struct StatsUpload
{
    XOverlapped overlapped;           // 0x00
    void** session;                   // 0x1C, where the session's handle is kept
    uint32_t error;                   // 0x20, the extended error of a failed write
    uint32_t state;                   // 0x24, 1 while it runs, 0 when done, 2 when it failed
    uint32_t entryCount;              // 0x28, the entry count
    void* (*allocate)(uint32_t size); // 0x2C, allocates the list and the entries' data
    void (*deallocate)(void* memory); // 0x30, frees the entries' data and the list
    StatsWriteEntry* entries;         // 0x34
    uint64_t xuid;                    // 0x38, the XUID the stats are for
    void (*callback)(StatsUpload* upload, void* context, bool success); // 0x40
    void* callbackContext;                      // 0x44, callback's context
};

// Sets the upload up empty with the session handle's slot and the memory functions.
StatsUpload* ReplaySaving_util_826C5948(StatsUpload* upload, void** session, void* (*alloc)(uint32_t size),
                                          void (*release)(void* memory)); // 0x826C5948
// Once the running write finishes, sets its state and reports it.
void ReplaySaving_util_826C59C0(StatsUpload* upload); // 0x826C59C0
uint32_t ReplaySaving_util_826C5A60(StatsUpload* upload); // 0x826C5A60, starts the write
// The view's entry gets room for count properties, taking the first free entry for a new view.
void ReplaySaving_util_826C5AE8(StatsUpload* upload, uint32_t view, uint32_t count); // 0x826C5AE8
void ReplaySaving_util_826C5C30(StatsUpload* upload); // 0x826C5C30, frees the list
// Sets the view's property to the 32-bit int; false when the view has no room for it.
bool ReplaySaving_util_826C5CD0(StatsUpload* upload, uint32_t view, uint32_t property, int32_t value); // 0x826C5CD0
// The value of the view's property, taking its first free slot; null without either.
XUserData* ReplaySaving_util_826C5D30(StatsUpload* upload, uint32_t view, uint32_t property); // 0x826C5D30
void ReplaySaving_util_823D4E10(StatsUpload* upload); // 0x823D4E10, frees the list, clears it and frees it

// The rows read before a score goes up: one that gets among them takes its replay along, without which the online
// service doesn't list it. The Xbox reads 10.
constexpr uint32_t kReplayPlaces = 100;

// The function-local static at 0x82E2B6A8: the leaderboard replay upload.
struct LeaderboardUpload // 0x821BCFB8
{
    StatsUpload* statsWrite = nullptr;  // 0x00, the running stats write
    ReplayTransfer* transfer = nullptr; // 0x04, the replay transfer; Leaderboard_FormatUploadReplayText shows it
    uint8_t hasPendingScore = 0;  // 0x08, set while a score waits to be written
    uint32_t score = 0;           // 0x0C, the score; 10000000 less it goes in while invertsScore is set
    uint32_t invertedRating = 0;  // 0x10, its low 4 bits go in the top bits of the rating
    uint32_t timeMs = 0;          // 0x14, negated into the rating's low half
    uint32_t leaderboardView = 0; // 0x18, the leaderboard view
    uint8_t unk1C[4] = {};
    uint64_t xuid = 0;            // 0x20, the XUID the stats are for
    int32_t replaySize = 0;       // 0x28, property 0x10008011's value
    uint8_t invertsScore = 0;     // 0x2C
    uint8_t writesReplaySize = 0; // 0x2D, set to write replaySize too
    uint8_t playerCreated = 0;    // 0x2E, set once the player's object was made in the stats party
    uint64_t expectedRating = 0;  // 0x30, the rating the board read is checked against
    uint64_t ownRowXuid = 0;      // 0x38, the XUID of the player's own row
    uint32_t readVerdict = 0;     // 0x40, the board read's verdict: 0 waiting, 1 upload, 2 not, 3 failed
    void* buffer = nullptr;     // 0x44, the replay's buffer
    uint32_t bufferSize = 0;    // 0x48, its size
    uint8_t transferFailed = 0; // 0x4C, set when the transfer failed
    uint8_t matchRequested = 0; // 0x4D, set once the stats party's match was asked for
    uint8_t wantsMatch = 0;     // 0x4E, set to ask for it
    uint8_t scoreDropped = 0;   // 0x4F, set when the score was dropped as the match didn't come

    ~LeaderboardUpload(); // 0x82D00C80
};

LeaderboardUpload* Common_util_821BCFB8(); // 0x821BCFB8
// Makes the stats write for the waiting score in the stats party's session; false with one running or no session.
bool ReplaySaving_Update_helper_823D4E70(LeaderboardUpload* upload); // 0x823D4E70
// Polls the write and the transfer, and runs the stats party: a match while asked, the write once it's started.
void ReplaySaving_Update_helper_82267A00(LeaderboardUpload* upload); // 0x82267A00
void UsesStr_leaderboard_upload_replay_callback(StatsReadTask* task, int32_t context, bool success); // 0x823D4FF8
void UsesStr_leaderboard_upload_replay_helper(LeaderboardUpload* upload, void* buffer, uint32_t size, uint32_t view,
                                              void* blueprint, uint32_t blueprintSize); // 0x823D5100
void UsesStr_leaderboard_upload_replay_helper_826C5EF0(ReplayTransfer* upload); // 0x826C5EF0

// A queued stats read, 92 bytes on the Xbox; MultiplayerPrompts_Update_helper_824E6218 queues a kind 3.
struct StatsReadRequest // 0x824E6048
{
    int32_t id = 0;                  // 0x00, its id
    int32_t kind = 0;                // 0x04, the kind
    std::vector<uint32_t> viewIds;   // 0x08, view ids, 0xFFFF0001 for kind 3
    std::vector<uint32_t> columnIds; // 0x20, columns, 61, 63 and 64 for kind 3
    uint32_t rowCount = 0;           // 0x38
    uint32_t startRank = 0;          // 0x3C
    std::vector<uint64_t> xuids;     // 0x40, the XUIDs
    StatsTaskCallback callback = nullptr; // 0x58, MultiplayerPrompts_Update_callback_824CB4B8 for kind 3

    ~StatsReadRequest(); // 0x824E6048
};

// The function-local static at 0x82E2DEB4: the stats read queue, one read running at a time.
struct StatsReadQueue // 0x8226C0B8
{
    StatsReadByXuids* xuidsRead = nullptr;     // 0x00, kinds 1 and 3
    StatsReadAroundXuid* aroundRead = nullptr; // 0x04, kind 2
    StatsReadFromRank* rankRead = nullptr;     // 0x08, kind 0
    std::deque<StatsReadRequest> requests;     // 0x0C
    int32_t nextId = 1;                        // 0x2C, the next read's id
    uint32_t lastStartTime = 0;                // 0x30, when the last read started

    ~StatsReadQueue(); // 0x82D01150
};

StatsReadQueue* Common_util_8226C0B8(); // 0x8226C0B8
void Class8214D060_util(StatsReadQueue* reads, int32_t id); // 0x824E6A28, drops the queued read

// The skill read (kind 3): the XDK's skill view for game mode 1, with its skill, mu and sigma columns.
constexpr int32_t kSkillRead = 3;
constexpr uint32_t kSkillView = 0xFFFF0001;
constexpr uint16_t kSkillColumn = 61;
constexpr uint16_t kMuColumn = 63;
constexpr uint16_t kSigmaColumn = 64;
// Queues a skill read of the XUID and returns its id.
int32_t MultiplayerPrompts_Update_helper_824E6218(StatsReadQueue* reads, uint64_t xuid); // 0x824E6218
// The leaderboard reads below ask for the attachment size column and return the read's id.
constexpr uint16_t kAttachmentSizeColumn = 0xFFFA;
// Kind 0: count rows of the view from the rank start.
int32_t Class8214D060_util_824E60C0(StatsReadQueue* reads, uint32_t view, uint32_t count, uint32_t start,
                                    StatsTaskCallback callback); // 0x824E60C0
// Kind 2: count rows of the view around the XUID, reported to Leaderboard_OnReadComplete.
int32_t Class8214D060_util_helper_824E6158(StatsReadQueue* reads, uint32_t view, uint32_t count,
                                           uint64_t xuid); // 0x824E6158
// Kind 1: the view's rows of the XUIDs, reported to Leaderboard_OnReadComplete.
int32_t Class8214D060_util_helper_824E5F08(StatsReadQueue* reads, uint32_t view, uint32_t count,
                                           const uint64_t* xuids); // 0x824E5F08
void Leaderboard_OnReadComplete(StatsReadTask* task, int32_t context, bool success); // 0x82565808
// Stores the read's skill, mu and sigma in the local player waiting on it, or 0, 3 and 1 when it failed.
void MultiplayerPrompts_Update_callback_824CB4B8(StatsReadTask* task, int32_t context, bool success); // 0x824CB4B8
void ReplaySaving_Update_helper(StatsReadQueue* reads); // 0x8225E598
void ReplaySaving_Update_helper_824E65D0(StatsReadQueue* reads); // 0x824E65D0
void ReplaySaving_Update_helper_824E62F8(StatsReadTask* task, const StatsReadRequest* read); // 0x824E62F8
