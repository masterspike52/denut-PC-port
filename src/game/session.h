#pragma once

#include <cstdint>
#include <map>
#include <string>

struct Profile;

constexpr int kSessionPlayerCount = 8;
constexpr int kSessionFocusSlots = 4;

// 0x82E1B240. The players of the current session and the UI state that follows them.
struct Session
{
    std::map<Profile*, uint32_t> playerIndices;        // 0x00, 32 bytes on the Xbox
    std::map<Profile*, uint32_t> retiredPlayerIndices; // 0x20, where Session_RetirePlayers moves the entries
    Profile* players[kSessionPlayerCount];             // 0x40; with index 0xFF, [0] stands in for a local profile
    uint8_t wasSignedOut[kSessionPlayerCount];         // 0x60, its isSignedOut when added; then its save is loaded
    Profile* releasedPlayers[kSessionPlayerCount]; // 0x68, where Session_Reset moves each released player
    int32_t playerCount;      // 0x88, the players in use: the slots Game_ResetVolatileState walks
    int32_t humanPlayerCount; // 0x8C, raised with playerCount when a player is added
    int32_t leavingPad;       // 0x90, a pad index Session_UpdatePlayers checks once, then sets to -1
    Profile* remoteProfiles[kSessionPlayerCount]; // 0x94, all named "BanjoHolder"
    uint8_t remoteProfilesCreated;               // 0xB4
    uint8_t playersChanged; // 0xB5, Session_AddPlayerToSlot sets it
    uint8_t hasFirstPlayer; // 0xB6, set once Session_SetFirstPlayer has made the first player
    int32_t signInPad;       // 0xB8, the pad index Session_UpdatePlayers showed the sign-in UI for, or -1
    void* listener;          // 0xBC, system notifications
    uint8_t systemUIVisible; // 0xC0, from XN_SYS_UI; Session_UpdatePlayers sets it when it shows the sign-in UI
    uint8_t joinBoxOpen;         // 0xC1, set while Session_AddPlayer's join message box is up
    int32_t joinBoxPad;          // 0xC4, the pad index that message box was shown for
    int32_t joinBoxScene;        // 0xC8, a scene id; Session_Reset closes it
    int32_t confirmedSlotPad;    // 0xCC, a pad index the join box confirmed, for Session_AddPlayerToSlot, or -1
    int32_t confirmedKazooiePad; // 0xD0, a pad index the join box confirmed, for Session_AddKazooieToSlot, or -1
    uint8_t joinConfirmed;       // 0xD4, set by the join box's confirm callbacks
    uint8_t onlineSignInShown;   // 0xD5
    uint8_t lostLocalProfile;    // 0xD6, set when a session player is no longer the local profile at its pad
    Profile* promptedPlayers[4]; // 0xD8, per pad: the session player there when the online prompt last ran
    Profile* banjoProfile;   // 0xE8, the "Banjo" profile Session_AddPlayer makes
    Profile* kazooieProfile; // 0xEC, the "Kazooie" profile Session_AddKazooieToSlot makes
    int32_t focusScenes[kSessionFocusSlots]; // 0xF0, scene ids, -1 for none
    uint8_t notificationsMoved;              // 0x100, set while notifications sit at position 5
};

extern Session g_session; // 0x82E1B240
extern int32_t g_sponsorStorageBoxIds[4]; // scene ids Session_Reset closes when g_storageBoxesReady is set
extern int32_t g_storageBoxesReady;
extern int32_t g_firstPlayerPad;
extern int32_t g_startMatchMessageBoxId; // -1 at start; Session_CanJoin needs it at -1

bool Session_CanJoin();                                  // 0x82285898
void Session_OnSaveLoaded(uintptr_t result, Profile* profile); // 0x82288540
void Session_Reset();                      // 0x8224B660
void Session_Update();                     // 0x821DBC18
void Session_RetirePlayers(Profile* key);  // 0x82286078
void Session_InsertPlayer(Profile* player, uint32_t value); // 0x822859F0
Profile* Session_FindPlayerByValue(int32_t value); // 0x82285F20
uint32_t Session_LookupPlayerValue(Profile* player); // 0x82285DC8
bool Session_AddPlayer(uint32_t index, Profile* profile, bool requested); // 0x82286758
void Session_ReleaseHolders(bool retire);                                // 0x82286CB0
void Session_OnHostLeft();                                               // 0x8228E248
void Session_AddPlayerToSlot(Profile* profile, uint32_t slot);           // 0x82288308
void Session_AddKazooieToSlot(uint32_t index, uint32_t slot);                     // 0x822883C8
void Session_SetFirstPlayer(Profile* profile);                                     // 0x82285AD8
bool Session_SetFirstPlayerFromPad(int32_t pad);                                  // 0x82286B88
Profile* Profile_CreateNamedLocal(const std::string& name, uint32_t index); // 0x82287408
bool Session_OnJoinConfirmed(void* unk, Profile* owner);              // 0x82288288
bool Session_OnKazooieJoinConfirmed(void* unk, Profile* owner);     // 0x822882B8
bool Session_OnJoinCancelled(void* unk, Profile* owner);     // 0x822882E8
void Session_UpdatePlayers();              // 0x82286150
void Session_UpdatePresence();             // 0x82287EE0
Profile* Session_GetLocalPlayerInSlot(uint32_t slot, bool skipReleased); // 0x82212D18
void Session_RecordPromptedPlayers();                        // 0x82285D20
