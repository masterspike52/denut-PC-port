#pragma once

#include <atomic>
#include <cstdint>
#include <list>
#include <map>
#include <set>
#include <string>

#include "core/asset_id.h"
#include "game/achievements.h"

struct ProfileVolatileData // what Game_ResetVolatileState clears
{
    uint32_t bitCount; // 0x00, the bit count
    uint32_t size;
    uint8_t* data;
};
ProfileVolatileData* BitArray_Create(uint32_t bits); // 0x822ED480, the bytes follow the header
bool BitArray_IsRangeSet(const ProfileVolatileData* array, uint32_t first, uint32_t end); // 0x822ED4E8

// 36 bytes on the Xbox, passed by value to Profile_CreateLocal and SystemClock::CreateProfile; callers pass zeros.
struct ProfileCreateArg
{
    uint8_t unk00[0x24];
};

struct Profile;
using PlayerSaveCallback = void (*)(uintptr_t context, Profile* profile); // Player_LoadSave's context
using PlayerLoadCallback = void (*)(Profile* profile, uintptr_t context, bool ok);

// A signed-in player's profile, vtable 0x82166E00; offsets in comments are the Xbox's.
// The Xbox's profile is 232 bytes and a Player adds the fields from 0xE8; the port keeps them all here.
struct Profile
{
    Profile(int32_t local, int32_t ai, int32_t pad, uint64_t id, const ProfileCreateArg& arg,
            const std::string& name, int32_t multiplayer, bool guest, int32_t sponsor, int32_t userContent, int32_t profileViewing, bool signedOut,
            bool communicationsBlocked); // 0x826C8F08
    virtual void vf0(); // 0x826C8CD0, drops a reference; Profiles_PollSignIns calls it when the user signs out
    virtual ~Profile(); // 0x826C8C78, slot 1: the deleting destructor (body 0x826C8C08)
    static void operator delete(void* block);

    uint8_t unk04[0x4];
    uint8_t isLocal; // 0x08, Player_AwardAchievement and Player_PollAchievements do nothing while it's clear
    uint8_t unk09[0x3];
    std::string userName; // 0x0C, the user name from the sign-in info
    uint64_t xuid;        // 0x28, the XUID, and the key UserStatusCache_Query looks up
    ProfileCreateArg netAddress; // 0x30
    uint32_t profileKey; // 0x54, Profile_CreateRemote's key in g_allProfiles and g_aiProfiles
    uint8_t isAlive;     // 0x58, cleared once the last reference is dropped
    uint8_t isAI; // 0x59, Session_GetLocalPlayerInSlot skips the player while set
    uint8_t unk5A[0x2];
    std::set<uint64_t> mutedXuids; // 0x5C, XUIDs; Class82152810_util_826C9278 drops one once it's on the mute list
    int32_t multiplayerPrivilege; // 0x7C, from the multiplayer privilege: 2 granted, 1 not, 0 offline
    int32_t padIndex;             // 0x80, the pad index Profile_FindLocal matches
    uint8_t isGuest;              // 0x84, set for a guest
    uint8_t unk85[0x3];
    int32_t sponsorPad;              // 0x88, the guest's sponsor, 4 for none
    int32_t userContentPrivilege;    // 0x8C, from the user-created content privilege: 0 all, 1 friends only, 2 none
    int32_t profileViewingPrivilege; // 0x90, from the profile viewing privilege, coded the same way
    uint8_t lacksCommunications;     // 0x94, set when the communications privilege is missing
    uint8_t remoteHasGamercard;      // 0x95
    uint8_t unk96[0x2];
    int32_t referenceCount;    // 0x98, the reference count
    uint32_t skillGames[5];    // 0x9C
    float skillMu[5];          // 0xB0
    float skillSigma[5];       // 0xC4
    uint8_t hasRequestedSkill; // 0xD8
    uint8_t unkD9[0x3];
    uint32_t skillRequest; // 0xDC
    uint8_t isSignedOut; // 0xE0, AssetBundle_Load skips the profile's storage when set
    uint8_t unkE1[0x7];
    int32_t contentDevice; // 0xE8, what Player_Owner returns
    int32_t isContentDeviceReady; // 0xEC, SaveQueue_util sets it
    uint32_t contentDatabase;     // 0xF0, a database id like dlcDatabase
    uint8_t hasAchievement41; // 0xF4, set once achievement 41 has been awarded
    uint8_t unkF5[0x3];
    int32_t gameEndTime; // 0xF8
    int32_t team;        // 0xFC, objective kind 28 counts a kill within it in a team game as friendly fire
    uint32_t playerColour; // 0x100, a colour from g_playerColours
    uint8_t otherTitleSaves[14]; // 0x104, set one by one by ContentDatabase_vf2_helper from the other titles' saves
    uint8_t isBanned; // 0x112
    uint8_t unk113[0x1];
    ProfileVolatileData* flags;          // 0x114, Player_SetFlag's set 0
    ProfileVolatileData* globalFlags;    // 0x118, Player_SetFlag's set 1, the achievement bits
    ProfileVolatileData* volatileFlags;  // 0x11C
    void* unk120;                        // 0x120, freed with the player
    ProfileVolatileData* collectedNotes; // 0x124
    void* unk128;                        // 0x128, freed with the player
    void* unk12C;                        // 0x12C, freed with the player
    ProfileVolatileData* progressFlags;  // 0x130, cleared when it's made
    int32_t* counters; // 0x134, one value per game state counter
    uint8_t canSave; // 0x138, Player_CheckStorage sets it when the storage has room for a save
    uint8_t unk139[0x3];
    float firstUnsavedTime;     // 0x13C, Player_NoteProgressTime's first time
    float lastProgressTime;     // 0x140, Player_NoteProgressTime's latest time
    uint8_t hasUnsavedProgress; // 0x144, set once firstUnsavedTime is
    uint8_t hasBackupToWrite;   // 0x145, set once backupSave is ready for AudioVolumes_Update to write to save slot 1
    uint8_t unk146[0x2];
    void* backupSave;          // 0x148, a copy of the last save
    int32_t saveDevice;        // 0x14C, SaveQueue_util_822877E8 sets it
    int32_t isSaveDeviceReady; // 0x150, SaveQueue_util_822878B8 sets it; Player_CheckStorage needs it set
    uint32_t saveDatabase; // 0x154, a database id like dlcDatabase
    uint32_t dlcDatabase;  // 0x158, a database id from 0x84 up, or 255; Player_ReleaseStorage removes it
    uint32_t dlcDevice;    // 0x15C
    uint32_t isDlcReady;   // 0x160, what Profile_FindLocal_wrapper_82287C68 returns
    int32_t enumeratedAchievements;    // 0x164, achievements enumerated so far: -1 before the first call, -2 when done
    uint32_t enumerationBufferSize;    // 0x168, the enumeration buffer's size
    void* enumerationBuffer;           // 0x16C, the enumeration buffer
    XOverlapped enumerationOverlapped; // 0x170
    void* enumerator;                  // 0x18C, the enumerator handle
    void* liveListener;            // 0x190, a live notification listener, or -1 before it is made
    uint8_t needsStorageCheck;     // 0x194, Session_Update checks the storage while set; Session_OnSaveLoaded sets it
    uint8_t asksAboutExistingSave; // 0x195, Session_OnSaveLoaded's result was non-zero
    uint8_t isSaveDeviceSettled;   // 0x196, Player_LoadSave clears it when its changesSaveDevice is set
};

// A player, vtable 0x8210EBAC: a profile that also releases its session slot, storage and buffers.
struct Player : Profile
{
    Player(int32_t local, int32_t ai, int32_t pad, uint64_t id, const ProfileCreateArg& arg, const std::string& name,
           int32_t multiplayer, bool guest, int32_t sponsor, int32_t userContent, int32_t profileViewing, bool signedOut, bool communicationsBlocked); // 0x82286FD0
    void vf0() override; // 0x821DD210
    ~Player() override;  // 0x82287258, the deleting destructor
};

constexpr int kLocalProfileCount = 4;

extern std::atomic<int32_t> g_savesInFlight; // saves in flight; Player_SaveGame starts none while above 0
extern uint8_t g_ethernetConnected;      // the Ethernet link is up; MultiplayerPrompts_util refreshes it
extern uint8_t g_haveSignInsBeenPolled;  // set by every Profiles_PollSignIns
extern uint8_t g_isSignOutPending;       // set while a sign-out waits out its grace period
extern uint8_t g_haveVoiceRightsChanged; // set when a profile is made or its privileges change
extern uint32_t g_nextProfileKey;  // Profile_CreateRemote's id is it with 0xCAFE0000
extern void* g_systemListener;      // the system notification listener
extern uint64_t g_signOutStartTime; // when the pending sign-out was first seen, in milliseconds

// Profile maps, 32 bytes each on the Xbox.
extern std::map<uint32_t, Profile*> g_allProfiles;    // Profile_CreateRemote adds to it, keyed by profileKey
extern std::map<uint32_t, Profile*> g_localProfiles;  // Profile_FindLocal searches it
extern std::map<uint32_t, Profile*> g_aiProfiles;     // Profile_CreateRemote adds to it, keyed by profileKey
extern std::map<uint32_t, Profile*> g_remoteProfiles; // Profile::vf0 drops profiles with isLocal clear from it

void Profiles_PollSignIns();                                // 0x821D9068
Profile* Profile_FindLocal(int32_t index);                  // 0x821DD268
bool FnTable8211623C_util_826C9448(); // 0x826C9448, whether a local profile lacks the communications privilege
// 0 when the XUID is on the profile's mute list, else 1 when it's in its mutedXuids and 2 when it isn't.
int32_t Class82152810_util_826C9278(Profile* profile, const uint64_t* xuid); // 0x826C9278
int32_t Class82152810_util_826C9220(int32_t user, const uint64_t* xuid);    // 0x826C9220, 2 without the profile
// Adds the XUID to the profile's mutedXuids or takes it out; whether that changed it. One on the mute list only
// comes out.
bool Class82152810_util_826C9348(Profile* profile, const uint64_t* xuid, bool add); // 0x826C9348
Profile* Profile_CreateRemote(const std::string& name);     // 0x82287320
Profile* Profile_CreateLocal(int32_t index, const std::string& name, uint64_t xuid, ProfileCreateArg address,
                             int32_t multiplayer, bool guest, int32_t sponsor, int32_t userContent,
                             int32_t profileViewing); // 0x826C8DA8
Profile* FnTable821007C8_util_826C9028(const std::string& name, const uint64_t* xuid, int32_t index,
                                       const ProfileCreateArg* arg); // 0x826C9028
uint32_t Profile_FindLocal_wrapper_82287C68(Profile* profile); // 0x82287C68
uint32_t Profile_FindLocal_wrapper_82287AC8(Profile* profile); // 0x82287AC8
int32_t Profile_FindLocal_wrapper(Profile* profile);           // 0x822876B8
uint32_t Profile_FindLocal_wrapper_82287788(Profile* profile); // 0x82287788
uint32_t Profile_FindLocal_wrapper_822879F8(Profile* profile); // 0x822879F8
int32_t Profile_FindLocal_wrapper_82287928(Profile* profile);  // 0x82287928
int32_t Profile_FindLocal_wrapper_82287858(Profile* profile);  // 0x82287858
uint32_t Profile_FindLocal_wrapper_82287B98(Profile* profile); // 0x82287B98
Profile* Class821554F8_util(uint32_t key);                     // 0x822874F8, by profileKey from g_allProfiles
// A local profile's: neither a guest nor AI, nor with isSignedOut set; a remote one's is its remoteHasGamercard.
bool Class821554F8_util_826C8E98(const Profile* profile);      // 0x826C8E98
int32_t Player_Owner(Profile* profile);                        // 0x822875E8
void SaveQueue_util(Profile* profile, int32_t value);          // 0x82287648
void SaveQueue_util_822877E8(Profile* profile, int32_t value); // 0x822877E8
void SaveQueue_util_822878B8(Profile* profile, int32_t value); // 0x822878B8
void Player_util_82287A58(Profile* profile, uint32_t value);   // 0x82287A58
void Player_util_82287B28(Profile* profile, uint32_t value);   // 0x82287B28
void Player_util_82287BF8(Profile* profile, uint32_t value);   // 0x82287BF8
void Player_SetStorageDeviceId(Profile* profile, int32_t value); // 0x82287578
void Player_util_82287718(Profile* profile, uint32_t value);   // 0x82287718
void Player_util_82287988(Profile* profile, uint32_t value);   // 0x82287988

// Profile storage, in game/player_storage.cpp.
extern int32_t g_storageDatabasesInUse[34]; // per database id 0x84 + index, set while it's in use
extern uint8_t g_isDlcBundleLoaded;         // set once Storage_Update has loaded the DLC bundle
extern uint8_t g_isDlcCorrupt;              // Mem_Free_static_82E18238 sets it for a status other than 0 and 2
extern int32_t g_corruptDlcPad;             // the pad index Mem_Free_static_82E18238 saw then; -1 at start
extern int32_t g_storageSceneToClose;       // the last waiting scene the storage prompts gave up; -1 at start
extern uint8_t g_isStoragePromptDone;       // set once a storage prompt has finished

// What Player_LoadSave allocates and the storage prompts pass around, 32 bytes on the Xbox.
struct PlayerSaveRequest
{
    PlayerSaveCallback callback; // 0x00, called with context and profile when the request ends
    uintptr_t context;           // 0x04, the context
    Profile* profile;            // 0x08
    int32_t waitingScene;         // 0x0C, the waiting scene, or -1
    int32_t forceSelector;        // 0x10, Player_LoadSave's
    int32_t changesSaveDevice;    // 0x14, Player_LoadSave's
    int32_t mountsRunning;        // 0x18, the database mounts still running
    int32_t isAfterDeviceRemoval; // 0x1C
};

// What Player_LoadSaveAsync queues for Player_ProcessFinishedSaveLoads, 32 bytes on the Xbox.
struct SaveLoadRequest
{
    int32_t isFinished; // 0x00, set once the load has finished
    Profile* profile;   // 0x04
    void* saveData;     // 0x08, the loaded save, or null
    uint32_t saveSize;  // 0x0C, its size
    int32_t slot;       // 0x10, the save slot
    int32_t loadingBox; // 0x14, the "Loading" box
    PlayerLoadCallback callback; // 0x18
    uintptr_t context;           // 0x1C, the callback's second argument
};
extern std::list<SaveLoadRequest*> g_pendingSaveLoads; // the loads Player_LoadSaveAsync started

struct IoResult;
void Player_ReleaseStorage(Profile* profile);                          // 0x8228DBA0
void Mem_Free_static_82E18238(IoResult* result, void* userData);       // 0x8228DD60
void Player_OnInviteAccepted(Profile* profile);                        // 0x8228E728
bool Live_HasPendingInvite();                                          // 0x8228E318
void* Storage_LoadAssetSync(const AssetId* id, Profile* profile, int32_t fromSaveDatabase, int32_t fromDlcDatabase,
                            int32_t reload); // 0x8228EEB8
void Player_CheckStorage(Profile* profile);                            // 0x82288558
void Player_CheckStorage_callback(Profile* profile, uintptr_t unk, bool ok); // 0x82288768
bool Player_callback(void* unk, Profile* profile);                     // 0x82288840
bool Group82288940(void* unk, Profile* profile);                       // 0x82288940
bool Group82288970(void* unk, Profile* profile);                       // 0x82288970
void Storage_OnDevicesChanged(const uint32_t* param);                  // 0x8228D578
void UsesStr_continuewithoutsave(const uint32_t* param);               // 0x8228D580
void Player_LoadSave(Profile* profile, int32_t forceSelector, PlayerSaveCallback callback, uintptr_t context,
                     int32_t changesSaveDevice);                             // 0x8228D880
void Player_DetachFromSession(Profile* profile, int32_t detachesSaveDevice); // 0x8228DC50
void UsesStr_storage_cancelsavedevice(void* request, Profile* profile); // 0x8228DD98
bool Storage_callback(void* request, Profile* owner);                  // 0x8228E368
bool StorageInserted_OnContinueWithoutSave(void* request, Profile* owner); // 0x8228E3E8
bool StorageInserted_OnContinue(void* data, Profile* owner);           // 0x8228E4A8
void UsesStr_storage_cancelsavedevice_callback(IoResult* result, void* userData); // 0x8228E500
bool Player_LoadSave_callback(void* request, Profile* owner);          // 0x8228E5F8
bool DlcCorrupt_OnYes(void* data, Profile* owner);                     // 0x8228E688
bool DlcCorrupt_OnNo(void* data, Profile* owner);                      // 0x8228E710
struct AssetIdList;
// Adds the type's assets from the profile's storage database, or from every database without a profile.
bool SharedVf6_util_8228B2E0(AssetIdList* list, uint32_t type, Profile* profile); // 0x8228B2E0
void Storage_Update();                                                 // 0x8228D208, the main loop's
bool Player_HasSaveOnStorage(Profile* profile);                        // 0x824E89A8
// Loads save slot 0, else slot 1, there and then; always true for demo builds.
bool Player_LoadSaveSync(Profile* profile);                            // 0x824E8A48
bool Player_LoadSaveSlotSync(Profile* profile, int32_t slot);          // 0x824E9990
// A new game: clears the player's progress but keeps 25 counters and carries some flags over.
void Class8214D970_util_824E8B88(Profile* profile);                     // 0x824E8B88
uint32_t Player_GetSaveDataSize();                                     // 0x824E8F30
bool Player_GetSaveSlotAssetId(int32_t slot, AssetId* id);             // 0x824E8FE8
bool Player_LoadSaveAsync(Profile* profile, int32_t slot, PlayerLoadCallback callback, uintptr_t context); // 0x824E9A28
void Player_OnSaveLoadComplete(IoResult* result, void* userData);      // 0x824E9B18
void Player_AddPendingSaveLoad(SaveLoadRequest** request);             // 0x824E9B50
bool Storage_HasFreeSpace(Profile* profile, uint32_t size, int32_t onSaveDevice); // 0x8228FA80
void Player_ApplyProfileSettingFlags(Profile* profile);                // 0x82286D58
bool XUserProfileSetting_IsPositive(const void* results, uint32_t index); // 0x82288488
bool Storage_ContainsAsset(const AssetId* id, Profile* profile, bool saveDatabase, bool inDlcDatabase); // 0x8228F1D0
// Posts Group8228F978_826CCA60's request for the asset to the profile's content database and waits for it.
void Group8228F978(const AssetId* id, Profile* profile); // 0x8228F978
bool Storage_LoadAssetAsync(const AssetId* id, void** out, void (*callback)(IoResult*, void*), void* userData,
                            Profile* profile, bool saveDatabase); // 0x8228ED60
bool Storage_SaveAssetAsync(const AssetId* id, const char16_t* tag, uintptr_t fetchArg,
                            bool (*fetch)(uintptr_t unk, void** data, uint32_t* size),
                            void (*callback)(IoResult*, void*), void* userData, Profile* profile,
                            bool saveDatabase); // 0x8228F5C8
void Common_util_callback(IoResult* result, void* userData); // 0x8228F550
void Storage_OnSaveWritten(IoResult* result, void* userData); // 0x8228F288
bool Storage_SaveAssetSync(const AssetId* id, const char16_t* tag, uintptr_t fetchArg,
                           bool (*fetch)(uintptr_t unk, void** data, uint32_t* size),
                           Profile* profile); // 0x8228F2C0
bool Group8221A350(const AssetId* id, uintptr_t fetchArg,
                   bool (*fetch)(uintptr_t unk, void** data, uint32_t* size)); // 0x8228F4A8

// What Player_SaveGame hands Mem_Free_wrapper_824E9330: the profile and a copy of the save it wrote.
struct SaveBackup
{
    Profile* profile; // 0x00
    void* saveCopy;   // 0x04
};

extern char16_t g_saveDisplayName[128];    // "savegamename", the saves' display name; Game_InitState reads it
extern char16_t g_saveLoadFailedText[128]; // "savegameloadfail", likewise; MainMenu_OnPress shows it
bool Player_SaveGame(Profile* player);                                       // 0x824E8838
void Player_ProcessFinishedSaveLoads();                                      // 0x824E8570
uint32_t Player_WriteSaveFlagBits(Profile* profile, int32_t set, uint8_t* out); // 0x824E9070
bool Player_WriteSaveData(Profile* profile, uint8_t* out);                   // 0x824E9148
bool Player_ReadSaveFlagBits(Profile* profile, int32_t set, const uint8_t* data, uint32_t bytes); // 0x824E9380
bool Player_ApplySaveData(Profile* profile, const void* data, uint32_t size); // 0x824E9410
bool AudioVolumes_callback(uintptr_t saveData, void** data, uint32_t* size); // 0x824E92F8
void Mem_Free_wrapper_824E9330(IoResult* result, void* userData);            // 0x824E9330
void AudioVolumes_Update();                                                  // 0x822649E8
void Settings_ApplyBrightnessAndVolumes(Profile* profile);                   // 0x82286E48
