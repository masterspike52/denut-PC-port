#pragma once

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "core/asset_id.h"
#include "game/net_message.h"
#include "game/xui_list.h"

class MultiplayerObject;
struct Profile;
struct SpeechBubble;
struct ButtonBarLabels;
struct UIScene;

// One row of the start lobby, 72 bytes on the Xbox: a player, or a searching slot. Offsets are the Xbox's.
struct StartLobbyEntry
{
    int32_t voiceIcon = 0;              // 0x00, its voice icon: 0 none, 1 quiet, 2 speaking, 3 muted
    std::u16string name;                // 0x04, the name
    NetObjKey playerKey = kNoNetObjKey; // 0x20, the player's
    int32_t skillGames = 0;             // 0x28, the games of its skill field, shown while showsSkill is set
    uint8_t showsSkill = 0;             // 0x2C
    uint8_t isKnown = 0;                // 0x2D, set for a known player; only then is voiceIcon shown
    int32_t team = 3;                   // 0x30, its team while teams are picked, else 3
    uint64_t xuid = 0;                  // 0x38, the XUID, set as the row is filled
    uint8_t hasGamercard = 0;           // 0x40, set while it has a gamercard to show
    uint8_t hasColour = 0;              // 0x41, set while the player has a colour
    uint8_t hasCompleted = 0;           // 0x42, set once it completed the challenge
    uint8_t isPlayer = 0;               // 0x43, set for a player: only then does its name count in comparisons
};

// The "MultiPlayerMenu_StartLobby_c" list (vtable 0x82153AD0), 8380 bytes on the Xbox: the lobby's players with their
// voice, skill and team, under a status group of transition frames and lines. Offsets are the Xbox's.
struct MultiPlayerMenu_StartLobby_c : XuiClassList
{
    MultiPlayerMenu_StartLobby_c();                           // 0x82580DE8
    ~MultiPlayerMenu_StartLobby_c() override;                 // 0x82580F10, the deleting form
    int32_t HandleMessage(XuiMessage* message) override;      // XuiClassList_vf1_wrapper
    void vf2() override;                                      // 0x825810C8
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x82581130
    int32_t vf12() override;                                  // the shared Get32_50, rowCount
    // Rebuilds the rows; whether the list was refilled rather than updated in place.
    virtual bool vf23(); // 0x82581510
    // The button bar's labels; the Xbox's callers pass a 7 it never reads.
    virtual void vf24(ButtonBarLabels* labels); // 0x82581B30

    int32_t groupState = 3;      // 0x1C, the status group: 0 coming in, 1 shown, 2 going out, 3 hidden
    int32_t wantsGroup = 0;      // 0x20, set while the group should be shown, as for the challenge waiting for players
    int32_t hasFrames = 0;       // 0x24, set once all of frames were found
    int32_t frames[7];           // 0x28, the group's named frames: DoNothing, then its trans in and out ones
    void* groupParent = nullptr; // 0x44, its "statusTextGroup" parent
    void* titleText = nullptr;   // 0x48, its title text element
    UIScene* focusScene = nullptr; // 0x4C, the scene whose player gets the focus
    int32_t rowCount = 0;     // 0x50, the rows listed
    uint8_t isGroupSetUp = 0; // 0x54, set once the status group is set up
    uint8_t unk55[3];
    uint32_t unk58 = 0;          // 0x58
    void* statusGroup = nullptr; // 0x5C, the "statusTextGroup", hidden at first
    SpeechBubble* statusBubble = nullptr; // 0x60, its status speech bubble
    int32_t teamChoiceMode; // 0x64, the mode UsesStr_mpmenus_StartLobbyChoosingTeams set
    AssetId completedIcon;  // 0x68, "challengestatusicon_completed"
    uint8_t isInGame = 0;   // 0x6C, set for a challenge level with a game state of 2 to 10
    uint8_t unk6D[3];
    AssetId voiceIcon;            // 0x70, "multiplayer_voiceicon"
    AssetId voiceSpeakingIcon;    // 0x74, "multiplayer_voicespeakingicon"
    AssetId muteIcon;             // 0x78, "multiplayer_muteicon"
    uint8_t areMachinesReady = 0; // 0x7C, set while every machine of the slave party is counted ready
    uint8_t isLoading = 0;        // 0x7D, set while loading
    uint8_t needsRefill = 0;      // 0x7E, set to have vf23 refill the list
    uint8_t unk7F;
    std::vector<StartLobbyEntry> rows; // 0x80, the rows
    uint8_t wasStatusPushed = 0;     // 0x98, set when a status line is pushed
    uint8_t unk99;
    char16_t statusText[0x1000] = {}; // 0x9A, the status lines joined
    std::deque<std::u16string> statusLines; // 0x209C, the status lines, 20 at most
};

int32_t MultiPlayerMenu_StartLobby_c_CreateInstance(void* object, void** instance); // 0x8256A288

void StartLobby_PushStatusLine(MultiPlayerMenu_StartLobby_c* lobby, const std::u16string& line); // 0x82583298
// Skips the line when it's the last one already.
void StartLobby_PushStatusLineUnique(MultiPlayerMenu_StartLobby_c* lobby, const std::u16string& line); // 0x825833B0
// Sets the mode and the bubble's text for it; count is the players or seconds still wanted.
void UsesStr_mpmenus_StartLobbyChoosingTeams(MultiPlayerMenu_StartLobby_c* lobby, int32_t mode,
                                             uint32_t count); // 0x825826A8
// Shows the waiting title while waiting, otherwise clears the mode.
void UsesStr_mpmenus_ChallengeWaitingForPlayers(MultiPlayerMenu_StartLobby_c* lobby, int32_t waiting); // 0x82582410
extern uint32_t g_lobbyCancelBox; // the lobby's cancel box while it's up, else -1
// Takes the status group's title and bubble, and the scene above it; the bubble starts empty and hidden.
void UsesStr_statusTextGroup(MultiPlayerMenu_StartLobby_c* lobby, void* group); // 0x82580F90
// Gives the list's first item the focus while no item has it.
int32_t StartLobby_EnsureListFocus(MultiPlayerMenu_StartLobby_c* lobby); // 0x82583018
// Shows the row's voice icon, if it's a known player's.
void StartLobby_UpdateVoiceIcon(MultiPlayerMenu_StartLobby_c* lobby, int32_t index); // 0x82581418
// Adds the player's row; an unknown one is named by the counter's opponent number, which goes up.
void StartLobby_AddPlayerEntry(MultiPlayerMenu_StartLobby_c* lobby, std::vector<StartLobbyEntry>* entries,
                               MultiplayerObject* player, bool known, int32_t* counter); // 0x82582098
// Adds a "searching" row, its trailing dots animated a third of a second each.
void StartLobby_AddSearchingEntry(std::vector<StartLobbyEntry>* entries); // 0x82581E38
bool WString_IsEllipsis(const std::u16string& text);                       // 0x82584330, text == u"..."
// The rows compare by key, name for players, team, colour, voice, skill and completion.
bool StartLobbyEntryRange_Equal(const StartLobbyEntry* first, const StartLobbyEntry* last,
                                const StartLobbyEntry* other); // 0x825844E0
// Each frame: the status group, its bubble and frames, the status text, and a second player's X to change team.
void MultiPlayerLoading_util_82582870(MultiPlayerMenu_StartLobby_c* lobby, float frameTime); // 0x82582870
// Moves the status group's state on as its timeline reaches the frame.
void UsesStr_StartLobbyGroupTransOutDone(MultiPlayerMenu_StartLobby_c* lobby, const char16_t* frame); // 0x825830A0
void StartLobby_BuildStatusText(MultiPlayerMenu_StartLobby_c* lobby); // 0x82583418, joins the lines into statusText
// The lobby's keys: 0x5801 asks to cancel, 0x5802 changes team, 0x5803 shows a gamercard and 0x5840 mutes or
// starts; whether it took the key.
bool UsesStr_mpmenus_wouldyouliketocancelthisgame(MultiPlayerMenu_StartLobby_c* lobby, int32_t key,
                                                  uint8_t user); // 0x82582C28
// The cancel box's yes: the game is left or its matchmaking stopped. Its no only forgets the box.
bool UsesStr_mpmenus_wouldyouliketocancelthisgame_callback(void* data, Profile* owner);          // 0x82582A48
bool UsesStr_mpmenus_wouldyouliketocancelthisgame_callback_82582C10(void* data, Profile* owner); // 0x82582C10
// The host may start: the slave party has players, the game wants it and team picking allows it.
bool Class82153AD0_vf24_helper(MultiPlayerMenu_StartLobby_c* lobby); // 0x825831A0
