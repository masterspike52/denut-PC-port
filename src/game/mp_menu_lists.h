#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "core/asset_id.h"
#include "game/match_slots.h"
#include "game/network.h"
#include "game/xui_list.h"

struct Profile;
struct ButtonBarLabels; // 0x82568268
struct UIManager_B4;

extern void* g_multiplayerMenuClass;     // the MultiPlayerMenu_c class
extern void* g_multiplayerMenuBaseClass; // the XuiScene class, with it
// The menu's list classes, each with the XuiList class after it, looked up on first use.
extern void* g_advancedOptionsMenuClass;         // 0x82E1033C, MultiPlayerMenu_AdvancedOptionsMenu_c
extern void* g_advancedOptionsMenuBaseClass;     // 0x82E10338
extern void* g_challengeTypeMenuClass;           // 0x82E10344, MultiPlayerMenu_ChallengeTypeMenu_c
extern void* g_challengeTypeMenuBaseClass;       // 0x82E10340
extern void* g_componentOptionsMenuClass;        // 0x82E1034C, MultiPlayerMenu_ComponentOptionsMenu_c
extern void* g_componentOptionsMenuBaseClass;    // 0x82E10348
extern void* g_friendsListClass;                 // 0x82E10354, MultiPlayerMenu_FriendsList_c
extern void* g_friendsListBaseClass;             // 0x82E10350
extern void* g_mainMenuClass;                    // 0x82E10394, MultiPlayerMenu_MainMenu_c
extern void* g_mainMenuBaseClass;                // 0x82E10390
extern void* g_matchListClass;                   // 0x82E1039C, MultiPlayerMenu_MatchList_c
extern void* g_matchListBaseClass;               // 0x82E10398
extern void* g_matchMakingOptionsMenuClass;      // 0x82E103A4, MultiPlayerMenu_MatchMakingOptionsMenu_c
extern void* g_matchMakingOptionsMenuBaseClass;  // 0x82E103A0
extern void* g_matchTypeMenuClass;               // 0x82E103AC, MultiPlayerMenu_MatchTypeMenu_c
extern void* g_matchTypeMenuBaseClass;           // 0x82E103A8
extern void* g_networkMenuClass;                 // 0x82E103B4, MultiPlayerMenu_NetworkMenu_c
extern void* g_networkMenuBaseClass;             // 0x82E103B0
extern void* g_partyListClass;                   // 0x82E103BC, MultiPlayerMenu_PartyList_c
extern void* g_partyListBaseClass;               // 0x82E103B8
extern void* g_customSeriesOptionsMenuClass;     // 0x82E103C4, MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c
extern void* g_customSeriesOptionsMenuBaseClass; // 0x82E103C0
extern void* g_customSeriesMenuClass;            // 0x82E103CC, MultiPlayerMenu_PrivateCustomSeriesMenu_c
extern void* g_customSeriesMenuBaseClass;        // 0x82E103C8
extern void* g_seriesLoadSaveListClass;          // MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c
extern void* g_seriesLoadSaveListBaseClass;
extern void* g_seriesPreviewListClass; // MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c
extern void* g_seriesPreviewListBaseClass;
extern void* g_privateSeriesTypeMenuClass;     // 0x82E103F4, MultiPlayerMenu_PrivateSeriesTypeMenu_c
extern void* g_privateSeriesTypeMenuBaseClass; // 0x82E103F0
extern void* g_seriesChallengeMenuClass;       // 0x82E103FC, MultiPlayerMenu_SeriesSpecificChallengeMenu_c
extern void* g_seriesChallengeMenuBaseClass;   // 0x82E103F8
extern void* g_specificChallengeMenuClass;     // 0x82E10404, MultiPlayerMenu_SpecificChallengeMenu_c
extern void* g_specificChallengeMenuBaseClass; // 0x82E10400
extern void* g_teamPlayMenuClass;              // 0x82E10414, MultiPlayerMenu_TeamPlayMenu_c
extern void* g_teamPlayMenuBaseClass;          // 0x82E10410
extern void* g_vehicleTypeMenuClass;           // 0x82E1041C, MultiPlayerMenu_VehicleTypeMenu_c
extern void* g_vehicleTypeMenuBaseClass;       // 0x82E10418

// The multiplayer menu scene behind the XUI object; the classes are looked up on first use.
UIManager_B4* MultiPlayerMenu_c_FromHandle(void* object); // 0x82570E48

// The multiplayer menu's list controls on "XuiList", 36 bytes on the Xbox; offsets in comments are the Xbox's. The
// base's own vtable didn't survive: each list's holds the defaults below.
class UIManager_B4_List : public XuiClassList
{
public:
    int32_t HandleMessage(XuiMessage* message) override; // XuiClassList_vf1_wrapper
    void vf2() override;                                 // 0x82570EC0, finds the menu above its groups
    int32_t vf12() override;                             // 0x82CC58B0, shared: itemCount
    // Refills it and reports whether it changed; the menus push themselves on the menu's stack too.
    virtual bool vf23(); // 0x82576ED0
    // The menus pop themselves off the stack and play the cue.
    virtual void vf24(int32_t cue);                    // 0x824E3AD0
    virtual int32_t vf25(int32_t index, uint32_t key); // 0x826B9BC8, whether it took the item's key
    virtual void vf26(int32_t index) = 0;              // the item was chosen
    virtual int32_t vf27();                            // 0x826B9BC8
    virtual bool vf28() = 0;                           // fills the list again
    virtual const char* vf29() = 0;                    // the current item's tip key
    virtual const char* vf30();                        // 0x82570F30, the title key: ""
    virtual const char16_t* vf31();                    // 0x82576F18, the choice's name: u""
    virtual const AssetId* vf32();                     // 0x826B9BC8, the choice's image
    virtual bool vf33();                               // 0x826B9BC8, whether the current item has options to view
    virtual int32_t vf34();                            // 0x826B9BC8
    virtual int32_t vf35();                            // 0x826B9BC8
    // The button bar's labels: start at mode 3, else select or view options, and back.
    virtual void vf36(ButtonBarLabels* labels, int32_t mode); // 0x8256FB58

    UIManager_B4* menu = nullptr; // 0x1C, the multiplayer menu
    int32_t itemCount = 0;        // 0x20, the items
};

// The "MultiPlayerMenu_NetworkMenu_c" list (vtable 0x82152570), UIManager_B4::networkMenu, 40 bytes on the Xbox: Live
// or system link.
class UIManager_B4_2FC : public UIManager_B4_List
{
public:
    UIManager_B4_2FC();           // inlined into its CreateInstance
    ~UIManager_B4_2FC() override; // 0x82578570, the deleting form
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x825785C8
    void vf26(int32_t index) override;                        // 0x825786D8
    bool vf28() override;                                     // 0x82578620
    const char* vf29() override;                              // 0x825786A0
    const char16_t* vf31() override;                          // 0x82578758

    int32_t choice; // 0x24, the parties' mode: 0 for Live (2), 1 for mode 3
};

int32_t MultiPlayerMenu_NetworkMenu_c_CreateInstance(void* object, void** instance); // 0x8256A7A8
// Takes the mode and names the friends list's caption after it.
void MultiPlayerMenu_SetFriendsOrSyslinkCaption(UIManager_B4_2FC* list, int32_t mode); // 0x82578778

// The "MultiPlayerMenu_ComponentOptionsMenu_c" list (vtable 0x821506F8), UIManager_B4::componentMenu, 76 bytes on the
// Xbox: the five component kinds, each allowed or not. The option manager's kind 4 copies lastOptions in and out.
class UIManager_B4_324 : public UIManager_B4_List
{
public:
    UIManager_B4_324();           // inlined into its CreateInstance
    ~UIManager_B4_324() override; // 0x82571640, the deleting form
    int32_t vf10(int32_t index, GameListItem* item) override;  // 0x825716A8
    int32_t vf25(int32_t index, uint32_t key) override;        // 0x82571858
    void vf26(int32_t index) override;                         // 0x82571890
    bool vf28() override;                                      // 0x825717B8
    const char* vf29() override;                               // 0x82571A10
    const char* vf30() override;                               // 0x82571A58, "TitleMatchRules"
    void vf36(ButtonBarLabels* labels, int32_t mode) override; // 0x82571B68

    uint32_t lastOptions[5]; // 0x24, per component kind: the option the party's field last had
    int32_t drawToggles[5];  // 0x38, per item: 1 or 2, flipped each time it's drawn again
};

int32_t MultiPlayerMenu_ComponentOptionsMenu_c_CreateInstance(void* object, void** instance); // 0x8256A530
// Puts the options back to the defaults, refills the list and sends them.
void MultiPlayerMenu_ComponentOptionsMenu_c_vf25_helper(UIManager_B4_324* list); // 0x82571A68

// The "MultiPlayerMenu_AdvancedOptionsMenu_c" list (vtable 0x82150348), 44 bytes on the Xbox: the vehicle type, team
// play, challenge type and component options menus, which ones by the match type.
class MultiPlayerMenu_AdvancedOptionsMenu_c : public UIManager_B4_List
{
public:
    ~MultiPlayerMenu_AdvancedOptionsMenu_c() override; // 0x82570F40, the deleting form
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x82570F98
    void vf26(int32_t index) override;                        // 0x82571140
    bool vf28() override;                                     // 0x82571050
    const char* vf29() override;                              // 0x825711C8
    bool vf33() override;                                     // 0x826B9BD0, true

    const int32_t* listedMenus = nullptr; // 0x24, the menus listed, ended by 4
    int32_t chosenItem = 0;               // 0x28, the item last chosen
};

int32_t MultiPlayerMenu_AdvancedOptionsMenu_c_CreateInstance(void* object, void** instance); // 0x8256A408

// The "MultiPlayerMenu_ChallengeTypeMenu_c" list (vtable 0x821505B0), 40 bytes on the Xbox: any, tasks or races. It
// takes the option manager's kind 3, which no option has.
class MultiPlayerMenu_ChallengeTypeMenu_c : public UIManager_B4_List
{
public:
    MultiPlayerMenu_ChallengeTypeMenu_c();           // inlined into its CreateInstance
    ~MultiPlayerMenu_ChallengeTypeMenu_c() override; // 0x82571428, the deleting form
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x82571490
    void vf26(int32_t index) override;                        // 0x825715C0
    bool vf28() override;                                     // 0x82571520
    const char* vf29() override;                              // 0x825715D8
    const char16_t* vf31() override;                          // 0x82571620

    int32_t choice = 0; // 0x24, the choice
};

int32_t MultiPlayerMenu_ChallengeTypeMenu_c_CreateInstance(void* object, void** instance); // 0x8256A490

// The "MultiPlayerMenu_MatchTypeMenu_c" list (vtable 0x82152468), UIManager_B4::matchTypeMenu, 64 bytes on the Xbox:
// ranked, social, private match, private series or co-op (4), which is never listed.
class UIManager_B4_300 : public UIManager_B4_List
{
public:
    UIManager_B4_300();           // 0x82577D18
    ~UIManager_B4_300() override; // 0x82577E70, the deleting form
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x82577EC8
    bool vf23() override;                                     // 0x825780F0
    void vf24(int32_t cue) override;                          // 0x82578140
    int32_t vf25(int32_t index, uint32_t key) override;       // 0x82578188
    void vf26(int32_t index) override;                        // 0x825781F8
    bool vf28() override;                                     // 0x82577FB8
    const char* vf29() override;                              // 0x82578308
    const char* vf30() override;                              // 0x825782F8
    const char16_t* vf31() override;                          // 0x82578358
    const AssetId* vf32() override;                           // 0x825783B0
    bool vf33() override;                                     // 0x825783F8

    int32_t filledForNetwork = 0;         // 0x24, the network menu's choice the list was filled for
    int32_t matchType = 0;                // 0x28, the type; at 2 or 3 UI_QueueMessage turns message 39 into 40
    const int32_t* listedTypes = nullptr; // 0x2C, the types listed, ended by 5
    AssetId typeImages[4];                // 0x30, the types' images
};
// Brings the other option menus in line with the match type; at 3 the main menu is filled again.
void Class82152468_util(UIManager_B4_300* menu, int32_t type); // 0x82578450

int32_t MultiPlayerMenu_MatchTypeMenu_c_CreateInstance(void* object, void** instance); // 0x8256A388

// The "MultiPlayerMenu_MatchMakingOptionsMenu_c" list (vtable 0x82152230), UIManager_B4::matchmakingMenu, 76 bytes on
// the Xbox: the playlists. The option manager's kind 6 copies choice in and out.
class UIManager_B4_30C : public UIManager_B4_List
{
public:
    UIManager_B4_30C();           // 0x825777A0
    ~UIManager_B4_30C() override; // 0x825778A8, the deleting form
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x82577910
    bool vf23() override;                                     // 0x82577AF0
    void vf24(int32_t cue) override;                          // 0x82577B40
    void vf26(int32_t index) override;                        // 0x82577B88
    bool vf28() override;                                     // 0x82577A30
    const char* vf29() override;                              // 0x82577BD0
    const char* vf30() override;                              // 0x82577C08
    const char16_t* vf31() override;                          // 0x82577C18
    const AssetId* vf32() override;                           // 0x82577C38
    bool vf33() override;                                     // 0x82577C50, the DLC playlist

    int32_t choice = 0;        // 0x24, the choice; over 3 goes back to 0 when Common_util_824CB450 holds
    AssetId playlistImages[9]; // 0x28, the playlists' images
};

int32_t MultiPlayerMenu_MatchMakingOptionsMenu_c_CreateInstance(void* object, void** instance); // 0x8256A728
// Whether the playlist may be picked for the match type: always for social, for ranked unless the party list holds two
// or more and byte_82D8BA8C rules it out, never for the rest.
bool Class82150178_util_82577C90(int32_t type, int32_t playlist); // 0x82577C90

// The "MultiPlayerMenu_VehicleTypeMenu_c" list (vtable 0x82153ED0), UIManager_B4::vehicleTypeMenu, 56 bytes on the
// Xbox: all, custom or preset vehicles. The option manager's kind 1 copies choice in and out.
class UIManager_B4_310 : public UIManager_B4_List
{
public:
    UIManager_B4_310();           // 0x82584BC0
    ~UIManager_B4_310() override; // 0x82584C70, the deleting form
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x82584CD8
    bool vf28() override;                                     // 0x82584DA8
    void vf26(int32_t index) override;                        // 0x82584ED8
    const char* vf29() override;                              // 0x82584F60
    const char* vf30() override;                              // 0x82571A58, "TitleMatchRules"
    const char16_t* vf31() override;                          // 0x82584FA8
    const AssetId* vf32() override;                           // 0x82584FC8
    virtual const char16_t* vf37();                           // 0x82584FE0, the caption

    int32_t choice = 0;          // 0x24, the choice; held at 2 while Common_util_824CB450 holds
    uint8_t allowsFirstItem = 1; // 0x28, cleared to disable the first item
    AssetId choiceImages[3];     // 0x2C, the choices' images
};

// The "MultiPlayerMenu_TeamPlayMenu_c" list (vtable 0x82153C10), UIManager_B4::teamPlayMenu, 56 bytes on the Xbox:
// either, no teams or teams. The option manager's kind 2 copies choice in and out.
class UIManager_B4_314 : public UIManager_B4_List
{
public:
    UIManager_B4_314();           // 0x82584640
    ~UIManager_B4_314() override; // 0x825846F0, the deleting form
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x82584758
    bool vf28() override;                                     // 0x82584828
    void vf26(int32_t index) override;                        // 0x825848E8
    const char* vf29() override;                              // 0x82584970
    const char* vf30() override;                              // 0x82571A58, "TitleMatchRules"
    const char16_t* vf31() override;                          // 0x825849B8
    const AssetId* vf32() override;                           // 0x82584FC8
    virtual const char16_t* vf37();                           // 0x825849D8, the caption

    int32_t choice = 0;          // 0x24, the choice
    uint8_t allowsFirstItem = 1; // 0x28, cleared to disable the first item
    AssetId choiceImages[3];     // 0x2C, the choices' images
};

int32_t MultiPlayerMenu_TeamPlayMenu_c_CreateInstance(void* object, void** instance);    // 0x8256AC40
int32_t MultiPlayerMenu_VehicleTypeMenu_c_CreateInstance(void* object, void** instance); // 0x8256ACC0

// One row of the friends list, 160 bytes on the Xbox; offsets in comments are the Xbox's. Its copy is
// 0x824D8678, its comparison 0x824D6E88.
struct UIManager_B4_330_F8
{
    // The session: 0 being looked up, 1 found with slots, 2 not reached, 3 none. A match's is 1 with slots, else 0.
    int32_t sessionState = 0;           // 0x00
    std::array<uint8_t, 8> sessionId{}; // 0x04, the session the friend is in, or the match's
    uint8_t hasVersion = 0;       // 0x0C, set once protocolVersion is known
    uint16_t protocolVersion = 0; // 0x0E, the session's protocol version
    uint8_t isFriend = 0;         // 0x10, set for a friend's row, clear for a match's
    uint8_t isJoinable = 1;       // 0x11, set when it may be joined
    MatchSlots slots;             // 0x14, the session's slots
    XnKey sessionKey{};           // 0x2C, its key
    XnAddr host{};                // 0x3C, its host
    int32_t matchNumber = -1;     // 0x60, a match's
    uint8_t constantFlags = 0;    // 0x64, the session's
    uint8_t variableFlags = 0;    // 0x65, its MultiplayerPrompts_util_824C66A8 bits
    uint8_t hasXuid = 0;          // 0x66, set when xuid holds the friend's XUID
    uint64_t xuid = 0;            // 0x68
    int32_t rowType = 0;          // 0x70, 0 a friend in a session, 1 a match, 2 a friend in none
    uint32_t friendState = 0;     // 0x74, the session's first friend's state
    std::vector<std::string> names; // 0x78, the names shown
    uint8_t isFirstOfSession = 1;    // 0x90, set on its session's first row, which shows the status
    // 0x94, the status icon: 0 other version, 1 other content, 2 locked, 3 joinable, 4 querying, 5 unreachable,
    // 6 inviteable, 7 invite sent, 8 none.
    int32_t icon = 8;       // 0x94
    uint8_t wasInvited = 0; // 0x98, set once the friend was sent an invite
};

// The "MultiPlayerMenu_FriendsList_c" list (vtable 0x821508E8), UIManager_B4::friends, 272 bytes on the Xbox: the
// Live friends playing, by session, then the rest, or on system link the matches found.
class UIManager_B4_330 : public XuiClassList
{
public:
    UIManager_B4_330();           // 0x82571D80
    ~UIManager_B4_330() override; // 0x82571EB8, the deleting form
    int32_t HandleMessage(XuiMessage* message) override;      // XuiClassList_vf1_wrapper
    void vf2() override;                                      // 0x82570EC0, finds the menu
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x82571F38
    int32_t vf12() override;                                  // 0x82571FD0, the rows
    void vf16() override;                                     // 0x82572218, once scrolled
    virtual bool vf23(); // 0x82571FE8, fills the list again and reports whether it changed
    virtual int32_t vf24(uint32_t index, uint32_t key, int32_t user); // 0x82572320, X invites, Y the gamer card
    virtual void vf25(ButtonBarLabels* labels);                       // 0x825726D8, the button bar's

    UIManager_B4* menu = nullptr; // 0x1C, the multiplayer menu
    AssetId sentInviteIcon = 0;       // 0x20, "multiplayer_sentinviteicon"
    AssetId inviteableIcon = 0;       // 0x24, "multiplayer_inviteableicon"
    AssetId joinableIcon = 0;         // 0x28, "multiplayer_joinableicon"
    AssetId lockedIcon = 0;           // 0x2C, "multiplayer_lockedicon"
    AssetId queryingIcon = 0;         // 0x30, "multiplayer_queryingicon"
    AssetId unreachableIcon = 0;      // 0x34, "multiplayer_unreachableicon"
    AssetId differentContentIcon = 0; // 0x38, "multiplayer_usercontentdifferent"
    AssetId differentVersionIcon = 0; // 0x3C, "multiplayer_differentversion"
    uint8_t hasRowSize = 0;           // 0x40, set once a row's size was measured
    float rowWidth = 0.0f;            // 0x44, its width
    float rowHeight = 0.0f;           // 0x48, its height
    float rowGap = 0.0f;              // 0x4C, the gap between rows
    int32_t lastTopItem = -1;         // 0x50, the top item last seen
    UIManager_B4_330_F8 joiningRow; // 0x58, the row being joined
    std::vector<UIManager_B4_330_F8> rows; // 0xF8, the rows
};

int32_t MultiPlayerMenu_FriendsList_c_CreateInstance(void* object, void** instance); // 0x8256A188
// The row's slots and status icon.
void MultiPlayerMenu_FriendsList_c_SetRowStatus(UIManager_B4_330* list, const UIManager_B4_330_F8* row,
                                                GameListItem* item); // 0x82572900
// Closes up the rows under the top one, without the gap inside a session.
void MultiPlayerMenu_FriendsList_c_LayoutRows(UIManager_B4_330* list); // 0x82572A30
// The join's yes: asks about the row being joined.
bool MultiPlayerMenu_FriendsList_c_JoinPendingFriend(void* list, Profile* owner); // 0x82572638

// The "MultiPlayerMenu_PrivateSeriesTypeMenu_c" list (vtable 0x821532D0), UIManager_B4::seriesTypeMenu, 64 bytes on the
// Xbox: all, all races, all tasks or a custom series. The option manager's kind 5 copies seriesType in and out.
class UIManager_B4_304 : public UIManager_B4_List
{
public:
    UIManager_B4_304();           // 0x8257F2F0
    ~UIManager_B4_304() override; // 0x8257F3A8, the deleting form
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x8257F410
    bool vf23() override;                                     // 0x8257F620
    void vf24(int32_t cue) override;                          // 0x8257F6E0
    int32_t vf25(int32_t index, uint32_t key) override;       // 0x8257F7A0
    void vf26(int32_t index) override;                        // 0x8257F7F0
    bool vf28() override;                                     // 0x8257F510
    const char* vf29() override;                              // 0x8257F8A0
    const char* vf30() override;                              // 0x825782F8, "TitleMatchType"
    const char16_t* vf31() override;                          // 0x8257F8F0
    const AssetId* vf32() override;                           // 0x8257F910

    int32_t filledForNetwork = 0;         // 0x24, the network menu's choice the list was filled for
    int32_t seriesType = 0;               // 0x28, the type; Multiplayer_GetInfo's seriesType follows it
    const int32_t* listedTypes = nullptr; // 0x2C, the types listed, ended by 4
    AssetId typeImages[4];                // 0x30, the types' images
};

int32_t MultiPlayerMenu_PrivateSeriesTypeMenu_c_CreateInstance(void* object, void** instance); // 0x8256AAC0

// A row of the debug match list, 32 bytes on the Xbox.
struct MultiPlayerMenu_MatchList_c_24
{
    uint32_t matchNumber = 0; // 0x00, the match's
    std::u16string text;      // 0x04, its debug string
};

// The "MultiPlayerMenu_MatchList_c" list (vtable 0x82151D30), 60 bytes on the Xbox: a debug list of the matches the
// party's first Live session holds.
class MultiPlayerMenu_MatchList_c : public UIManager_B4_List
{
public:
    ~MultiPlayerMenu_MatchList_c() override; // 0x825768E8, the deleting form
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x82576950
    void vf26(int32_t) override {}                            // 0x824E3AD0
    int32_t vf27() override;                                  // 0x82576EE0, drops the party's sessions
    bool vf28() override;                                     // 0x825769B0
    const char* vf29() override { return ""; }                // 0x82570F30

    std::vector<MultiPlayerMenu_MatchList_c_24> rows; // 0x24, the rows
};

int32_t MultiPlayerMenu_MatchList_c_CreateInstance(void* object, void** instance); // 0x8256A678

// The "MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c" list (vtable 0x82152C88),
// UIManager_B4::customSeriesOptionsMenu, 60 bytes on the Xbox: add a race or task game, load, save or clear the series.
class MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c : public UIManager_B4_List
{
public:
    MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c();           // inlined into its CreateInstance
    ~MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c() override; // 0x8257B9E8, the deleting form
    int32_t vf10(int32_t index, GameListItem* item) override;  // 0x8257BA40
    void vf26(int32_t index) override;                         // 0x8257BD68
    bool vf28() override;                                      // 0x8257BBD8
    const char* vf29() override;                               // 0x8257BEE0
    void vf36(ButtonBarLabels* labels, int32_t mode) override; // 0x8257BF28
    // Enables save and clear while the series has games and the first player may save.
    virtual void vf37(); // 0x8257BCB0

    AssetId itemIcons[5];     // 0x24, the items' icons
    uint8_t wasGameAdded = 0; // 0x38, set when a game was added; the series list refills once its challenge was chosen
};

int32_t MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c_CreateInstance(void* object, void** instance); // 0x8256A8C8

// A main menu item kind's visual size, measured once, 12 bytes on the Xbox.
struct MultiPlayerMenu_MainMenu_c_24
{
    float height = 0.0f;    // 0x00, the height
    float width = 0.0f;     // 0x04, the width
    uint8_t isMeasured = 0; // 0x08, set once measured
};

// The "MultiPlayerMenu_MainMenu_c" list (vtable 0x82151C98), UIManager_B4::mainMenu, 160 bytes on the Xbox. Its items
// are kinds (g_mainMenuItemKinds): find a co-op buddy, network, start, match type, series, challenge, rules, playlist.
class MultiPlayerMenu_MainMenu_c : public UIManager_B4_List
{
public:
    MultiPlayerMenu_MainMenu_c();           // 0x82575468
    ~MultiPlayerMenu_MainMenu_c() override; // 0x82575510, the deleting form
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x825755A0
    bool vf23() override;                                     // 0x82576018
    void vf24(int32_t cue) override;                          // 0x82576068
    void vf26(int32_t index) override;                        // 0x825760B0
    bool vf28() override;                                     // 0x82575D90
    const char* vf29() override;                              // 0x82575C78
    const char16_t* vf31() override;                          // 0x82575D30
    bool vf33() override;                                     // 0x825763C0

    MultiPlayerMenu_MainMenu_c_24 itemSizes[8]; // 0x24, by kind
    float firstItemX = 0.0f;        // 0x84, the first item's x
    float firstItemY = 0.0f;        // 0x88, and y
    uint8_t hasFirstPosition = 0;   // 0x8C, set once those were taken
    uint8_t itemsEnabled = 0;       // 0x8D, the flag MultiplayerPrompts_Update_helper_82575BA0 last spread over items
    uint8_t needsEnableRefresh = 1; // 0x8E, set to have it spread them again
    uint8_t wasHost = 0;            // 0x8F, whether the party's local machine was host then
    // 0x90, by kind: set to have the next refill choose that item, while the main menu is the only one shown. The
    // series type menu sets 4 for a custom series, the match type menu 5 for a private match and 7 for the rest.
    uint8_t itemsToReselect[8] = {}; // 0x90
    uint8_t unk98[4];
    AssetId firstKindImage; // 0x9C, kind 0's image
};

extern uint8_t g_mainMenuItemsFilled[8]; // by kind: set once the main menu has filled such an item

int32_t MultiPlayerMenu_MainMenu_c_CreateInstance(void* object, void** instance); // 0x8256A5F8
// The start match confirmation's yes: the host starts the match, then the box is gone.
bool MultiPlayerMenu_MainMenu_c_OnStartMatchConfirmed(void* unk, Profile* owner); // 0x825762A0
bool MultiPlayerMenu_MainMenu_c_OnStartMatchDeclined(void* unk, Profile* owner);  // 0x825763A8

// One entry of the specific challenge menu's lists, 16 bytes on the Xbox.
struct MultiPlayerMenu_SpecificChallengeMenu_c_24
{
    uint32_t challengeId; // 0x00, the challenge's id
    uint32_t category;    // 0x04, its category
    uint8_t isRandom;     // 0x08, set for a random pick of the category
    uint8_t unk09[3];
    void* challenge;    // 0x0C, the challenge
};

// The game entry info panel (vtable 0x82150E40), UIManager_B4::entryInfo, 128 bytes on the Xbox: a challenge's names,
// blurb and image, brought in and taken out by its timeline.
class UIManager_B4_34C
{
public:
    UIManager_B4_34C(void* const* element, UIManager_B4* menu); // 0x82572EF0
    virtual ~UIManager_B4_34C();                                // 0x82573158, the deleting form
    virtual int32_t vf1(int32_t unk, uint32_t key);             // 0x82573528, B takes it away while it's up

    int32_t state = 3;                  // 0x04, its state: 0 coming in, 1 shown, 2 going out, 3 hidden
    uint8_t hasFrames = 0;              // 0x08, set once its named frames were found
    int32_t frames[7] = {};             // 0x0C, the named frames, as off_82D8BB2C lists them
    void* vehicleAdviseLabel = nullptr; // 0x28, "gameEntryInfoVehicleAdviseLabel"
    void* vehicleAdvise = nullptr;      // 0x2C, "gameEntryInfoVehicleAdvise"
    void* gameNameLabel = nullptr;      // 0x30, "gameEntryInfoGameNameLabel"
    void* gameName = nullptr;           // 0x34, "gameEntryInfoGameName"
    void* worldNameLabel = nullptr;     // 0x38, "gameEntryInfoWorldNameLabel"
    void* worldName = nullptr;          // 0x3C, "gameEntryInfoWorldName"
    void* title = nullptr;              // 0x40, "gameEntryInfoTitle"
    void* gameBlurb = nullptr;          // 0x44, "gameEntryInfoGameBlurb"
    void* const* element;               // 0x48, where the panel's XUI element is held
    void* image = nullptr;              // 0x4C, "gameEntryInfoImage"
    void* randomImage = nullptr;        // 0x50, "gameEntryInfoRandomImage"
    void* imageAsset = nullptr;         // 0x54, the image's asset data while it's shown
    void* defaultFocusButton = nullptr; // 0x58, "defaultFocusButton"
    MultiPlayerMenu_SpecificChallengeMenu_c_24 challenge; // 0x5C, the challenge shown
    uint8_t isWanted = 0;         // 0x6C, set while it's wanted up
    void* imageTexture = nullptr; // 0x70, the image's XUI texture
    AssetId randomRaceImage = 0;  // 0x74, "live_randomrace"
    AssetId randomSportImage = 0; // 0x78, "live_randomsport"
    UIManager_B4* menu;           // 0x7C, the multiplayer menu
};

// Shows the challenge, or the random pick of its category, in the panel and has it come in.
void UsesStr_GameInfoUnknown(UIManager_B4_34C* info, const MultiPlayerMenu_SpecificChallengeMenu_c_24* challenge); // 0x825731B0
// Each frame: finds the named frames once, moves the state on and keeps the focus on the panel while it's up.
void Class82150178_vf6_helper_82573430(UIManager_B4_34C* info); // 0x82573430
// Moves the state on at the frame reached, playing the next transition.
void UsesStr_GameInfoEntryTransOutDone(UIManager_B4_34C* info, const char16_t* frame); // 0x82573598
// Lets go of the image's resources, texture and asset.
void Class82150178_util_825736A0(UIManager_B4_34C* info); // 0x825736A0

// One row of the party list, 64 bytes on the Xbox; offsets in comments are the Xbox's.
struct UIManager_B4_32C_44
{
    std::string name;              // 0x00, the player's name
    uint64_t xuid = 0;             // 0x20, its XUID
    int32_t isInGame = 0;          // 0x28, set when Class82152810_util_824CB970 fails for its machine: the in-game icon
    int32_t skillGames = 0;        // 0x2C, its TrueSkill games, 0 without a skill
    uint8_t isRanked = 0;          // 0x30, set for a ranked match, which shows the games
    uint8_t isHost = 0;            // 0x31, set when its machine is the host
    uint8_t isGuest = 0;           // 0x32, the guest icon's flag, never set
    uint8_t isBlueprintLocked = 0; // 0x33, "Blue print is locked"
    uint8_t unk34 = 0;
    uint8_t hasGamercard = 0;  // 0x35, "Has Valid Gamercard"
    // 0x38, the voice icon: 0 the speaking one while Common_util_82693B60 holds, else 1 the plain one, 2 muted, 3 none.
    int32_t voiceIcon = 3; // 0x38
};

// The "MultiPlayerMenu_PartyList_c" list (vtable 0x82152810), UIManager_B4::party, 92 bytes on the Xbox: the
// connected party's players.
class UIManager_B4_32C : public XuiClassList
{
public:
    UIManager_B4_32C();           // 0x825787D8, inlined into its CreateInstance
    ~UIManager_B4_32C() override; // 0x825788E8, the deleting form
    int32_t HandleMessage(XuiMessage* message) override;      // XuiClassList_vf1_wrapper
    void vf2() override;                                      // 0x82570EC0, finds the menu
    int32_t vf10(int32_t index, GameListItem* item) override; // 0x82578950
    int32_t vf12() override;                                  // 0x82578AF8, the rows
    virtual bool vf23(); // 0x82578B10, fills the list again and reports whether it changed
    // X boots or locks the party, Y shows the gamer card, the action key mutes or locks the blueprint.
    virtual int32_t vf24(uint32_t index, uint32_t key, int32_t user); // 0x825792C8
    virtual void vf25(ButtonBarLabels* labels); // 0x82579558, the button bar's

    UIManager_B4* menu = nullptr; // 0x1C, the multiplayer menu
    AssetId blueprintIcon = 0;       // 0x20, "multiplayer_blueprinticon"
    AssetId lockedBlueprintIcon = 0; // 0x24, "multiplayer_lockedblueprinticon"
    AssetId guestIcon = 0;           // 0x28, "multiplayer_guesticon"
    AssetId hostIcon = 0;            // 0x2C, "multiplayer_hosticon"
    AssetId voiceIcon = 0;           // 0x30, "multiplayer_voiceicon"
    AssetId voiceSpeakingIcon = 0;   // 0x34, "multiplayer_voicespeakingicon"
    AssetId muteIcon = 0;            // 0x38, "multiplayer_muteicon"
    AssetId inGameIcon = 0;          // 0x3C, "multiplayer_ingameicon"
    AssetId trueSkillIcon = 0;       // 0x40, "multiplayer_trueskillicon"
    std::vector<UIManager_B4_32C_44> rows; // 0x44, the rows
};

int32_t MultiPlayerMenu_PartyList_c_CreateInstance(void* object, void** instance); // 0x8256A208
// The row's voice icon in column 0.
void MultiPlayerMenu_PartyList_c_SetRowStatusIcon(UIManager_B4_32C* list, int32_t index,
                                                  GameListItem* item); // 0x82579230
