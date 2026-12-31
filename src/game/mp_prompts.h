#pragma once

#include <array>
#include <cstdint>
#include <list>
#include <memory>
#include <set>
#include <string>
#include <vector>

class MatchSearch; // 0x821508E8
class FoundMatch;  // 0x821657EC
class MultiPlayerMenu_MainMenu_c;
struct MatchSearchRef;
class NetField;
struct Profile;
struct UIManager;
struct FriendSession;
struct MatchmakingState;

// The UI manager's online step: leaves when the menu asks to, runs the prompts and matchmaking, works out what keeps
// the game from starting, and hands the menu focus back and forth.
void UIManager_Update(UIManager* manager); // 0x824C5678
// Spreads the flag over g_mainMenuItemsEnabled, with byte 2 also needing the party's local machine to host.
void MultiPlayerMenu_MainMenu_c_EnableItems(MultiPlayerMenu_MainMenu_c* menu, bool enabled); // 0x82575BA0
// The "Party" party's local machine's 0x168 byte is 1 or 2.
bool MultiplayerPrompts_IsMatchmaking(const MatchmakingState* ui); // 0x824D1D18
// The "Party" party's 4-bit match state; 0 while it isn't connected.
uint32_t MultiplayerPrompts_GetMMState(const MatchmakingState* ui); // 0x824D1C08
bool MultiplayerPrompts_IsHostingMM(const MatchmakingState* ui);     // 0x824D1CA8, hosting with a match state
// A team game with the party's match type at 2 (private match), or at 3 (private series) before the series runs or
// in its first round.
bool NeedsToPickTeams(const MatchmakingState* ui); // 0x824D29E0
// Connected, needing to pick teams, with the match state at 11.
bool MultiplayerPrompts_IsPickingTeams(MatchmakingState* ui); // 0x824D2AC0
// Picking teams, as the host, for 5 seconds at least.
bool MultiplayerPrompts_CanEndTeamPicking(MatchmakingState* ui); // 0x824D2940
// The host's A in the lobby ends team picking with match state 12, once it may; otherwise the fail cue plays.
void MultiplayerPrompts_EndTeamPicking(MatchmakingState* ui); // 0x824D2868
uint8_t MultiplayerPrompts_GetHostMachineMMState(const MatchmakingState* ui); // 0x824D1E18
bool MultiplayerPrompts_IsTopMenuHidden();                           // 0x824D0BC0
void MultiplayerPrompts_FailMM(MatchmakingState* ui, int32_t message); // 0x824D2C80
// Leaves when hosting a match state without both parties on the same kind of session, then steps matchmaking and
// the client's state byte.
void MultiplayerPrompts_UpdateMMAndMachineState(MatchmakingState* ui); // 0x824D1820
void MultiplayerPrompts_UpdateClientMMState(MatchmakingState* ui); // 0x824D1FF8
// The host's match state, written to the "Party" party's 0x3BC field with the time it changed.
void MultiplayerPrompts_SetMMState(MatchmakingState* ui, uint32_t state); // 0x824D1A78
// Steps the host's match state; a client's state byte goes back to 0 without one.
void MultiplayerPrompts_UpdateMatchmaking(MatchmakingState* ui); // 0x824D3518
void MultiplayerPrompts_MMBeginSearch(MatchmakingState* ui);     // 0x824D3728
// Private, system link, co-op, or the menu's matchTypeMenu's matchType at 2 or 3: no search phase.
bool MultiplayerPrompts_HasNoSearchPhase(const MatchmakingState* ui); // 0x824D1D80
// Drops the "Slave" party's sessions and the search, leaving that party first when asked to.
void MultiplayerPrompts_ResetMM(MatchmakingState* ui, bool leave); // 0x824D1940
// With the "Party" party full, starts the search; a guest in the party stops a ranked one with message 31.
bool MultiplayerPrompts_StartMM(MatchmakingState* ui, Profile* player); // 0x824D1EB8
// Match state 10: the host waits for the "Slave" party to fill, taking fewer players once the wait runs out, and gives
// up 15 seconds later; the others report their searches.
void MultiplayerPrompts_MMUpdateWaitingForOthers(MatchmakingState* ui); // 0x824D4DF8
// The most searches made, here or by any of the "Slave" party's machines; 0 unless that party is hosted here.
uint32_t MultiplayerPrompts_GetMostSearchesMade(const MatchmakingState* ui); // 0x824D3348
// The "Slave" party's search field as state 1, state 2 with players, or state 3 with seconds left.
void MultiplayerPrompts_PublishFinalising(MatchmakingState* ui); // 0x824D3130
void MultiplayerPrompts_PublishPlayersWanted(MatchmakingState* ui, uint32_t players); // 0x824D31D8
void MultiplayerPrompts_PublishCountdown(MatchmakingState* ui, uint32_t seconds); // 0x824D3290
void NetField2_WriteField(NetField* field, uint32_t value, uint32_t index); // 0x824D3468, 2 and 8 bits
// Match states 2 and 6, with first set for 2.
void MultiplayerPrompts_MMUpdateSearch(MatchmakingState* ui, bool first); // 0x824D38D0
// Match states 3 and 7, with first set for 3.
void MultiplayerPrompts_MMUpdateQos(MatchmakingState* ui, bool first); // 0x824D4060
void MatchSearch_ResetScoreTerm(MatchSearchRef* ref); // 0x824D2BC0
void MatchSearch_DropBadQosMatches(MatchSearch* session); // 0x826A8660
void MatchSearch_AppendMatches(MatchSearch* into,
                                                                     MatchSearch* from); // 0x826A84F0
void MatchSearch_DropDuplicateMatches(MatchSearch* session); // 0x826A87D8
void MatchSearchRefs_Add(std::vector<MatchSearchRef>* refs, const MatchSearchRef* ref); // 0x824D5700, push_back
void MatchSearchRefs_Free(std::vector<MatchSearchRef>* refs);                               // 0x824D5688, the destructor
void MultiplayerPrompts_MMUpdateJoinMatches(MatchmakingState* ui);            // 0x824D4448, match state 4
void MultiplayerPrompts_MMUpdateCreateMatch(MatchmakingState* ui);   // 0x824D4768, match state 5
void MultiplayerPrompts_MMDropUnusableMatches(MatchmakingState* ui);   // 0x824D4990, match state 8
void MultiplayerPrompts_MMUpdateCreatedButJoining(MatchmakingState* ui);  // 0x824D4B50, match state 9
bool MultiplayerPrompts_HasOutsidersInMatch(const MatchmakingState* ui); // 0x824D2FA0
void MultiplayerPrompts_MMUpdatePickingTeams(MatchmakingState* ui);          // 0x824D5380, match state 11
void MultiplayerPrompts_MMUpdateReadyToStart(MatchmakingState* ui);          // 0x824D5448, match state 12
void MultiplayerPrompts_MMUpdateInGame(MatchmakingState* ui); // 0x824D5590, match state 13
// Any of the "Party" party's class 1 objects has its 0x23C byte set.
bool UIManager_HasGuestInParty(const UIManager* manager); // 0x824CBC80
// Shares the "Party" party's seed through the local machines' fields, and the host flag to the "Slave" party.
void UIManager_SharePartyInfo(UIManager* manager); // 0x824CB730
void FriendSessions_Clear(std::list<FriendSession>* list); // 0x824CD140, empties it

// Packed values in net fields' bytes, by index.
uint32_t NetField2_ReadField(NetField* field, uint32_t index); // 0x824CCAC0, 2 and 8 bits
uint32_t SmallPartyInfo_ReadField(NetField* field, uint32_t index); // 0x824CCCF0, 1 and 16 bits
void SmallPartyInfo_WriteField(NetField* field, uint32_t value, uint32_t index); // 0x824CCDB8
uint32_t PartyInfo_ReadField(NetField* field, uint32_t index); // 0x823550B0, 1, 1, 1 and 16 bits
void PartyInfo_WriteField(NetField* field, uint32_t value, uint32_t index); // 0x824CCE68
// A class 1 object's skill field: 1, 6, 16 and 16 bits, with mu and sigma in ten-thousandths.
void TrueSkillField_Read(NetField* field, bool* has, uint32_t* games, float* mu, float* sigma); // 0x82357BF0
// Queues a skill read for each local player without one, dropping the old skill 10 seconds after a game.
void UIManager_RequestPlayerSkills(UIManager* manager); // 0x824CA598
// Shows the first queued message allowed now as a dialog; those never allowed here are dropped.
void UIManager_ShowQueuedMessage(UIManager* manager); // 0x824C9F08
// The welcome dialog's: once it ends, marks the welcome seen in the first player's flags.
void MultiplayerPrompts_OnWelcomeDialogDone(void* dialog); // 0x824CA508
// Asks a client whether to go along with the host starting the match.
void MultiplayerPrompts_ShowHostStartingMatchDialog(MatchmakingState* ui); // 0x824D2300
bool MultiplayerPrompts_OnHostStartingMatchConfirm(void* unk, Profile* owner); // 0x824D22A0
bool MultiplayerPrompts_OnHostStartingMatchReject(void* unk, Profile* owner);  // 0x824D22D0
// While the dialog is up, sends the answer as the state byte: 2 to go, 3 not; a host or a lost party gets message
// 18 for a yes instead.
void MultiplayerPrompts_AnswerHostStartingMatch(MatchmakingState* ui, bool confirm); // 0x824D2768
// Asks to join the "Party" party's own Live session again, even if it kicked us.
void UIManager_RejoinParty(UIManager* manager); // 0x824C9C70
struct XSessionInfo;
class MatchSlots;
struct SessionJoin;
// Notes a Live session to join; one that kicked us gets message 20 unless forced.
void SessionJoin_Request(SessionJoin* join, bool live, const XSessionInfo* info, int32_t heldSlotId,
                                 const MatchSlots* slots, uint8_t constantFlags, bool force); // 0x824CAED8

// The matchmaking search's criteria, 48 bytes on the Xbox.
struct MatchmakingCriteria // 0x824CA6A0
{
    uint8_t isRanked = 0;       // 0x00, set when the party's 0x130 source is 0
    int32_t procedure = 0;      // 0x04, always 10
    int32_t rangeLow = 0;       // 0x08, the low end of the range around the party's 0x254 source
    int32_t rangeHigh = 0;      // 0x0C, its high end
    uint8_t hasSkill = 0;       // 0x10, set once a class 1 object had a skill to aggregate
    uint8_t isRangeWidened = 0; // 0x11, set when the range was widened
    double skillMu = 0.0;       // 0x18, the aggregate mu: the mean
    double skillSigma = 0.0;    // 0x20, the aggregate sigma: the root mean square
    int32_t userCount = 0;      // 0x28, MultiplayerSession_CountRemainingPlayers
};
// Aggregates the class 1 objects' skills, widening the range by spread when the 0x254 source names a value.
void MatchmakingCriteria_Fill(MatchmakingCriteria* out, UIManager* manager, Profile* player, int32_t spread); // 0x824CA6A0
// Starts a Live query for the "Slave" party; false outside Live. widened says whether the range was widened.
bool MultiplayerPrompts_CreateMMSearch(MatchmakingState* ui, Profile* player, uint8_t* widened); // 0x824D2D10
struct PartyNotice;
// After 4 seconds, folds up to 4 like joined or left players into one notice, then drops the notices done.
void UIManager_QueuePartyNotices(UIManager* manager); // 0x824CBFD8
// Whether the notice is to go unshown: a local player, the party down, or a game notice the game can't show now.
bool UIManager_CanDropPartyNotice(const UIManager* manager, const PartyNotice* notice); // 0x824CC498
// The name in a font tag of the colour, 0xRRGGBBAA; 255 is grey.
std::u16string UIString_WrapFontColor(const std::u16string& name, uint32_t colour); // 0x824CC550
// The host of an up party joins the "Slave" party to the match found, with the first player's "Game Mode".
void UIManager_JoinFoundMatch(UIManager* manager, std::shared_ptr<FoundMatch> match); // 0x824C5430
// The host of an up party sets the match's challenge, ranking and options, then has the "Slave" party host it.
void UIManager_CreateMatch(UIManager* manager); // 0x824C4A60
// Bit 1 for the connected party's 0x384 source, bit 2 for Session_HasContentRestrictedPlayer.
uint8_t UIManager_GetSessionVariableFlags(const UIManager* manager); // 0x824C66A8
// Takes the first two local players' pad entities out of the world, then its local entities.
void Carpark_RemovePlayersAndVehicles(); // 0x824D0AC8
// 3 until the player's flags 1610 to 1612 are all set, then 7, or 8 when g_loadedDlcCount is positive.
int32_t Player_GetHighestMatchBucket(const Profile* player); // 0x824AE998

// A machine's 62-byte match field (NetMachineFields::sessionField): has, id, key, host address and the public and
// private slots, at the bits of dword_82144708 and widths of dword_821446CC.
uint32_t MatchField_ReadValue(NetField* field, uint32_t index); // 0x824CCB88, 0 past the end
void MatchField_ReadBytes(NetField* field, uint32_t index, void* out, int32_t count); // 0x824CCC50
void MatchField_WriteValue(NetField* field, uint32_t value, uint32_t index);                 // 0x824D0F58
void MatchField_WriteBytes(NetField* field, uint32_t index, const void* data, int32_t count); // 0x824D1008
// Reads the match into info and slots, zeroing both when it has none; whether it has one.
bool MatchField_ReadSession(NetField* field, XSessionInfo* info, MatchSlots* slots); // 0x824C43E8
class NetMachine;                                                                     // 0x82163F38
// The machine and, while its 0x168 flag 2 is set, the "Slave" party's machines with that flag and the same field 3.
std::set<NetMachine*> UIManager_FindSamePartyMachines(const UIManager* manager, NetMachine* machine); // 0x824CC6D8
// Whether one of UIManager_FindSamePartyMachines's machines sent its party's session for the others to join.
bool UIManager_HasPartyAskedToPartyUp(const UIManager* manager, NetMachine* machine); // 0x824CC8A8
// Writes the match; without has, the slots go as 0.
void MatchField_WriteSession(NetField* field, const XSessionInfo* info, const MatchSlots* slots,
                                      bool has); // 0x824CFB18
class NetMachine;
// Follows the links over machines of the same "Slave" party; one of another gives its 0x1D8 flag. True when the
// "Party" party isn't connected or a link is lost; at the local machine, g_isOnline and the manager's isInLobby.
bool UIManager_IsMachineInCarpark(UIManager* manager, NetMachine* link); // 0x824CB970
struct Vec4;
// The positions of the first world's type 4 level elements.
void Carpark_GetSpawnPoints(std::vector<Vec4>* out); // 0x824CFBC8
// Finds a match a "Party" machine is in to join or else hosts one, publishes the "Slave" match this machine is in,
// and spawns or removes the pads' avatars to follow the party's player objects.
void UIManager_UpdateCarpark(UIManager* manager); // 0x824CFF48

struct XnAddr;
struct XnKid;
struct XnKey;
struct PartyMove;
// The "Party" party's 64-byte move field (0xF8): host, id, key, pending, live, packed slots, constantFlags and force.
uint32_t PartyMoveField_ReadValue(NetField* field, uint32_t index);                              // 0x824CF860
void PartyMoveField_WriteValue(NetField* field, uint32_t value, uint32_t index);                 // 0x824CF638
void PartyMoveField_WriteBytes(NetField* field, uint32_t index, const void* data, int32_t count); // 0x824CF238
void PartyMoveField_WriteMove(NetField* field, const XnAddr* host, const XnKid* id, const XnKey* key, uint32_t heldSlotId,
                             bool live, const MatchSlots* slots, uint8_t constantFlags, bool force, uint32_t gameMode,
                             bool rankedMatch, bool socialMatch); // 0x824CF6E8
void PartyMoveField_ReadBytes(NetField* field, uint32_t index, void* data, int32_t count); // 0x824CEEF8
void PartyMoveField_Clear(NetField* field);                                            // 0x824CED30
void PartyMoveField_ReadMove(NetField* field, XnAddr* host, XnKid* id, XnKey* key, uint32_t* heldSlotId, bool* live,
                             MatchSlots* slots, uint8_t* constantFlags, bool* force, uint32_t* gameMode, bool* rankedMatch,
                             bool* socialMatch); // 0x824CEF98
// Whether the party's players fit the match's free slots, taking the whole party or just the local players.
void UIManager_CheckPartyFitsMatch(UIManager* manager, int32_t take, const MatchSlots* slots, bool* fits,
                            uint32_t* free, uint32_t* localPlayers, uint32_t* players); // 0x824CB660
// Checks the match and joins it, asking the host of a multi-machine party first whether to take the party along.
void UIManager_JoinMatch(UIManager* manager, const XnKid* id, const XnAddr* host,
                                                const XnKey* key, const MatchSlots* slots, bool live,
                                                uint8_t constantFlags, uint8_t bits, uint16_t version, bool force,
                                                int32_t kind, int32_t take, const std::string& name); // 0x824C70B8
// The answer to the "take your party" question: joins the stored match unless cancelled.
void UIManager_AnswerTakePartyBox(UIManager* manager, bool cancelled, bool take); // 0x824CBA68
bool MultiplayerPrompts_OnTakePartyConfirm(void* manager, Profile* owner);          // 0x824CBB30
bool MultiplayerPrompts_OnTakePartyReject(void* manager, Profile* owner); // 0x824CBC50
bool MultiplayerPrompts_OnTakePartyCancel(void* manager, Profile* owner); // 0x824CBC20

// The multiplayer frontend's per-frame checks: true once the session lost its first player, false otherwise.
bool UIManager_UpdateFrontend(UIManager* manager); // 0x824C60D0
// Player two's leave box: its yes, and its no.
bool MultiplayerPrompts_OnPlayerTwoLeaveConfirm(void* manager, Profile* owner);      // 0x824CBB60
bool MultiplayerPrompts_OnPlayerTwoLeaveReject(void* manager, Profile* owner); // 0x824CBBC8
bool UIManager_CheckPlayersMayPlay(UIManager* manager); // 0x824C8B10
bool UIManager_IsInCarparkMenus(const UIManager* manager); // 0x824CBD70
void UIManager_RefreshVoicesWhenAway(UIManager* manager); // 0x824CB370
void UIManager_StartJoinedLiveSession(UIManager* manager); // 0x824CC9B0
void UIManager_StopStepWhenLobbyResets(UIManager* manager);          // 0x824C6738
void UIManager_LeaveMismatchedSessions(UIManager* manager); // 0x824C8958
void UIManager_SyncMenusToJoin(UIManager* manager);                           // 0x824C7508
void UIManager_UpdateJoinRequests(UIManager* manager); // 0x824C67E0
void UIManager_UpdateFriendSessions(UIManager* manager); // 0x824C8D38
struct MultiPlayerMenu_c;
void MultiPlayerMenu_c_OnPlayersChanged(MultiPlayerMenu_c* menu); // 0x8256E1B0
// Makes the match the join or the menus ask for while the "Party" party is idle, and keeps the lists fresh.
void UIManager_UpdatePartySession(UIManager* manager);                       // 0x824C7860
void UIManager_DropStaleSearches(UIManager* manager);                // 0x824C7618, drops stale Live sessions
void UIManager_RouteLocalVoices(UIManager* manager);       // 0x824C7758, routes local voice
void UIManager_RefreshFriends(UIManager* manager);       // 0x824C8BA8, the friends list
// A host publishes the menus' match settings; the others take them.
void UIManager_SyncMatchSettings(UIManager* manager); // 0x824C8030
// Whether the "Slave" party's machines agree on one match to move the party to.
bool PartyMove_Start(PartyMove* ui); // 0x824D8FA0
void PartyMove_Update(PartyMove* ui); // 0x824D8DD8

class FriendList;        // 0x821447F8
class FriendSessionList; // 0x821654EC
struct FriendsListRow;
// The friends to list: online, of this title, no friend requests, in a session not ours and not the party's players,
// grouped by session. others gets the rest online who aren't in those sessions.
void UIManager_CollectFriendSessions(UIManager* manager, FriendSessionList* sessions,
                                        FriendList* others); // 0x824D5E50
// The friends list's rows: on Live the friends by session, then the rest; otherwise the matches found.
std::vector<FriendsListRow> UIManager_BuildFriendsListRows(UIManager* manager); // 0x824D6658
bool FriendsListRow_IsSame(const FriendsListRow& a, const FriendsListRow& b); // 0x824D6E88
std::string FriendsListRow_JoinNames(const FriendsListRow* row); // 0x824D7058, the names joined by ", "
// A match's row.
FriendsListRow FriendsListRow_FromMatch(uint32_t id,
                                                       const std::array<uint8_t, 8>* session); // 0x824D7150
void FriendsListRow_PickIcon(FriendsListRow* row); // 0x824D7210, picks its status icon
// Sends the first player's invite to the XUID and shows message 64.
void UIManager_SendInvite(UIManager* manager, const uint64_t* xuid); // 0x824C65F8
void UIManager_JoinSyslinkMatch(UIManager* manager, uint32_t id);  // 0x824C4958, joins a system link match's row
// The host asks the pad's player whether to boot the party's remote player with the XUID.
void UIManager_AskToBootPlayer(UIManager* manager, int32_t user, const uint64_t* xuid); // 0x824CAD58
bool MultiplayerPrompts_OnBootPlayerConfirm(void* key, Profile* owner);                   // 0x824CAC50
void UIManager_TogglePartyLock(UIManager* manager); // 0x824CAFC8, the host locks or unlocks the party
