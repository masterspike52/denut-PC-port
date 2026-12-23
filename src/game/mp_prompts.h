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
struct UIManager_18;
struct UIManager_168;

// The UI manager's online step: leaves when the menu asks to, runs the prompts and matchmaking, works out what keeps
// the game from starting, and hands the menu focus back and forth.
void MultiplayerPrompts_Update_helper_824C5678(UIManager* manager); // 0x824C5678
// Spreads the flag over g_mainMenuItemsEnabled, with byte 2 also needing the party's local machine to host.
void MultiplayerPrompts_Update_helper_82575BA0(MultiPlayerMenu_MainMenu_c* menu, bool enabled); // 0x82575BA0
// The "Party" party's local machine's 0x168 byte is 1 or 2.
bool MultiplayerPrompts_util_824D1D18(const UIManager_168* ui); // 0x824D1D18
// The "Party" party's 4-bit match state; 0 while it isn't connected.
uint32_t MultiplayerPrompts_util_824D1C08(const UIManager_168* ui); // 0x824D1C08
bool MultiplayerPrompts_util_824D1CA8(const UIManager_168* ui);     // 0x824D1CA8, hosting with a match state
// Ranked, with the party's 0x130 byte at 2, or at 3 outside matchmaking or in its first round.
bool NeedsToPickTeams(const UIManager_168* ui); // 0x824D29E0
// Connected, needing to pick teams, with the match state at 11.
bool Class82153AD0_util_824D2AC0(UIManager_168* ui); // 0x824D2AC0
// Picking teams, as the host, for 5 seconds at least.
bool Class82153AD0_util(UIManager_168* ui); // 0x824D2940
// The host's A in the lobby ends team picking with match state 12, once it may; otherwise the fail cue plays.
void UsesStr_Party_owner_pressed_A_on_lobby_screen_so(UIManager_168* ui); // 0x824D2868
uint8_t Common_util_824D1E18(const UIManager_168* ui); // 0x824D1E18
bool Common_util_824D0BC0();                           // 0x824D0BC0
void MultiplayerPrompts_util_824D2C80(UIManager_168* ui, int32_t message); // 0x824D2C80
// Leaves when hosting a match state without both parties on the same kind of session, then steps matchmaking and
// the client's state byte.
void MultiplayerPrompts_Update_helper_824D1820(UIManager_168* ui); // 0x824D1820
void MultiplayerPrompts_Update_helper_824D1FF8(UIManager_168* ui); // 0x824D1FF8
// The host's match state, written to the "Party" party's 0x3BC field with the time it changed.
void MultiplayerPrompts_util_824D1A78(UIManager_168* ui, uint32_t state); // 0x824D1A78
// Steps the host's match state; a client's state byte goes back to 0 without one.
void MultiplayerPrompts_UpdateMatchmaking(UIManager_168* ui); // 0x824D3518
void MultiplayerPrompts_MMBeginSearch(UIManager_168* ui);     // 0x824D3728
// Private, system link, co-op, or the menu's matchTypeMenu's matchType at 2 or 3: no search phase.
bool Group824D1D80(const UIManager_168* ui); // 0x824D1D80
// Drops the "Slave" party's sessions and the search, leaving that party first when asked to.
void Group824D1940(UIManager_168* ui, bool leave); // 0x824D1940
// With the "Party" party full, starts the search unless a class 1 object is ready in a ranked search.
bool UsesStr_MM_STARTING(UIManager_168* ui, Profile* player); // 0x824D1EB8
// Match state 10: the host waits for the "Slave" party to fill, taking fewer players once the wait runs out, and gives
// up 15 seconds later; the others report their searches.
void MultiplayerPrompts_MMUpdateWaitingForOthers(UIManager_168* ui); // 0x824D4DF8
// The most searches made, here or by any of the "Slave" party's machines; 0 unless that party is hosted here.
uint32_t UsesStr_We_re_in_no_state_whilst_waiting_for_oth_helper_824D3348(const UIManager_168* ui); // 0x824D3348
// The "Slave" party's search field as state 1, state 2 with players, or state 3 with seconds left.
void UsesStr_We_re_in_no_state_whilst_waiting_for_oth_helper(UIManager_168* ui); // 0x824D3130
void UsesStr_We_re_in_no_state_whilst_waiting_for_oth_helper_824D31D8(UIManager_168* ui, uint32_t players); // 0x824D31D8
void UsesStr_We_re_in_no_state_whilst_waiting_for_oth_helper_824D3290(UIManager_168* ui, uint32_t seconds); // 0x824D3290
void NetField2_WriteField(NetField* field, uint32_t value, uint32_t index); // 0x824D3468, 2 and 8 bits
// Match states 2 and 6, with first set for 2.
void UsesStr_INTERNAL_Failed_MM_as_someThingFailed_tr(UIManager_168* ui, bool first); // 0x824D38D0
// Match states 3 and 7, with first set for 3.
void UsesStr_INTERNAL_Failed_MM_as_QOS_state_invalid(UIManager_168* ui, bool first); // 0x824D4060
void UsesStr_INTERNAL_Failed_MM_as_QOS_state_invalid_helper(MatchSearchRef* ref); // 0x824D2BC0
void UsesStr_INTERNAL_Failed_MM_as_QOS_state_invalid_helper_826A8660(MatchSearch* session); // 0x826A8660
void UsesStr_INTERNAL_Failed_MM_as_someThingFailed_tr_helper_826A84F0(MatchSearch* into,
                                                                     MatchSearch* from); // 0x826A84F0
void UsesStr_INTERNAL_Failed_MM_as_someThingFailed_tr_helper_826A87D8(MatchSearch* session); // 0x826A87D8
void Group824D5700(std::vector<MatchSearchRef>* refs, const MatchSearchRef* ref); // 0x824D5700, push_back
void Group824D5688(std::vector<MatchSearchRef>* refs);                               // 0x824D5688, the destructor
void UsesStr_INTERNAL_Failed_MM_as_party_join_system(UIManager_168* ui);            // 0x824D4448, match state 4
void UsesStr_INTERNAL_Failed_MM_as_party_join_system_824D4768(UIManager_168* ui);   // 0x824D4768, match state 5
void UsesStr_INTERNAL_Failed_MM_as_we_re_in_a_bad_sta_helper(UIManager_168* ui);   // 0x824D4990, match state 8
void UsesStr_INTERNAL_Failed_MM_as_party_join_system_824D4B50(UIManager_168* ui);  // 0x824D4B50, match state 9
bool UsesStr_INTERNAL_Failed_MM_as_party_join_system_helper(const UIManager_168* ui); // 0x824D2FA0
void UsesStr_Timed_out_NeedsToPickTeams_so_auto_start(UIManager_168* ui);          // 0x824D5380, match state 11
void UsesStr_Failed_MM_as_we_re_no_longer_in_a_sessio(UIManager_168* ui);          // 0x824D5448, match state 12
void UsesStr_Failed_MM_as_we_re_no_longer_in_a_sessio_824D5590(UIManager_168* ui); // 0x824D5590, match state 13
// Any of the "Party" party's class 1 objects has its 0x23C byte set.
bool MultiplayerPrompts_util_824CBC80(const UIManager* manager); // 0x824CBC80
// Shares the "Party" party's seed through the local machines' fields, and the host flag to the "Slave" party.
void MultiplayerPrompts_Update_helper_824CB730(UIManager* manager); // 0x824CB730
void UIManager_util(std::list<UIManager_18>* list); // 0x824CD140, empties it

// Packed values in net fields' bytes, by index.
uint32_t MultiplayerPrompts_Update_helper_824CCAC0(NetField* field, uint32_t index); // 0x824CCAC0, 2 and 8 bits
uint32_t MultiplayerPrompts_Update_helper_824CCCF0(NetField* field, uint32_t index); // 0x824CCCF0, 1 and 16 bits
void MultiplayerPrompts_Update_helper_824CCDB8(NetField* field, uint32_t value, uint32_t index); // 0x824CCDB8
uint32_t Common_util_823550B0(NetField* field, uint32_t index); // 0x823550B0, 1, 1, 1 and 16 bits
void MultiplayerPrompts_Update_helper_824CCE68(NetField* field, uint32_t value, uint32_t index); // 0x824CCE68
// A class 1 object's skill field: 1, 6, 16 and 16 bits, with mu and sigma in ten-thousandths.
void Class82152810_util(NetField* field, bool* has, uint32_t* games, float* mu, float* sigma); // 0x82357BF0
// Queues a skill read for each local player without one, dropping the old skill 10 seconds after a game.
void MultiplayerPrompts_Update_helper_824CA598(UIManager* manager); // 0x824CA598
// Shows the first queued message allowed now as a dialog; those never allowed here are dropped.
void MultiplayerPrompts_Update_helper_824C9F08(UIManager* manager); // 0x824C9F08
// The welcome dialog's: once it ends, marks the welcome seen in the first player's flags.
void MultiplayerPrompts_Update_callback(void* dialog); // 0x824CA508
// Asks a client whether to go along with the host starting the match.
void MultiplayerPrompts_ShowHostStartingMatchDialog(UIManager_168* ui); // 0x824D2300
bool MultiplayerPrompts_OnHostStartingMatchConfirm(void* unk, Profile* owner); // 0x824D22A0
bool MultiplayerPrompts_OnHostStartingMatchReject(void* unk, Profile* owner);  // 0x824D22D0
// While the dialog is up, sends the answer as the state byte: 2 to go, 3 not; a host or a lost party gets message
// 18 for a yes instead.
void Group824D2768(UIManager_168* ui, bool confirm); // 0x824D2768
// Asks to join the "Party" party's own Live session again, even if it kicked us.
void Class8214E268_util(UIManager* manager); // 0x824C9C70
struct XSessionInfo;
class MatchSlots;
struct UIManager_D0;
// Notes a Live session to join; one that kicked us gets message 20 unless forced.
void Class8214E268_util_824CAED8(UIManager_D0* join, bool live, const XSessionInfo* info, int32_t heldSlotId,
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
    int32_t userCount = 0;      // 0x28, Group824AD130_8268CF78
};
// Aggregates the class 1 objects' skills, widening the range by spread when the 0x254 source names a value.
void Group824AD130_824CA6A0(MatchmakingCriteria* out, UIManager* manager, Profile* player, int32_t spread); // 0x824CA6A0
// Starts a Live query for the "Slave" party; false outside Live. widened says whether the range was widened.
bool MultiplayerPrompts_CreateMMSearch(UIManager_168* ui, Profile* player, uint8_t* widened); // 0x824D2D10
struct UIManager_00;
// After 4 seconds, folds up to 4 like joined or left players into one notice, then drops the notices done.
void MultiplayerPrompts_Update_helper_824CBFD8(UIManager* manager); // 0x824CBFD8
// Whether the notice is to go unshown: a local player, the party down, or a game notice the game can't show now.
bool MultiplayerPrompts_util_824CC498(const UIManager* manager, const UIManager_00* notice); // 0x824CC498
// The name in a font tag of the colour, 0xRRGGBBAA; 255 is grey.
std::u16string UIString_WrapFontColor(const std::u16string& name, uint32_t colour); // 0x824CC550
// The host of an up party joins the "Slave" party to the match found, with the first player's "Game Mode".
void Group824AD130_824C5430(UIManager* manager, std::shared_ptr<FoundMatch> match); // 0x824C5430
// The host of an up party sets the match's challenge, ranking and options, then has the "Slave" party host it.
void Group824AD130_824C4A60(UIManager* manager); // 0x824C4A60
// Bit 1 for the connected party's 0x384 source, bit 2 for Common_util_824CB450.
uint8_t MultiplayerPrompts_util_824C66A8(const UIManager* manager); // 0x824C66A8
// Takes the first two local players' pad entities out of the world, then its local entities.
void PartyPartyMover_util(); // 0x824D0AC8
// 3 until the player's flags 1610 to 1612 are all set, then 7, or 8 when g_loadedDlcCount is positive.
int32_t Group824AD130_824AE998(const Profile* player); // 0x824AE998

// A machine's 62-byte match field (NetMachineFields::sessionField): has, id, key, host address and the public and
// private slots, at the bits of dword_82144708 and widths of dword_821446CC.
uint32_t SharedVf4_util_helper_824CCB88(NetField* field, uint32_t index); // 0x824CCB88, 0 past the end
void SharedVf4_util_helper_824CCC50(NetField* field, uint32_t index, void* out, int32_t count); // 0x824CCC50
void NetField62_WriteField(NetField* field, uint32_t value, uint32_t index);                 // 0x824D0F58
void NetField62_WriteBytes(NetField* field, uint32_t index, const void* data, int32_t count); // 0x824D1008
// Reads the match into info and slots, zeroing both when it has none; whether it has one.
bool SharedVf4_util_824C43E8(NetField* field, XSessionInfo* info, MatchSlots* slots); // 0x824C43E8
class NetMachine;                                                                     // 0x82163F38
// The machine and, while its 0x168 flag 2 is set, the "Slave" party's machines with that flag and the same field 3.
std::set<NetMachine*> SharedVf4_helper_824CC6D8(const UIManager* manager, NetMachine* machine); // 0x824CC6D8
// Whether one of SharedVf4_helper_824CC6D8's machines is in a "Slave" match.
bool SharedVf4_helper(const UIManager* manager, NetMachine* machine); // 0x824CC8A8
// Writes the match; without has, the slots go as 0.
void MultiplayerPrompts_util_824CFB18(NetField* field, const XSessionInfo* info, const MatchSlots* slots,
                                      bool has); // 0x824CFB18
class NetMachine;
// Follows the links over machines of the same "Slave" party; one of another gives its 0x1D8 flag. True when the
// "Party" party isn't connected or a link is lost; at the local machine, g_isOnline and the manager's isInLobby.
bool Class82152810_util_824CB970(UIManager* manager, NetMachine* link); // 0x824CB970
struct Vec4;
// The positions of the first world's type 4 level elements.
void MultiplayerPrompts_util_824CFBC8(std::vector<Vec4>* out); // 0x824CFBC8
// Finds a match a "Party" machine is in to join or else hosts one, publishes the "Slave" match this machine is in,
// and spawns or removes the pads' avatars to follow the party's player objects.
void MultiplayerPrompts_util_824CFF48(UIManager* manager); // 0x824CFF48

struct XnAddr;
struct XnKid;
struct XnKey;
struct UIManager_16C;
// The "Party" party's 64-byte move field (0xF8): host, id, key, pending, live, packed slots, constantFlags and force.
uint32_t NetField64_ReadField(NetField* field, uint32_t index);                              // 0x824CF860
void NetField64_WriteField(NetField* field, uint32_t value, uint32_t index);                 // 0x824CF638
void NetField64_WriteBytes(NetField* field, uint32_t index, const void* data, int32_t count); // 0x824CF238
void SharedVf0_util_824CF6E8(NetField* field, const XnAddr* host, const XnKid* id, const XnKey* key, uint32_t heldSlotId,
                             bool live, const MatchSlots* slots, uint8_t constantFlags, bool force, uint32_t gameMode,
                             bool rankedMatch, bool socialMatch); // 0x824CF6E8
void NetField64_ReadBytes(NetField* field, uint32_t index, void* data, int32_t count); // 0x824CEEF8
void NetField64_ClearAll(NetField* field);                                            // 0x824CED30
void SharedVf0_util_824CEF98(NetField* field, XnAddr* host, XnKid* id, XnKey* key, uint32_t* heldSlotId, bool* live,
                             MatchSlots* slots, uint8_t* constantFlags, bool* force, uint32_t* gameMode, bool* rankedMatch,
                             bool* socialMatch); // 0x824CEF98
// Whether the party's players fit the match's free slots, taking the whole party or just the local players.
void Group824AD130_824CB660(UIManager* manager, int32_t take, const MatchSlots* slots, bool* fits,
                            uint32_t* free, uint32_t* localPlayers, uint32_t* players); // 0x824CB660
// Checks the match and joins it, asking the host of a multi-machine party first whether to take the party along.
void UsesStr_wouldyouliketotakeyourpartywithyou(UIManager* manager, const XnKid* id, const XnAddr* host,
                                                const XnKey* key, const MatchSlots* slots, bool live,
                                                uint8_t constantFlags, uint8_t bits, uint16_t version, bool force,
                                                int32_t kind, int32_t take, const std::string& name); // 0x824C70B8
// The answer to the "take your party" question: joins the stored match unless cancelled.
void Group824CBA68(UIManager* manager, bool cancelled, bool take); // 0x824CBA68
bool UsesStr_wouldyouliketotakeyourpartywithyou_callback(void* manager, Profile* owner);          // 0x824CBB30
bool UsesStr_wouldyouliketotakeyourpartywithyou_callback_824CBC50(void* manager, Profile* owner); // 0x824CBC50
bool UsesStr_wouldyouliketotakeyourpartywithyou_callback_824CBC20(void* manager, Profile* owner); // 0x824CBC20

// The multiplayer frontend's per-frame checks: true once the session lost its first player, false otherwise.
bool UsesStr_playertwoareyousureguest(UIManager* manager); // 0x824C60D0
// Player two's leave box: its yes, and its no.
bool UsesStr_playertwoareyousureguest_callback(void* manager, Profile* owner);      // 0x824CBB60
bool UsesStr_playertwoareyousureguest_helper_824CBBC8(void* manager, Profile* owner); // 0x824CBBC8
bool UsesStr_playertwoareyousureguest_helper_824C8B10(UIManager* manager); // 0x824C8B10
bool UsesStr_playertwoareyousureguest_helper_824CBD70(const UIManager* manager); // 0x824CBD70
void UsesStr_playertwoareyousureguest_helper_824CB370(UIManager* manager); // 0x824CB370
void UsesStr_playertwoareyousureguest_helper_824CC9B0(UIManager* manager); // 0x824CC9B0
void UsesStr_playertwoareyousureguest_helper(UIManager* manager);          // 0x824C6738
void UsesStr_playertwoareyousureguest_helper_824C8958(UIManager* manager); // 0x824C8958
void UsesStr_FriendsCaption(UIManager* manager);                           // 0x824C7508
void UsesStr_playertwoareyousureguest_helper_824C67E0(UIManager* manager); // 0x824C67E0
void UsesStr_playertwoareyousureguest_helper_824C8D38(UIManager* manager); // 0x824C8D38
struct UIManager_B4;
void UsesStr_playertwoareyousureguest_helper_8256E1B0(UIManager_B4* menu); // 0x8256E1B0
// Makes the match the join or the menus ask for while the "Party" party is idle, and keeps the lists fresh.
void UsesStr_User_Content_Disabled(UIManager* manager);                       // 0x824C7860
void UsesStr_User_Content_Disabled_helper(UIManager* manager);                // 0x824C7618, drops stale Live sessions
void UsesStr_User_Content_Disabled_helper_824C7758(UIManager* manager);       // 0x824C7758, routes local voice
void UsesStr_User_Content_Disabled_helper_824C8BA8(UIManager* manager);       // 0x824C8BA8, the friends list
// A host publishes the menus' match settings; the others take them.
void UsesStr_MatchType(UIManager* manager); // 0x824C8030
// Whether the "Slave" party's machines agree on one match to move the party to.
bool MultiplayerPrompts_Update_helper_824D8FA0(UIManager_16C* ui); // 0x824D8FA0
void MultiplayerPrompts_Update_helper_824D8DD8(UIManager_16C* ui); // 0x824D8DD8

class FriendList;        // 0x821447F8
class FriendSessionList; // 0x821654EC
struct UIManager_B4_330_F8;
// The friends to list: online, of this title, no friend requests, in a session not ours and not the party's players,
// grouped by session. others gets the rest online who aren't in those sessions.
void MatchSearch_vf23_helper_824D5E50(UIManager* manager, FriendSessionList* sessions,
                                        FriendList* others); // 0x824D5E50
// The friends list's rows: on Live the friends by session, then the rest; otherwise the matches found.
std::vector<UIManager_B4_330_F8> MatchSearch_vf23_helper(UIManager* manager); // 0x824D6658
bool MatchSearch_vf23_helper_824D6E88(const UIManager_B4_330_F8& a, const UIManager_B4_330_F8& b); // 0x824D6E88
std::string MatchSearch_shared(const UIManager_B4_330_F8* row); // 0x824D7058, the names joined by ", "
// A match's row.
UIManager_B4_330_F8 MatchSearch_vf23_helper_824D7150(uint32_t id,
                                                       const std::array<uint8_t, 8>* session); // 0x824D7150
void MatchSearch_vf23_helper_824D7210(UIManager_B4_330_F8* row); // 0x824D7210, picks its status icon
// Sends the first player's invite to the XUID and shows message 64.
void UsesStr_invitesend(UIManager* manager, const uint64_t* xuid); // 0x824C65F8
void MatchSearch_vf24_helper(UIManager* manager, uint32_t id);  // 0x824C4958, joins a system link match's row
// The host asks the pad's player whether to boot the party's remote player with the XUID.
void UsesStr_doyouwanttobootplayer(UIManager* manager, int32_t user, const uint64_t* xuid); // 0x824CAD58
bool UsesStr_doyouwanttobootplayer_callback(void* key, Profile* owner);                   // 0x824CAC50
void Class82152810_vf24_helper(UIManager* manager); // 0x824CAFC8, the host locks or unlocks the party
