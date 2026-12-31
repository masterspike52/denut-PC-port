#include "game/load_vehicle_display.h"

#include <atomic>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

#include "core/array.h"
#include "core/asset_id_list.h"
#include "core/frame_timer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "game/blueprint_preview.h"
#include "game/blueprint_save.h"
#include "game/camera.h"
#include "game/challenge_start.h"
#include "game/challenges.h"
#include "game/engine.h"
#include "game/content_albums.h"
#include "game/game_callback3.h"
#include "game/game_main.h"
#include "game/game_state.h"
#include "game/game_update.h"
#include "game/garage_block_sets.h"
#include "game/hud_indicators.h"
#include "game/info_point_display.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/level_load.h"
#include "game/live_challenges.h"
#include "game/localization.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/vehicle_spawn.h"
#include "game/worlds.h"
#include "libraries/xui.h"

// 0x82CF22B8, its static initializer
AssetId g_sns2Blueprints[7] = { // 0x82E2929C
    AssetId_FromName("aid_vehicle_banjoxdlc_sns_01", 0), AssetId_FromName("aid_vehicle_banjoxdlc_sns_02", 0),
    AssetId_FromName("aid_vehicle_banjoxdlc_sns_03", 0), AssetId_FromName("aid_vehicle_banjoxdlc_sns_04", 0),
    AssetId_FromName("aid_vehicle_banjoxdlc_sns_05", 0), AssetId_FromName("aid_vehicle_banjoxdlc_sns_06", 0),
    AssetId_FromName("aid_vehicle_banjoxdlc_sns_07", 0),
};

void* g_ingameLoadVehicleDisplayBaseClass;  // 0x82E10764
void* g_ingameLoadVehicleDisplayClass;      // 0x82E10768
void* g_loadVehicleListCategoriesBaseClass; // 0x82E1076C
void* g_loadVehicleListCategoriesClass;     // 0x82E10770
void* g_loadVehicleListComponentsBaseClass; // 0x82E10774
void* g_loadVehicleListComponentsClass;     // 0x82E10778
void* g_loadVehicleListVehiclesBaseClass;   // 0x82E1077C
void* g_loadVehicleListVehiclesClass;       // 0x82E10780

namespace
{
constexpr int32_t kTextSize = 2048;
constexpr int32_t kNoItem = -1;
constexpr int32_t kListMoveSound = 2;
constexpr int32_t kFocusCategories = 0;
constexpr int32_t kFocusVehicles = 1;
constexpr int32_t kFocusComponents = 2;
constexpr uint32_t kModeLoad = 0;
constexpr uint32_t kModeSave = 1;
constexpr uint32_t kModeDelete = 2;
constexpr uint32_t kModeBuy = 3;
constexpr uint32_t kModeAwarded = 4;
constexpr uint32_t kModeTemplates = 5;
constexpr uint32_t kModeSend = 6;
constexpr uint32_t kLastSlotBlueprint = 1000; // ids up to it are the player's own blueprint slots
constexpr uint32_t kHumbaShopTiers = 10;
constexpr uint32_t kHumbaShopTierOffset = 0x2C4;
constexpr int32_t kRequestLoaded = 2;
constexpr int32_t kRequestDropping = 3;
constexpr uint32_t kNotLocal = 255; // Profile_GetContentDatabase's answer for a player who isn't local
constexpr uint32_t kSns2FirstFlag = 1261;
constexpr int32_t kIngameScene = 14;
constexpr int32_t kFrontendScene = 32;
constexpr uint32_t kMessageNotify = 14;
constexpr int32_t kNotifyFocusMoved = 4;
constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);
constexpr int32_t kSelectCue = 0;
constexpr int32_t kErrorCue = 5;
constexpr int32_t kBackCue = 7;
constexpr uint32_t kMaxQueuedLoads = 10;
constexpr float kLoadDelay = 0.5f; // how long the focus rests on a vehicle before its load starts
constexpr AssetId kNoBlueprint = 0; // dword_82108278
constexpr uint32_t kProblemParts = 0x01; // the player lacks some of its blocks
constexpr uint32_t kProblemNoSeat = 0x04;
constexpr uint32_t kProblemNotConnected = 0x08;
constexpr uint32_t kProblemEmpty = 0x10;
constexpr uint32_t kProblemRestrictions = 0x20;
constexpr uint32_t kProblemCorrupt = 0x40;

// off_820FF698: each problem bit and its text.
constexpr struct
{
    uint32_t bit;
    const char* key;
} kVehicleProblems[] = {
    {0x01, "loadvehicle_notenoughparts"},        {0x02, "loadvehicle_componentrestrictions"},
    {0x04, "loadvehicle_nodriverseat"},          {0x08, "loadvehicle_notconnected"},
    {0x10, "loadvehicle_emptyvehicle"},          {0x20, "loadvehicle_challengerestrictions"},
    {0x40, "loadvehicledisplay_corruptvehicle"},
};

// unk_821019FC: each kind of vehicle a multiplayer game advises, with its advice and its components'.
constexpr struct
{
    uint32_t kind;
    const char* advice;
    const char* components;
} kVehicleAdvice[] = {
    {1, "loadvehicle_multiplayervehicleadvise_land", "loadvehicle_multiplayervehicleadvise_landcomponents"},
    {2, "loadvehicle_multiplayervehicleadvise_air", "loadvehicle_multiplayervehicleadvise_aircomponents"},
    {4, "loadvehicle_multiplayervehicleadvise_water", "loadvehicle_multiplayervehicleadvise_watercomponents"},
    {8, "loadvehicle_multiplayervehicleadvise_carrying", "loadvehicle_multiplayervehicleadvise_carryingcomponents"},
};

// The global OnPressing stamps with g_frameCount once a press was handled; another press that frame is taken unheard.
uint32_t g_loadSaveFrame; // 0x82E1A90C
// The DLC carpark vehicles and the flags that unlock them.
constexpr struct
{
    const char* name;
    uint32_t flag;
} kCarparkVehicles[] = {
    {"aid_vehicle_banjoxdlc_carpark_chariot", 868},     {"aid_vehicle_banjoxdlc_carpark_banjosumo", 876},
    {"aid_vehicle_banjoxdlc_carpark_paintpotwagon", 884}, {"aid_vehicle_banjoxdlc_carpark_hoopscoop", 892},
    {"aid_vehicle_banjoxdlc_carpark_benhurdle", 900},   {"aid_vehicle_banjoxdlc_carpark_cavalcade", 908},
};

// A row of the unlockable blueprint tables, 0x90 bytes on the Xbox.
struct BlueprintUnlockRow
{
    AssetId blueprint;    // 0x00, the vehicle's blueprint
    char ownedFlag[0x40]; // 0x04, the flag set once it's the player's
    float price;          // 0x44, its price
    LevelDialogHint hint; // 0x48, the hint the level gets while it's picked
};
static_assert(sizeof(BlueprintUnlockRow) == 0x90);

// A tier of "showdowntownsettings_humbashop" from 0x2C4, 0x44 bytes on the Xbox.
struct HumbaShopTier
{
    AssetId unlockTable; // 0x00, its BlueprintUnlockRow table
    char openFlag[0x40]; // 0x04, the flag that opens it
};
static_assert(sizeof(HumbaShopTier) == 0x44);

Profile* ScenePlayer(const UIScene* scene)
{
    return scene->userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

// Whether the player has the named game flag; the Xbox doesn't check the player.
bool HasFlagNamed(const Profile* player, const char* name)
{
    const int32_t index = WorldChallenges_FindSortedName(static_cast<int32_t>(g_gameStateDefinition.flagCount) - 1,
                                                         g_gameStateDefinition.flagNames + 1, name);
    const uint32_t flag = index == -1 ? 0 : static_cast<uint32_t>(index) + 1;
    return flag && (player->flags->data[flag >> 3] & (1u << (flag & 7))) != 0;
}

bool HasFlag(const Profile* player, uint32_t flag)
{
    return (player->flags->data[flag >> 3] & (1u << (flag & 7))) != 0;
}

// Online, but not in the lobby.
bool OnlineOutsideLobby()
{
    return g_isOnline && !UIManager_Get()->isInLobby;
}

void RetirePreview(BlueprintPreview* preview)
{
    preview->challengeStartDisplay = nullptr;
    preview->loadVehicleDisplay = nullptr;
    preview->isRetired = 1;
}

// The preview's dynamic texture stops drawing and is cleared.
void ClearPreviewTexture(IngameLoadVehicleDisplay* display)
{
    if (XuiClassDynamicTexture* const texture = XuiClass_DynamicTexture_c_FromHandle(display->previewTexture))
    {
        texture->draw = nullptr;
        texture->drawData = nullptr;
        XuiClassDynamicTexture_Clear(texture);
    }
}

// Inlined at each use: the level gets the vehicle's dialog hint, or drops its own without one.
void ApplyHint(const LoadVehicleDisplay_ListVehicles* vehicles, int32_t index)
{
    WorldLevel* const level = g_uiWorld->level;
    const Array* const hints = vehicles->category.hints;
    const auto* const hint = reinterpret_cast<const LevelDialogHint*>(hints->begin + hints->elementSize * index);
    if (hint && hint->dialogId)
    {
        WorldLevel_SetHint(level, vehicles->player, hint);
        return;
    }
    level->previousHint.dialogId = 0;
    level->hint.dialogId = 0;
    Dialog_EndHeldForPlayer(level->dialogQueue, vehicles->player);
}

// Inlined at each use: a request for the blueprint, not started.
BundleRequest* NewRequest(const AssetId* blueprint, Profile* player)
{
    auto* const request = static_cast<BundleRequest*>(Mem_Alloc(sizeof(BundleRequest)));
    if (!request)
        return nullptr;
    *request = BundleRequest{};
    request->assetId = *blueprint;
    request->player = player;
    return request;
}

// Inlined at each use: the ids up to 1000 load from the player's storage.
void StartLoad(BundleRequest* request)
{
    request->state = 1;
    std::atomic_thread_fence(std::memory_order_release);
    if (request->assetId && request->assetId <= kLastSlotBlueprint)
        Storage_LoadAssetAsync(&request->assetId, &request->asset, BundleRequest_OnLoaded, request, request->player, false);
    else
        Asset_Request(&request->assetId, &request->asset, -1, nullptr, 1, BundleRequest_OnLoaded, request);
}

// Loaded with its asset, or failed.
bool LoadFinished(const BundleRequest* request)
{
    return request->state == kRequestLoaded || request->state == kRequestDropping;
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

// Queues the dialog with its count in place of its suffix and the texts split by '|'.
void QueueListDialog(const char* name, Profile* player, uint32_t count, const std::u16string& texts)
{
    AssetId dialog = 0;
    NamedAssets_Find(name, &dialog);
    const std::string suffix = std::to_string(count);
    Dialog_QueueAsset(g_uiWorld->level->dialogQueue, &dialog, nullptr, player, suffix.c_str(), 1, nullptr, 0,
                         texts.c_str(), 0, 0, 0, 0);
}

// Inlined at each use: the list's items go before it's refilled.
void DeleteItems(XuiClassList* list)
{
    const auto count = static_cast<int32_t>(Array_Count(list->listItems));
    if (count > 0)
        XuiList_DeleteItems(list->object, 0, count);
}

// Inlined at each use: the display hears from the list as if it had notified, its muteCount raised meanwhile.
void NotifyDisplay(void* list)
{
    void* parent = nullptr;
    XuiElementGetParent(list, &parent);
    IngameLoadVehicleDisplay* const display = IngameLoadVehicleDisplay_c_FromHandle(parent);
    int32_t handled = 0;
    ++display->muteCount;
    LoadVehicleDisplay_OnSelectionMoved(display, list, 0, &handled);
    --display->muteCount;
}

// Inlined at each Add: a new category with the name and empty price and hint arrays. The Xbox leaves the flags
// an Add doesn't set as the pushed slot had them; the port clears them.
LoadVehicleCategory* NewCategory(LoadVehicleDisplay_ListCategories* list, const char* key)
{
    auto* const category = static_cast<LoadVehicleCategory*>(InlineArray_Push(&list->categories));
    *category = LoadVehicleCategory{};
    category->blueprints = AssetIdList_Create(32);
    String_Printf(category->nameKey, sizeof(category->nameKey), "%s", key);
    category->prices = Array_Create(sizeof(int32_t), 5);
    category->hints = Array_Create(sizeof(LevelDialogHint), 5);
    return category;
}

// The category's arrays go; the Xbox frees prices unchecked when it drops an empty category.
void FreeCategory(LoadVehicleCategory* category)
{
    if (AssetIdList* const ids = category->blueprints)
    {
        Mem_Free(ids->array);
        Mem_Free(ids);
        category->blueprints = nullptr;
    }
    if (category->prices)
    {
        Mem_Free(category->prices);
        category->prices = nullptr;
    }
    if (category->hints)
    {
        Mem_Free(category->hints);
        category->hints = nullptr;
    }
}

void SortDescending(AssetIdList* ids)
{
    Array_Sort(ids->array, Compare_S32Descending);
}

// Adds the table's vehicles the player has, those with an id unless anyId.
void AddOwnedRows(LoadVehicleCategory* category, const Profile* player, const char* table, bool anyId)
{
    AssetId id;
    NamedAssets_Find(table, &id);
    if (!id)
        return;
    void* const data = Asset_Get(&id, 1);
    if (!data)
        return;
    const auto* const rows = static_cast<const BlueprintUnlockRow*>(data);
    for (int32_t i = 0; i < static_cast<int32_t>(Asset_GetSize(data) / sizeof(BlueprintUnlockRow)); ++i)
    {
        if (HasFlagNamed(player, rows[i].ownedFlag) && (anyId || rows[i].blueprint))
            AssetIdList_Add(category->blueprints, &rows[i].blueprint);
    }
    Asset_Release(data);
}

void* GetShopSettings()
{
    AssetId id;
    NamedAssets_Find("showdowntownsettings_humbashop", &id);
    return Asset_Get(&id, 1);
}

// Each tier of the Humba shop the player has opened, up to the first that isn't, hands its rows to visit.
template <typename Visit>
void ForEachOpenShopTier(const void* settings, const Profile* player, Visit visit)
{
    const auto* const tiers =
        reinterpret_cast<const HumbaShopTier*>(static_cast<const uint8_t*>(settings) + kHumbaShopTierOffset);
    for (uint32_t t = 0; t < kHumbaShopTiers; ++t)
    {
        if (!HasFlagNamed(player, tiers[t].openFlag))
            break;
        AssetId tableId = tiers[t].unlockTable;
        if (!tableId)
            continue;
        void* const table = Asset_Get(&tableId, 1);
        if (!table)
            continue;
        const auto* const rows = static_cast<const BlueprintUnlockRow*>(table);
        const auto count = static_cast<int32_t>(Asset_GetSize(table) / sizeof(BlueprintUnlockRow));
        for (int32_t i = 0; i < count; ++i)
            visit(rows[i]);
        Asset_Release(table);
    }
}
} // namespace

// 0x825C2B70
LoadVehicleDisplay_ListVehicles* LoadVehicleDisplay_ListVehicles_c_FromHandle(void* object)
{
    if (!g_loadVehicleListVehiclesClass)
    {
        g_loadVehicleListVehiclesClass = XuiFindClass(u"LoadVehicleDisplay_ListVehicles_c");
        g_loadVehicleListVehiclesBaseClass = XuiFindClass(u"XuiList");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<LoadVehicleDisplay_ListVehicles*>(instance);
}

// 0x825C2CA8
LoadVehicleDisplay_ListComponents* LoadVehicleDisplay_ListComponents_c_FromHandle(void* object)
{
    if (!g_loadVehicleListComponentsClass)
    {
        g_loadVehicleListComponentsClass = XuiFindClass(u"LoadVehicleDisplay_ListComponents_c");
        g_loadVehicleListComponentsBaseClass = XuiFindClass(u"XuiList");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<LoadVehicleDisplay_ListComponents*>(instance);
}

// 0x825C2DB8
LoadVehicleDisplay_ListCategories* LoadVehicleDisplay_ListCategories_c_FromHandle(void* object)
{
    if (!g_loadVehicleListCategoriesClass)
    {
        g_loadVehicleListCategoriesClass = XuiFindClass(u"LoadVehicleDisplay_ListCategories_c");
        g_loadVehicleListCategoriesBaseClass = XuiFindClass(u"XuiList");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<LoadVehicleDisplay_ListCategories*>(instance);
}

// 0x825C2EC0
IngameLoadVehicleDisplay* IngameLoadVehicleDisplay_c_FromHandle(void* object)
{
    if (!g_ingameLoadVehicleDisplayClass)
    {
        g_ingameLoadVehicleDisplayClass = XuiFindClass(u"IngameLoadVehicleDisplay_c");
        g_ingameLoadVehicleDisplayBaseClass = XuiFindClass(u"XuiScene");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<IngameLoadVehicleDisplay*>(instance);
}

// 0x825C2BE8
int32_t LoadVehicleDisplay_ListVehicles_c_CreateInstance(void* object, void** instance)
{
    return CreateObject(object, instance, new LoadVehicleDisplay_ListVehicles());
}

LoadVehicleDisplay_ListVehicles::LoadVehicleDisplay_ListVehicles() = default;

// 0x825C2D20
int32_t LoadVehicleDisplay_ListComponents_c_CreateInstance(void* object, void** instance)
{
    return CreateObject(object, instance, new LoadVehicleDisplay_ListComponents());
}

LoadVehicleDisplay_ListComponents::LoadVehicleDisplay_ListComponents()
{
    constexpr uint32_t kCapacity = 20;
    InlineArray_Init(&components, sizeof(LoadVehicleComponent), kCapacity, 0);
}

// 0x825C2E30
int32_t LoadVehicleDisplay_ListCategories_c_CreateInstance(void* object, void** instance)
{
    return CreateObject(object, instance, new LoadVehicleDisplay_ListCategories());
}

LoadVehicleDisplay_ListCategories::LoadVehicleDisplay_ListCategories()
{
    InlineArray_Init(&categories, sizeof(LoadVehicleCategory), 1, 0);
}

// 0x825C2F38
int32_t IngameLoadVehicleDisplay_c_CreateInstance(void* object, void** instance)
{
    return CreateObject(object, instance, new IngameLoadVehicleDisplay(kIngameScene));
}

// 0x825C2FC8
int32_t FrontendLoadVehicleDisplay_c_CreateInstance(void* object, void** instance)
{
    return CreateObject(object, instance, new FrontendLoadVehicleDisplay());
}

// 0x825C3170. The Xbox leaves 0x140 to 0x17E as Mem_Alloc gave them but for loadingVehicle.
IngameLoadVehicleDisplay::IngameLoadVehicleDisplay(int32_t sceneIndex) : UIScene(sceneIndex)
{
}

// 0x825C3060 is IngameLoadVehicleDisplay's deleting dtor: UIScene's dtor, then Mem_Free.
IngameLoadVehicleDisplay::~IngameLoadVehicleDisplay() = default;

// The frontend display raises g_uiPauseHolds while it's up.
FrontendLoadVehicleDisplay::FrontendLoadVehicleDisplay() : IngameLoadVehicleDisplay(kFrontendScene)
{
    UI_AddPauseHold();
}

// 0x825C30B8 is FrontendLoadVehicleDisplay's deleting dtor: the body below, then Mem_Free.
// 0x825C3108. Forgets its scene id and lowers g_uiPauseHolds.
FrontendLoadVehicleDisplay::~FrontendLoadVehicleDisplay()
{
    g_loadVehicleScene = kNoScene;
    if (g_uiPauseHolds > 0 && !--g_uiPauseHolds)
        Worlds_Resume();
}

// 0x825C2B40. A focus move goes to the lists' notify.
int32_t IngameLoadVehicleDisplay::ProcessMessage(XuiMessage* message)
{
    if (message->id == kMessageNotify)
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        if (notify->kind == kNotifyFocusMoved)
            return LoadVehicleDisplay_OnSelectionMoved(this, notify->source,
                                           static_cast<int32_t>(reinterpret_cast<intptr_t>(notify->payload)),
                                           &message->isHandled);
    }
    return UIScene::ProcessMessage(message);
}

// 0x825C3238. Finds the controls, labels and zeroes the dials, hides the count and notes and shows the dials.
int32_t IngameLoadVehicleDisplay::OnInit(const void*)
{
    struct Child
    {
        const char16_t* name;
        void** out;
    };
    const Child children[] = {
        {u"vehicleTitleText", &vehicleNameText}, {u"numBlueprintsText", &vehicleCountText}, {u"slash", &slash},
        {u"selectedBlueprintText", &selectedVehicleText}, {u"BlueprintMenuText", &titleText}, {u"categoryText", &categoryText},
        {u"notesHeader", &notesHeader}, {u"arrows", &arrows},
    };
    for (const Child& child : children)
        XuiElementGetChildById(object, child.name, child.out);
    XuiElementGetChildById(arrows, u"leftArrow", &leftArrow);
    XuiElementGetChildById(arrows, u"rightArrow", &rightArrow);
    XuiElementGetChildById(object, u"dialsGroup", &dialsGroup);
    const Child dials[] = {
        {u"powerDial", &this->dials[0]},          {u"ammoDial", &this->dials[2]},           {u"fuelDial", &this->dials[1]},
        {u"weightDial", &this->dials[3]},         {u"partsDial", &this->dials[4]},          {u"strengthDial", &this->dials[5]},
        {u"powerTitleText", &dialTitles[0]},     {u"ammoTitleText", &dialTitles[2]},      {u"fuelTitleText", &dialTitles[1]},
        {u"weightTitleText", &dialTitles[3]},    {u"partsTitleText", &dialTitles[4]},     {u"strengthTitleText", &dialTitles[5]},
    };
    for (const Child& child : dials)
        XuiElementGetChildById(dialsGroup, child.name, child.out);
    const Child controls[] = {
        {u"CategoryList", &categoryList},         {u"BlueprintsList", &vehicleList},     {u"ComponentsList", &componentList},
        {u"backButton", &backButton},           {u"componentsInfoButton", &componentsInfoButton}, {u"toggleButton", &toggleButton},
        {u"selectDeviceButton", &selectDeviceButton},   {u"vehiclePreview", &previewTexture},
    };
    for (const Child& child : controls)
        XuiElementGetChildById(object, child.name, child.out);

    IngameLoadVehicleDisplay_c_SetLocalizedLabels(this);
    IngameLoadVehicleDisplay_c_SetStatusDials(this, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0);
    showsDials = 0;
    usesSceneStacks = 1;
    categoryCount = 0;
    openCategory = kNoItem;
    focusedList = kFocusCategories;
    shownSaveState = entityStateSaveBlueprint_GetState()->isIdle;
    canPick = 0;
    isCategoryOpen = 0;
    firstVehicle = 0;
    XuiElementSetShow(notesHeader, 0);
    XuiElementSetShow(vehicleCountText, 0);
    XuiElementSetShow(selectedVehicleText, 0);
    XuiElementSetShow(slash, 0);
    IngameLoadVehicleDisplay_c_ToggleComponentList(this, 1);
    if (Profile* const player = ScenePlayer(this))
    {
        if (MultiplayerObject* const net = NetPlayer_FindByProfile(player))
            net->pickedCustomVehicle = 0;
    }
    holdsWorldGroups = 0;
    pickingDevice = 0;
    needsRefill = 0;
    return 1;
}

// 0x825C35C0. The preview goes; online after the first player was made, the blueprint save lets go of the player.
void IngameLoadVehicleDisplay::OnDestroy()
{
    if (BlueprintPreview* const preview = this->preview)
    {
        RetirePreview(preview);
        this->preview = nullptr;
        ClearPreviewTexture(this);
    }
    if (holdsWorldGroups)
        EntityGroupPauses_HoldOrRelease(&g_uiWorld->holds, 0xFFFF, 1);
    if (g_session.hasFirstPlayer && g_isOnline)
    {
        if (Profile* const player = ScenePlayer(this))
            BlueprintSaveState_FreePlayerBlueprint(entityStateSaveBlueprint_GetState(), player);
    }
}

// 0x825C36B0. Back, a category, the display toggle, the storage device, a vehicle or the component info.
int32_t IngameLoadVehicleDisplay::OnPressing(void* source, int32_t, uint8_t user)
{
    if (g_loadSaveFrame == g_frameCount)
        return 1;
    if (pickingDevice)
        return 0;
    auto presser = [user] { return user == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(user); };

    if (source == backButton)
    {
        LoadVehicleDisplay_HandleBack(this, presser());
        return 0;
    }
    if (source == categoryList)
    {
        const int32_t index = XuiList_GetCurrentItem(categoryList);
        if (index != kNoItem)
            IngameLoadVehicleDisplay_c_OpenCategory(this, index);
        return 0;
    }
    if (source == toggleButton)
    {
        if (isCategoryOpen)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kListMoveSound);
            IngameLoadVehicleDisplay_c_ToggleComponentList(this, 0);
        }
        return 0;
    }
    if (source == selectDeviceButton)
    {
        const Profile* const owner = mode <= kModeDelete ? ScenePlayer(this) : nullptr;
        if (owner && !owner->isSignedOut)
        {
            pickingDevice = 1;
            // The Xbox hands Profile_ChooseSaveDevice its shared no-op as the callback.
            Profile_ChooseSaveDevice(presser(), 1, [](uintptr_t, Profile*) {}, 0, 0);
            g_loadSaveFrame = g_frameCount;
        }
        return 0;
    }

    if (source == vehicleList)
    {
        LoadVehicleDisplay_ListVehicles* const vehicles = LoadVehicleDisplay_ListVehicles_c_FromHandle(vehicleList);
        if (!canPick || !entityStateSaveBlueprint_GetState()->isIdle)
            return 1;
        const int32_t index = XuiList_GetCurrentItem(vehicleList);
        if (index == kNoItem)
            return 1;
        int32_t price = 0;
        LoadVehicleDisplay_ListVehicles_c_GetEntry(vehicles, index, &this->vehicle, &price);
        const LoadVehicleDisplay_Vehicle* const vehicle = vehicles->vehicles ? &vehicles->vehicles[index] : nullptr;
        if (!vehicle || !vehicle->canPick)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kErrorCue);
            if (vehicle)
                IngameLoadVehicleDisplay_c_ShowVehicleProblemsDialog(this, vehicle, false);
            return 1;
        }

        Audio_PlayCueFromTable(g_frontendSounds, kSelectCue);
        if (vehicle->warnings)
            IngameLoadVehicleDisplay_c_ShowVehicleProblemsDialog(this, vehicle, true);
        Profile* const player = ScenePlayer(this);
        if (g_isOnline && vehicle->givesOnlineAdvice)
            LoadVehicleDisplay_ShowMultiplayerAdvice(g_uiWorld, player, vehicle->blockBits);
        if (MultiplayerObject* const net = NetPlayer_FindByProfile(player))
        {
            const LoadVehicleDisplay_ListCategories* const categories =
                LoadVehicleDisplay_ListCategories_c_FromHandle(categoryList);
            const auto* const category = reinterpret_cast<const LoadVehicleCategory*>(
                categories->categories.data + categories->categories.elementSize * openCategory);
            net->pickedCustomVehicle = std::strcmp(category->nameKey, "bp_category_custom") == 0;
        }
        bool close = true;
        if (callback)
        {
            int32_t picked;
            if (mode == kModeSave && Movie_SameAsset(&this->vehicle, &kNoBlueprint))
            {
                this->vehicle = Profile_FindFreeBlueprintSlot(player);
                if (!Storage_HasFreeSpace(player, static_cast<uint32_t>(saveSize), 0))
                {
                    char16_t text[kTextSize] = {};
                    GameText_GetFrontEnd("storage_nospace", text, kTextSize, 1);
                    MessageBox_ShowOneButton(player, reinterpret_cast<void*>(ownerWorld), text, "confirm", nullptr,
                                             nullptr);
                    picked = 0;
                }
                else
                {
                    picked = callback(callbackData, &this->vehicle, static_cast<uint32_t>(price), 0);
                }
            }
            else
            {
                picked = callback(callbackData, &this->vehicle, static_cast<uint32_t>(price), 0);
            }
            g_loadSaveFrame = g_frameCount;
            close = picked != 0;
        }
        if (close)
        {
            if (sceneIndex == kIngameScene)
                IngameView_CloseLoadVehicle(player);
            else
                FrontendLoadVehicleDisplay_Close(player, 0);
        }
        return 1;
    }

    if (source != componentsInfoButton || focusedList != kFocusComponents)
        return 0;
    const LoadVehicleDisplay_ListComponents* const components = LoadVehicleDisplay_ListComponents_c_FromHandle(componentList);
    const int32_t index = XuiList_GetCurrentItem(componentList);
    if (index != kNoItem)
    {
        AssetId block = reinterpret_cast<const LoadVehicleComponent*>(components->components.data +
                                                                      components->components.elementSize * index)
                            ->block;
        IngameView_ShowComponentInfoForBlock(presser(), LoadVehicleDisplay_OnComponentInfoClosed, this, &block, 0, -1, 0, nullptr, 0,
                                             nullptr, nullptr);
    }
    return 1;
}

// 0x825C3C30. The Xbox closes an ingame display a second time on the way out.
void LoadVehicleDisplay_HandleBack(IngameLoadVehicleDisplay* display, Profile* player)
{
    if (display->focusedList == kFocusVehicles && display->categoryCount > 1)
    {
        IngameLoadVehicleDisplay_c_ReturnToCategories(display);
        display->isCategoryOpen = 0;
        LoadVehicleDisplay_SetupFaceButtons(display, player);
        return;
    }
    if (display->callback)
        display->callback(display->callbackData, &kNoBlueprint, 0, 1);
    Audio_PlayCueFromTable(g_frontendSounds, kBackCue);
    if (display->sceneIndex == kIngameScene)
        IngameView_CloseLoadVehicle(player);
    else
        FrontendLoadVehicleDisplay_Close(player, 0);
    IngameView_CloseLoadVehicle(player);
}

// 0x825C3D00. Keeps the face buttons, the frontend preview and the refill up, fills loaded vehicles' items, and
// once the focus rests on a vehicle loads and shows it.
void IngameLoadVehicleDisplay::Update(float frameTime)
{
    if (shownSaveState != entityStateSaveBlueprint_GetState()->isIdle && !isLeaving)
    {
        LoadVehicleDisplay_SetupFaceButtons(this, ScenePlayer(this));
        shownSaveState = entityStateSaveBlueprint_GetState()->isIdle;
    }
    if (sceneIndex == kFrontendScene && preview)
        preview->Update(frameTime, 0);
    if (needsRefill)
    {
        LoadVehicleDisplay_RefillCategories(this, ScenePlayer(this));
        pickingDevice = 0;
        needsRefill = 0;
    }
    LoadVehicleDisplay_ListVehicles* const vehicles = LoadVehicleDisplay_ListVehicles_c_FromHandle(vehicleList);
    if (!vehicles)
        return;
    for (int32_t i = 0; i < static_cast<int32_t>(XuiList_GetItemCount(vehicles->object)); ++i)
        LoadVehicleDisplay_ListVehicles_c_SetupItem(vehicles, i, vehicles->Item(i));
    if (loadingVehicle == kNoItem || !vehicles->vehicles)
        return;
    const BundleRequest* const request = vehicles->vehicles[loadingVehicle].request;
    if (!request)
        return;
    if (request->state == 0)
    {
        if (Time_SinceStartup() - lastNotifyTime >= kLoadDelay)
            LoadVehicleDisplay_ListVehicles_c_QueueEntryLoad(vehicles, &vehicles->vehicles[loadingVehicle]);
        return;
    }
    if (!LoadFinished(request))
        return;
    const int32_t index = loadingVehicle;
    if (index < vehicles->GetItemCount() && LoadFinished(vehicles->vehicles[index].request))
    {
        LoadVehicleDisplay_ShowVehicle(this, index);
        if (vehicles->category.showsHints)
            ApplyHint(vehicles, index);
    }
    loadingVehicle = kNoItem;
}

// 0x8254C3D0. One past the highest saved slot, or, with that past 1000, the first gap from slot 1.
uint32_t Profile_FindFreeBlueprintSlot(Profile* player)
{
    AssetIdList* const saved = AssetIdList_Create(32);
    Storage_FindAssetsByType(saved, 0, player);
    Array* const array = saved->array;
    Array_Sort(array, Compare_S32Ascending);
    const uint32_t count = Array_Count(array);
    const auto* const slots = reinterpret_cast<const uint32_t*>(array->begin);
    uint32_t slot = count ? slots[count - 1] + 1 : 1;
    if (slot > kLastSlotBlueprint)
    {
        if (slots[0] != 1)
            slot = 1;
        else
        {
            for (uint32_t i = 1; i < count; ++i)
            {
                if (slots[i - 1] + 1 < slots[i])
                {
                    slot = slots[i - 1] + 1;
                    break;
                }
            }
        }
    }
    Mem_Free(array);
    Mem_Free(saved);
    return slot <= kLastSlotBlueprint ? slot : 0;
}

// 0x8254FA90
int LoadVehicleComponent_CompareOrder(const void* a, const void* b)
{
    const int32_t left = static_cast<const LoadVehicleComponent*>(a)->order;
    const int32_t right = static_cast<const LoadVehicleComponent*>(b)->order;
    return left < right ? -1 : left > right ? 1 : 0;
}

// 0x825C3FC0. The Xbox doesn't check the vehicle has a load before reading its state.
void LoadVehicleDisplay_ShowVehicle(IngameLoadVehicleDisplay* display, uint32_t index)
{
    LoadVehicleDisplay_ListVehicles* const vehicles = LoadVehicleDisplay_ListVehicles_c_FromHandle(display->vehicleList);
    char16_t text[kTextSize] = {};
    if (const AssetIdList* const ids = vehicles->category.blueprints)
        display->vehicle = *static_cast<const AssetId*>(Array_At(ids->array, index));
    const LoadVehicleDisplay_Vehicle* const vehicle = &vehicles->vehicles[index];
    WString_Printf(text, kTextSize, u"%d", index + 1);
    XuiTextElement_SetText(display->selectedVehicleText, text);

    auto buildComponents = [display] {
        if (!display->showsDials)
        {
            LoadVehicleDisplay_ListComponents_c_BuildFromVehicle(
                LoadVehicleDisplay_ListComponents_c_FromHandle(display->componentList), &display->vehicle,
                ScenePlayer(display));
        }
    };

    if (vehicle->request->state == kRequestLoaded)
    {
        XuiTextElement_SetText(display->vehicleNameText, vehicle->name);
        IngameLoadVehicleDisplay_c_SetStatusDials(display, vehicle->dialValues[0], vehicle->dialValues[1],
                                                  vehicle->dialValues[2], vehicle->dialValues[3], vehicle->dialValues[4],
                                                  vehicle->blockCount);
        buildComponents();
        if (BlueprintPreview* const old = display->preview)
        {
            RetirePreview(old);
            display->preview = nullptr;
        }
        BlueprintPreview* const preview = new BlueprintPreview(g_uiWorld, &display->vehicle, ScenePlayer(display));
        if (preview)
            preview->loadVehicleDisplay = display;
        display->preview = preview;
        XuiClassDynamicTexture* const texture = XuiClass_DynamicTexture_c_FromHandle(display->previewTexture);
        texture->cullMode = 2;
        texture->draw = BlueprintPreview_DrawTexture;
        texture->drawData = display->preview;
        return;
    }

    GameText_GetIngame("loadvehicledisplay_corruptvehicle", text, kTextSize, 1);
    XuiTextElement_SetText(display->vehicleNameText, text);
    IngameLoadVehicleDisplay_c_SetStatusDials(display, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0);
    buildComponents();
    if (BlueprintPreview* const old = display->preview)
    {
        RetirePreview(old);
        display->preview = nullptr;
        if (XuiClassDynamicTexture* const texture = XuiClass_DynamicTexture_c_FromHandle(display->previewTexture))
        {
            texture->draw = nullptr;
            texture->drawData = nullptr;
            XuiClassDynamicTexture_Clear(texture);
        }
    }
}

// 0x825C42B8. Labels A select while a vehicle may be picked, B back, X the display toggle once a category is
// open, and in the load, save and delete modes Y the storage device for a player who hasn't one.
void LoadVehicleDisplay_SetupFaceButtons(IngameLoadVehicleDisplay* display, Profile* player)
{
    IngameView_ShowButtonMenu(player, CameraSystem_IsSplitScreen() ? 2 : 4);
    const char* storage = "";
    if (display->mode <= kModeDelete)
    {
        const Profile* const owner = ScenePlayer(display);
        if (owner && !owner->isSignedOut)
            storage = CameraSystem_IsSplitScreen() ? "ChooseStorageDeviceShort" : "ChooseStorageDevice";
    }
    const char* const toggle = display->isCategoryOpen ? "toggledisplay" : "";
    const char* const select = display->canPick && entityStateSaveBlueprint_GetState()->isIdle ? "select" : "";
    FullButtonMenu_SetAllLabels(player, select, "back", toggle, storage, "", "", "", "", "", "");
    if (display->focusedList == kFocusComponents)
        FullButtonMenu_SetRightBumperToInfo(player);
}

// 0x825C4480. The Xbox doesn't bounds-check the vehicle's dialog hint.
int32_t LoadVehicleDisplay_OnSelectionMoved(IngameLoadVehicleDisplay* display, void* source, int32_t unk, int32_t* handled)
{
    (void)unk;
    display->lastNotifyTime = Time_SinceStartup();
    if (source == display->vehicleList)
    {
        const int32_t index = XuiList_GetCurrentItem(display->vehicleList);
        display->focusedList = kFocusVehicles;
        if (index != kNoItem)
        {
            LoadVehicleDisplay_ListVehicles* const vehicles =
                LoadVehicleDisplay_ListVehicles_c_FromHandle(display->vehicleList);
            *handled = 1;
            XuiElementSetShow(display->leftArrow, 0);
            XuiElementSetShow(display->rightArrow, !display->showsDials);
            Audio_PlayCueFromTable(g_frontendSounds, kListMoveSound);
            if (const AssetIdList* const ids = vehicles->category.blueprints)
                display->vehicle = *static_cast<const AssetId*>(Array_At(ids->array, index));
            const BundleRequest* const request = vehicles->vehicles[index].request;
            if (request && LoadFinished(request))
            {
                LoadVehicleDisplay_ShowVehicle(display, index);
                if (vehicles->category.showsHints)
                    ApplyHint(vehicles, index);
                display->loadingVehicle = kNoItem;
            }
            else
            {
                display->loadingVehicle = index;
                if (display->preview)
                {
                    XuiClassDynamicTexture* const texture = XuiClass_DynamicTexture_c_FromHandle(display->previewTexture);
                    texture->draw = nullptr;
                    texture->drawData = nullptr;
                    XuiClassDynamicTexture_Clear(texture);
                    RetirePreview(display->preview);
                    display->preview = nullptr;
                }
            }
        }
    }
    else if (source == display->componentList)
    {
        if (display->focusedList == kFocusComponents)
            LoadVehicleDisplay_HighlightComponent(display);
        display->focusedList = kFocusComponents;
        if (XuiList_GetCurrentItem(display->componentList) != kNoItem)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kListMoveSound);
            *handled = 1;
        }
    }
    else if (source == display->categoryList)
    {
        display->focusedList = kFocusCategories;
        const int32_t index = XuiList_GetCurrentItem(display->categoryList);
        XuiElementSetShow(display->leftArrow, 0);
        XuiElementSetShow(display->rightArrow, 0);
        if (index != kNoItem)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kListMoveSound);
            *handled = 1;
        }
    }
    else if (display->focusedList == kFocusComponents)
    {
        LoadVehicleDisplay_HighlightComponent(display);
        XuiElementSetShow(display->leftArrow, 1);
        XuiElementSetShow(display->rightArrow, 0);
        *handled = 1;
    }
    if (!display->hadSelectionChange)
        display->hadSelectionChange = 1;
    return 0;
}

// 0x825C4750
bool LoadVehicleDisplay_RefillAfterDelete(IngameLoadVehicleDisplay* display)
{
    IngameLoadVehicleDisplay_c_SetMenuMode(display, display->mode, nullptr, display->saveSize);
    if (display->focusedList == kFocusVehicles && !LoadVehicleDisplay_ListVehicles_c_FromHandle(display->vehicleList)->GetItemCount())
    {
        if (BlueprintPreview* const old = display->preview)
        {
            RetirePreview(old);
            display->preview = nullptr;
            if (XuiClassDynamicTexture* const texture = XuiClass_DynamicTexture_c_FromHandle(display->previewTexture))
            {
                texture->draw = nullptr;
                texture->drawData = nullptr;
                XuiClassDynamicTexture_Clear(texture);
            }
        }
        return false;
    }
    return LoadVehicleDisplay_ListCategories_c_FromHandle(display->categoryList)->GetItemCount() > 0;
}

// 0x825C4740. The Xbox doesn't call UIScene's.
void IngameLoadVehicleDisplay::OnTransitionOut(bool)
{
    isLeaving = 1;
}

// 0x825C4828
bool LoadVehicleDisplay_RefillCategories(IngameLoadVehicleDisplay* display, Profile* player)
{
    LoadVehicleDisplay_ListCategories* const categories =
        LoadVehicleDisplay_ListCategories_c_FromHandle(display->categoryList);
    const int32_t focus = display->focusedList;
    const int32_t before = display->categoryCount;
    const int32_t open = display->openCategory;
    display->categoryCount =
        LoadVehicleDisplay_ListCategories_c_Populate(categories, display->mode, player, &display->firstVehicle);
    if (before == display->categoryCount && display->categoryCount && open <= display->categoryCount && open != kNoItem)
        IngameLoadVehicleDisplay_c_OpenCategory(display, open);
    else if (focus != kFocusCategories)
        IngameLoadVehicleDisplay_c_ReturnToCategories(display);
    return categories->GetItemCount() > 0;
}

// 0x825C48D0
void IngameLoadVehicleDisplay_c_SetMenuMode(IngameLoadVehicleDisplay* display, uint32_t mode, const uint32_t* selectedBlueprint,
                                            int32_t saveSize)
{
    static constexpr const char* kTitles[] = {
        "loadvehicledisplay_loadmenu",   "loadvehicledisplay_savemenu",      "loadvehicledisplay_deletemenu",
        "loadvehicledisplay_buymenu",    "loadvehicledisplay_awardmenu",     "loadvehicledisplay_templatesmenu",
        "loadvehicledisplay_send",
    };
    char16_t title[kTextSize] = {};
    LoadVehicleDisplay_ListCategories* const categories =
        LoadVehicleDisplay_ListCategories_c_FromHandle(display->categoryList);
    display->saveSize = saveSize;
    display->isCategoryOpen = 0;
    display->canPick = entityStateSaveBlueprint_GetState()->isIdle;
    if (mode <= kModeSend)
        GameText_GetIngame(kTitles[mode], title, kTextSize, 1);
    if (mode == kModeAwarded)
        display->canPick = 0;
    display->mode = mode;
    if (selectedBlueprint)
        display->firstVehicle = *selectedBlueprint;
    XuiTextElement_SetText(display->titleText, title);
    display->categoryCount =
        LoadVehicleDisplay_ListCategories_c_Populate(categories, display->mode, ScenePlayer(display), &display->firstVehicle);
    if (display->categoryCount == 0)
    {
        display->canPick = 0;
        display->isCategoryOpen = 0;
    }
    else if (display->categoryCount == 1)
    {
        IngameLoadVehicleDisplay_c_OpenCategory(display, 0);
        if (!XuiList_GetItemCount(LoadVehicleDisplay_ListVehicles_c_FromHandle(display->vehicleList)->object))
        {
            display->canPick = 0;
            display->isCategoryOpen = 0;
        }
    }
    else
    {
        display->focusedList = kFocusCategories;
        XuiElement_FocusForUser(display->categoryList, display->userIndex);
    }
    LoadVehicleDisplay_SetupFaceButtons(display, ScenePlayer(display));
}

// 0x825C4AA8
void IngameLoadVehicleDisplay_c_SetStatusDials(IngameLoadVehicleDisplay* display, float power, float fuel, float ammo,
                                               float weight, float strength, int32_t blockCount)
{
    const float values[] = {power, fuel, ammo, weight, static_cast<float>(blockCount), strength};
    for (int32_t i = 0; i < 6; ++i)
    {
        StatusDial* const dial = StatusDial_FromHandle(display->dials[i]);
        StatusDial_ValueToNeedle(dial, values[i], &dial->targetNeedle);
        StatusDial_SetBandForValue(dial, values[i], false);
    }
}

// 0x825C4C08. The Xbox prints the key with "%s_%ls" into 64 bytes; the texts are ASCII, narrowed one by one here.
void IngameLoadVehicleDisplay_c_SetLocalizedLabels(IngameLoadVehicleDisplay* display)
{
    constexpr const char* kSection = "editordisplay"; // off_82D8C000[0]
    constexpr size_t kKeySize = 64;
    for (void* const title : display->dialTitles)
    {
        const char16_t* current = XuiTextElement_GetText(title);
        if (!current)
            current = u"(null)";
        std::string key = std::string(kSection) + "_";
        for (const char16_t* c = current; *c; ++c)
            key += static_cast<char>(*c);
        if (key.size() > kKeySize - 1)
            key.resize(kKeySize - 1);
        char16_t text[kTextSize] = {};
        GameText_GetIngame(key.c_str(), text, kTextSize, 1);
        XuiTextElement_SetText(title, text);
    }
}

// 0x825C4DF8
void IngameLoadVehicleDisplay_c_OpenCategory(IngameLoadVehicleDisplay* display, int32_t index)
{
    Profile* const player = ScenePlayer(display);
    char16_t text[kTextSize] = {};
    display->openCategory = index;
    display->isCategoryOpen = 1;
    LoadVehicleDisplay_ListCategories* const categories =
        LoadVehicleDisplay_ListCategories_c_FromHandle(display->categoryList);
    const auto* const category = reinterpret_cast<const LoadVehicleCategory*>(
        categories->categories.data + categories->categories.elementSize * index);
    LoadVehicleDisplay_ListVehicles* const vehicles = LoadVehicleDisplay_ListVehicles_c_FromHandle(display->vehicleList);
    const int32_t selected = LoadVehicleDisplay_ListVehicles_c_SetCategory(vehicles, category, player, &display->firstVehicle);
    if (selected != kNoItem)
        XuiList_SetCurrentItemInView(display->vehicleList, selected);
    XuiElementSetShow(display->notesHeader, category->showsPrices);
    GameText_GetIngame(category->nameKey, text, kTextSize, 1);
    XuiTextElement_SetText(display->categoryText, text);
    XuiElementSetShow(display->categoryText, 1);
    XuiElementSetShow(display->categoryList, 0);
    XuiElementSetShow(display->vehicleList, 1);
    XuiElement_FocusForUser(display->vehicleList, display->userIndex);
    display->focusedList = kFocusVehicles;
    WString_Printf(text, kTextSize, u"%d", vehicles->itemCount); // the Xbox asks the list's GetItemCount
    XuiTextElement_SetText(display->vehicleCountText, text);
    XuiElementSetShow(display->vehicleCountText, 1);
    XuiElementSetShow(display->selectedVehicleText, 1);
    XuiElementSetShow(display->slash, 1);
    LoadVehicleDisplay_SetupFaceButtons(display, player);
}

// 0x825C4F78. The preview's texture is cleared, though the preview is left as it is.
void IngameLoadVehicleDisplay_c_ReturnToCategories(IngameLoadVehicleDisplay* display)
{
    ClearPreviewTexture(display);
    XuiElementSetShow(display->notesHeader, 0);
    XuiElementSetShow(display->categoryText, 0);
    XuiElementSetShow(display->categoryList, 1);
    XuiElementSetShow(display->vehicleList, 0);
    XuiElementSetShow(display->vehicleCountText, 0);
    XuiElementSetShow(display->selectedVehicleText, 0);
    XuiElementSetShow(display->slash, 0);
    XuiTextElement_SetText(display->vehicleNameText, u"");
    display->focusedList = kFocusCategories;
    XuiElement_FocusForUser(display->categoryList, display->userIndex);
}

// 0x825C5040. The components list comes back rebuilt for the vehicle shown; the dials focus the vehicles.
void IngameLoadVehicleDisplay_c_ToggleComponentList(IngameLoadVehicleDisplay* display, int32_t force)
{
    if (display->focusedList != kFocusVehicles && display->focusedList != kFocusComponents && !force)
        return;
    display->showsDials = !display->showsDials;
    if (!display->showsDials)
    {
        LoadVehicleDisplay_ListComponents_c_BuildFromVehicle(
            LoadVehicleDisplay_ListComponents_c_FromHandle(display->componentList), &display->vehicle, ScenePlayer(display));
        XuiElementSetShow(display->leftArrow, 0);
        XuiElementSetShow(display->rightArrow, 1);
    }
    else
    {
        display->focusedList = kFocusVehicles;
        XuiElement_FocusForUser(display->vehicleList, display->userIndex);
        XuiElementSetShow(display->leftArrow, 0);
        XuiElementSetShow(display->rightArrow, 0);
    }
    XuiElementSetShow(display->dialsGroup, display->showsDials);
    XuiElementSetShow(display->componentList, !display->showsDials);
}

// 0x825C5140. Nothing without the world, the player or a problem.
void IngameLoadVehicleDisplay_c_ShowVehicleProblemsDialog(IngameLoadVehicleDisplay* display,
                                                          const LoadVehicleDisplay_Vehicle* vehicle, bool loads)
{
    Profile* const player = ScenePlayer(display);
    const uint32_t problems = loads ? vehicle->warnings : vehicle->blockingProblems;
    if (!g_uiWorld || !player || !problems)
        return;
    constexpr int32_t kProblemTextSize = 256;
    std::u16string texts;
    uint32_t count = 0;
    for (const auto& problem : kVehicleProblems)
    {
        if (!(problem.bit & problems))
            continue;
        char16_t text[kProblemTextSize] = {};
        GameText_GetIngame(problem.key, text, kProblemTextSize, 1);
        texts += count ? u"|" : u"";
        texts += text;
        ++count;
    }
    QueueListDialog(loads ? "dialog_vehicleloadedbutmayhaveproblems" : "dialog_vehicleunloadable", player, count,
                    texts);
}

// 0x825C5338
void LoadVehicleDisplay_HighlightComponent(IngameLoadVehicleDisplay* display)
{
    BlueprintPreview* const preview = display->preview;
    if (!preview)
        return;
    for (int32_t i = 0; i < preview->blockCount; ++i)
        preview->blocks[i].isHighlighted = 0;
    const int32_t index = XuiList_GetCurrentItem(display->componentList);
    FullButtonMenu_SetRightBumperToInfo(ScenePlayer(display));
    if (index == kNoItem)
        return;
    LoadVehicleDisplay_ListComponents* const components =
        LoadVehicleDisplay_ListComponents_c_FromHandle(display->componentList);
    const AssetId block = reinterpret_cast<const LoadVehicleComponent*>(
                              components->components.data + components->components.elementSize * index)
                              ->block;
    for (int32_t i = 0; i < display->preview->blockCount; ++i)
    {
        if (Movie_SameAsset(&display->preview->blocks[i].asset, &block))
            display->preview->blocks[i].isHighlighted = 1;
    }
}

// 0x825C5458 is LoadVehicleDisplay_ListVehicles_c's deleting dtor: the body below, then Mem_Free.
// 0x825C54A8. The level drops the vehicle's dialog hint, and the vehicles and their loads go.
LoadVehicleDisplay_ListVehicles::~LoadVehicleDisplay_ListVehicles()
{
    if (category.showsHints && g_uiWorld && player)
    {
        WorldLevel* const level = g_uiWorld->level;
        level->previousHint.dialogId = 0;
        level->hint.dialogId = 0;
        Dialog_EndHeldForPlayer(level->dialogQueue, player);
    }
    LoadVehicleDisplay_ListVehicles_c_FreeEntries(this);
    itemCount = 0;
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t LoadVehicleDisplay_ListVehicles::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x82CC58A8, shared
int32_t LoadVehicleDisplay_ListVehicles::GetItemCount()
{
    return itemCount;
}

// 0x825C5628. The Xbox reads the id unchecked past the category's end.
void LoadVehicleDisplay_ListVehicles_c_GetEntry(const LoadVehicleDisplay_ListVehicles* list, uint32_t index,
                                                AssetId* blueprint, int32_t* price)
{
    if (const AssetIdList* const ids = list->category.blueprints)
        *blueprint = *static_cast<const AssetId*>(Array_At(ids->array, index));
    if (!price)
        return;
    const Array* const prices = list->category.prices;
    *price = list->category.showsPrices ? *reinterpret_cast<const int32_t*>(prices->begin + prices->elementSize * index) : 0;
}

// 0x825C56B0. The empty slot is "create new"; a saved blueprint shows its save tag's name until it's loaded, and
// any other starts loading.
int32_t LoadVehicleDisplay_ListVehicles::FillItem(int32_t index, GameListItem* item)
{
    char16_t text[kTextSize] = {};
    const auto* const id = static_cast<const AssetId*>(Array_At(category.blueprints->array, static_cast<uint32_t>(index)));
    LoadVehicleDisplay_Vehicle* const vehicle = &vehicles[index];
    if (!*id)
    {
        GameText_GetIngame("loadvehicledisplay_createnew", text, kTextSize, 1);
        vehicle->isCreateNew = 1;
        ListItem_SetText(item, 0, text);
        vehicle->canPick = 1;
        return 1;
    }
    vehicle->isCreateNew = 0;
    if (Storage_GetAssetTitle(id, text, kTextSize, player))
    {
        vehicle->needsSetup = 1;
        vehicle->request = NewRequest(id, player);
        char16_t tag[kTextSize] = {};
        GameText_GetIngame("loadvehicledisplay_vehiclesavetag", tag, kTextSize, 1);
        WString_CopyS(vehicle->name, kTextSize, text + WString_Length(tag));
        ListItem_SetText(item, 0, vehicle->name);
        return 1;
    }
    vehicle->needsSetup = 1;
    vehicle->request = NewRequest(id, player);
    StartLoad(vehicle->request);
    return 1;
}

// 0x825C5958. Problems that stop a vehicle are blockingProblems's, the rest warnings's; online most stop it.
void LoadVehicleDisplay_ListVehicles_c_SetupItem(LoadVehicleDisplay_ListVehicles* list, uint32_t index,
                                                 GameListItem* item)
{
    LoadVehicleDisplay_Vehicle* const vehicle = &list->vehicles[index];
    BundleRequest* const request = vehicle->request;
    if (!vehicle->needsSetup || !request || !LoadFinished(request))
        return;
    vehicle->needsSetup = 0;
    if (vehicle->isCreateNew)
    {
        ListItem_SetText(item, 0, u"Create New");
        vehicle->canPick = 1;
        return;
    }
    const LoadVehicleCategory& category = list->category;
    vehicle->warnings = 0;
    vehicle->blockingProblems = 0;
    vehicle->givesOnlineAdvice = category.givesOnlineAdvice;
    AssetId icon = 0;
    if (request->state != kRequestLoaded)
    {
        if (category.reportsCorrupt)
            vehicle->blockingProblems |= kProblemCorrupt;
        else
            vehicle->canPick = 1;
        NamedAssets_Find("vehicle_unloadable_icon", &icon);
        ListItem_SetImageAsset(item, 0, &icon);
        return;
    }

    const Array* const ids = category.blueprints->array;
    const auto* const id =
        index < Array_Count(ids) ? reinterpret_cast<const AssetId*>(ids->begin + ids->elementSize * index) : nullptr;
    if (!request->isReleasing)
    {
        std::atomic_thread_fence(std::memory_order_release);
        request->isReleasing = 1;
    }
    const auto* const blueprint = static_cast<const VehicleBlueprint*>(request->asset);
    char16_t text[kTextSize] = {};
    VehicleBlueprint_GetDisplayName(blueprint, text, kTextSize);
    WString_CopyS(vehicle->name, kTextSize, text);
    ListItem_SetText(item, 0, text);
    item->userData = const_cast<AssetId*>(id);
    uint32_t& online = g_isOnline ? vehicle->blockingProblems : vehicle->warnings;
    if (category.checksParts && !GarageBlocks_HasEnoughForBlueprint(id, list->player))
        online |= kProblemParts;
    int32_t connected = 0;
    VehicleBlueprint_GetStats(blueprint, &vehicle->dialValues[0], &vehicle->dialValues[1], &vehicle->dialValues[2],
                                       &vehicle->dialValues[3], &vehicle->dialValues[4], &vehicle->blockCount, &connected);
    vehicle->blockBits = blueprint->blockBits;
    if (category.checksRestrictions)
    {
        int32_t under = 0;
        if (VehicleBlueprint_BreaksBlockLimits(g_uiWorld->level, blueprint, &under))
            (under ? vehicle->blockingProblems : vehicle->warnings) |= kProblemRestrictions;
    }
    if (category.needsSeat && !blueprint->hasDriverSeat)
        vehicle->blockingProblems |= kProblemNoSeat;
    if (category.needsConnected && !connected)
        online |= kProblemNotConnected;
    if (category.needsBlocks && vehicle->blockCount <= 0)
        vehicle->blockingProblems |= kProblemEmpty;
    vehicle->canPick = vehicle->blockingProblems == 0;
    if (vehicle->blockingProblems || vehicle->warnings)
    {
        NamedAssets_Find(vehicle->blockingProblems ? "vehicle_unloadable_icon" : "warning_icon", &icon);
        ListItem_SetImageAsset(item, 0, &icon);
    }
    if (category.showsPrices)
    {
        const Array* const prices = category.prices;
        WString_Printf(text, kTextSize, u"%d",
                       *reinterpret_cast<const int32_t*>(prices->begin + prices->elementSize * index));
        ListItem_SetText(item, 2, text);
    }
}

// 0x825C5548. The Xbox pops the queue one by one.
void LoadVehicleDisplay_ListVehicles_c_FreeEntries(LoadVehicleDisplay_ListVehicles* list)
{
    if (list->vehicles)
    {
        for (int32_t i = 0; i < list->itemCount; ++i)
        {
            if (BundleRequest* const request = list->vehicles[i].request)
            {
                BundleRequest_IsDone(request);
                list->vehicles[i].request = nullptr;
            }
        }
        Mem_Free(list->vehicles);
        list->vehicles = nullptr;
    }
    list->queuedVehicles.clear();
}

// 0x825C5D98
int32_t LoadVehicleDisplay_ListVehicles_c_SetCategory(LoadVehicleDisplay_ListVehicles* list,
                                                      const LoadVehicleCategory* category, Profile* player,
                                                      const AssetId* select)
{
    int32_t selected = kNoItem;
    if (list->itemCount)
        DeleteItems(list);
    LoadVehicleDisplay_ListVehicles_c_FreeEntries(list);
    list->category = *category;
    list->player = player;
    list->firstVehicle = select ? *select : 0;
    list->itemCount = static_cast<int32_t>(Array_Count(list->category.blueprints->array));
    if (list->itemCount > 0)
    {
        list->vehicles = static_cast<LoadVehicleDisplay_Vehicle*>(
            Mem_AllocZeroed(sizeof(LoadVehicleDisplay_Vehicle) * static_cast<uint32_t>(list->itemCount)));
        XuiClassList_InsertItemsAtTop(list, list->itemCount);
    }
    if (list->firstVehicle)
    {
        const Array* const ids = list->category.blueprints->array;
        const auto* const begin = reinterpret_cast<const AssetId*>(ids->begin);
        const auto* const end = reinterpret_cast<const AssetId*>(ids->end);
        for (const AssetId* id = begin; id < end; ++id)
        {
            if (*id == list->firstVehicle)
            {
                selected = static_cast<int32_t>(id - begin);
                break;
            }
        }
    }
    NotifyDisplay(list->object);
    return selected;
}

// 0x825C5F00. The oldest queued vehicle's load goes once more than ten are queued.
void LoadVehicleDisplay_ListVehicles_c_QueueEntryLoad(LoadVehicleDisplay_ListVehicles* list,
                                                      LoadVehicleDisplay_Vehicle* vehicle)
{
    if (list->queuedVehicles.size() > kMaxQueuedLoads)
    {
        LoadVehicleDisplay_Vehicle* const oldest = list->queuedVehicles.front();
        list->queuedVehicles.pop_front();
        BundleRequest_IsDone(oldest->request);
        oldest->request = nullptr;
    }
    StartLoad(vehicle->request);
    list->queuedVehicles.push_back(vehicle);
}

// 0x825C6088 is LoadVehicleDisplay_ListComponents_c's deleting dtor: the body below, then Mem_Free.
// 0x825C60D8
LoadVehicleDisplay_ListComponents::~LoadVehicleDisplay_ListComponents()
{
    InlineArray_Free(&components);
    itemCount = 0;
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t LoadVehicleDisplay_ListComponents::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x82CC58A8, shared
int32_t LoadVehicleDisplay_ListComponents::GetItemCount()
{
    return itemCount;
}

// 0x825C6128. The block's name, and how many the vehicle has; red with how many the player has when that's fewer.
int32_t LoadVehicleDisplay_ListComponents::FillItem(int32_t index, GameListItem* item)
{
    constexpr uint32_t kShortColour = 0xFFFF0000;
    char16_t text[kTextSize] = {};
    const auto* const component =
        reinterpret_cast<const LoadVehicleComponent*>(components.data + components.elementSize * index);
    if (void* const asset = Asset_Get(&component->block, 1))
    {
        LocTextReader_Get(&g_blockText, static_cast<const GarageBlockAsset*>(asset)->textKey, text, kTextSize, 1);
        Asset_Release(asset);
    }
    const int32_t found = GarageBlockSets_FindBlockIndex(&component->block);
    const int32_t owned = found == -1 ? 0
                                      : InlineArray_Begin<GarageBlock>(g_garageBlocks)[found]
                                            .counts[Player_SlotFromController(player)]
                                            .total;
    ListItem_SetText(item, 0, text);
    if (owned < component->count)
    {
        for (int32_t column = 0; column < 2; ++column)
        {
            item->columns[column].colour = kShortColour;
            item->columns[column].hasColour = 1;
        }
        WString_Printf(text, kTextSize, u"%d/%d", owned, component->count);
    }
    else
    {
        WString_Printf(text, kTextSize, u"%d", component->count);
    }
    ListItem_SetText(item, 1, text);
    return 1;
}

// 0x825C6270. A slot blueprint loads from the player's storage, any other from its asset.
void LoadVehicleDisplay_ListComponents_c_BuildFromVehicle(LoadVehicleDisplay_ListComponents* list,
                                                          const AssetId* blueprint, Profile* player)
{
    if (list->itemCount)
        DeleteItems(list);
    list->components.count = 0;
    list->components.end = list->components.data;
    list->player = player;
    if (blueprint && *blueprint)
    {
        void* const data = *blueprint <= kLastSlotBlueprint ? Storage_LoadAssetSync(blueprint, player, 0, 0, 0)
                                                            : Asset_Get(blueprint, 1);
        if (data)
        {
            const auto* const vehicle = static_cast<const VehicleBlueprint*>(data);
            for (uint32_t b = 0; b < vehicle->blockCount; ++b)
            {
                const AssetId& block = vehicle->blocks[b].asset;
                LoadVehicleComponent* found = nullptr;
                for (auto* it = InlineArray_Begin<LoadVehicleComponent>(list->components);
                     it < InlineArray_End<LoadVehicleComponent>(list->components); ++it)
                {
                    if (Movie_SameAsset(&block, &it->block))
                    {
                        found = it;
                        break;
                    }
                }
                if (found)
                    ++found->count;
                else
                {
                    auto* const component = static_cast<LoadVehicleComponent*>(InlineArray_Push(&list->components));
                    component->block = block;
                    component->count = 1;
                }
            }
            Asset_Release(data);
        }
    }

    AssetId orderId;
    NamedAssets_Find("vehicleBlockOrder", &orderId);
    void* const order = Asset_Get(&orderId, 0);
    const auto* const blocks = static_cast<const AssetId*>(order);
    for (auto* it = InlineArray_Begin<LoadVehicleComponent>(list->components);
         it < InlineArray_End<LoadVehicleComponent>(list->components); ++it)
    {
        int32_t count = 0;
        if (blocks)
        {
            while (blocks[count])
                ++count;
        }
        it->order = kNoItem;
        for (int32_t i = 0; i < count; ++i)
        {
            if (Movie_SameAsset(it, &blocks[i]))
            {
                it->order = i;
                break;
            }
        }
    }
    if (order)
        Asset_Release(order);
    InlineArray_Sort(&list->components, LoadVehicleComponent_CompareOrder);
    list->itemCount = list->components.count;
    if (list->itemCount)
        XuiClassList_InsertItemsAtTop(list, list->itemCount);
    NotifyDisplay(list->object);
}

// 0x825C64E8 is LoadVehicleDisplay_ListCategories_c's deleting dtor: the body below, then Mem_Free.
// 0x825C6538
LoadVehicleDisplay_ListCategories::~LoadVehicleDisplay_ListCategories()
{
    if (categories.end != categories.data)
    {
        for (auto* it = InlineArray_Begin<LoadVehicleCategory>(categories); it < InlineArray_End<LoadVehicleCategory>(categories);
             ++it)
            FreeCategory(it);
    }
    InlineArray_Free(&categories);
    itemCount = 0;
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t LoadVehicleDisplay_ListCategories::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x82CC58A8, shared
int32_t LoadVehicleDisplay_ListCategories::GetItemCount()
{
    return itemCount;
}

// 0x825C65E8. The category's name and how many vehicles it has.
int32_t LoadVehicleDisplay_ListCategories::FillItem(int32_t index, GameListItem* item)
{
    char16_t text[kTextSize] = {};
    const auto* const category = reinterpret_cast<const LoadVehicleCategory*>(categories.data + categories.elementSize * index);
    GameText_GetIngame(category->nameKey, text, kTextSize, 1);
    ListItem_SetText(item, 0, text);
    WString_Printf(text, kTextSize, u"%d", static_cast<int32_t>(Array_Count(category->blueprints->array)));
    ListItem_SetText(item, 1, text);
    return 1;
}

// 0x825C66A0
int32_t LoadVehicleDisplay_ListCategories_c_Populate(LoadVehicleDisplay_ListCategories* list, uint32_t mode,
                                                     Profile* player, const AssetId* select)
{
    list->firstVehicle = select ? *select : 0;
    if (list->itemCount)
        DeleteItems(list);
    InlineArray& categories = list->categories;
    if (categories.end != categories.data)
    {
        for (auto* it = InlineArray_Begin<LoadVehicleCategory>(categories);
             it < InlineArray_End<LoadVehicleCategory>(categories); ++it)
            FreeCategory(it);
        categories.count = 0;
        categories.end = categories.data;
    }
    list->player = player;
    switch (mode)
    {
    case kModeLoad:
        if (g_demoFlag[0])
            LoadVehicleDisplay_ListCategories_c_AddE3Category(list);
        else
            LoadVehicleDisplay_ListCategories_c_AddLoadCategories(list);
        break;
    case kModeSave:
        LoadVehicleDisplay_ListCategories_c_AddSaveCategory(list);
        break;
    case kModeDelete:
        LoadVehicleDisplay_ListCategories_c_AddDeleteCategory(list);
        break;
    case kModeBuy:
        LoadVehicleDisplay_ListCategories_c_AddBuyCategory(list);
        break;
    case kModeAwarded:
        LoadVehicleDisplay_ListCategories_c_AddAwardedCategory(list);
        break;
    case kModeTemplates:
        LoadVehicleDisplay_ListCategories_c_AddTemplatesCategory(list);
        break;
    case kModeSend:
        LoadVehicleDisplay_ListCategories_c_AddSendCategory(list);
        break;
    default:
        break;
    }
    for (auto* it = InlineArray_Begin<LoadVehicleCategory>(categories);
         it < InlineArray_End<LoadVehicleCategory>(categories);)
    {
        if (Array_Count(it->blueprints->array) == 0)
        {
            FreeCategory(it);
            InlineArray_Remove(&categories, it);
            continue;
        }
        ++it;
    }
    list->itemCount = categories.count;
    if (list->itemCount)
        XuiClassList_InsertItemsAtTop(list, list->itemCount);
    NotifyDisplay(list->object);
    return list->itemCount;
}

// 0x825C6908. The shop's vehicles the player hasn't bought, from each tier opened, with their prices and hints.
// The Xbox reads the shop settings unchecked.
void LoadVehicleDisplay_ListCategories_c_AddBuyCategory(LoadVehicleDisplay_ListCategories* list)
{
    LoadVehicleCategory* const category = NewCategory(list, "bp_category_buy");
    category->showsPrices = 1;
    category->showsHints = 1;
    const Profile* const player = list->player;
    void* const settings = GetShopSettings();
    ForEachOpenShopTier(settings, player, [category, player](const BlueprintUnlockRow& row) {
        if (HasFlagNamed(player, row.ownedFlag) || !row.blueprint)
            return;
        AssetIdList_Add(category->blueprints, &row.blueprint);
        *static_cast<int32_t*>(Array_Push(&category->prices)) = static_cast<int32_t>(row.price);
        *static_cast<LevelDialogHint*>(Array_Push(&category->hints)) = row.hint;
    });
    if (settings)
        Asset_Release(settings);
}

// 0x825C6B60. Online the multiplayer game's vehicle, then the player's saves, the log's choices with the DLC carpark
// vehicles, what they've bought, the golf carts, and with the DLC the sns2 vehicles.
void LoadVehicleDisplay_ListCategories_c_AddLoadCategories(LoadVehicleDisplay_ListCategories* list)
{
    const WorldLevel* const level = g_uiWorld->level;
    const bool online = g_isOnline != 0;
    const int32_t needsConnected = OnlineOutsideLobby();
    const int32_t checksRestrictions = !online && level->gameId && level->blockLimits;
    const int32_t needsSeat = OnlineOutsideLobby();
    const Profile* const player = list->player;
    auto setFlags = [&](LoadVehicleCategory* category) {
        category->checksParts = 1;
        category->needsBlocks = 1;
        category->needsConnected = needsConnected;
        category->isOnline = online;
        category->checksRestrictions = checksRestrictions;
        category->needsSeat = needsSeat;
        category->givesOnlineAdvice = 1;
    };

    if (online)
    {
        LoadVehicleCategory* const mp = NewCategory(list, "bp_category_mp");
        mp->needsBlocks = 1;
        mp->needsConnected = needsConnected;
        mp->isOnline = online;
        mp->checksRestrictions = checksRestrictions;
        if (level->gameVehicleId)
            AssetIdList_Add(mp->blueprints, &level->gameVehicleId);
    }

    LoadVehicleCategory* const custom = NewCategory(list, "bp_category_custom");
    setFlags(custom);
    custom->reportsCorrupt = 1;
    if (list->player)
        Storage_FindAssetsByType(custom->blueprints, 0, list->player);
    SortDescending(custom->blueprints);

    LoadVehicleCategory* const logChoice = NewCategory(list, "bp_category_logchoice");
    setFlags(logChoice);
    AddOwnedRows(logChoice, player, "logchoice_blueprints", false);
    if (g_loadedDlcCount > 0)
    {
        for (const auto& vehicle : kCarparkVehicles)
        {
            if (HasFlag(player, vehicle.flag))
            {
                const AssetId id = AssetId_FromName(vehicle.name, 0);
                AssetIdList_Add(logChoice->blueprints, &id);
            }
        }
    }

    LoadVehicleCategory* const bought = NewCategory(list, "bp_category_buy");
    setFlags(bought);
    void* const settings = GetShopSettings();
    AddOwnedRows(bought, player, "unlockable_blueprints", false);
    ForEachOpenShopTier(settings, player, [bought, player](const BlueprintUnlockRow& row) {
        if (HasFlagNamed(player, row.ownedFlag) && row.blueprint)
            AssetIdList_Add(bought->blueprints, &row.blueprint);
    });
    if (settings)
        Asset_Release(settings);

    LoadVehicleCategory* const golfCarts = NewCategory(list, "bp_category_golfcarts");
    setFlags(golfCarts);
    AddOwnedRows(golfCarts, player, "unlockable_golfcarts", true);

    bool anySns2 = false;
    for (uint32_t i = 0; i < std::size(g_sns2Blueprints); ++i)
        anySns2 = anySns2 || HasFlag(player, kSns2FirstFlag + i);
    if (g_loadedDlcCount > 0 && anySns2)
    {
        LoadVehicleCategory* const sns2 = NewCategory(list, "bp_category_sns2");
        setFlags(sns2);
        for (uint32_t i = 0; i < std::size(g_sns2Blueprints); ++i)
        {
            if (HasFlag(player, kSns2FirstFlag + i))
                AssetIdList_Add(sns2->blueprints, &g_sns2Blueprints[i]);
        }
    }
}

// 0x825C75F8. The template vehicles the player has.
void LoadVehicleDisplay_ListCategories_c_AddTemplatesCategory(LoadVehicleDisplay_ListCategories* list)
{
    const int32_t online = g_isOnline;
    const int32_t needsConnected = OnlineOutsideLobby();
    const int32_t needsSeat = OnlineOutsideLobby();
    LoadVehicleCategory* const category = NewCategory(list, "bp_category_templates");
    category->checksParts = 1;
    category->needsBlocks = 1;
    category->needsConnected = needsConnected;
    category->isOnline = online;
    category->needsSeat = needsSeat;
    category->givesOnlineAdvice = 1;
    AddOwnedRows(category, list->player, "template_blueprints", false);
}

// 0x825C77F0. The E3 demo's table of the challenge's vehicles.
void LoadVehicleDisplay_ListCategories_c_AddE3Category(LoadVehicleDisplay_ListCategories* list)
{
    LoadVehicleCategory* const category = NewCategory(list, "bp_category_e3");
    category->checksParts = 1;
    category->needsBlocks = 1;
    const AssetId* const ids = g_e3UsesTestVehicles ? g_e3TestVehicles : g_e3BanjolandVehicles;
    for (uint32_t i = 0; i < std::size(g_e3TestVehicles); ++i)
        AssetIdList_Add(category->blueprints, &ids[i]);
}

// 0x825C78D8. A new slot when one is free, then the vehicle to pick, then the player's other saves, newest first.
void LoadVehicleDisplay_ListCategories_c_AddSaveCategory(LoadVehicleDisplay_ListCategories* list)
{
    LoadVehicleCategory* const category = NewCategory(list, "bp_category_custom");
    if (Profile_GetContentDatabase(list->player) == kNotLocal)
        return;
    if (Profile_FindFreeBlueprintSlot(list->player))
    {
        const AssetId none = 0;
        AssetIdList_Add(category->blueprints, &none);
    }
    AssetIdList* const saved = AssetIdList_Create(32);
    if (list->player)
        Storage_FindAssetsByType(saved, 0, list->player);
    if (list->firstVehicle)
    {
        auto* const begin = reinterpret_cast<AssetId*>(saved->array->begin);
        auto* const end = reinterpret_cast<AssetId*>(saved->array->end);
        for (AssetId* id = begin; id < end; ++id)
        {
            if (*id == list->firstVehicle)
            {
                AssetIdList_Add(category->blueprints, &list->firstVehicle);
                Array_RemoveElement(saved->array, id);
                break;
            }
        }
    }
    SortDescending(saved);
    for (uint32_t i = 0; i < Array_Count(saved->array); ++i)
        AssetIdList_Add(category->blueprints, static_cast<const AssetId*>(Array_At(saved->array, i)));
    Mem_Free(saved->array);
    Mem_Free(saved);
}

// 0x825C7AF0. The player's saves, newest first.
void LoadVehicleDisplay_ListCategories_c_AddDeleteCategory(LoadVehicleDisplay_ListCategories* list)
{
    LoadVehicleCategory* const category = NewCategory(list, "bp_category_custom");
    if (list->player)
        Storage_FindAssetsByType(category->blueprints, 0, list->player);
    SortDescending(category->blueprints);
}

// 0x825C7BE8. Like the delete category, with reportsCorrupt set.
void LoadVehicleDisplay_ListCategories_c_AddSendCategory(LoadVehicleDisplay_ListCategories* list)
{
    LoadVehicleCategory* const category = NewCategory(list, "bp_category_custom");
    category->reportsCorrupt = 1;
    if (list->player)
        Storage_FindAssetsByType(category->blueprints, 0, list->player);
    SortDescending(category->blueprints);
}

// 0x825C7CE8. The vehicles the frontend level's 0x4AC0 block awarded.
void LoadVehicleDisplay_ListCategories_c_AddAwardedCategory(LoadVehicleDisplay_ListCategories* list)
{
    const InlineArray& awarded = g_uiWorld->level->display->awardedVehicles;
    LoadVehicleCategory* const category = NewCategory(list, "bp_category_awarded");
    category->checksParts = 1;
    category->needsBlocks = 1;
    for (uint32_t i = 0; i < awarded.count; ++i)
        AssetIdList_Add(category->blueprints, reinterpret_cast<const AssetId*>(awarded.data + awarded.elementSize * i));
}

// 0x825C7DC8
int32_t LoadVehicleDisplay_OnComponentInfoClosed(void* data, int32_t, ComponentInfoEntry*, int32_t)
{
    auto* const display = static_cast<IngameLoadVehicleDisplay*>(data);
    LoadVehicleDisplay_SetupFaceButtons(display, ScenePlayer(display));
    return 1;
}

// 0x825C7E20
void LoadVehicleDisplay_ListVehicles_c_RegisterClasses()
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
    registerClass(u"LoadVehicleDisplay_ListVehicles_c", u"XuiList", LoadVehicleDisplay_ListVehicles_c_CreateInstance,
                  XuiCppList_DestroyInstance);
    g_loadVehicleListVehiclesClass = XuiFindClass(u"LoadVehicleDisplay_ListVehicles_c");
    g_loadVehicleListVehiclesBaseClass = XuiFindClass(u"XuiList");
    registerClass(u"LoadVehicleDisplay_ListComponents_c", u"XuiList",
                  LoadVehicleDisplay_ListComponents_c_CreateInstance, XuiCppList_DestroyInstance);
    g_loadVehicleListComponentsClass = XuiFindClass(u"LoadVehicleDisplay_ListComponents_c");
    g_loadVehicleListComponentsBaseClass = XuiFindClass(u"XuiList");
    registerClass(u"LoadVehicleDisplay_ListCategories_c", u"XuiList",
                  LoadVehicleDisplay_ListCategories_c_CreateInstance, XuiCppList_DestroyInstance);
    g_loadVehicleListCategoriesClass = XuiFindClass(u"LoadVehicleDisplay_ListCategories_c");
    g_loadVehicleListCategoriesBaseClass = XuiFindClass(u"XuiList");
    registerClass(u"IngameLoadVehicleDisplay_c", u"XuiScene", IngameLoadVehicleDisplay_c_CreateInstance,
                  XuiCppScene_DestroyInstance);
    g_ingameLoadVehicleDisplayClass = XuiFindClass(u"IngameLoadVehicleDisplay_c");
    g_ingameLoadVehicleDisplayBaseClass = XuiFindClass(u"XuiScene");
    registerClass(u"FrontendLoadVehicleDisplay_c", u"XuiScene", FrontendLoadVehicleDisplay_c_CreateInstance,
                  XuiCppScene_DestroyInstance);
    g_frontendLoadVehicleDisplayClass = XuiFindClass(u"FrontendLoadVehicleDisplay_c");
    g_frontendLoadVehicleDisplayBaseClass = XuiFindClass(u"XuiScene");
}

// 0x824E8018. Each kind's advice goes first, then each kind's components; the Xbox reads the game unchecked.
void LoadVehicleDisplay_ShowMultiplayerAdvice(GameWorld* world, Profile* player, uint32_t vehicleBits)
{
    if (g_isOnline && UIManager_Get()->isInLobby)
        return;
    const uint32_t advised = Multiplayer_Get()->advisedVehicles;
    const uint16_t bits = static_cast<uint16_t>(vehicleBits);
    const bool wanted[] = {
        (advised & 1) && !(bits & 0x40),
        (advised & 2) && !(bits & 0x120) && !(bits & 0xA0),
        (advised & 4) && !(bits & 0x200),
        (advised & 8) && !(bits & 0x400),
    };
    std::vector<const char*> advice;
    std::vector<const char*> components;
    for (size_t i = 0; i < std::size(kVehicleAdvice); ++i)
    {
        if (!wanted[i])
            continue;
        advice.push_back(kVehicleAdvice[i].advice);
        components.push_back(kVehicleAdvice[i].components);
    }
    if (advice.empty())
        return;
    constexpr int32_t kAdviceTextSize = 64;
    std::u16string texts;
    char16_t text[kAdviceTextSize] = {};
    for (size_t i = 0; i < advice.size(); ++i)
    {
        GameText_GetIngame(advice[i], text, kAdviceTextSize, 1);
        texts += i ? u"|" : u"";
        texts += text;
    }
    for (const char* key : components)
    {
        GameText_GetIngame(key, text, kAdviceTextSize, 1);
        texts += u"|";
        texts += text;
    }
    AssetId dialog = 0;
    NamedAssets_Find("dialog_multiplayervehicleadvise", &dialog);
    const std::string count = std::to_string(advice.size());
    Dialog_QueueAsset(world->level->dialogQueue, &dialog, nullptr, player, count.c_str(), 1, nullptr, 0,
                         texts.c_str(), 0, 0, 0, 0);
}
