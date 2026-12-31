#include "game/list_msg_box.h"

#include <cstring>

#include "core/array.h"
#include "game/loading_screen.h"
#include "game/profiles.h"
#include "game/session.h"
#include "libraries/xui.h"

void* g_listMsgBoxListBaseClass; // 0x82E10744
void* g_listMsgBoxListClass;     // 0x82E10748
void* g_listMsgBoxBaseClass;     // 0x82E1074C
void* g_listMsgBoxClass;         // 0x82E10750

namespace
{
constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);
constexpr int32_t kListMsgBoxScene = 7;
constexpr int32_t kFrontendListMsgBoxScene = 82;
constexpr uint32_t kMessageNotify = 14;
constexpr int32_t kNotifyFocusMoved = 4;
constexpr int32_t kNoItem = -1;
constexpr int32_t kNoItemPicked = -2; // what the wrap buttons hand the callback
constexpr int32_t kItemTextSize = 2048;
constexpr int32_t kAllButtonMenus = 0xFFE;
// The buttons the callback hears of.
constexpr int32_t kButtonA = 0;
constexpr int32_t kButtonB = 1;
constexpr int32_t kButtonX = 2;
constexpr int32_t kButtonY = 3;
constexpr int32_t kWrappedToLast = 4;
constexpr int32_t kWrappedToFirst = 5;
// The g_frontendSounds cues.
constexpr int32_t kSelectCue = 0;
constexpr int32_t kBackCue = 1;
constexpr int32_t kMoveCue = 2;

Profile* ScenePlayer(const UIScene* scene)
{
    return scene->userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

ListMsgBox_List* ListFromHandle(void* object)
{
    if (!g_listMsgBoxListClass)
    {
        g_listMsgBoxListClass = XuiFindClass(u"ListMsgBox_List_c");
        g_listMsgBoxListBaseClass = XuiFindClass(u"XuiList");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<ListMsgBox_List*>(instance);
}

// 0x825C25A8. Plays the move cue, and tells the callback when the current item wraps round the list's end.
int32_t ListMsgBox_OnSelectionChanged(ListMsgBox* box, void* source)
{
    int32_t close = 0;
    if (source == box->mainList)
    {
        const int32_t current = XuiList_GetCurrentItem(box->mainList);
        if (current != kNoItem && !box->muteCount)
            Audio_PlayCueFromTable(g_frontendSounds, kMoveCue);
        Profile* const player = ScenePlayer(box);
        ListMsgBox_List* const list = ListFromHandle(box->mainList);
        if (current == 0 && box->previousItem == list->GetItemCount() - 1)
        {
            if (box->callback)
                close = box->callback(box->context, kWrappedToFirst, kNoItemPicked, player);
        }
        else if (current == list->GetItemCount() - 1 && box->previousItem == 0)
        {
            if (box->callback)
                close = box->callback(box->context, kWrappedToLast, kNoItemPicked, player);
        }
        box->previousItem = current;
    }
    if (!box->hadSelectionChange)
        box->hadSelectionChange = 1;
    if (close)
        box->Close();
    return 0;
}

template <typename Scene>
int32_t CreateScene(void* object, void** instance, Scene* scene)
{
    *instance = nullptr;
    if (!scene)
        return kEOutOfMemory;
    scene->object = object;
    *instance = scene;
    return 0;
}
} // namespace

// 0x825C2138 is ListMsgBox's deleting dtor: UIScene's destructor, then Mem_Free.

// 0x825C1F70
int32_t ListMsgBox::ProcessMessage(XuiMessage* message)
{
    if (message->id == kMessageNotify)
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        if (notify->kind == kNotifyFocusMoved)
            return ListMsgBox_OnSelectionChanged(this, notify->source);
    }
    return UIScene::ProcessMessage(message);
}

// 0x825C2190. Sets the text, the button labels and the callbacks, then fills the list afresh.
int32_t ListMsgBox::OnInit(const void* data)
{
    const auto& params = *static_cast<const ListMsgBoxParams*>(data);
    XuiElementGetChildById(object, u"buttonCancel", &cancelButton);
    XuiElementGetChildById(object, u"buttonX", &xButton);
    XuiElementGetChildById(object, u"buttonY", &yButton);
    XuiElementGetChildById(object, u"mainList", &mainList);
    XuiElementGetChildById(object, u"titleText", &titleText);
    usesSceneStacks = 1;
    Profile* const player = ScenePlayer(this);
    XuiTextElement_SetText(titleText, params.text);
    callback = params.callback;
    context = params.context;
    FullButtonMenu_ClearAllTexts(player);
    FullButtonMenu_SetALabel(player, params.buttonLabels[0]);
    FullButtonMenu_SetBLabel(player, params.buttonLabels[1]);
    FullButtonMenu_SetXLabel(player, params.buttonLabels[2]);
    FullButtonMenu_SetYLabel(player, params.buttonLabels[3]);
    ListMsgBox_List* const list = ListFromHandle(mainList);
    if (list->itemCount)
    {
        const Array* const items = list->listItems;
        const int32_t count = static_cast<int32_t>((items->end - items->begin) / items->elementSize);
        if (count > 0)
            XuiList_DeleteItems(list->object, 0, count);
    }
    list->itemText = params.itemText;
    list->context = context;
    list->player = player;
    list->itemCount = params.itemCount;
    if (params.itemCount > 0)
        XuiClassList_InsertItemsAtTop(list, params.itemCount);
    XuiList_SetCurrentItem(list->object, params.firstItem);
    return 1;
}

// 0x825C2358
void ListMsgBox::Update(float)
{
    if (closesNextFrame)
    {
        closesNextFrame = 0;
        Close();
    }
}

// 0x825C2378. B, X, Y or an item hands the callback its button; a nonzero answer closes the box.
int32_t ListMsgBox::OnPressing(void* source, int32_t, uint8_t)
{
    Profile* const player = ScenePlayer(this);
    if (source == cancelButton)
    {
        const int32_t close = callback ? callback(context, kButtonB, kNoItem, player) : 1;
        Audio_PlayCueFromTable(g_frontendSounds, kBackCue);
        if (!close)
            return 1;
        if (sceneIndex != kListMsgBoxScene)
            closesNextFrame = 1;
        else
            Close();
        return 1;
    }
    int32_t button;
    int32_t cue = kBackCue;
    if (source == xButton)
    {
        button = kButtonX;
    }
    else if (source == yButton)
    {
        button = kButtonY;
    }
    else if (source == mainList)
    {
        button = kButtonA;
        cue = kSelectCue;
    }
    else
    {
        return 0;
    }
    const int32_t current = XuiList_GetCurrentItem(mainList);
    if (button == kButtonA && current == kNoItem)
        return 1;
    const int32_t close = callback ? callback(context, button, current, player) : 1;
    Audio_PlayCueFromTable(g_frontendSounds, cue);
    if (close)
        Close();
    return 1;
}

// 0x825C2508. Scene 7 goes through its view; the frontend one closes itself and its button bar.
void ListMsgBox::Close()
{
    Profile* const player = ScenePlayer(this);
    if (sceneIndex == kListMsgBoxScene)
    {
        IngameView_CloseListMsgBox(player, 0);
        return;
    }
    uint32_t id = sceneId;
    App_CloseScene(g_app, &id, 1);
    IngameView_HideButtonMenu(player, kAllButtonMenus, 1);
}

// 0x825C2730
ListMsgBox_List::~ListMsgBox_List()
{
    itemCount = 0;
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t ListMsgBox_List::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x825C2790. The callback writes the item's text and says whether it's enabled.
int32_t ListMsgBox_List::FillItem(int32_t index, GameListItem* item)
{
    char16_t text[kItemTextSize] = {};
    int32_t enabled = 1;
    if (itemText)
        enabled = itemText(context, index, player, text, kItemTextSize);
    ListItem_SetText(item, 0, text);
    ListItem_SetEnabled(item, enabled);
    return 1;
}

// Returns itemCount, as MultiPlayerMenuList's shared slot does.
int32_t ListMsgBox_List::GetItemCount()
{
    return itemCount;
}

// 0x825C1F98
int32_t ListMsgBox_c_CreateInstance(void* object, void** instance)
{
    return CreateScene(object, instance, new ListMsgBox(kListMsgBoxScene));
}

// 0x825C2028
int32_t FrontendListMsgBox_c_CreateInstance(void* object, void** instance)
{
    return CreateScene(object, instance, new ListMsgBox(kFrontendListMsgBoxScene));
}

// 0x825C20B8
int32_t ListMsgBox_List_c_CreateInstance(void* object, void** instance)
{
    return CreateScene(object, instance, new ListMsgBox_List());
}

// 0x825C2820. The Xbox looks the first class up again after registering the second, and keeps that.
void ListMsgBox_c_RegisterClasses()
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
    registerClass(u"ListMsgBox_c", u"XuiScene", ListMsgBox_c_CreateInstance, XuiCppScene_DestroyInstance);
    g_listMsgBoxClass = XuiFindClass(u"ListMsgBox_c");
    g_listMsgBoxBaseClass = XuiFindClass(u"XuiScene");
    registerClass(u"FrontendListMsgBox_c", u"XuiScene", FrontendListMsgBox_c_CreateInstance,
                  XuiCppScene_DestroyInstance);
    g_listMsgBoxClass = XuiFindClass(u"ListMsgBox_c");
    g_listMsgBoxBaseClass = XuiFindClass(u"XuiScene");
    registerClass(u"ListMsgBox_List_c", u"XuiList", ListMsgBox_List_c_CreateInstance, XuiCppList_DestroyInstance);
    g_listMsgBoxListClass = XuiFindClass(u"ListMsgBox_List_c");
    g_listMsgBoxListBaseClass = XuiFindClass(u"XuiList");
}
