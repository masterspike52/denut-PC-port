#include "game/coop_results.h"

#include "core/string_util.h"
#include "game/level_script.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kCoopResultsScene = 88;
constexpr uint8_t kSharedSlot = 255;
constexpr int32_t kRows = 2;
constexpr int32_t kTextSize = 256;
constexpr int32_t kBarA = 2; // the bar ButtonBar_Open opens with only A

// The frontend or active world's level script, else the current one.
const LevelScript* Script()
{
    GameWorld* const world = g_uiWorld ? g_uiWorld
                                                    : (g_currentWorldSlot ? g_currentWorldSlot->world : nullptr);
    if (!world)
        return Level_CurrentScript();
    // The Xbox reads a world with no level at offset 0x1D0.
    return world->level ? &world->level->script : nullptr;
}

bool ScriptPaused()
{
    const LevelScript* const script = Script();
    return script && script->isReplay;
}
} // namespace

void* g_coopResultsClass;                   // 0x82E10314
void* g_coopResultsBaseClass;               // 0x82E10310
void* g_coopResultsListClass;               // 0x82E1030C
void* g_coopResultsListBaseClass;           // 0x82E10308
uint32_t g_coopResultsButtonBar = kNoScene; // 0x82D8BC04

// 0x82566FB8
int32_t MultiPlayerCoopResults_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new MultiPlayerCoopResults();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

MultiPlayerCoopResults::MultiPlayerCoopResults() : UIScene(kCoopResultsScene) {}

// 0x82567048
int32_t MultiPlayerCoopResults_List_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerCoopResults_List();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x825670C8 is the deleting form: UIScene's destructor and Mem_Free.
MultiPlayerCoopResults::~MultiPlayerCoopResults() = default;

// 0x82567120
void MultiPlayerCoopResults::OnDestroy()
{
    if (g_coopResultsButtonBar != kNoScene)
    {
        const uint32_t bar = g_coopResultsButtonBar;
        App_CloseScene(g_app, &bar, 1);
        g_coopResultsButtonBar = kNoScene;
    }
}

// 0x82567178. Fills the two team rows, shows the first trophy and labels A "continue" on a bar it opens unless the
// script is paused.
int32_t MultiPlayerCoopResults::OnInit(const void*)
{
    XuiElementGetChildById(object, u"titleText", &titleText);
    XuiElementGetChildById(object, u"trophyTeam1", &trophyTeam1);
    XuiElementGetChildById(object, u"trophyTeam2", &trophyTeam2);
    XuiElementGetChildById(object, u"coopResultsList", &resultsListElement);
    XuiElementGetChildById(object, u"aButton", &aButton);
    usesSceneStacks = 1;
    owner = userIndex == kSharedSlot ? g_session.players[0] : Profile_FindLocal(userIndex);
    if (!g_coopResultsListClass)
    {
        g_coopResultsListClass = XuiFindClass(u"MultiPlayerCoopResults_List");
        g_coopResultsListBaseClass = XuiFindClass(u"XuiList");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(resultsListElement, &instance);
    resultsList = static_cast<MultiPlayerCoopResults_List*>(instance);
    resultsList->itemCount = kRows;
    XuiClassList_InsertItemsAtTop(resultsList, kRows);

    char16_t text[kTextSize];
    LocTextReader_Get(&g_multiplayerText, "coopresults_tablecaption", text, kTextSize, 1);
    XuiTextElement_SetText(titleText, text);
    XuiElementSetShow(trophyTeam1, 1);

    if (g_coopResultsButtonBar == kNoScene && !ScriptPaused())
    {
        g_coopResultsButtonBar = ButtonBar_Open(owner, kBarA, 1);
        ButtonBar_SetAllLabels(g_coopResultsButtonBar, "", "", "", "", "", "", "");
    }
    ButtonBar_SetAllLabels(g_coopResultsButtonBar, "continue", "", "", "", "", "", "");
    return 1;
}

// 0x825673A0. A closes it and its child while the script isn't paused.
int32_t MultiPlayerCoopResults::OnPressing(void* source, int32_t, uint8_t)
{
    if (!ScriptPaused() && source == aButton)
    {
        UIScene_CloseChildScene(this);
        App_CloseScene(app, &sceneId, 1);
    }
    return 1;
}

// 0x82567458 is the deleting form: the base's destructor and Mem_Free.
MultiPlayerCoopResults_List::~MultiPlayerCoopResults_List() = default;

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t MultiPlayerCoopResults_List::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x825674B0. Placeholder rows: "1", "Team 1", "100" and "2", "Team 2", "50".
int32_t MultiPlayerCoopResults_List::FillItem(int32_t index, GameListItem* item)
{
    const int32_t team = index ? 1 : 0;
    const int32_t score = index ? 50 : 100;
    char16_t text[kTextSize] = {};
    ListItem_SetText(item, 1, index ? u"Team 2" : u"Team 1");
    WString_Printf(text, kTextSize, u"%d", score);
    ListItem_SetText(item, 2, text);
    WString_Printf(text, kTextSize, u"%d", team + 1);
    ListItem_SetText(item, 0, text);
    return 1;
}

// 0x82CC58A8, shared
int32_t MultiPlayerCoopResults_List::GetItemCount()
{
    return itemCount;
}

// 0x825675D8
void MultiPlayerCoopResults_RegisterClasses()
{
    XuiClassInfo info{};
    info.name = u"MultiPlayerCoopResults";
    info.baseName = u"XuiScene";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = MultiPlayerCoopResults_CreateInstance;
    info.destroy = XuiCppScene_DestroyInstance;
    void* handle = nullptr;
    XuiRegisterClass(&info, &handle);
    g_coopResultsClass = XuiFindClass(u"MultiPlayerCoopResults");
    g_coopResultsBaseClass = XuiFindClass(u"XuiScene");

    info = XuiClassInfo{};
    info.name = u"MultiPlayerCoopResults_List";
    info.baseName = u"XuiList";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = MultiPlayerCoopResults_List_CreateInstance;
    info.destroy = XuiCppList_DestroyInstance;
    XuiRegisterClass(&info, &handle);
    g_coopResultsListClass = XuiFindClass(u"MultiPlayerCoopResults_List");
    g_coopResultsListBaseClass = XuiFindClass(u"XuiList");
}
