#include "game/warp_pad_menu.h"

#include <string>

#include "core/io/file_streamer.h"
#include "core/string_util.h"
#include "game/achievements.h"
#include "game/entity.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/warp_pad.h"
#include "libraries/xui.h"

void* g_warpPadMenuClass;      // 0x82E10860
void* g_warpPadMenuSceneClass; // 0x82E1085C
void* g_warpPadListClass;      // 0x82E10858
void* g_warpPadXuiListClass;   // 0x82E10854

namespace
{
constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);
constexpr uint32_t kMessageNotify = 14;
constexpr int32_t kNotifyFocus = 2;
constexpr int32_t kMoveCue = 2;
constexpr int32_t kPads = 6;
constexpr int32_t kPadSet = 1; // the progress flag set of the pads unlocked
constexpr int32_t kTextSize = 2048;
constexpr int32_t kPadNameSize = 64;
constexpr size_t kKeySize = 64;
constexpr int32_t kPadPicked = 5;   // EntityAvatarShowDownTownWarpPad_SetState's states
constexpr int32_t kPadClosing = 2;
constexpr uint32_t kWarpToTarget = 1; // EntityAvatarShowDownTownWarpPad_SetWarpTargetMode's

WarpPadMenu_ListWarpPads* ListFromHandle(void* object)
{
    if (!g_warpPadListClass)
    {
        g_warpPadListClass = XuiFindClass(u"WarpPadMenu_ListWarpPads");
        g_warpPadXuiListClass = XuiFindClass(u"XuiList");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<WarpPadMenu_ListWarpPads*>(instance);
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
} // namespace

// 0x825D6B80
int32_t WarpPadMenu_c_CreateInstance(void* object, void** instance)
{
    return CreateObject(object, instance, new WarpPadMenu());
}

// 0x825D6C08. A focus notify plays the move cue once the scene's shown.
int32_t WarpPadMenu::ProcessMessage(XuiMessage* message)
{
    if (message->id != kMessageNotify ||
        static_cast<const XuiNotifyData*>(message->payload)->kind != kNotifyFocus)
        return UIScene::ProcessMessage(message);
    if (hadSelectionChange)
        Audio_PlayCueFromTable(g_frontendSounds, kMoveCue);
    return 0;
}

// 0x825D6D20 is WarpPadMenu's deleting dtor: UIScene's destructor, then Mem_Free.

// 0x825D6D78. The title's text is a key into the ingame texts, printed with "%s_%ls" into 64 bytes; the list
// takes the pads the first player unlocked, other than this one.
int32_t WarpPadMenu::OnInit(const void* data)
{
    constexpr const char* kSection = "warppad"; // off_82D8C004[0]
    warpPad = static_cast<Entity*>(const_cast<void*>(data));
    XuiElementGetChildById(object, u"warpPadList", &warpPadList);
    XuiElementGetChildById(object, u"title", &title);
    XuiElementGetChildById(object, u"backButton", &backButton);
    char16_t text[kTextSize] = {};
    const char16_t* current = XuiTextElement_GetText(title);
    if (!current)
        current = u"(null)";
    std::string key = std::string(kSection) + "_";
    for (const char16_t* c = current; *c; ++c)
        key += static_cast<char>(*c);
    if (key.size() > kKeySize - 1)
        key.resize(kKeySize - 1);
    GameText_GetIngame(key.c_str(), text, kTextSize, 1);
    XuiTextElement_SetText(title, text);

    WarpPadMenu_ListWarpPads* const list = ListFromHandle(warpPadList);
    list->openedFromPad = warpPad->warpPad.padId;
    const Profile* const first = g_session.players[0];
    for (int32_t pad = 0; pad < kPads; ++pad)
    {
        if (pad != list->openedFromPad && Player_IsProgressFlagSet(first, kPadSet, static_cast<uint32_t>(pad)))
            *static_cast<int32_t*>(InlineArray_Push(&list->pads)) = pad;
    }
    list->itemCount = list->pads.count;
    if (list->itemCount)
        XuiClassList_InsertItemsAtTop(list, list->itemCount);
    usesSceneStacks = 1;
    return 1;
}

// 0x825D6F08. Back closes the menu at the next frame; a pad is picked and warped to.
int32_t WarpPadMenu::OnPressing(void* source, int32_t, uint8_t)
{
    if (source == backButton)
    {
        isLeaving = 1;
        return 0;
    }
    if (source != warpPadList)
        return 0;
    const WarpPadMenu_ListWarpPads* const list = ListFromHandle(warpPadList);
    const int32_t index = XuiList_GetCurrentItem(warpPadList);
    const int32_t pad = InlineArray_Begin<int32_t>(list->pads)[index];
    warpPad->warpPad.targetPad = static_cast<uint8_t>(pad);
    EntityAvatarShowDownTownWarpPad_SetState(warpPad, kPadPicked);
    EntityAvatarShowDownTownWarpPad_SetWarpTargetMode(warpPad, kWarpToTarget);
    return 0;
}

// 0x825D6FD8. Once back was pressed, the pad closes the menu unless a pad was picked meanwhile.
void WarpPadMenu::Update(float)
{
    if (isLeaving && warpPad->warpPad.state != kPadPicked)
        EntityAvatarShowDownTownWarpPad_SetState(warpPad, kPadClosing);
}

// 0x825D6C70
int32_t WarpPadMenu_ListWarpPads_CreateInstance(void* object, void** instance)
{
    return CreateObject(object, instance, new WarpPadMenu_ListWarpPads());
}

// Inlined in 0x825D6C70.
WarpPadMenu_ListWarpPads::WarpPadMenu_ListWarpPads()
{
    InlineArray_Init(&pads, sizeof(int32_t), 3, 0);
    AssetId id = 0;
    NamedAssets_Find("warppads_loctext", &id);
    LocTextReader_Open(&texts, &id, "warppad");
}

// 0x825D7038
WarpPadMenu_ListWarpPads::~WarpPadMenu_ListWarpPads()
{
    InlineArray_Free(&pads);
    itemCount = 0;
    if (texts.data)
    {
        Asset_Release(texts.data);
        texts.data = nullptr;
    }
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t WarpPadMenu_ListWarpPads::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x825D70A0. The pad's name, keyed by its number; the Xbox prints it into 3 bytes.
int32_t WarpPadMenu_ListWarpPads::FillItem(int32_t index, GameListItem* item)
{
    char key[3];
    char16_t text[kPadNameSize] = {};
    String_Printf(key, sizeof(key), "%i", InlineArray_Begin<int32_t>(pads)[index]);
    LocTextReader_Get(&texts, key, text, kPadNameSize, 1);
    ListItem_SetText(item, 0, text);
    return 1;
}

// 0x82CC58A8, shared
int32_t WarpPadMenu_ListWarpPads::GetItemCount()
{
    return itemCount;
}

// 0x825D7128
void WarpPadMenu_c_RegisterClasses()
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
    registerClass(u"WarpPadMenu_c", u"XuiScene", WarpPadMenu_c_CreateInstance, XuiCppScene_DestroyInstance);
    g_warpPadMenuClass = XuiFindClass(u"WarpPadMenu_c");
    g_warpPadMenuSceneClass = XuiFindClass(u"XuiScene");
    registerClass(u"WarpPadMenu_ListWarpPads", u"XuiList", WarpPadMenu_ListWarpPads_CreateInstance,
                  XuiCppList_DestroyInstance);
    g_warpPadListClass = XuiFindClass(u"WarpPadMenu_ListWarpPads");
    g_warpPadXuiListClass = XuiFindClass(u"XuiList");
}
