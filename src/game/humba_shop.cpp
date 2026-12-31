#include "game/humba_shop.h"

#include <initializer_list>
#include <memory>
#include <string>

#include "core/array.h"
#include "core/asset_key.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/achievements.h"
#include "game/blueprint_preview.h"
#include "game/component_info_display.h"
#include "game/game_callback3.h"
#include "game/game_state.h"
#include "game/garage_block_sets.h"
#include "game/info_point_display.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/load_vehicle_display.h"
#include "game/loading_screen.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);
constexpr int32_t kHumbaShopScene = 36;
constexpr int32_t kTiers = 10;
constexpr int32_t kShopMenus = 64;
constexpr int32_t kNoMenus = 4094;
constexpr float kInputDelay = 0.5f;
constexpr int32_t kNotesCounter = 90; // index in Profile::counters, offset 0x168
constexpr uint32_t kAchievementBlueprintBuyout = 19;
constexpr uint32_t kLoadVehicleBuyMode = 3;
constexpr uint32_t kAllGroups = 0xFFFF;
constexpr uint8_t kAnyDatabase = 0xFF;
constexpr uint32_t kComponentCapacity = 10;
constexpr uint32_t kKeySize = 64;
constexpr int32_t kTextSize = 2048;
constexpr int32_t kMessageSize = 256;
constexpr const char* kSection = "humbashop"; // off_82D8BFF8[0]
constexpr AssetId kNone = 0;                   // dword_82108278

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

// Whether the first player has the named game flag; an unknown name never is.
bool HasFlag(const char* name)
{
    const uint32_t flag = FlagIndex(name);
    return flag && (g_session.players[0]->flags->data[flag >> 3] & (1u << (flag & 7))) != 0;
}

int32_t Notes()
{
    return g_session.players[0]->counters[kNotesCounter];
}

// Each open tier's items, held until fn returns; fn returns true to skip the rest of the tier.
template <typename Fn>
void ForEachOpenTier(const HumbaShopTier* tiers, Fn fn)
{
    for (int32_t i = 0; i < kTiers; ++i)
    {
        const HumbaShopTier& tier = tiers[i];
        if (!HasFlag(tier.unlockFlagName))
            break;
        AssetId id = tier.itemsAsset;
        if (!id)
            continue;
        void* const list = Asset_Get(&id, 1);
        if (!list)
            continue;
        const auto* const items = static_cast<const HumbaShopItem*>(list);
        for (int32_t j = 0; j < static_cast<int32_t>(Asset_GetSize(list) / sizeof(HumbaShopItem)); ++j)
        {
            if (fn(items[j]))
                break;
        }
        Asset_Release(list);
    }
}

// The Xbox prints "<section>_<text>" into 64 bytes with "%s_%ls"; the texts are ASCII, narrowed one by one here.
std::string Key(const char16_t* text)
{
    std::string key = std::string(kSection) + "_";
    for (const char16_t* c = text; *c; ++c)
        key += static_cast<char>(*c);
    if (key.size() > kKeySize - 1)
        key.resize(kKeySize - 1);
    return key;
}
} // namespace

// 0x825CF9C8
int32_t HumbaShop_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new HumbaShop();
    if (!scene)
        return kEOutOfMemory;
    scene->object = object;
    *instance = scene;
    return 0;
}

// Inlined in HumbaShop_c_CreateInstance.
HumbaShop::HumbaShop() : UIScene(kHumbaShopScene)
{
    AssetId id = 0;
    NamedAssets_Find("showdowntown_loctext", &id);
    LocTextReader_Open(&texts, &id, "showdowntown");
}

// 0x825CFA88 is HumbaShop's deleting dtor: the body below, then Mem_Free.
// 0x825CFAD8
HumbaShop::~HumbaShop()
{
    if (texts.data)
    {
        Asset_Release(texts.data);
        texts.data = nullptr;
    }
}

// 0x825CFB30. Finds the buttons, loads the settings and has Humba greet the player.
int32_t HumbaShop::OnInit(const void*)
{
    Profile* const player = ScenePlayer(this);
    XuiElementGetChildById(object, u"OptionsTitle", &optionsTitle);
    XuiElementGetChildById(object, u"BuyBlueprintBtn", &buyBlueprintButton);
    XuiElementGetChildById(object, u"BuyComponentBtn", &buyComponentButton);
    XuiElementGetChildById(object, u"backButton", &backButton);
    usesSceneStacks = 1;
    AssetId id = 0;
    NamedAssets_Find("showdowntownsettings_humbashop", &id);
    settings = static_cast<const HumbaShopSettings*>(Asset_Get(&id, 1));
    buttonMenus = kShopMenus;
    restoresButtonMenus = 0;
    inputDelay = kInputDelay;
    IngameView_ShowButtonMenu(player, kShopMenus);
    FullButtonMenu_SetALabel(player, "select");
    FullButtonMenu_SetBLabel(player, "back");
    HumbaShop_c_SetLocalizedText(this);
    pickedComponent = nullptr;
    OnNavigate(buyBlueprintButton, nullptr);
    const int32_t notes = Notes();
    IngameView_ShowNotesDisplay(ScenePlayer(this), 0, 9, 1, -1, -1, -1, notes, notes, 0.0f, 0.0f, 0.2f, 0);
    HumbaShop_QueueDialog(this, settings ? &settings->greetingDialog : nullptr);
    return 1;
}

// 0x825CFCC8. Humba says goodbye, and the notes display loses its hold.
void HumbaShop::OnDestroy()
{
    HumbaShop_QueueDialog(this, &settings->leaveDialog);
    if (settings)
    {
        Asset_Release(const_cast<HumbaShopSettings*>(settings));
        settings = nullptr;
    }
    if (UIScene* const notes = IngameView_GetNotesDisplayScene(g_app->layoutStack, ScenePlayer(this)))
        --static_cast<NotesDisplay*>(notes)->holdCount;
}

// 0x825CFD60. Counts down the input delay, and puts the button menus back once a pick list closed.
void HumbaShop::Update(float frameTime)
{
    if (inputDelay > 0.0f)
    {
        const float left = inputDelay - frameTime;
        inputDelay = left >= 0.0f ? left : 0.0f;
    }
    if (!restoresButtonMenus)
        return;
    restoresButtonMenus = 0;
    Profile* const player = ScenePlayer(this);
    buttonMenus = kShopMenus;
    IngameView_ShowButtonMenu(player, kShopMenus);
    FullButtonMenu_SetALabel(player, "select");
    FullButtonMenu_SetBLabel(player, "back");
}

void HumbaShop::OnTransitionIn()
{
    UIScene_PauseWorldOnTransitionIn(this);
}

// 0x825CFE80. Lets the world's groups go, then saves the first player's game when it may.
void HumbaShop::OnTransitionedOut()
{
    EntityGroupPauses_HoldOrRelease(&g_uiWorld->holds, kAllGroups, 1);
    Profile* const player = g_session.players[0];
    if (player->hasUnsavedProgress && g_savesInFlight.load() <= 0 && g_session.hasFirstPlayer && !player->isGuest && player->canSave &&
        !player->isSignedOut)
        Player_SaveGame(player);
}

// 0x825CFF28. Back leaves; the buy buttons open the blueprint or component pick lists, or Humba says there's none.
int32_t HumbaShop::OnPressing(void* source, int32_t, uint8_t user)
{
    Profile* const player = user == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(user);
    if (inputDelay > 0.0f)
        return 0;
    if (source == backButton)
    {
        IngameView_HideButtonMenu(player, buttonMenus, 0);
        buttonMenus = kNoMenus;
        IngameView_HideFullViewport(g_app->layoutStack, player);
    }
    else if (source == buyBlueprintButton)
    {
        if (HumbaShop_c_HasBlueprintsForSale(this))
        {
            IngameView_HideButtonMenu(player, buttonMenus, 0);
            buttonMenus = kNoMenus;
            IngameView_ShowLoadVehicle(player, HumbaShop_c_OnBlueprintChosen, this, kLoadVehicleBuyMode, nullptr, 0);
        }
        else
        {
            HumbaShop_QueueDialog(this, &settings->noBlueprintsDialog);
        }
        return 1;
    }
    else if (source == buyComponentButton)
    {
        Array* components = Array_Create(sizeof(ComponentInfoEntry), kComponentCapacity); // 100 bytes on the Xbox
        HumbaShop_c_CollectComponentsForSale(this, &components);
        if (!components)
            return 0;
        if (components->end == components->begin)
        {
            HumbaShop_QueueDialog(this, &settings->noComponentsDialog);
            Mem_Free(components);
            return 0;
        }
        IngameView_HideButtonMenu(player, buttonMenus, 0);
        ComponentInfoParams params{};
        params.components = components;
        params.canToggleClass = 1;
        params.canPick = 1;
        params.onPicked = HumbaShop_c_OnComponentChosen;
        params.callbackData = this;
        buttonMenus = kNoMenus;
        IngameView_ShowComponentInfo(g_app->layoutStack, player, &params);
    }
    return 0;
}

// 0x825D0100. Clears the dialog queue's two delayed dialogs; navigation goes where it was going.
void* HumbaShop::OnNavigate(void* target, void* from)
{
    for (DialogQueueTimer& delayed : g_uiWorld->level->dialogQueue->timers)
    {
        delayed.dialogId = 0;
        delayed.timeLeft = 0.0f;
    }
    return target ? target : from;
}

// 0x825D0148
void HumbaShop_c_ShowBuyBlueprintConfirm(HumbaShop* scene)
{
    char16_t text[kMessageSize] = {};
    AssetId id = 0;
    NamedAssets_Find("garage_loctext", &id);
    LocTextReader reader{};
    LocTextReader_Open(&reader, &id, "garage");
    LocTextReader_Get(&reader, "blueprintsdisplay_buyconfirm", text, kMessageSize, 1);
    if (reader.data)
    {
        Asset_Release(reader.data);
        reader.data = nullptr;
    }
    IngameView_ShowMsgBoxTwoButtons(ScenePlayer(scene), text, "confirm", HumbaShop_c_OnBuyBlueprintConfirmed, scene,
                                    "cancel", HumbaShop_c_OnBuyBlueprintCancelled, scene);
}

// 0x825D0238
void HumbaShop_c_ShowBuyComponentConfirm(HumbaShop* scene)
{
    char16_t text[kMessageSize] = {};
    LocTextReader_Get(&scene->texts, "humbashop_confirm_buy_component", text, kMessageSize, 1);
    IngameView_ShowMsgBoxTwoButtons(ScenePlayer(scene), text, "confirm", HumbaShop_c_OnBuyComponentConfirmed, scene,
                                    "cancel", HumbaShop_c_OnBuyComponentCancelled, scene);
}

// 0x825D0320. Sets the picked blueprint's flag and takes its price, then refreshes the load-vehicle display.
// With nothing left in it, the display closes and Humba says there are no more blueprints.
void HumbaShop_c_PurchaseBlueprint(HumbaShop* scene, Profile* player)
{
    bool bought = false;
    ForEachOpenTier(scene->settings->blueprintTiers, [&](const HumbaShopItem& item) {
        if (!Movie_SameAsset(&item, &scene->pickedBlueprint))
            return false;
        if (const uint32_t flag = FlagIndex(item.gameFlagName))
            Player_SetFlag(g_session.players[0], 0, flag, true);
        Player_AwardAchievement(player, kAchievementBlueprintBuyout);
        if (scene->blueprintPrice)
            Player_SpendNotes(g_session.players[0], static_cast<int32_t>(scene->blueprintPrice));
        HumbaShop_QueueDialog(scene, &scene->settings->blueprintBoughtDialog);
        bought = true;
        return true;
    });
    if (!bought)
        return;
    auto* const display = static_cast<IngameLoadVehicleDisplay*>(
        IngameView_GetLoadVehicleScene(g_app->layoutStack, ScenePlayer(scene)));
    bool remaining = false;
    if (display)
    {
        IngameLoadVehicleDisplay_c_SetMenuMode(display, display->mode, nullptr, display->saveSize);
        if (display->focusedList == 1 && LoadVehicleDisplay_ListVehicles_c_FromHandle(display->vehicleList)->GetItemCount() == 0)
        {
            // The focused vehicles list emptied: its preview goes.
            if (BlueprintPreview* const preview = display->preview)
            {
                preview->isRetired = 1;
                preview->challengeStartDisplay = nullptr;
                preview->loadVehicleDisplay = nullptr;
                display->preview = nullptr;
                if (XuiClassDynamicTexture* const texture = XuiClass_DynamicTexture_c_FromHandle(display->previewTexture))
                {
                    texture->draw = nullptr;
                    texture->drawData = nullptr;
                    XuiClassDynamicTexture_Clear(texture);
                }
            }
        }
        else
        {
            remaining = LoadVehicleDisplay_ListCategories_c_FromHandle(display->categoryList)->GetItemCount() > 0;
        }
    }
    if (remaining)
        return;
    IngameView_CloseLoadVehicle(ScenePlayer(scene));
    HumbaShop_QueueDialog(scene, &scene->settings->noBlueprintsDialog);
}

// 0x825D05D0. The title and the two buy buttons, from "humbashop_<text>".
void HumbaShop_c_SetLocalizedText(HumbaShop* scene)
{
    auto text = std::make_unique<char16_t[]>(kTextSize);
    text[0] = 0;
    LocTextReader_Get(&scene->texts, Key(XuiTextElement_GetText(scene->optionsTitle)).c_str(), text.get(), kTextSize, 1);
    XuiTextElement_SetText(scene->optionsTitle, text.get());
    for (void* const button : {scene->buyBlueprintButton, scene->buyComponentButton})
    {
        text[0] = 0;
        LocTextReader_Get(&scene->texts, Key(XuiSend_XM_CONTROL_GET_TEXT(button)).c_str(), text.get(), kTextSize, 1);
        XuiControlSetText_Inline(button, text.get());
    }
}

// 0x825D06F0
int32_t HumbaShop_QueueDialog(HumbaShop* scene, const AssetId* dialog)
{
    if (!dialog || !g_uiWorld)
        return 0;
    RingQueueHolder* const queue = g_uiWorld->level->dialogQueue;
    if (!*dialog)
        return 0;
    AssetKey key(*dialog);
    if (!FileManager_Contains(&key, kAnyDatabase))
        return 0;
    return Dialog_QueueAsset(queue, dialog, nullptr, ScenePlayer(scene), "", 1, nullptr, 0, nullptr, 0, 0, 0,
                                0) != 0;
}

// 0x825D07E0. Whether an open tier has a blueprint the first player hasn't bought.
bool HumbaShop_c_HasBlueprintsForSale(HumbaShop* scene)
{
    bool any = false;
    ForEachOpenTier(scene->settings->blueprintTiers, [&](const HumbaShopItem& item) {
        if (HasFlag(item.gameFlagName))
            return false;
        any = true;
        return true;
    });
    return any;
}

// 0x825D0940. Adds an entry for each component of the open tiers the first player hasn't bought; the count added.
// The block set's count carries over from the last one found when a component's flag names none.
int32_t HumbaShop_c_CollectComponentsForSale(HumbaShop* scene, Array** components)
{
    int32_t count = 1;
    int32_t added = 0;
    ForEachOpenTier(scene->settings->componentTiers, [&](const HumbaShopItem& item) {
        if (HasFlag(item.gameFlagName))
            return false;
        auto* const entry = static_cast<ComponentInfoEntry*>(Array_Push(components));
        entry->setting = 0;
        entry->settings = nullptr;
        entry->settingCount = 0;
        entry->count = 1;
        entry->block = item.asset;
        entry->price = static_cast<uint32_t>(static_cast<int32_t>(item.price));
        entry->gameFlag = FlagIndex(item.gameFlagName);
        entry->hint = item.hint;
        AssetId block = 0;
        Unlockables_GetFirstBlockOfSet(entry->gameFlag, &block, &count);
        ++added;
        entry->count = count;
        return false;
    });
    return added;
}

// 0x825D0B50. A blueprint picked asks to confirm, unless the notes fall short; closing brings the menus back.
int32_t HumbaShop_c_OnBlueprintChosen(void* data, const uint32_t* blueprint, uint32_t price, int32_t closed)
{
    auto* const scene = static_cast<HumbaShop*>(data);
    if (closed)
    {
        scene->restoresButtonMenus = 1;
        return 0;
    }
    scene->blueprintPrice = price;
    scene->pickedBlueprint = *blueprint;
    if (Movie_SameAsset(&scene->pickedBlueprint, &kNone))
        return 0;
    if (price && static_cast<uint32_t>(Notes()) < price)
        HumbaShop_QueueDialog(scene, &scene->settings->notEnoughNotesDialog);
    else
        HumbaShop_c_ShowBuyBlueprintConfirm(scene);
    return 0;
}

// 0x825D0BF0
bool HumbaShop_c_OnBuyBlueprintConfirmed(void* data, Profile* player)
{
    HumbaShop_c_PurchaseBlueprint(static_cast<HumbaShop*>(data), player);
    if (UIScene* const display = IngameView_GetLoadVehicleScene(g_app->layoutStack, player))
        LoadVehicleDisplay_SetupFaceButtons(static_cast<IngameLoadVehicleDisplay*>(display), player);
    return true;
}

// 0x825D0C48
bool HumbaShop_c_OnBuyBlueprintCancelled(void*, Profile* player)
{
    if (UIScene* const display = IngameView_GetLoadVehicleScene(g_app->layoutStack, player))
        LoadVehicleDisplay_SetupFaceButtons(static_cast<IngameLoadVehicleDisplay*>(display), player);
    return true;
}

// 0x825D0C98. Unlocks the component's block set and takes its price; with none left, the list closes and Humba
// says so.
bool HumbaShop_c_OnBuyComponentConfirmed(void* data, Profile* player)
{
    auto* const scene = static_cast<HumbaShop*>(data);
    Unlockables_UnlockBlockSet(&g_uiWorld->level->display->unlockedBlocks, scene->pickedComponent->gameFlag, 0);
    if (const uint32_t price = scene->pickedComponent->price)
        Player_SpendNotes(g_session.players[0], static_cast<int32_t>(price));
    ComponentInfoEntry* const component = scene->pickedComponent;
    auto* const info = static_cast<ComponentInfoDisplay*>(
        IngameView_GetComponentInfoScene(g_app->layoutStack, ScenePlayer(scene)));
    if (!info || !ComponentInfoDisplay_RemoveComponentAndRefresh(info, component))
    {
        IngameView_HideComponentInfo(g_app->layoutStack, ScenePlayer(scene));
        HumbaShop_QueueDialog(scene, &scene->settings->noComponentsDialog);
    }
    if (UIScene* const shown = IngameView_GetComponentInfoScene(g_app->layoutStack, player))
        ComponentInfoDisplay_SetupFaceButtons(static_cast<ComponentInfoDisplay*>(shown), player);
    return true;
}

// 0x825D0DA8
bool HumbaShop_c_OnBuyComponentCancelled(void*, Profile* player)
{
    if (UIScene* const info = IngameView_GetComponentInfoScene(g_app->layoutStack, player))
        ComponentInfoDisplay_SetupFaceButtons(static_cast<ComponentInfoDisplay*>(info), player);
    return true;
}

// 0x825D0DF8. A component picked asks to confirm, unless the notes fall short; closing brings the menus back.
int32_t HumbaShop_c_OnComponentChosen(void* data, int32_t, ComponentInfoEntry* component, int32_t closed)
{
    auto* const scene = static_cast<HumbaShop*>(data);
    if (closed)
    {
        scene->restoresButtonMenus = 1;
        return 1;
    }
    scene->pickedComponent = component;
    const uint32_t price = component->price;
    if (price && static_cast<uint32_t>(Notes()) < price)
        HumbaShop_QueueDialog(scene, &scene->settings->notEnoughNotesDialog);
    else
        HumbaShop_c_ShowBuyComponentConfirm(scene);
    return 1;
}
