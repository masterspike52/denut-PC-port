#pragma once

#include <cstdint>

// XNet, Winsock and Xbox Live, the Xbox's network libraries: what the game calls of them, not decompiled code.

struct SockAddrIn;
struct StatsWriteEntry;
struct XInviteInfo;
struct XOverlapped;
struct XSessionInfo;
struct XSystemTime;
struct XUserContext;
struct XUserProperty;
struct XUserStatsReadResults;
struct XUserStatsSpec;
struct XnAddr;
struct XnKey;
struct XnKid;
struct XnQos;

// XNet.
struct XNetStartupParams // 13 bytes
{
    uint8_t cfgSizeOfStruct;
    uint8_t cfgFlags;
    uint8_t cfgSockMaxDgramSockets;
    uint8_t cfgSockMaxStreamSockets;
    uint8_t cfgSockDefaultRecvBufsizeInK;
    uint8_t cfgSockDefaultSendBufsizeInK;
    uint8_t cfgKeyRegMax;
    uint8_t cfgSecRegMax;
    uint8_t cfgQosDataLimitDiv4;
    uint8_t cfgQosProbeTimeoutInSeconds;
    uint8_t cfgQosProbeRetries;
    uint8_t cfgQosSrvMaxSimultaneousResponses;
    uint8_t cfgQosPairWaitTimeInSeconds;
};
int32_t XNetStartup(const XNetStartupParams* params);                                                   // 0x82A04F88
int32_t ContentService_util_82A05190();                                                                 // 0x82A05190, its setup; an HRESULT
int32_t NetDll_XNetCleanup_thunk();                                                                     // 0x82A04F98
int32_t NetDll_XNetXnAddrToInAddr_thunk(const XnAddr* xnAddr, const XnKid* session, uint32_t* address); // 0x82A04FB0
int32_t NetDll_XNetInAddrToXnAddr_thunk(uint32_t address, XnAddr* xnAddr, XnKid* session);              // 0x82A04FE0
int32_t NetDll_XNetUnregisterInAddr_thunk(uint32_t address);                                            // 0x82A05010
int32_t NetDll_XNetConnect_thunk(uint32_t address);                                                     // 0x82A05020
int32_t NetDll_XNetGetConnectStatus_thunk(uint32_t address);                                            // 0x82A05030, 3 once lost
uint32_t NetDll_XNetGetEthernetLinkStatus_thunk();                                                      // 0x821BF598
uint32_t NetDll_XNetGetTitleXnAddr_thunk(XnAddr* addr);                                                 // 0x82A050E8
int32_t XNetQosLookup(uint32_t hosts, XnAddr** addrs, XnKid** ids, XnKey** keys, uint32_t inAddrs, const uint32_t* inAddr,
                      const uint32_t* serviceIds, uint32_t probes, uint32_t bitsPerSec, uint32_t flags, void* event,
                      XnQos** qos); // 0x82A05060
int32_t NetDll_XNetQosServiceLookup_thunk(uint32_t flags, void* event, XnQos** qos); // 0x82A050C0
int32_t NetDll_XNetQosRelease_thunk(void* qos);                                      // 0x82A050D8
// Flags 1 enable, 4 set the data, 0x10 release.
int32_t XNetQosListen(const XnKid* id, const uint8_t* data, uint32_t size, uint32_t bitsPerSec,
                      uint32_t flags); // 0x82A05040

// Winsock.
struct WsaData // WSADATA, 408 bytes on the Xbox; only the version bytes are read
{
    uint8_t version[2];
    uint8_t unk02[0x196];
};
struct WsaBuf // WSABUF
{
    uint32_t length; // 0x00, the length
    uint8_t* bytes;  // 0x04, the data
};
constexpr uint32_t kSocketError = 0xFFFFFFFF; // INVALID_SOCKET, and SOCKET_ERROR from the calls returning ints
constexpr uint32_t kFionbio = 0x8004667E;     // FIONBIO
int32_t WSAStartup(uint16_t version, WsaData* data);                                  // 0x82A05530
int32_t NetDll_WSACleanup_thunk();                                                    // 0x82A05540
int32_t j_NetDll_WSAGetLastError();                                                   // 0x821CB248
uint32_t NetDll_socket_thunk(int32_t family, int32_t type, int32_t protocol);         // 0x82A05548
int32_t NetDll_ioctlsocket_thunk(uint32_t socket, uint32_t command, uint32_t* value); // 0x82A05580
int32_t setsockopt(uint32_t socket, int32_t level, int32_t option, const void* value, int32_t length); // 0x82A05598
int32_t NetDll_bind_thunk(uint32_t socket, const SockAddrIn* address, int32_t length);                 // 0x82A05608
int32_t WSASendTo(uint32_t socket, WsaBuf* buffers, uint32_t count, uint32_t* sent, uint32_t flags,
                  const SockAddrIn* to, int32_t length, void* overlapped, void* completion); // 0x82A05720
int32_t Socket_RecvFrom(uint32_t socket, WsaBuf* buffers, uint32_t count, uint32_t* received, uint32_t* flags,
                        SockAddrIn* from, int32_t* length, void* overlapped, void* completion); // 0x821CB1E8

// The XSession calls LiveSession makes, by their XMsg ids.
uint32_t LiveSession_util_82C51750(uint32_t flags, int32_t user, uint32_t publicSlots, uint32_t privateSlots,
                                     uint64_t* nonce, XSessionInfo* info, XOverlapped* overlapped,
                                     void** session); // 0x82C51750, 0xB0010 (create)
uint32_t LiveSession_shared_helper(void* session, uint32_t flags, uint32_t publicSlots, uint32_t privateSlots,
                                     XOverlapped* overlapped); // 0x82C51900, 0xB0018 (modify)
uint32_t LiveSession_shared_helper_82C519C0(void* session, XOverlapped* overlapped); // 0x82C519C0, 0xB0011 (delete)
uint32_t LiveSession_vf1_helper(void* session, uint32_t flags, uint64_t nonce, uint32_t* size, void* results,
                                  XOverlapped* overlapped); // 0x82C51D20, 0xB001A (arbitration registration)
uint32_t LiveSession_vf1_helper_82C51E00(void* session, uint32_t flags, XOverlapped* overlapped); // 0x82C51E00, 0xB0014 (start)
uint32_t LiveSession_vf1_helper_82C51EA0(void* session, XOverlapped* overlapped); // 0x82C51EA0, 0xB0015 (end)
uint32_t SharedVf0_util_helper_82C51A70(void* session, uint32_t count, const uint32_t* users,
                                        const uint32_t* privateSlots, XOverlapped* overlapped); // 0x82C51A70, 0xB0012 (join local)
uint32_t SharedVf0_util_helper_82C51B20(void* session, uint32_t count, const uint64_t* xuids,
                                        const uint32_t* privateSlots, XOverlapped* overlapped); // 0x82C51B20, 0xB0012 (join remote)
uint32_t SharedVf0_util_helper_82C51BD0(void* session, uint32_t count, const uint32_t* users,
                                        XOverlapped* overlapped); // 0x82C51BD0, 0xB0013 (leave local)
uint32_t SharedVf0_util_helper_82C51C78(void* session, uint32_t count, const uint64_t* xuids,
                                        XOverlapped* overlapped); // 0x82C51C78, 0xB0013 (leave remote)
uint32_t SharedVf0_shared_82C522C0(void* session, int32_t user, XSessionInfo* info,
                                   XOverlapped* overlapped); // 0x82C522C0, 0xB001E (migrate host)
uint32_t ReplaySaving_util_helper_82C52200(void* session, uint64_t xuid, uint32_t viewCount,
                                           const StatsWriteEntry* views,
                                           XOverlapped* overlapped); // 0x82C52200, XSessionWriteStats
// The XSessionSearch calls LiveSearchCall makes, likewise; results points at an XSessionSearchResultHeader.
uint32_t LiveSearch_vf9_helper_82C51F50(uint32_t procedure, int32_t user, uint32_t maxResults,
                                           uint16_t propertyCount, uint16_t contextCount,
                                           const XUserProperty* properties, const XUserContext* contexts,
                                           uint32_t* size, void* results,
                                           XOverlapped* overlapped); // 0x82C51F50, 0xB0016 (search)
uint32_t LiveSearch_vf9_helper_82C52038(uint32_t procedure, int32_t user, uint32_t maxResults, uint32_t users,
                                           uint16_t propertyCount, uint16_t contextCount,
                                           const XUserProperty* properties, const XUserContext* contexts,
                                           uint32_t* size, void* results,
                                           XOverlapped* overlapped); // 0x82C52038, 0xB001C (search for users)
uint32_t LiveSearch_vf9_helper_82C52120(XnKid id, int32_t user, uint32_t* size, void* results,
                                           XOverlapped* overlapped); // 0x82C52120, 0xB001B (search by id)

// Invites and friends. XINVITE_INFO has the invitee and inviter XUIDs, the title id, the session and fFromGameInvite.
uint32_t UsesStr_invitesend_helper_82A04188(int32_t user, uint32_t count, const uint64_t* xuids, const char16_t* text,
                                            XOverlapped* overlapped);       // 0x82A04188, XInviteSend
uint32_t SharedVf0_util_helper_82A04058(uint32_t user, XInviteInfo* info); // 0x82A04058, XInviteGetAcceptedInfo
uint32_t Class82125114_util_82A03EF8(uint32_t userIndex, uint32_t start, uint32_t count, uint32_t* size,
                                     void** handle); // 0x82A03EF8, a friends enumerator
// XStringVerify: strings are STRING_DATA (a length word, then the text); results a STRING_VERIFY_RESPONSE.
uint32_t Group82A04C88(uint32_t flags, const char* locale, uint32_t count, const void* strings, uint32_t resultsSize,
                       void* results, XOverlapped* overlapped); // 0x82A04C88

// Stats (game/stats_read.h): XUserReadStats, then the enumerators by XUID and by rank.
uint32_t StatsReadByXuids_shared(uint32_t titleId, uint32_t xuidCount, const uint64_t* xuids, uint32_t specCount,
                              const XUserStatsSpec* specs, uint32_t* resultsSize, XUserStatsReadResults* results,
                              XOverlapped* overlapped); // 0x826EFE88
uint32_t StatsReadAroundXuid_vf2_helper(uint32_t titleId, uint64_t xuid, uint32_t rows, uint32_t specCount,
                                  const XUserStatsSpec* specs, uint32_t* bufferSize, void** handle); // 0x826EFFC0
uint32_t StatsReadFromRank_vf2_helper(uint32_t titleId, uint64_t rank, uint32_t rows, uint32_t specCount,
                                  const XUserStatsSpec* specs, uint32_t* bufferSize, void** handle); // 0x826EFF60

// XStorage: XStorageBuildServerPathByXuid, XStorageBuildServerPath, then the transfers.
uint32_t ReplaySaving_util_helper_82A05868(uint64_t xuid, uint32_t facility, const void* info, uint32_t infoSize,
                                           const char16_t* itemName, char16_t* path,
                                           uint32_t* pathLength); // 0x82A05868
uint32_t Group82A057D0(uint32_t userIndex, uint32_t facility, const void* info, uint32_t infoSize,
                       const char16_t* itemName, char16_t* serverPath, uint32_t* pathLength); // 0x82A057D0
uint32_t ReplaySaving_util_82A04490(uint32_t userIndex, const char16_t* path, uint32_t bufferSize, void* buffer,
                                    uint32_t resultsSize, void* results,
                                    XOverlapped* overlapped); // 0x82A04490, XStorageDownloadToMemory
uint32_t UsesStr_V_3i_OSInfo_helper_82A04770(uint32_t userIndex, const char16_t* serverPath, uint32_t startingIndex,
                                             uint32_t maxResults, uint32_t resultsSize, void* results,
                                             XOverlapped* overlapped); // 0x82A04770, XStorageEnumerate
uint32_t UsesStr_leaderboard_upload_replay_helper_82A049F8(uint32_t userIndex, const char16_t* path,
                                                           uint32_t bufferSize, const void* buffer,
                                                           XOverlapped* overlapped); // 0x82A049F8, XStorageUploadFromMemory
// The overlapped call's progress in percent; 0 on success.
uint32_t Group826C60D8_82A057C8(XOverlapped* overlapped, uint32_t* percent, void* unk,
                                void* unk2); // 0x82A057C8

// The content manager and its tasks (XTS), which carry the content sharing's transfers.
using ContentTaskCallback = int32_t (*)(uint32_t* task, int32_t result, uint32_t unk);
using ContentNotifyCallback = int32_t (*)(uint32_t* task, int32_t result, uint32_t unk);
int32_t ContentManager_Initialize(uint32_t titleId, void* module, const char* name, void* context,
                                  uint32_t* task); // 0x82BF6018, an HRESULT
int32_t ContentManager_SetCallbacks(ContentTaskCallback onTaskComplete, ContentNotifyCallback onNotify,
                                    void* unk);  // 0x82BF6C08, an HRESULT
int32_t ContentManager_CloseTask(uint32_t task); // 0x82BF75B8
int32_t Common_util_8225D578(uint32_t task);     // 0x8225D578, the task's state: 2 while it runs
void XTS_TaskClose(uint32_t task);               // 0x82B6E700
int32_t Class82157F48_util_82BF7320(uint32_t task, uint32_t* info); // 0x82BF7320; info[2] is 4 once done
int32_t Class82125114_util_82BF73F0(uint32_t unk, void* buffer, uint32_t size, uint32_t* task); // 0x82BF73F0
int32_t Class82125114_util_helper(uint32_t task, uint32_t unk, uint32_t unk2, uint32_t unk3, uint32_t unk4,
                                  uint32_t unk5, uint32_t unk6); // 0x82BF6DF8
bool Class82125114_util_helper_82BF6F08();                       // 0x82BF6F08
int32_t DataRef_helper_82BF6CE8(uint32_t task, void* data, uint32_t size, uint32_t unk, uint32_t unk2,
                                uint32_t unk3, uint32_t unk4); // 0x82BF6CE8
int32_t ContentTransfer_Update_helper(uint32_t task, uint32_t* progress); // 0x82BF70A8; progress[5] moves
int32_t LocalAlbum_util_helper(uint32_t task, uint32_t* progress);        // 0x82BF7180; progress[5] moves
bool Class82156DB0_util_helper_82BF6FD8();                                // 0x82BF6FD8
uint32_t Class82156DB0_util_82BF7258();              // 0x82BF7258, a count from the content manager, 0 on failure
int32_t Class82156DB0_util_82BF74D8(uint32_t index); // 0x82BF74D8, the game calls it for each of that count

// The XNA Live content server's client, generated call stubs that sit in the game's own file. Each returns an HRESULT
// and the task that runs the call; the upload ones also the task that transfers the data.
int32_t UsesStr_SubmitRating(uint32_t userIndex, uint32_t entry, int16_t rating, void* buffer,
                             uint32_t* task);                                                  // 0x82BF7838
int32_t UsesStr_FlagForAdminInvestigation(uint32_t userIndex, uint32_t entry, uint32_t* task); // 0x82BF77A0
int32_t Class8212504C_vf4_helper(uint32_t userIndex, uint32_t size, uint32_t unk, uint32_t unk2, uint32_t header,
                                 const char16_t* author, const char16_t* description, void* thumbnail,
                                 uint32_t* transfer, uint32_t* task); // 0x824A9340
int32_t Class82125070_vf4_helper(uint32_t userIndex, uint32_t size, const char16_t* author, const char16_t* name,
                                 uint64_t unk, void* thumbnail, uint32_t* transfer,
                                 uint32_t* task); // 0x824A9630
int32_t Class821250A8_vf4_helper(uint32_t userIndex, uint32_t size, const char16_t* author, const char16_t* name,
                                 uint64_t unk, uint32_t dataSize, void* data, uint32_t* transfer,
                                 uint32_t* task); // 0x824A9B38
int32_t Class82125114_vf4_helper(uint32_t userIndex, uint32_t unk, uint32_t unk2, uint32_t unk3, const char16_t* name,
                                 const XSystemTime* since, float maxRating, float minRating, uint32_t flags,
                                 bool byOwners, uint32_t ownerCount, const uint64_t* owners, uint32_t unk4,
                                 uint32_t unk5, void* total, void* entries, void* count,
                                 uint32_t* task); // 0x824AA2A8
int32_t Class82125088_util(uint32_t userIndex, uint64_t owner, uint32_t unk, uint32_t unk2, uint32_t unk3,
                           const uint64_t* xuid, uint32_t unk4, uint32_t unk5, void* total, void* entries, void* count,
                           uint32_t* task); // 0x824AAA48
int32_t Class82125088_util_824AAF70(uint32_t userIndex, uint64_t owner, uint32_t unk, uint32_t unk2, uint32_t unk3,
                                    const uint64_t* xuid, void* total, void* result, void* count,
                                    uint32_t* task); // 0x824AAF70
int32_t Class821250F4_util(uint32_t userIndex, uint64_t owner, uint32_t unk, uint32_t unk2, uint32_t unk3,
                           const uint64_t* xuid, uint32_t unk4, uint32_t unk5, void* total, void* entries, void* count,
                           uint32_t* task); // 0x824AB500
int32_t Class821250F4_util_824AB880(uint32_t userIndex, uint64_t owner, uint32_t unk, uint32_t unk2, uint32_t unk3,
                                    const uint64_t* xuid, void* total, void* result, void* count,
                                    uint32_t* task); // 0x824AB880
int32_t Unreferenced_helper_824A9980(uint32_t userIndex, uint32_t unk, uint32_t* task); // 0x824A9980
int32_t Unreferenced_helper_824A9E88(uint32_t userIndex, uint32_t unk, uint32_t* task); // 0x824A9E88
