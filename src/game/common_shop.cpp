#include "game/common_shop.h"

#include <bit>
#include <cstring>

#include "core/array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/string_util.h"
#include "game/achievements.h"
#include "game/anim_events.h"
#include "game/challenges.h"
#include "game/dialog_camera.h"
#include "game/engine.h"
#include "game/game_state.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/level_load.h"
#include "game/loading_screen.h"
#include "game/named_assets.h"
#include "game/objects.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/xui.h"

void* g_commonShopMenuListBaseClass; // 0x82E107E4
void* g_commonShopMenuListClass;     // 0x82E107E8
void* g_commonShopBaseClass;         // 0x82E107EC
void* g_commonShopClass;             // 0x82E107F0

namespace
{
constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);
constexpr int32_t kCommonShopScene = 75;
constexpr uint32_t kMessageNotify = 14;
constexpr int32_t kNotifyFocusMoved = 4;
constexpr int32_t kTextSize = 256;
constexpr int32_t kTimeSize = 2048;
constexpr int32_t kNotesCounter = 90;    // counters index 90, offset 0x168
constexpr int32_t kProgressCounter = 57; // offset 0xE4, the counter session.cpp's presence value shows
constexpr int32_t kOnceCounter = 60;     // offset 0xF0, raised by each type 7 purchase
constexpr int32_t kPickMenus = 64;
constexpr int32_t kRandomMenus = 128;
constexpr int32_t kBribeMenus = 512;
constexpr int32_t kTimeDialogs = 5;
constexpr int32_t kRandomMenuLimit = 4;
constexpr int32_t kSelectCue = 0;
constexpr int32_t kBackCue = 1;
constexpr int32_t kFocusCue = 2;
constexpr int32_t kRefuseCue = 5;
constexpr int32_t kTimeBoughtCue = 12;
constexpr int32_t kTimeRefusedCue = 13;

enum State : int32_t
{
    kGreeting = 0,
    kBribe = 1,
    kMenu = 2,
    kDialog = 3,
    kTimeDialog = 4,
    kClosing = 5,
    kClosed = 6,
};

// A character_info_mapping record, 0x84 bytes, as dialog_camera.cpp reads it too.
struct CharacterInfoMapping
{
    char characterId[0x40];    // 0x00, a dbCharData_Id name
    char objectTypeName[0x40]; // 0x40, the character's object type name
    AssetId dialogActor;       // 0x80, the character's dialog actor asset
};
static_assert(sizeof(CharacterInfoMapping) == 0x84);

// objMsgId_Banjo_ShowdownTown_CanBribePikelet, 12 bytes on the Xbox.
struct WorldMessageCanBribePikelet : WorldMessage
{
    int32_t canBribe; // 0x04, the answer
    int32_t unk08;
};

// objMsgId_Banjo_ShowdownTown_PikeletBribed, 8 bytes on the Xbox.
struct WorldMessagePikeletBribed : WorldMessage
{
    int32_t bribe; // 0x04, the bribe item's
};

Profile* ScenePlayer(const UIScene* scene)
{
    return scene->userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

uint32_t FlagIndex(const char* name)
{
    const int32_t index = WorldChallenges_FindSortedName(static_cast<int32_t>(g_gameStateDefinition.flagCount) - 1,
                                                         g_gameStateDefinition.flagNames + 1, name);
    return index == -1 ? 0 : static_cast<uint32_t>(index) + 1;
}

// The first player's flag bit; an unknown name gives flag 0, whose bit is still read.
bool FlagSet(uint32_t flag)
{
    return (g_session.players[0]->flags->data[flag >> 3] & (1u << (flag & 7))) != 0;
}

uint32_t Counter(int32_t counter)
{
    return static_cast<uint32_t>(g_session.players[0]->counters[counter]);
}

const CommonShopRecord* Next(const CommonShopRecord* record)
{
    return reinterpret_cast<const CommonShopRecord*>(reinterpret_cast<const uint8_t*>(record) + record->size);
}

// The first record of the type from this one on, or null at the chain's end.
const CommonShopRecord* FindRecord(const CommonShopRecord* record, int32_t type)
{
    for (; record->type; record = Next(record))
    {
        if (record->type == type)
            return record;
    }
    return nullptr;
}

template <typename T>
const T* As(const CommonShopRecord* record)
{
    return reinterpret_cast<const T*>(record);
}

RingQueueHolder* FrontendQueue()
{
    return g_uiWorld->level->dialogQueue;
}

RingQueueHolder* ActiveQueue()
{
    return g_app->activeWorld->level->dialogQueue;
}

int32_t QueueDialog(Profile* player, RingQueueHolder* queue, const AssetId* dialog)
{
    return Dialog_QueueAsset(queue, dialog, nullptr, player, "", 0, nullptr, 0, nullptr, 0, 0, 0, 0);
}

// Stops the dialog if one is set, and forgets it.
void StopDialog(RingQueueHolder* queue, int32_t& dialog)
{
    if (dialog == -1)
        return;
    Dialog_StopCurrent(queue, dialog);
    dialog = -1;
}

// Whether the dialog is gone or done; then it's stopped and forgotten.
bool DialogDone(RingQueueHolder* queue, int32_t& dialog)
{
    const Dialog* const found = Dialog_FindById(queue, dialog);
    if (found && found->lineIndex != -3)
        return false;
    Dialog_StopCurrent(queue, dialog);
    dialog = -1;
    return true;
}

void DeleteAllItems(XuiClassList* list)
{
    const auto count = static_cast<int32_t>(Array_Count(list->listItems));
    if (count > 0)
        XuiList_DeleteItems(list->object, 0, count);
}

void ReleaseNotes(CommonShop* scene)
{
    if (!scene->holdsNotesDisplay)
        return;
    if (UIScene* const notes = IngameView_GetNotesDisplayScene(g_app->layoutStack, scene->player))
        --static_cast<NotesDisplay*>(notes)->holdCount;
    scene->holdsNotesDisplay = 0;
}

void ShowTitles(CommonShop* scene)
{
    XuiTextElement_SetText(scene->titleText, scene->menuList->title);
    XuiTextElement_SetText(scene->subtitleText, scene->menuList->subtitle);
}

// The menu's buttons: random menus can't go back.
void ShowMenuButtons(CommonShop* scene)
{
    if (scene->header->picksRandomMenus)
    {
        IngameView_ShowButtonMenu(scene->player, kRandomMenus);
        FullButtonMenu_SetALabel(scene->player, CommonShop_GetItemButtonLabel(scene, 0));
    }
    else
    {
        IngameView_ShowButtonMenu(scene->player, kPickMenus);
        FullButtonMenu_SetALabel(scene->player, CommonShop_GetItemButtonLabel(scene, 0));
        FullButtonMenu_SetBLabel(scene->player, "cancel");
    }
}

// Plays the dialog the menu now shown opens with, then shows its buttons.
void OnMenuShown(CommonShop* scene)
{
    CommonShop_MenuList* const list = scene->menuList;
    const CommonShopMenu* const menu = list->menuStates[list->depth].menu;
    if (menu && menu->openingDialog)
        CommonShop_QueueItemDialog(scene, &menu->openingDialog);
    ShowMenuButtons(scene);
}

void NotEnoughNotes(CommonShop* scene)
{
    CommonShop_QueueItemDialog(scene, &scene->header->tooFewNotesDialog);
    Audio_PlayCueFromTable(g_frontendSounds, kRefuseCue);
}

void SetCurrentValue(CommonShop* scene, const char16_t* text)
{
    ListItem_SetText(XuiClassList_GetShownCurrentItem(scene->menuList), 1, text);
}

CommonShop_MenuList* MenuListFromHandle(void* object)
{
    if (!g_commonShopMenuListClass)
    {
        g_commonShopMenuListClass = XuiFindClass(u"CommonShop_MenuList");
        g_commonShopMenuListBaseClass = XuiFindClass(u"XuiList");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<CommonShop_MenuList*>(instance);
}
} // namespace

// 0x825CD0F0
int32_t CommonShop_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new CommonShop();
    if (!scene)
        return kEOutOfMemory;
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825CD170. The list's focus notify goes to CommonShop_OnItemFocused.
int32_t CommonShop::ProcessMessage(XuiMessage* message)
{
    if (message->id == kMessageNotify)
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        if (notify->kind == kNotifyFocusMoved)
            return CommonShop_OnItemFocused(this, static_cast<const int32_t*>(notify->payload));
    }
    return UIScene::ProcessMessage(message);
}

// 0x825CD198
int32_t CommonShop_MenuList_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new CommonShop_MenuList();
    if (!list)
        return kEOutOfMemory;
    list->object = object;
    *instance = list;
    return 0;
}

// Inlined in CommonShop_MenuList_CreateInstance.
CommonShop_MenuList::CommonShop_MenuList()
{
}

// 0x825CD270
CommonShop::CommonShop() : UIScene(kCommonShopScene)
{
    skipsDisabledControls = 1;
}

// 0x825CD318. Lets go of the loctext, the camera, the buttons, the notes and the asset; then loads the level or
// runs the script an item picked.
void CommonShop::OnDestroy()
{
    GameWorld* const world = g_uiWorld;
    if (locText.data)
    {
        Asset_Release(locText.data);
        locText.data = nullptr;
    }
    CameraSystem_RemoveCamera(&camera);
    IngameView_HideButtonMenu(ScenePlayer(this), kPickMenus, 0);
    ReleaseNotes(this);
    if (shopAsset)
    {
        Asset_Release(const_cast<CommonShopRecord*>(shopAsset));
        shopAsset = nullptr;
    }
    if (levelToLoad)
    {
        if (world)
        {
            g_leftLevel.builtBlueprint = 0;
            g_leftLevel.hasBuiltVehicle = 0;
            g_leftLevel.getsGolfCart = 0;
            g_leftLevel.levelKind = world->levelNumber;
            g_leftLevel.level = world->assetId;
            Level_Request(reinterpret_cast<intptr_t>(world), &levelToLoad, 0, 1, 0, 0);
        }
    }
    else if (scriptToRun)
    {
        // The Xbox doesn't check for no frontend world here.
        if (void* const script = Asset_Get(&scriptToRun, 0))
        {
            World_PushScriptOnNewStack(world, script, 1);
            WorldScriptRequests_NoteStartedScript(&world->scriptRequests, script, &scriptToRun);
        }
    }
}

// 0x825CD478. Finds the elements, loads the shop and its shopkeeper, and greets the player or opens the menu.
int32_t CommonShop::OnInit(const void* data)
{
    player = ScenePlayer(this);
    XuiElementGetChildById(object, u"backButton", &backButton);
    XuiElementGetChildById(object, u"xButton", &xButton);
    XuiElementGetChildById(object, u"titleText", &titleText);
    XuiElementGetChildById(object, u"subtitleText", &subtitleText);
    XuiElementGetChildById(object, u"shopMenuList", &shopMenuList);
    XuiElementGetChildById(object, u"time", &timeElement);
    XuiElementGetChildById(object, u"backgroundCommonShop", &background);
    XuiElementGetChildById(object, u"cogs", &cogs);
    XuiElementGetChildById(timeElement, u"currentTime", &currentTimeText);

    shopAsset = static_cast<const CommonShopRecord*>(Asset_Get(static_cast<const AssetId*>(data), 1));
    header = As<CommonShopHeader>(FindRecord(shopAsset, kCommonShopRecordHeader));

    AssetId id = 0;
    NamedAssets_Find("character_info_mapping", &id);
    auto* const mapping = static_cast<CharacterInfoMapping*>(Asset_Get(&id, 1));
    const auto count = static_cast<int32_t>(Asset_GetSize(mapping) / sizeof(CharacterInfoMapping));
    for (int32_t i = 0; i < count; ++i)
    {
        if (DialogCharacter_IndexFromName(mapping[i].characterId) == header->shopkeeper)
        {
            shopkeeperType = ObjType_FindByName(mapping[i].objectTypeName);
            shopkeeperDialogActor = mapping[i].dialogActor;
            break;
        }
    }
    Asset_Release(mapping);
    LocTextReader_Open(&locText, &header->locText, header->locTextSection);

    CommonShop_MenuList* const list = MenuListFromHandle(shopMenuList);
    menuList = list;
    list->shopAsset = shopAsset;
    list->firstMenu = As<CommonShopMenu>(FindRecord(shopAsset, kCommonShopRecordMenu));
    list->header = As<CommonShopHeader>(FindRecord(shopAsset, kCommonShopRecordHeader));
    LocTextReader_Open(&list->locText, &list->header->locText, list->header->locTextSection);

    Camera_Init(&camera, "CommonShopCamera", 0);
    CameraSystem_AddCamera(Player_SlotFromController(player), &camera, 1);
    hasShownMenu = 0;
    needsFraming = 1;
    randomMenuCount = 0;
    CommonShop_SetState(this, header->greetingDialog ? kGreeting : kMenu);
    return 1;
}

// 0x825CD770. Waits on the state's dialog, then moves on; closing lets go of everything and stops the dialogs.
void CommonShop::Update(float)
{
    RingQueueHolder* const queue = FrontendQueue();
    switch (state)
    {
    case kGreeting:
        if (DialogDone(queue, greetingDialog))
            CommonShop_SetState(this, kClosing);
        break;
    case kBribe:
        if (DialogDone(queue, bribeDialog))
            CommonShop_SetState(this, kClosing);
        break;
    case kDialog:
        if (DialogDone(queue, itemDialog))
            CommonShop_SetState(this, menuList->GetItemCount() > 0 && !closesAfterPurchase ? kMenu : kClosing);
        break;
    case kTimeDialog:
        if (!DialogDone(queue, itemDialog))
            break;
        if (XuiList_GetCurrentItem(menuList->object) == -1)
            break;
        if (randomMenuCount >= kRandomMenuLimit)
        {
            CommonShop_CloseWithTimeDialog(this);
        }
        else
        {
            menuList->depth = -1;
            DeleteAllItems(menuList);
            CommonShop_ShowRandomMenu(this);
            ShowTitles(this);
            CommonShop_SetState(this, kMenu);
            ++randomMenuCount;
        }
        break;
    case kClosing:
        ReleaseNotes(this);
        IngameView_HideFullViewport(g_app->layoutStack, player);
        CommonShop_SetState(this, kClosed);
        StopDialog(queue, itemDialog);
        StopDialog(queue, greetingDialog);
        StopDialog(queue, bribeDialog);
        StopDialog(queue, focusDialog);
        break;
    default:
        break;
    }
}

// 0x825CDA48. The greeting's X button pays the bribe or opens the menu; back goes up a menu, A buys.
int32_t CommonShop::OnPressing(void* source, int32_t, uint8_t)
{
    if (state == kGreeting)
    {
        if (source == xButton)
            CommonShop_SetState(this, requirementsMet ? kMenu : canBribe ? kBribe : kClosing);
    }
    else if (state == kMenu)
    {
        if (source == backButton && !header->picksRandomMenus)
        {
            CommonShop_MenuList* const list = menuList;
            if (list->depth + 1 <= 1)
            {
                CommonShop_SetState(this, kClosing);
            }
            else
            {
                --list->depth;
                DeleteAllItems(list);
                CommonShop_MenuList_ShowMenu(list, list->menuStates[list->depth].menu);
                FullButtonMenu_SetALabel(player, CommonShop_GetItemButtonLabel(this, 0));
                FullButtonMenu_SetBLabel(player, "cancel");
                ShowTitles(this);
            }
            Audio_PlayCueFromTable(g_frontendSounds, kBackCue);
        }
        else if (source == shopMenuList)
        {
            CommonShop_BuySelectedItem(this);
        }
    }
    return 0;
}

// 0x825CDBD0. Leaves the old state, then sets up the new one.
void CommonShop_SetState(CommonShop* scene, int32_t state)
{
    const int32_t old = scene->state;
    if (old == kGreeting)
    {
        StopDialog(FrontendQueue(), scene->greetingDialog);
        IngameView_HideButtonMenu(ScenePlayer(scene), kBribeMenus, 0);
    }
    else if (old == kBribe)
    {
        StopDialog(FrontendQueue(), scene->bribeDialog);
    }
    else if ((old == kDialog || old == kTimeDialog) && state == kMenu)
    {
        XuiElementSetShow(scene->object, 1);
        ShowMenuButtons(scene);
    }

    scene->state = state;
    if (state == kGreeting)
    {
        XuiElementSetShow(scene->timeElement, 0);
        CommonShop_SetTimeText(scene, 0);
        CommonShop_QueueDialogHidingBackground(scene, &scene->header->greetingDialog, &scene->greetingDialog);
        CommonShop_CheckRequirements(scene, scene->shopAsset);
        if (scene->requirementsMet || scene->canBribe)
        {
            IngameView_ShowButtonMenu(scene->player, kBribeMenus);
            FullButtonMenu_ClearAllTexts(scene->player);
            FullButtonMenu_SetXLabel(scene->player, "paybribe");
        }
    }
    else if (state == kBribe)
    {
        CommonShop_QueueDialogHidingBackground(scene, &scene->header->bribeDialog, &scene->bribeDialog);
    }
    else if (state == kMenu)
    {
        XuiElementSetShow(scene->background, 1);
        XuiElementSetShow(scene->cogs, 1);
        XuiElementSetShow(scene->timeElement, 0);
        CommonShop_SetTimeText(scene, 0);
        if (!scene->hasShownMenu)
        {
            if (scene->header->picksRandomMenus)
            {
                CommonShop_ShowRandomMenu(scene);
                ++scene->randomMenuCount;
            }
            else
            {
                CommonShop_OpenMenu(scene, nullptr);
            }
            scene->hasShownMenu = 1;
        }
        ShowTitles(scene);
        if (scene->header->showsNotes && !scene->holdsNotesDisplay)
        {
            const int32_t notes = g_session.players[0]->counters[kNotesCounter];
            IngameView_ShowNotesDisplay(scene->player, 0, 9, 1, -1, -1, -1, notes, notes, 0.0f, 0.0f, 0.2f, 0);
            scene->holdsNotesDisplay = 1;
        }
        ShowMenuButtons(scene);
        XuiElement_FocusForUser(scene->menuList->object, scene->userIndex);
    }
    else if (state == kDialog || state == kTimeDialog)
    {
        XuiElementSetShow(scene->object, 0);
        IngameView_HideButtonMenu(ScenePlayer(scene), kPickMenus, 0);
    }
}

// 0x825CDF78
void CommonShop_QueueItemDialog(CommonShop* scene, const AssetId* dialog)
{
    scene->itemDialog = QueueDialog(scene->player, ActiveQueue(), dialog);
}

// 0x825CDFF8. Buys the selected item, by its type.
void CommonShop_BuySelectedItem(CommonShop* scene)
{
    CommonShop_MenuList* const list = scene->menuList;
    const int32_t index = XuiList_GetCurrentItem(list->object);
    if (index == -1)
        return;
    const CommonShopRecord* const item = list->items[index];
    char16_t text[kTextSize] = {};
    Profile* const player = g_session.players[0];
    switch (item->type)
    {
    case kCommonShopItemSubmenu:
        CommonShop_OpenMenu(scene, As<CommonShopSubmenu>(item)->menuName);
        FullButtonMenu_SetALabel(scene->player, CommonShop_GetItemButtonLabel(scene, 0));
        FullButtonMenu_SetBLabel(scene->player, "cancel");
        ShowTitles(scene);
        Audio_PlayCueFromTable(g_frontendSounds, kSelectCue);
        break;
    case kCommonShopItemCounter:
    {
        const auto* const counter = As<CommonShopCounterItem>(item);
        const uint32_t flag = FlagIndex(counter->boughtFlag);
        if (!FlagSet(flag))
        {
            if (Counter(kNotesCounter) < counter->price)
            {
                NotEnoughNotes(scene);
                break;
            }
            Player_SetFlag(player, 0, flag, true);
            Player_SpendNotes(player, static_cast<int32_t>(counter->price));
            WString_Printf(text, kTextSize, u"%u", Counter(WorldChallenges_FindGameCounter(counter->counterName)));
            SetCurrentValue(scene, text);
        }
        Audio_PlayCueFromTable(g_frontendSounds, kSelectCue);
        CommonShop_QueueItemDialog(scene, &counter->dialog);
        CommonShop_SetState(scene, kDialog);
        break;
    }
    case kCommonShopItemFlag:
    {
        const auto* const bought = As<CommonShopFlagItem>(item);
        const uint32_t flag = FlagIndex(bought->boughtFlag);
        if (!flag || !bought->price || FlagSet(flag))
        {
            CommonShop_QueueItemDialog(scene, &bought->dialog);
            CommonShop_SetState(scene, kDialog);
            break;
        }
        if (Counter(kNotesCounter) < bought->price)
        {
            NotEnoughNotes(scene);
            break;
        }
        Player_SetFlag(player, 0, flag, true);
        Player_SpendNotes(player, static_cast<int32_t>(bought->price));
        CommonShop_QueueItemDialog(scene, &bought->dialog);
        CommonShop_SetState(scene, kDialog);
        LocTextReader_Get(&scene->locText, "commonshop_paid", text, kTextSize, 1);
        SetCurrentValue(scene, text);
        break;
    }
    case kCommonShopItemOnce:
    {
        const auto* const once = As<CommonShopOnceItem>(item);
        const uint32_t flag = FlagIndex(once->boughtFlag);
        if (Counter(kNotesCounter) < once->price)
        {
            NotEnoughNotes(scene);
            break;
        }
        Player_SetFlag(player, 0, flag, true);
        Player_SpendNotes(player, static_cast<int32_t>(once->price));
        ++g_session.players[0]->counters[kOnceCounter];
        Player_NoteProgressTime(g_session.players[0]);
        const uint32_t first = FlagIndex(once->firstPurchaseFlag);
        CommonShop_MenuList_RemoveItem(list, index);
        if (!FlagSet(first))
        {
            CommonShop_QueueItemDialog(scene, &once->firstPurchaseDialog);
            CommonShop_SetState(scene, kDialog);
            Player_SetFlag(g_session.players[0], 0, first, true);
        }
        else if (list->GetItemCount() == 0)
        {
            CommonShop_SetState(scene, kClosing);
        }
        break;
    }
    case kCommonShopItemBribe:
    {
        const auto* const bribe = As<CommonShopBribeItem>(item);
        GameWorld* const world = g_app->activeWorld;
        const uint32_t notes = Counter(kNotesCounter);
        StopDialog(world->level->dialogQueue, scene->focusDialog);
        if (notes < bribe->price)
        {
            NotEnoughNotes(scene);
            break;
        }
        Player_SpendNotes(g_session.players[0], static_cast<int32_t>(bribe->price));
        CommonShop_QueueItemDialog(scene, &bribe->paidDialog);
        CommonShop_SetState(scene, kDialog);
        scene->closesAfterPurchase = 1;
        WorldMessagePikeletBribed message;
        WorldMessage_Init(&message, kObjMsgBanjoShowdownTownPikeletBribed);
        message.bribe = bribe->bribe;
        WorldMessages_Post(world, &message);
        break;
    }
    case kCommonShopItemTime:
    {
        const auto* const time = As<CommonShopValueItem>(item);
        if (time->actionArgument)
        {
            ++scene->timePurchaseCount;
            scene->secondsBought += time->addedSeconds;
            CommonShop_SetTimeText(scene, scene->secondsBought);
            IngameView_HideButtonMenu(scene->player, kRandomMenus, 0);
            Audio_PlayCueFromTable(g_frontendSounds, kTimeBoughtCue);
            CommonShop_QueueItemDialog(scene, &scene->header->timeBoughtDialog);
        }
        else
        {
            Audio_PlayCueFromTable(g_frontendSounds, kTimeRefusedCue);
            IngameView_HideButtonMenu(scene->player, kRandomMenus, 0);
            CommonShop_QueueItemDialog(scene, &scene->header->timeDeclinedDialog);
        }
        CommonShop_SetState(scene, kTimeDialog);
        break;
    }
    case kCommonShopItemLevel:
        CommonShop_SetState(scene, kClosing);
        scene->levelToLoad = As<CommonShopValueItem>(item)->actionArgument;
        CommonShop_SetState(scene, kClosing);
        break;
    case kCommonShopItemScript:
        scene->scriptToRun = As<CommonShopValueItem>(item)->actionArgument;
        CommonShop_SetState(scene, kClosing);
        break;
    default:
        break;
    }
}

// 0x825CE5A0. Shows the seconds as minutes and seconds.
void CommonShop_SetTimeText(CommonShop* scene, uint32_t seconds)
{
    char time[kTimeSize] = {};
    char16_t text[kTimeSize] = {};
    String_AppendTimeMinSec(time, kTimeSize, static_cast<float>(seconds), 0);
    WString_Printf(text, kTimeSize, u"%hs", time);
    XuiTextElement_SetText(scene->currentTimeText, text);
}

// 0x825CE648. The Xbox doesn't check for no type 10 record.
void CommonShop_CloseWithTimeDialog(CommonShop* scene)
{
    const auto* const dialogs = As<CommonShopTimeDialogs>(FindRecord(scene->shopAsset, kCommonShopRecordTimeDialogs));
    if (static_cast<uint32_t>(scene->timePurchaseCount) >= kTimeDialogs)
        return;
    CommonShop_QueueItemDialog(scene, &dialogs->dialogs[scene->timePurchaseCount]);
    CommonShop_SetState(scene, kDialog);
    scene->closesAfterPurchase = 1;
}

// 0x825CE708
const char* CommonShop_GetItemButtonLabel(CommonShop* scene, int32_t index)
{
    CommonShop_MenuList* const list = scene->menuList;
    if (index >= list->GetItemCount())
        return "";
    const CommonShopRecord* const item = list->items[index];
    switch (item->type)
    {
    case kCommonShopItemSubmenu:
    case kCommonShopItemTime:
    case kCommonShopItemLevel:
    case kCommonShopItemScript:
        return "select";
    case kCommonShopItemCounter:
        return FlagSet(FlagIndex(As<CommonShopCounterItem>(item)->boughtFlag)) ? "view" : "buy";
    case kCommonShopItemFlag:
    {
        const auto* const bought = As<CommonShopFlagItem>(item);
        const uint32_t flag = FlagIndex(bought->boughtFlag);
        if (!flag || !bought->price || FlagSet(flag))
            return "select";
        return "buy";
    }
    case kCommonShopItemOnce:
        return "buy";
    case kCommonShopItemBribe:
        return "paybribe";
    default:
        return "";
    }
}

// 0x825CE8B8
void CommonShop_ShowRandomMenu(CommonShop* scene)
{
    CommonShop_MenuList_PushUnusedRandomMenu(scene->menuList, &scene->randomMenuCount, scene->randomMenusShown);
    OnMenuShown(scene);
}

// 0x825CE990
void CommonShop_OpenMenu(CommonShop* scene, const char* menu)
{
    CommonShop_MenuList_PushMenuByName(scene->menuList, menu);
    OnMenuShown(scene);
}

// 0x825CEB60. Labels the A button for the item; a type 7 plays its dialog, the bribe queues its own.
int32_t CommonShop_OnItemFocused(CommonShop* scene, const int32_t* data)
{
    if (scene->hadSelectionChange)
        Audio_PlayCueFromTable(g_frontendSounds, kFocusCue);
    const int32_t index = data[1] == -1 ? 0 : data[0];
    FullButtonMenu_SetALabel(scene->player, CommonShop_GetItemButtonLabel(scene, index));
    FullButtonMenu_SetBLabel(scene->player, "cancel");
    const CommonShopRecord* const item = scene->menuList->items[index];
    if (item->type == kCommonShopItemOnce)
    {
        const auto* const once = As<CommonShopOnceItem>(item);
        if (once->focusDialog)
            CommonShop_QueueItemDialog(scene, &once->focusDialog);
    }
    else if (item->type == kCommonShopItemBribe)
    {
        const auto* const bribe = As<CommonShopBribeItem>(item);
        if (bribe->focusDialog)
        {
            RingQueueHolder* const queue = FrontendQueue();
            StopDialog(queue, scene->focusDialog);
            scene->focusDialog = QueueDialog(scene->player, queue, &bribe->focusDialog);
        }
    }
    if (!scene->hadSelectionChange)
        scene->hadSelectionChange = 1;
    return 0;
}

// 0x825CECC0 is CommonShop_MenuList's deleting dtor: the body below, then XuiClassList's and Mem_Free.
CommonShop_MenuList::~CommonShop_MenuList()
{
    if (locText.data)
    {
        Asset_Release(locText.data);
        locText.data = nullptr;
    }
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t CommonShop_MenuList::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x825CED38. Walks the type 12 and 13 records after the first until one isn't met; requirementsMet says whether all
// are.
int32_t CommonShop_CheckRequirements(CommonShop* scene, const CommonShopRecord* asset)
{
    scene->requirementsMet = 1;
    scene->canBribe = 1;
    auto find = [](const CommonShopRecord* record) {
        for (; record->type; record = Next(record))
        {
            if (record->type == kCommonShopRecordCounterNeeded || record->type == kCommonShopRecordFlagNeeded)
                return record;
        }
        return static_cast<const CommonShopRecord*>(nullptr);
    };
    bool met = true;
    for (const CommonShopRecord* record = find(Next(asset)); record; record = find(Next(record)))
    {
        if (!met)
            break;
        const auto* const requirement = As<CommonShopRequirement>(record);
        if (record->type == kCommonShopRecordCounterNeeded)
            met = Counter(WorldChallenges_FindGameCounter(requirement->name)) >= requirement->neededValue;
        else if (record->type == kCommonShopRecordFlagNeeded)
            met = (requirement->neededValue >> 24) == (FlagSet(FlagIndex(requirement->name)) ? 1u : 0u);
        else
            continue;
        scene->requirementsMet = met;
        if (!met)
            scene->canBribe = requirement->canBribe;
    }
    return scene->requirementsMet;
}

// 0x825CEEB0. Queues the dialog into id and hides the background.
void CommonShop_QueueDialogHidingBackground(CommonShop* scene, const AssetId* dialog, int32_t* id)
{
    *id = QueueDialog(scene->player, FrontendQueue(), dialog);
    XuiElementSetShow(scene->background, 0);
    XuiElementSetShow(scene->cogs, 0);
}

// 0x825CEF50. Picks until it finds a menu not yet used; the caller counts it.
void CommonShop_MenuList_PushUnusedRandomMenu(CommonShop_MenuList* list, const int32_t* count, int32_t* used)
{
    DeleteAllItems(list);
    ++list->depth;
    int32_t pick = 0;
    bool unused = false;
    while (!unused)
    {
        int32_t menus = 0;
        for (const CommonShopRecord* record = Next(list->shopAsset); record->type; record = Next(record))
        {
            if (record->type == kCommonShopRecordMenu)
                ++menus;
        }
        g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
        const float random = std::bit_cast<float>((g_randomSeed & 0x7FFFFFu) | 0x3F800000u) - 1.0f;
        pick = static_cast<int32_t>(random * static_cast<float>(menus));
        unused = true;
        for (int32_t i = 0; i < *count; ++i)
        {
            if (used[i] == pick)
            {
                unused = false;
                break;
            }
        }
    }
    used[*count] = pick;
    int32_t menu = 0;
    for (const CommonShopRecord* record = list->shopAsset; record->type; record = Next(record))
    {
        if (record->type != kCommonShopRecordMenu)
            continue;
        if (menu == pick)
        {
            list->menuStates[list->depth].menu = As<CommonShopMenu>(record);
            CommonShop_MenuList_ShowMenu(list, As<CommonShopMenu>(record));
            break;
        }
        ++menu;
    }
    XuiList_SetCurrentItem(list->object, 0);
}

// 0x825CF0D8. Opens the named menu a level deeper, or the first menu without a name; an unknown name shows nothing.
void CommonShop_MenuList_PushMenuByName(CommonShop_MenuList* list, const char* name)
{
    ++list->depth;
    list->menuStates[list->depth].selectedItem = 0;
    list->menuStates[list->depth].topItem = 0;
    DeleteAllItems(list);
    const CommonShopMenu* menu = list->firstMenu;
    if (name)
    {
        const CommonShopRecord* record = list->shopAsset;
        for (; record->type; record = Next(record))
        {
            if (record->type == kCommonShopRecordMenu && std::strcmp(As<CommonShopMenu>(record)->name, name) == 0)
                break;
        }
        if (!record->type)
            return;
        menu = As<CommonShopMenu>(record);
    }
    list->menuStates[list->depth].menu = menu;
    CommonShop_MenuList_ShowMenu(list, menu);
    XuiList_SetCurrentItem(list->object, 0);
}

// 0x825CF210. The title and subtitle, then the items that pass CommonShop_IsItemListed.
void CommonShop_MenuList_ShowMenu(CommonShop_MenuList* list, const CommonShopMenu* menu)
{
    int32_t count = 0;
    if (menu->type == kCommonShopRecordMenu)
    {
        LocTextReader_Get(&list->locText, menu->titleKey, list->title, kTextSize, 1);
        if (!menu->subtitleKey[0])
            list->subtitle[0] = 0;
        else
            LocTextReader_Get(&list->locText, menu->subtitleKey, list->subtitle, kTextSize, 1);
        for (const CommonShopRecord* item = Next(reinterpret_cast<const CommonShopRecord*>(menu));
             item->type != kCommonShopRecordMenuEnd; item = Next(item))
        {
            // The Xbox doesn't check for more than 64 items.
            if (CommonShop_IsItemListed(item))
                list->items[count++] = item;
        }
    }
    CommonShopMenuState& state = list->menuStates[list->depth];
    state.itemCount = count;
    if (count > 0)
        XuiClassList_InsertItemsAtTop(list, count);
    XuiList_SetCurrentItem(list->object, state.selectedItem);
    XuiList_SetTopItem(list->object, state.topItem);
}

// 0x825CF340. The item's name in column 0 and its value or price in column 1.
int32_t CommonShop_MenuList::FillItem(int32_t index, GameListItem* item)
{
    char16_t name[kTextSize] = {};
    char16_t value[kTextSize] = {};
    const CommonShopRecord* const record = items[index];
    switch (record->type)
    {
    case kCommonShopItemSubmenu:
        LocTextReader_Get(&locText, As<CommonShopSubmenu>(record)->textKey, name, kTextSize, 1);
        break;
    case kCommonShopItemCounter:
    {
        const auto* const counter = As<CommonShopCounterItem>(record);
        LocTextReader_Get(&locText, counter->textKey, name, kTextSize, 1);
        const uint32_t flag = FlagIndex(counter->boughtFlag);
        if (!flag || FlagSet(flag))
            WString_Printf(value, kTextSize, u"%u", Counter(WorldChallenges_FindGameCounter(counter->counterName)));
        else if (counter->price)
            WString_Printf(value, kTextSize, u"%d", counter->price);
        break;
    }
    case kCommonShopItemFlag:
    {
        const auto* const bought = As<CommonShopFlagItem>(record);
        LocTextReader_Get(&locText, bought->textKey, name, kTextSize, 1);
        const uint32_t flag = FlagIndex(bought->boughtFlag);
        if (!flag || !bought->price)
            break;
        if (FlagSet(flag))
            LocTextReader_Get(&locText, "commonshop_paid", value, kTextSize, 1);
        else
            WString_Printf(value, kTextSize, u"%d", bought->price);
        break;
    }
    case kCommonShopItemOnce:
        LocTextReader_Get(&locText, As<CommonShopOnceItem>(record)->textKey, name, kTextSize, 1);
        WString_Printf(value, kTextSize, u"%d", As<CommonShopOnceItem>(record)->price);
        break;
    case kCommonShopItemBribe:
        LocTextReader_Get(&locText, As<CommonShopBribeItem>(record)->textKey, name, kTextSize, 1);
        WString_Printf(value, kTextSize, u"%d", As<CommonShopBribeItem>(record)->price);
        break;
    case kCommonShopItemTime:
    case kCommonShopItemLevel:
    case kCommonShopItemScript:
        LocTextReader_Get(&locText, As<CommonShopValueItem>(record)->textKey, name, kTextSize, 1);
        break;
    default:
        // The Xbox leaves the name unset here.
        break;
    }
    ListItem_SetText(item, 0, name);
    ListItem_SetText(item, 1, value);
    return 1;
}

// 0x825CF5C0. Shifts the items after it down and deletes its row.
void CommonShop_MenuList_RemoveItem(CommonShop_MenuList* list, int32_t index)
{
    CommonShopMenuState& state = list->menuStates[list->depth];
    for (int32_t i = index; i < state.itemCount - 1 && i < kCommonShopMaxItems - 1; ++i)
        list->items[i] = list->items[i + 1];
    list->isInserting = 1;
    XuiList_DeleteItems(list->object, index, 1);
    list->isInserting = 0;
    XuiList_SetCurrentItem(list->object, 0);
    --state.itemCount;
}

// 0x825CF688
int32_t CommonShop_MenuList::GetItemCount()
{
    return depth == -1 ? 0 : menuStates[depth].itemCount;
}

// 0x825CF6B0. Types 4 to 6 need their flag, when it's known, and the progress counter; a bought type 7 is hidden;
// the bribe asks the world.
int32_t CommonShop_IsItemListed(const CommonShopRecord* item)
{
    auto needs = [](const char* name, uint32_t least) {
        const uint32_t flag = FlagIndex(name);
        if (flag && !FlagSet(flag))
            return 0;
        return Counter(kProgressCounter) >= least ? 1 : 0;
    };
    switch (item->type)
    {
    case kCommonShopItemSubmenu:
        return needs(As<CommonShopSubmenu>(item)->neededFlag, As<CommonShopSubmenu>(item)->neededProgress);
    case kCommonShopItemCounter:
        return needs(As<CommonShopCounterItem>(item)->neededFlag, As<CommonShopCounterItem>(item)->neededProgress);
    case kCommonShopItemFlag:
        return needs(As<CommonShopFlagItem>(item)->neededFlag, As<CommonShopFlagItem>(item)->neededProgress);
    case kCommonShopItemOnce:
    {
        const uint32_t flag = FlagIndex(As<CommonShopOnceItem>(item)->boughtFlag);
        if (flag && FlagSet(flag))
            return 0;
        return Counter(kProgressCounter) >= As<CommonShopOnceItem>(item)->neededProgress ? 1 : 0;
    }
    case kCommonShopItemBribe:
    {
        WorldMessageCanBribePikelet message;
        WorldMessage_Init(&message, kObjMsgBanjoShowdownTownCanBribePikelet);
        WorldMessages_Post(g_app->activeWorld, &message);
        return message.canBribe;
    }
    default:
        return 1;
    }
}

// 0x825CF898. Registers the scene, then its list.
void CommonShop_RegisterClasses()
{
    struct Class
    {
        const char16_t* name;
        const char16_t* base;
        int32_t (*create)(void* object, void** instance);
        int32_t (*destroy)(void* instance);
        void** found;
        void** foundBase;
    };
    const Class classes[] = {
        {u"CommonShop", u"XuiScene", CommonShop_CreateInstance, XuiCppScene_DestroyInstance, &g_commonShopClass,
         &g_commonShopBaseClass},
        {u"CommonShop_MenuList", u"XuiList", CommonShop_MenuList_CreateInstance, XuiCppList_DestroyInstance,
         &g_commonShopMenuListClass, &g_commonShopMenuListBaseClass},
    };
    for (const Class& entry : classes)
    {
        XuiClassInfo info{};
        info.name = entry.name;
        info.baseName = entry.base;
        info.objectProc = XuiCpp_ObjectProc;
        info.create = entry.create;
        info.destroy = entry.destroy;
        void* handle = nullptr;
        XuiRegisterClass(&info, &handle);
        *entry.found = XuiFindClass(entry.name);
        *entry.foundBase = XuiFindClass(entry.base);
    }
}
