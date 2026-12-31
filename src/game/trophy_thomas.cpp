#include "game/trophy_thomas.h"

#include "core/array.h"
#include "core/asset_key.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/string_util.h"
#include "game/boggys_gym.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/frontend.h"
#include "game/game_callback3.h"
#include "game/game_information.h"
#include "game/ingame_view.h"
#include "game/leaderboard.h"
#include "game/level_load.h"
#include "game/level_script.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/world_challenges.h"
#include "game/world_info.h"
#include "game/worlds.h"
#include "libraries/xui.h"

int32_t g_trophySummaryButtonMenus = 0x100; // 0x82D8BEE8, the button menus the summary shows

namespace
{
constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);
constexpr int32_t kTrophyThomasScene = 34;
constexpr uint32_t kMessageNotify = 14;
constexpr int32_t kNotifyFocus = 2;
constexpr int32_t kNotifyFocusMoved = 4;
constexpr int32_t kTitleSize = 80;
constexpr int32_t kCounterSize = 20;
constexpr int32_t kButtonMenus = 4; // when the menus' global is -1
constexpr uint8_t kAnyDatabase = 0xFF;
constexpr int32_t kJiggyPieces = 241; // of the first player's counters, offset 0x3C4
constexpr int32_t kPiecesPerJiggy = 4;
constexpr int32_t kJiggyIcons = 4;
constexpr int32_t kJiggies = 24;
constexpr int32_t kTTPieces = 97;
constexpr int32_t kWorlds = 7; // the toolbar's items: the summary and six worlds
constexpr int32_t kWorldsWithDlc = 8;
constexpr uint32_t kTestTrackChallenges = 0x4000; // g_levelFlagsOverride for an even challenge on the DLC test track
constexpr uint32_t kTestTrackOddChallenges = 0x1000;

// The views.
constexpr int32_t kSummary = 0;
constexpr int32_t kChallenges = 1;
constexpr int32_t kLeaving = 2;
constexpr int32_t kLeft = 3;

// The cues.
constexpr int32_t kStartCue = 0;
constexpr int32_t kBackCue = 1;
constexpr int32_t kMoveCue = 2;

constexpr int32_t kFirstWorld = 2;
constexpr int32_t kActs = 6;
constexpr int32_t kActNameSize = 20;
constexpr int32_t kNoChallenge = -1;
constexpr int32_t kTextSize = 256;
constexpr int32_t kJinjoIcons = 5;
constexpr float kDimmedOpacity = 0.33f;

// The item's columns.
constexpr int32_t kColumnName = 1;
constexpr int32_t kColumnValue = 2;
constexpr int32_t kColumnNameWon = 3;
constexpr int32_t kColumnValueWon = 4;
constexpr int32_t kColumnNote = 5;
constexpr int32_t kColumnJiggy = 6;
constexpr int32_t kColumnTT = 7;

bool FlagSet(uint32_t flag)
{
    const ProfileVolatileData* const flags = g_session.players[0]->flags;
    return flag && (flags->data[flag >> 3] & (1u << (flag & 7)));
}

const WorldChallengesAct& RowAct(const TrophyThomas_ListChallenges* list, const TrophyThomasRow& row)
{
    return g_worldChallenges[list->world]->acts[row.act];
}

// The header's icon for a type 3 entry: its jinjoCounter is the jinjo's letter, 'C' blue to 'H' yellow.
const AssetId* JinjoIcon(const TrophyThomas_ListChallenges* list, int32_t kind)
{
    switch (kind)
    {
    case 'C':
        return &list->blueJinjoIcon;
    case 'D':
        return &list->greenJinjoIcon;
    case 'E':
        return &list->orangeJinjoIcon;
    case 'F':
        return &list->pinkJinjoIcon;
    case 'G':
        return &list->redJinjoIcon;
    case 'H':
        return &list->yellowJinjoIcon;
    default:
        return &list->replayIcon;
    }
}

Profile* ScenePlayer(const UIScene* scene)
{
    return scene->userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

int32_t MenusOr(int32_t menus)
{
    return menus == -1 ? kButtonMenus : menus;
}

// Swaps the button menus shown for the ones given, when they differ.
void ShowMenus(TrophyThomas* scene, Profile* player, int32_t menus)
{
    if (scene->buttonMenus == menus)
        return;
    IngameView_HideButtonMenu(player, scene->buttonMenus, 0);
    scene->buttonMenus = menus;
    IngameView_ShowButtonMenu(player, menus);
}

template <typename Object>
int32_t CreateObject(void* object, void** instance, Object* created)
{
    *instance = nullptr;
    if (!created)
        return kEOutOfMemory;
    created->object = object;
    *instance = created;
    return 0;
}

template <typename List>
List* ListFromHandle(void* object, void*& found, void*& base, const char16_t* name)
{
    if (!found)
    {
        found = XuiFindClass(name);
        base = XuiFindClass(u"XuiList");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<List*>(instance);
}
} // namespace

void* g_ttChallengeListClass;    // 0x82E10848
void* g_ttChallengeXuiListClass; // 0x82E10844
void* g_ttToolBarListClass;      // 0x82E10840
void* g_ttToolBarXuiListClass;   // 0x82E1083C
void* g_trophyThomasClass;       // 0x82E10850
void* g_trophyThomasSceneClass;  // 0x82E1084C

// 0x825D50E0
int32_t TrophyThomas_c_CreateInstance(void* object, void** instance)
{
    return CreateObject(object, instance, new TrophyThomas());
}

// 0x825D5160. A focus notify plays the move cue once the scene's shown; a focus move goes to the list helper.
int32_t TrophyThomas::ProcessMessage(XuiMessage* message)
{
    if (message->id == kMessageNotify)
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        if (notify->kind == kNotifyFocus)
        {
            if (hadSelectionChange)
                Audio_PlayCueFromTable(g_frontendSounds, kMoveCue);
            return 0;
        }
        if (notify->kind == kNotifyFocusMoved)
            return TrophyThomas_c_OnSelectionChanged(this, notify->source, static_cast<const int32_t*>(notify->payload),
                                            &message->isHandled);
    }
    return UIScene::ProcessMessage(message);
}

// 0x825D52F0. Opens the loctext and reads the summary's title.
TrophyThomas::TrophyThomas() : UIScene(kTrophyThomasScene)
{
    AssetId id = 0;
    NamedAssets_Find("showdowntown_loctext", &id);
    LocTextReader_Open(&texts, &id, "showdowntown");
    LocTextReader_Get(&texts, "trophythomas_summarytitle", summaryTitle, kTitleSize, 1);
    skipsDisabledControls = 1;
}

// 0x825D53B0 is TrophyThomas's deleting dtor: the body below, then Mem_Free.
// 0x825D5400
TrophyThomas::~TrophyThomas()
{
    if (texts.data)
    {
        Asset_Release(texts.data);
        texts.data = nullptr;
    }
    if (settings)
        Asset_Release(settings);
}

// 0x825D5468. The toolbar lists the DLC test track's world too once g_loadedDlcCount is above 0.
int32_t TrophyThomas::OnInit(const void*)
{
    XuiElementGetChildById(object, u"challengeList", &challengeList);
    XuiElementGetChildById(object, u"toolBarList", &toolBarList);
    XuiElementGetChildById(object, u"titleText", &titleText);
    XuiElementGetChildById(object, u"backButton", &backButton);
    XuiElementGetChildById(object, u"leftButton", &leftButton);
    XuiElementGetChildById(object, u"rightButton", &rightButton);
    XuiElementGetChildById(object, u"jiggyCounterScore", &jiggyCounterScore);
    XuiElementGetChildById(object, u"jiggyIcon0", &jiggyIcons[0]);
    XuiElementGetChildById(object, u"jiggyIcon1", &jiggyIcons[1]);
    XuiElementGetChildById(object, u"jiggyIcon2", &jiggyIcons[2]);
    XuiElementGetChildById(object, u"jiggyIcon3", &jiggyIcons[3]);
    XuiElementGetChildById(object, u"ttChallengeScore", &challengeScore);
    XuiElementGetChildById(object, u"ttHeadIcon", &headIcon);
    AssetId id = 0;
    settings = NamedAssets_Find("showdowntownsettings_trophythomas", &id) ? Asset_Get(&id, 0) : nullptr;
    usesSceneStacks = 1;
    unk1F0 = 1;
    challengeListControl = ListFromHandle<TrophyThomas_ListChallenges>(challengeList, g_ttChallengeListClass, g_ttChallengeXuiListClass,
                                                         u"TrophyThomas_ListChallenges");
    TrophyThomas_ListChallenges_BuildRows(challengeListControl);
    toolBarListControl = ListFromHandle<TrophyThomas_ListToolBar>(toolBarList, g_ttToolBarListClass, g_ttToolBarXuiListClass,
                                                      u"TrophyThomas_ListToolBar");
    toolBarListControl->itemCount = g_loadedDlcCount > 0 ? kWorldsWithDlc : kWorlds;
    XuiClassList_InsertItemsAtTop(toolBarListControl, toolBarListControl->itemCount);
    XuiList_SetCurrentItem(challengeListControl->object, 1);
    Profile* const player = ScenePlayer(this);
    buttonMenus = MenusOr(g_minigameButtonMenus);
    IngameView_ShowButtonMenu(player, buttonMenus);
    TrophyThomas_c_SetView(this, kSummary);
    return 1;
}

// 0x825D5700. Back leaves; left and right move along the toolbar, between the summary and the worlds; a won
// challenge starts, any other plays Thomas's dialog.
int32_t TrophyThomas::OnPressing(void* source, int32_t, uint8_t)
{
    if (source == backButton)
    {
        Audio_PlayCueFromTable(g_frontendSounds, kBackCue);
        view = kLeaving;
        return 0;
    }
    if (source == leftButton)
    {
        const int32_t current = XuiList_GetCurrentItem(toolBarList);
        if (current > 0)
            XuiList_SetCurrentItem(toolBarList, current - 1);
        if (current == 1)
            TrophyThomas_c_SetView(this, kSummary);
        return 0;
    }
    if (source == rightButton)
    {
        const int32_t current = XuiList_GetCurrentItem(toolBarList);
        if (current < static_cast<int32_t>(XuiList_GetItemCount(toolBarList)) - 1)
            XuiList_SetCurrentItem(toolBarList, current + 1);
        if (current == 0)
            TrophyThomas_c_SetView(this, kChallenges);
        return 0;
    }
    if (source != challengeList || view != kChallenges)
        return 0;
    const TrophyThomasRow& row = challengeListControl->rows[XuiList_GetCurrentItem(challengeList)];
    if (row.isPlayable)
    {
        TrophyThomas_c_StartChallenge(this, &row);
        Audio_PlayCueFromTable(g_frontendSounds, kStartCue);
    }
    else
    {
        Audio_PlayCueFromTable(g_frontendSounds, kBackCue);
        if (settings)
            UIScene_QueueDialog(this, reinterpret_cast<const AssetId*>(static_cast<const uint8_t*>(settings) + 8));
    }
    return 1;
}

// 0x825D5870. The Xbox also looks the player up when the challenge moves, and drops it.
int32_t TrophyThomas_c_OnSelectionChanged(TrophyThomas* scene, void* source, const int32_t* move, int32_t* handled)
{
    TrophyThomas_ListChallenges* const list = scene->challengeListControl;
    if (source == scene->challengeList)
    {
        if (XuiClassList_MoveToEnabledItem(list, move) && !list->isMovingCurrent)
            Audio_PlayCueFromTable(g_frontendSounds, kMoveCue);
        TrophyThomas_ListChallenges_RefreshAllIcons(list);
    }
    else if (source == scene->toolBarList && move[0] != move[1])
    {
        if (move[0])
        {
            list->world = XuiList_GetCurrentItem(scene->toolBarListControl->object) + 1;
            const Array* const items = list->listItems;
            const int32_t count = static_cast<int32_t>((items->end - items->begin) / items->elementSize);
            if (count > 0)
                XuiList_DeleteItems(list->object, 0, count);
            TrophyThomas_ListChallenges_BuildRows(list);
            XuiList_SetCurrentItem(list->object, 1);
            XuiElement_FocusForUser(scene->challengeList, scene->userIndex);
            scene->refocusesChallenges = 1;
            const uint32_t flag = kStatsPageFlags[list->world];
            XuiTextElement_SetText(scene->titleText, FlagSet(flag) ? g_worldChallenges[list->world]->worldName : u"???");
        }
        Audio_PlayCueFromTable(g_frontendSounds, kMoveCue);
        XuiClassList_MoveToEnabledItem(scene->toolBarListControl, move);
    }
    *handled = 1;
    return 0;
}

// 0x825D5A38. Leaving hides the menus and the full viewport; after a world change the challenges take focus again.
void TrophyThomas::Update(float)
{
    if (view == kLeft)
        return;
    if (view == kLeaving)
    {
        Profile* const player = ScenePlayer(this);
        IngameView_HideButtonMenu(player, buttonMenus, 0);
        IngameView_HideFullViewport(g_app->layoutStack, player);
        view = kLeft;
    }
    else if (refocusesChallenges)
    {
        refocusesChallenges = 0;
        XuiList_SetCurrentItem(challengeListControl->object, 1);
        XuiElement_FocusForUser(challengeList, userIndex);
    }
}

// 0x825D5B08. The summary counts the first player's jiggy pieces: whole jiggies of 24, the pieces of 97, and the
// icon of the jiggy in progress.
void TrophyThomas_c_SetView(TrophyThomas* scene, int32_t view)
{
    Profile* const player = ScenePlayer(scene);
    if (view == kSummary)
    {
        scene->usesSceneStacks = 1;
        XuiElement_FocusForUser(scene->object, scene->userIndex);
        XuiElementSetShow(scene->challengeList, 0);
        XuiElementSetShow(scene->challengeScore, 1);
        XuiElementSetShow(scene->jiggyCounterScore, 1);
        const int32_t pieces = g_session.players[0]->counters[kJiggyPieces];
        char16_t jiggies[kCounterSize];
        WString_Printf(jiggies, kCounterSize, u"(%d/%d)", pieces / kPiecesPerJiggy, kJiggies);
        XuiTextElement_SetText(scene->jiggyCounterScore, jiggies);
        char16_t tt[kCounterSize];
        WString_Printf(tt, kCounterSize, u"(%d/%d)", pieces, kTTPieces);
        XuiTextElement_SetText(scene->challengeScore, tt);
        const int32_t inProgress = pieces % kPiecesPerJiggy;
        for (int32_t i = 0; i < kJiggyIcons; ++i)
            XuiElementSetShow(scene->jiggyIcons[i], i == inProgress);
        XuiElementSetShow(scene->headIcon, 1);
        XuiTextElement_SetText(scene->titleText, scene->summaryTitle);
        ShowMenus(scene, player, MenusOr(g_trophySummaryButtonMenus));
        FullButtonMenu_SetALabel(player, "");
        FullButtonMenu_SetBLabel(player, "back");
    }
    else if (view == kChallenges)
    {
        XuiElementSetShow(scene->challengeList, 1);
        XuiElementSetShow(scene->challengeScore, 0);
        XuiElementSetShow(scene->jiggyCounterScore, 0);
        for (void* const icon : scene->jiggyIcons)
            XuiElementSetShow(icon, 0);
        XuiElementSetShow(scene->headIcon, 0);
        ShowMenus(scene, player, MenusOr(g_minigameButtonMenus));
        FullButtonMenu_SetALabel(player, "startchal");
        FullButtonMenu_SetBLabel(player, "back");
        FullButtonMenu_SetYLabel(player, "");
        XuiList_SetCurrentItem(scene->challengeListControl->object, 1);
    }
    scene->view = view;
}

// 0x825D5D88. A challenge on the DLC test track picks its flag set by whether it's even.
void TrophyThomas_c_StartChallenge(TrophyThomas* scene, const TrophyThomasRow* row)
{
    const WorldChallenge& challenge = RowAct(scene->challengeListControl, *row).challenges[row->challenge];
    if (!challenge.challengeAsset)
        return;
    const LevelScript* const script = Level_CurrentScript();
    Level_StartOrLoadChallenge(&challenge.challengeAsset, &challenge.levelAsset, g_uiWorld,
                                       script ? script->isReplay : 0);
    if (Movie_SameAsset(&g_dlcTestTrackLevelId, &challenge.levelAsset))
        g_levelFlagsOverride = row->challenge % 2 == 0 ? kTestTrackChallenges : kTestTrackOddChallenges;
}

// 0x82543350. In the current world, with handles taken, the first player's entity starts it; otherwise the
// world loads with it. Nonzero once it's pending.
int32_t Level_StartOrLoadChallenge(const AssetId* challenge, const uint32_t* world,
                                           GameWorld* current, uint8_t ignoreHandles)
{
    if (Movie_SameAsset(current, world) && !ignoreHandles)
    {
        const Profile* const first = g_session.players[0];
        if (!first || first->isAI)
            return 0;
        const uint32_t pad = static_cast<uint32_t>(first->padIndex);
        Entity* const entity = pad < 4 ? current->players[pad].entity : nullptr;
        if (!entity)
            return 0;
        g_pendingLevelLoad.challenge = *challenge;
        g_showsFinishedGame = 0;
        g_pendingLevelLoad.world = *world;
        Entity_ArriveForPendingChallenge(entity);
        return 1;
    }
    Level_LeaveForScene(world, current, 0, nullptr);
    g_pendingLevelLoad.challenge = *challenge;
    g_showsFinishedGame = 0;
    g_pendingLevelLoad.world = *world;
    return 1;
}

// 0x825D5E70
int32_t UIScene_QueueDialog(UIScene* scene, const AssetId* dialog)
{
    RingQueueHolder* const queue = scene->app->activeWorld->level->dialogQueue;
    if (!*dialog)
        return 0;
    AssetKey key(*dialog);
    if (!FileManager_Contains(&key, kAnyDatabase))
        return 0;
    return Dialog_QueueAsset(queue, dialog, nullptr, ScenePlayer(scene), "", 1, nullptr, 0, nullptr, 0, 0, 0,
                                0) != 0;
}

// 0x825D5270
int32_t TrophyThomas_ListToolBar_CreateInstance(void* object, void** instance)
{
    return CreateObject(object, instance, new TrophyThomas_ListToolBar());
}

// 0x825D68D8
TrophyThomas_ListToolBar::~TrophyThomas_ListToolBar()
{
    itemCount = 0;
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t TrophyThomas_ListToolBar::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x825D6938. The summary's "earthicon", then each world's "worldicon_" asset where there's one.
int32_t TrophyThomas_ListToolBar::FillItem(int32_t index, GameListItem* item)
{
    char name[64];
    const char* key = "earthicon";
    if (index)
    {
        String_Printf(name, sizeof(name), "worldicon_%s", g_worldInfo[index + 1].name);
        key = name;
    }
    AssetId icon = 0;
    if (NamedAssets_Find(key, &icon))
        ListItem_SetImageAsset(item, 0, &icon);
    return 1;
}

// 0x82CC58A8, shared
int32_t TrophyThomas_ListToolBar::GetItemCount()
{
    return itemCount;
}

// 0x825D69C8
void TrophyThomas_c_RegisterClasses()
{
    const auto registerClass = [](const char16_t* name, const char16_t* base, int32_t (*create)(void*, void**),
                                  int32_t (*destroy)(void*)) {
        XuiClassInfo info{};
        info.name = name;
        info.baseName = base;
        info.objectProc = XuiCpp_ObjectProc;
        info.create = create;
        info.destroy = destroy;
        void* handle = nullptr;
        XuiRegisterClass(&info, &handle);
    };
    registerClass(u"TrophyThomas_c", u"XuiScene", TrophyThomas_c_CreateInstance, XuiCppScene_DestroyInstance);
    g_trophyThomasClass = XuiFindClass(u"TrophyThomas_c");
    g_trophyThomasSceneClass = XuiFindClass(u"XuiScene");
    registerClass(u"TrophyThomas_ListChallenges", u"XuiList", TrophyThomas_ListChallenges_CreateInstance,
                  XuiCppList_DestroyInstance);
    g_ttChallengeListClass = XuiFindClass(u"TrophyThomas_ListChallenges");
    g_ttChallengeXuiListClass = XuiFindClass(u"XuiList");
    registerClass(u"TrophyThomas_ListToolBar", u"XuiList", TrophyThomas_ListToolBar_CreateInstance,
                  XuiCppList_DestroyInstance);
    g_ttToolBarListClass = XuiFindClass(u"TrophyThomas_ListToolBar");
    g_ttToolBarXuiListClass = XuiFindClass(u"XuiList");
}

// 0x825D51F0
int32_t TrophyThomas_ListChallenges_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new TrophyThomas_ListChallenges();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x825D5F48. The rows are left as they are until BuildRows.
TrophyThomas_ListChallenges::TrophyThomas_ListChallenges()
{
    static const char* const kActKeys[kActs] = {"act1", "act2", "act3", "act4", "act5", "act6"};
    world = kFirstWorld;
    rowCount = 0;
    NamedAssets_Find("bluejinjoicon", &blueJinjoIcon);
    NamedAssets_Find("greenjinjoicon", &greenJinjoIcon);
    NamedAssets_Find("orangejinjoicon", &orangeJinjoIcon);
    NamedAssets_Find("pinkjinjoicon", &pinkJinjoIcon);
    NamedAssets_Find("redjinjoicon", &redJinjoIcon);
    NamedAssets_Find("whitejinjoicon", &whiteJinjoIcon);
    NamedAssets_Find("yellowjinjoicon", &yellowJinjoIcon);
    NamedAssets_Find("noteicon", &noteIcon);
    NamedAssets_Find("jiggyicon", &jiggyIcon);
    NamedAssets_Find("tticon", &ttIcon);
    NamedAssets_Find("leaderboards_replayicon", &replayIcon);
    for (int32_t i = 0; i < kActs; ++i)
        GameText_GetChallenge(kActKeys[i], actNames[i], kActNameSize, 1);
}

// 0x825D60D8 is the deleting form: it clears the row count, then the base's destructor and Mem_Free.
TrophyThomas_ListChallenges::~TrophyThomas_ListChallenges()
{
    rowCount = 0;
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t TrophyThomas_ListChallenges::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x825D6270. A header shows its act and its jinjos and is disabled. A challenge of an act whose flag is set
// shows its name and, once played, its best score with what it won; the Xbox prints up to 2048 into the 256.
int32_t TrophyThomas_ListChallenges::FillItem(int32_t index, GameListItem* item)
{
    char16_t text[kTextSize] = {};
    TrophyThomasRow& row = rows[index];
    const int32_t act = row.act;
    if (row.isHeader)
    {
        ListItem_SetText(item, 0, actNames[act]);
        ListItem_SetText(item, 1, u"");
        ListItem_SetText(item, 2, u"");
        const WorldChallengesAct& acts = RowAct(this, row);
        for (int32_t j = 0; j < acts.extraCount; ++j)
        {
            ListItem_SetImageAsset(item, j, JinjoIcon(this, acts.extras[j].jinjoCounter));
            TrophyThomas_ListChallenges_RefreshIcon(this, index, j);
        }
        ListItem_SetEnabled(item, 0);
        XuiList_SetItemEnabled(object, index, 0);
        row.isPlayable = 0;
        return 1;
    }

    row.isPlayable = 0;
    const WorldChallenge& challenge = RowAct(this, row).challenges[row.challenge];
    const int32_t first = kWorldFirstActFlags[world];
    ListItem_SetText(item, 0, u"");
    if (!first || !FlagSet(static_cast<uint32_t>(first + act)))
    {
        ListItem_SetText(item, kColumnName, u"");
        ListItem_SetText(item, kColumnNameWon, u"???");
        return 1;
    }

    const bool won = FlagSet(static_cast<uint32_t>(challenge.jiggyFlag));
    ListItem_SetText(item, won ? kColumnNameWon : kColumnName, u"");
    ListItem_SetText(item, won ? kColumnName : kColumnNameWon, challenge.name);
    if (challenge.challengeAsset)
    {
        if (FlagSet(static_cast<uint32_t>(challenge.noteFlag)))
        {
            const int32_t value = g_session.players[0]->counters[challenge.bestCounter];
            if (challenge.scoreKind)
            {
                WString_Printf(text, kTextSize, u"%d", value);
            }
            else
            {
                char time[2048] = {};
                String_AppendTimeMinSec(time, sizeof(time), static_cast<float>(value) * 0.0001f, 0);
                WString_Printf(text, kTextSize, u"%hs", time);
            }
            ListItem_SetImageAsset(item, kColumnNote, &noteIcon);
        }
        if (FlagSet(static_cast<uint32_t>(challenge.jiggyFlag)))
            ListItem_SetImageAsset(item, kColumnJiggy, &jiggyIcon);
        if (FlagSet(static_cast<uint32_t>(challenge.trophyFlag)))
            ListItem_SetImageAsset(item, kColumnTT, &ttIcon);
        row.isPlayable = FlagSet(static_cast<uint32_t>(challenge.jiggyFlag)) ? 1 : 0;
    }
    if (FlagSet(static_cast<uint32_t>(challenge.jiggyFlag)))
    {
        ListItem_SetText(item, kColumnValue, text);
        ListItem_SetText(item, kColumnValueWon, u"");
    }
    else
    {
        ListItem_SetText(item, kColumnValue, u"");
        ListItem_SetText(item, kColumnValueWon, text);
    }
    return 1;
}

// 0x825D68D0
int32_t TrophyThomas_ListChallenges::GetItemCount()
{
    return rowCount;
}

// 0x825D6138
void TrophyThomas_ListChallenges_BuildRows(TrophyThomas_ListChallenges* list)
{
    list->rowCount = 0;
    const int32_t acts = g_worldChallenges[list->world]->actCount;
    for (int32_t act = 0; act < acts; ++act)
    {
        TrophyThomasRow& header = list->rows[list->rowCount++];
        header.isHeader = 1;
        header.isPlayable = 0;
        header.act = act;
        header.challenge = kNoChallenge;
        const int32_t challenges = g_worldChallenges[list->world]->acts[act].challengeCount;
        for (int32_t i = 0; i < challenges; ++i)
        {
            TrophyThomasRow& row = list->rows[list->rowCount++];
            row.isHeader = 0;
            row.isPlayable = 0;
            row.act = act;
            row.challenge = i;
        }
    }
    XuiClassList_InsertItemsAtTop(list, list->rowCount);
}

// 0x825D6740
void TrophyThomas_ListChallenges_RefreshAllIcons(TrophyThomas_ListChallenges* list)
{
    for (int32_t index = 0; index < list->rowCount; ++index)
    {
        const TrophyThomasRow& row = list->rows[index];
        if (!row.isHeader)
            continue;
        const int32_t extras = RowAct(list, row).extraCount;
        for (int32_t j = 0; j < extras; ++j)
            TrophyThomas_ListChallenges_RefreshIcon(list, index, j);
    }
}

// 0x825D67E0. The Xbox's table names five icons and reads on past them for a sixth entry; the port finds none.
void TrophyThomas_ListChallenges_RefreshIcon(TrophyThomas_ListChallenges* list, int32_t index, int32_t extra)
{
    static const char16_t* const kIconIds[kJinjoIcons] = {u"jinjo1Icon", u"jinjo2Icon", u"jinjo3Icon",
                                                          u"jinjo4Icon", u"jinjo5Icon"};
    void* visual = nullptr;
    if (XuiControlGetVisual(XuiList_GetItemControl(list->object, index), &visual) != 0)
        return;
    void* icon = nullptr;
    if (extra < kJinjoIcons)
        XuiElementGetChildById(visual, kIconIds[extra], &icon);
    const WorldChallengeExtra& entry = RowAct(list, list->rows[index]).extras[extra];
    XuiElementSetOpacity(icon, FlagSet(static_cast<uint32_t>(entry.wonFlag)) ? 1.0f : kDimmedOpacity);
}
