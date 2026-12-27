#include "game/component_selection.h"

#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>

#include "core/array.h"
#include "core/asset_id.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "core/io/file_requests.h"
#include "game/blueprint_preview.h"
#include "game/entity.h"
#include "game/hud_indicators.h"
#include "game/ingame_view.h"
#include "game/loading_screen.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/pause.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/vehicle_spawn.h"
#include "game/worlds.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kComponentSelectionScene = 29;
constexpr const char* kTitleSection = "componentselection"; // off_82D8C068[0]
constexpr uint8_t kSharedSlot = 255;
constexpr int32_t kKeySize = 64;
constexpr int32_t kTextSize = 2048;
constexpr int32_t kEntryCapacity = 32;
constexpr int32_t kBarButtons = 2048; // the bar Common_util_825553C8 opens with only B
constexpr uint32_t kMessageNotify = 14;
constexpr int32_t kNotifyFocusMoved = 4;
constexpr uint32_t kListKey = 0x5800;

constexpr int32_t kSelectSound = 0; // frontend sound 0
constexpr int32_t kBackSound = 1;   // frontend sound 1
constexpr int32_t kMoveSound = 2;   // frontend sound 2

constexpr uint32_t kButtonA = 0x1000;
constexpr uint32_t kButtonB = 0x2000;
constexpr uint32_t kButtonX = 0x4000;
constexpr uint32_t kButtons[3] = {kButtonA, kButtonB, kButtonX};

constexpr float kPreviewTilt = 0.34906584f;     // 20 degrees
constexpr float kInvTwoPi = 0.15915494f;
constexpr float kTurnsPerSecond = 0.25f;
constexpr double kTwoPi = 6.2831854820251465; // 2 pi as a float, widened

Profile* Owner(const UIScene* scene)
{
    return scene->userIndex == kSharedSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

Entity* Avatar(const Profile* owner)
{
    if (!owner || owner->isAI)
        return nullptr;
    const auto pad = static_cast<uint32_t>(owner->padIndex);
    return pad < 4 ? g_uiWorld->players[pad].entity : nullptr;
}

ComponentSelection_ListComponents* ListFromHandle(void* object)
{
    if (!g_componentSelectionListClass)
    {
        g_componentSelectionListClass = XuiFindClass(u"ComponentSelection_ListComponents");
        g_componentSelectionListBaseClass = XuiFindClass(u"XuiList");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<ComponentSelection_ListComponents*>(instance);
}

int32_t ButtonSlot(uint32_t button)
{
    return button == kButtonA ? 0 : button == kButtonB ? 1 : 2;
}

// Notes the entry as the button's in the list, for each of the button flags given.
void SetButtonEntries(ComponentSelection_ListComponents* list, uint32_t buttons, AssetId icon, uint32_t entry)
{
    for (int32_t slot = 0; slot < 3; ++slot)
    {
        if (buttons & kButtons[slot])
        {
            list->assignedEntries[slot] = entry;
            list->assignedIcons[slot] = icon;
        }
    }
}

void* ChildOfItem(void* list, int32_t item, const char16_t* id)
{
    void* visual = nullptr;
    XuiControlGetVisual(XuiSend_XM_2009(list, item), &visual);
    void* child = nullptr;
    XuiElementGetChildById(visual, id, &child);
    return child;
}

// The Xbox shows these through the first word of the element's instance.
void ShowInstance(void* instance, int32_t show)
{
    XuiElementSetShow(*static_cast<void**>(instance), show);
}
} // namespace

void* g_componentSelectionClass;         // 0x82E10290
void* g_componentSelectionBaseClass;     // 0x82E1028C
void* g_componentSelectionListClass;     // 0x82E10288
void* g_componentSelectionListBaseClass; // 0x82E10284

// 0x8255EE18
int32_t ComponentSelection_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new ComponentSelection();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

ComponentSelection::ComponentSelection() : UIScene(kComponentSelectionScene)
{
    AssetId id = 0;
    NamedAssets_Find("frontend_loctext", &id);
    LocTextReader_Open(&locText, &id, "frontend");
    canAssign = 0;
    skipsDisabledControls = 1;
}

// 0x8255EEE8. A move to another component shows its name and icon.
int32_t ComponentSelection::ProcessMessage(XuiMessage* message)
{
    if (message->id != kMessageNotify)
        return UIScene::ProcessMessage(message);
    const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
    if (notify->kind != kNotifyFocusMoved)
        return UIScene::ProcessMessage(message);
    if (hadSelectionChange)
        Audio_PlayCueFromTable(g_frontendSounds, kMoveSound);
    if (notify->source == componentList)
        ComponentSelection_RefreshSelectedInfo(this);
    if (!hadSelectionChange)
        hadSelectionChange = 1;
    return 0;
}

// 0x8255EF90
int32_t ComponentSelection_ListComponents_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new ComponentSelection_ListComponents();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

ComponentSelection_ListComponents::ComponentSelection_ListComponents()
{
    entries = Array_Create(sizeof(ComponentEntry), kEntryCapacity);
}

// 0x8255F038 is the deleting form: lets the icon and the loctext go, then UIScene's destructor and Mem_Free.
ComponentSelection::~ComponentSelection()
{
    if (iconAsset)
    {
        Common_util_82A53258(iconTexture, 1);
        Asset_Release(iconAsset);
        iconAsset = nullptr;
    }
    if (locText.data)
    {
        Asset_Release(locText.data);
        locText.data = nullptr;
    }
}

// 0x8255F0B8. Hides the button bar its data names behind a B-only one, fills the list from the ride and sends the
// assigned blocks to the buttons while the avatar's seat allows it.
int32_t ComponentSelection::OnInit(const void* data)
{
    XuiElementGetChildById(object, u"titleText", &titleText);
    XuiElementGetChildById(object, u"titleIcon", &titleIcon);
    XuiElementGetChildById(object, u"backButton", &backButton);
    XuiElementGetChildById(object, u"aButton", &aButton);
    XuiElementGetChildById(object, u"bButton", &bButton);
    XuiElementGetChildById(object, u"xButton", &xButton);
    XuiElementGetChildById(object, u"componentList", &componentList);
    listInstance = ListFromHandle(componentList);

    Profile* const owner = Owner(this);
    hiddenButtonBar = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(data));
    ComponentSelection_util_82555430(hiddenButtonBar, 0);
    buttonBar = Common_util_825553C8(owner, kBarButtons, 0);
    if (FullButtonMenu* const menu = Frontend_FullButtonMenu_c_FromHandle(App_FindScene(g_app, buttonBar)))
    {
        FullButtonMenu_SetLabel(menu, "back", &menu->buttons[9], &menu->labels[14], &menu->labelHidden[8]);
        FullButtonMenu_SetLabel(menu, "back", &menu->buttons[9], &menu->labels[13], &menu->labelHidden[8]);
    }
    iconAsset = nullptr;
    ComponentSelection_PopulateList(listInstance, owner);

    // The Xbox reads the avatar and its ride unchecked here.
    Entity* const avatar = Avatar(owner);
    const Entity* const ride = avatar ? avatar->ride : nullptr;
    if (ride)
    {
        for (const Entity_1220* part = ride->parts; part < ride->partsEnd; ++part)
        {
            const Entity_C40* const seat = part->block;
            if (seat->firstRider == avatar || seat->secondRider == avatar || seat->thirdRider == avatar)
            {
                canAssign = (seat->firstPoint ? seat->flags & 1 : 0) == 0;
                break;
            }
        }
    }

    std::string key = std::string(kTitleSection) + "_";
    for (const char16_t* c = Common_util_82A257D0(titleText); *c; ++c)
        key += static_cast<char>(*c);
    if (key.size() > kKeySize - 1)
        key.resize(kKeySize - 1);
    auto title = std::make_unique<char16_t[]>(kTextSize);
    LocTextReader_Get(&locText, key.c_str(), title.get(), kTextSize, 1);
    Common_util_82A25780(titleText, title.get());

    for (int32_t slot = 0; slot < 3; ++slot)
    {
        const AssetId icon = listInstance->assignedIcons[slot];
        if (canAssign)
            ComponentSelection_util_825529E0(Owner(this), kButtons[slot], &icon,
                                             static_cast<int32_t>(listInstance->assignedEntries[slot]));
    }
    ComponentSelection_RefreshSelectedInfo(this);
    return 1;
}

// 0x8255F468. Closes its bar, shows the one it hid, and leaves the pause scene with no child to close.
void ComponentSelection::vf5()
{
    const uint32_t bar = buttonBar;
    App_CloseScene(g_app, &bar, 1);
    ComponentSelection_util_82555430(hiddenButtonBar, 1);
    if (g_pauseScene != kNoScene)
    {
        if (auto* const pause = static_cast<Pause*>(App_FindSceneInstance(g_app->sceneTable, g_pauseScene)))
            pause->componentSelectionScene = kNoScene;
    }
}

// 0x8255F4F0
void ComponentSelection::vf6(float frameTime)
{
    ComponentSelection_UpdateVisibleItems(listInstance, frameTime);
}

// 0x8255F4F8. Back goes back; A, B and X toggle the button on the current component.
int32_t ComponentSelection::vf13(void* source, int32_t, uint8_t user)
{
    if (source == backButton)
    {
        Audio_PlayCueFromTable(g_frontendSounds, kBackSound);
        ChallengeSelect_util(this);
        return 0;
    }
    uint32_t button = 0;
    if (source == aButton)
        button = kButtonA;
    else if (source == bButton)
        button = kButtonB;
    else if (source == xButton)
        button = kButtonX;
    else
        return 0;

    ComponentSelection_ToggleAssignment(listInstance, XuiSend_XM_2007(componentList), button);
    const int32_t slot = ButtonSlot(button);
    const AssetId icon = listInstance->assignedIcons[slot];
    if (canAssign)
        ComponentSelection_util_825529E0(Owner(this), button, &icon, static_cast<int32_t>(listInstance->assignedEntries[slot]));
    listInstance->vf18(kListKey, user);
    Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
    ComponentSelection_UpdateAssignPrompts(this);
    return 0;
}

// 0x8255F650. Shows the current component's name, and its icon when it has one.
void ComponentSelection_RefreshSelectedInfo(ComponentSelection* scene)
{
    ComponentSelection_ListComponents* const list = scene->listInstance;
    // The Xbox reads the entry before the first with no current item.
    const int32_t index = XuiSend_XM_2007(list->object);
    if (index < 0)
        return;
    const ComponentEntry* const entry = list->Entry(index);
    VehicleBlock* const block = entry->block;
    Common_util_82A25780(scene->titleText, block->name);
    if (!block->icon)
    {
        Class82155C60_util_82A256B0(scene->titleIcon, u"");
        return;
    }

    void* const old = scene->iconAsset;
    void* const oldTexture = scene->iconTexture;
    scene->iconAsset = Asset_Get(&block->icon, 0);
    auto path = std::make_unique<char16_t[]>(kTextSize);
    WString_Printf(path.get(), kTextSize, u"tex://0x%diconf%d", block->icon, entry->blockEntry);
    Common_util_8254B058(static_cast<const TextureRecord*>(scene->iconAsset), path.get(), &scene->iconTexture,
                         static_cast<int32_t>(entry->blockEntry));
    Class82155C60_util_82A256B0(scene->titleIcon, path.get());
    if (old)
    {
        Common_util_82A53258(oldTexture, 1);
        Asset_Release(old);
    }
    ComponentSelection_UpdateAssignPrompts(scene);
}

// 0x8255F790. A, B and X offer to take the current component off their button, or to put it on.
void ComponentSelection_UpdateAssignPrompts(ComponentSelection* scene)
{
    const int32_t index = XuiSend_XM_2007(scene->listInstance->object);
    if (index < 0)
        return;
    const auto label = [&](uint32_t button) {
        return scene->listInstance->Entry(index)->assignedButtons & button ? "removeassignment" : "assigncomponent";
    };
    Class8214D060_util_82555490(scene->buttonBar, label(kButtonA));
    Class8214D060_util_82555500(scene->buttonBar, label(kButtonB));
    Class8214D060_util_82555570(scene->buttonBar, label(kButtonX));
}

ComponentEntry* ComponentSelection_ListComponents::Entry(int32_t index) const
{
    return reinterpret_cast<ComponentEntry*>(entries->begin + entries->elementSize * index);
}

// 0x8255F868 is the deleting form: lets each entry's camera and model go, then the base's destructor and Mem_Free.
ComponentSelection_ListComponents::~ComponentSelection_ListComponents()
{
    for (uint8_t* at = entries->begin; at < entries->end; at += entries->elementSize)
    {
        auto* const entry = reinterpret_cast<ComponentEntry*>(at);
        if (entry->modelView)
        {
            Mem_Free(entry->modelView);
            entry->modelView = nullptr;
        }
        if (entry->model)
        {
            DelayedRelease_Schedule(entry->model);
            entry->model = nullptr;
        }
    }
    itemCount = 0;
    if (entries)
    {
        Mem_Free(entries);
        entries = nullptr;
    }
}

// The vtable holds XuiClassList_vf1_wrapper itself here.
int32_t ComponentSelection_ListComponents::HandleMessage(XuiMessage* message)
{
    return XuiClassList_vf1_wrapper(this, message);
}

// 0x8255F910. The ride's blocks and those of the entities riding with it, sorted by name.
int32_t ComponentSelection_PopulateList(ComponentSelection_ListComponents* list, Profile* owner)
{
    Entity* const avatar = Avatar(owner);
    if (!avatar)
        return 0;
    if (Entity* const ride = avatar->ride)
    {
        for (const Entity_1498* block = ride->blocks; block < ride->blocksEnd; ++block)
            ComponentSelection_AddComponentEntries(list, block->block, ride);
        for (Entity** other = ride->attached; other < ride->attachedEnd; ++other)
        {
            for (const Entity_1498* block = (*other)->blocks; block < (*other)->blocksEnd; ++block)
                ComponentSelection_AddComponentEntries(list, block->block, ride);
        }
        Array* const entries = list->entries;
        if (entries->end > entries->begin)
            std::qsort(entries->begin, Array_Count(entries), entries->elementSize, ComponentEntry_CompareByName);
        int32_t index = 0;
        for (uint8_t* at = entries->begin; at < entries->end; at += entries->elementSize)
            reinterpret_cast<ComponentEntry*>(at)->itemIndex = index++;
    }
    if (list->itemCount <= 0)
        return 0;
    Common_util_823B2130(list, list->itemCount);
    return 1;
}

// 0x8255FA80
void ComponentSelection_AddComponentEntries(ComponentSelection_ListComponents* list, VehicleBlock* block,
                                            Entity* ride)
{
    if (!block->hasButton)
        return;
    const auto count = static_cast<int32_t>(block->buttonEntryCount);
    ComponentEntry key;
    key.block = block;
    for (int32_t i = 0; i < count; ++i)
    {
        key.blockEntry = static_cast<uint32_t>(i);
        bool found = false;
        for (uint8_t* at = list->entries->begin; at < list->entries->end; at += list->entries->elementSize)
        {
            if (ComponentEntry_Equals(reinterpret_cast<const ComponentEntry*>(at), &key))
            {
                found = true;
                break;
            }
        }
        if (found)
            continue;

        // The Xbox leaves the rest of the new entry as it was.
        auto* const entry = static_cast<ComponentEntry*>(Array_Push(&list->entries));
        *entry = ComponentEntry{};
        entry->block = block;
        entry->blockEntry = static_cast<uint32_t>(i);
        entry->assignedButtons = ComponentSelection_util_825D8778(ride, &block->asset, entry->blockEntry);
        SetButtonEntries(list, entry->assignedButtons, block->icon, entry->blockEntry);
        void* const asset = Asset_Get(&block->asset, 0);
        entry->model = ComponentSelection_util(static_cast<const ObjCreateParams*>(asset), 1, &entry->modelCentre,
                                               &entry->modelRadius, 1);
        entry->modelView = nullptr;
        Asset_Release(asset);
        ++list->itemCount;
    }
}

// 0x8255FBD0. Tilts the preview and names the component.
int32_t ComponentSelection_ListComponents::vf10(int32_t index, GameListItem* item)
{
    auto text = std::make_unique<char16_t[]>(kTextSize);
    ComponentEntry* const entry = Entry(index);
    entry->modelAngles[0] = kPreviewTilt;
    entry->modelAngles[1] = 0.0f;
    entry->modelAngles[2] = 0.0f;
    WString_CopyS(text.get(), kTextSize, entry->block->name);
    ListItem_SetText(item, 0, text.get());
    return 1;
}

// The vtable holds Get32_1C_82CC58A8 itself here.
int32_t ComponentSelection_ListComponents::vf12()
{
    return itemCount;
}

// 0x8255FC70
void ComponentSelection_ToggleAssignment(ComponentSelection_ListComponents* list, int32_t index, uint32_t button)
{
    void* parent = nullptr;
    XuiElementGetParent(list->object, &parent);
    // The Xbox reads the avatar and its ride unchecked here.
    Entity* const avatar = Avatar(Owner(UIScene_FromObject(parent)));
    Entity* const ride = avatar ? avatar->ride : nullptr;
    if (!ride)
        return;

    ComponentEntry* const entry = list->Entry(index);
    if (entry->assignedButtons & button)
    {
        entityStateDriveVehicle_util_825D8230(ride, &entry->block->asset, button, entry->blockEntry);
        entry->assignedButtons &= ~button;
        SetButtonEntries(list, button, 0, 0);
        return;
    }

    for (uint8_t* at = list->entries->begin; at < list->entries->end; at += list->entries->elementSize)
    {
        auto* const other = reinterpret_cast<ComponentEntry*>(at);
        if (other->assignedButtons & button)
        {
            other->assignedButtons &= ~button;
            entityStateDriveVehicle_util_825D8230(ride, &other->block->asset, button, other->blockEntry);
            SetButtonEntries(list, button, 0, other->blockEntry);
            break;
        }
    }
    entry->assignedButtons |= button;
    entityStateDriveVehicle_util_825D8088(ride, &entry->block->asset, button, entry->blockEntry, 0);
    SetButtonEntries(list, button, entry->block->icon, entry->blockEntry);
}

// 0x8255FE70. Points the item's preview at the entry's model and finds its buttons; the mode icons show which of
// two entries it is, for blocks with more than one.
void ComponentSelection_SetupItemVisual(ComponentSelection_ListComponents* list, ComponentEntry* entry)
{
    if (!XuiSend_XM_2009(list->object, entry->itemIndex))
        return;
    DialogSceneView_A0* const texture =
        XuiClass_DynamicTexture_c_FromHandle(ChildOfItem(list->object, entry->itemIndex, u"blockPreview"));
    if (entry->modelView)
    {
        Mem_Free(entry->modelView);
        entry->modelView = nullptr;
    }
    if (entry->model)
        entry->modelView = Common_util_823B5160(texture, entry->model, entry->modelAngles, entry->modelRadius, nullptr, &entry->modelCentre);

    XuiCpp_InstanceFromHandle(ChildOfItem(list->object, entry->itemIndex, u"aButton"), &entry->itemButtons[0]);
    XuiCpp_InstanceFromHandle(ChildOfItem(list->object, entry->itemIndex, u"bButton"), &entry->itemButtons[1]);
    XuiCpp_InstanceFromHandle(ChildOfItem(list->object, entry->itemIndex, u"xButton"), &entry->itemButtons[2]);
    void* mode0 = nullptr;
    void* mode1 = nullptr;
    XuiCpp_InstanceFromHandle(ChildOfItem(list->object, entry->itemIndex, u"mode0Icon"), &mode0);
    XuiCpp_InstanceFromHandle(ChildOfItem(list->object, entry->itemIndex, u"mode1Icon"), &mode1);
    const bool modes = static_cast<int32_t>(entry->block->buttonEntryCount) > 1;
    ShowInstance(mode0, modes && entry->blockEntry == 0);
    ShowInstance(mode1, modes && entry->blockEntry != 0);
}

// 0x82560040. Sets up the items that came into view, spins the previews and draws the visible ones.
void ComponentSelection_UpdateVisibleItems(ComponentSelection_ListComponents* list, float frameTime)
{
    const int32_t top = MatchSearch_util_82570D48(list->object);
    const auto shown = static_cast<int32_t>(XuiSend_XM_2012_82A2FBE8(list->object));
    const int32_t count = list->vf12();
    int32_t last = shown + top - 1;
    if (last >= count - 1)
        last = count - 1;
    // The Xbox sets up the entry before the first when there's no top item and one in view.
    if (top < 0)
        return;

    int32_t from = 0;
    if (list->shownTopItem != top)
    {
        from = top;
        for (; from <= last; ++from)
            ComponentSelection_SetupItemVisual(list, list->Entry(from));
        list->shownTopItem = top;
    }
    const auto entries = static_cast<int32_t>(Array_Count(list->entries));
    for (int32_t i = from; i < entries; ++i)
    {
        float& spin = list->Entry(i)->modelAngles[1];
        const float turns = spin * kInvTwoPi + frameTime * kTurnsPerSecond;
        spin = static_cast<float>((turns - std::nearbyint(turns)) * kTwoPi);
    }

    for (int32_t i = top; i <= last; ++i)
    {
        const ComponentEntry* const entry = list->Entry(i);
        void* button = nullptr;
        XuiCpp_InstanceFromHandle(ChildOfItem(list->object, entry->itemIndex, u"aButton"), &button);
        ShowInstance(button, (entry->assignedButtons & kButtonA) != 0);
        XuiCpp_InstanceFromHandle(ChildOfItem(list->object, entry->itemIndex, u"bButton"), &button);
        ShowInstance(button, (entry->assignedButtons & kButtonB) != 0);
        XuiCpp_InstanceFromHandle(ChildOfItem(list->object, entry->itemIndex, u"xButton"), &button);
        ShowInstance(button, (entry->assignedButtons & kButtonX) != 0);
        DialogSceneView_A0* const texture =
            XuiClass_DynamicTexture_c_FromHandle(ChildOfItem(list->object, entry->itemIndex, u"blockPreview"));
        // The Xbox writes the turn through the camera unchecked.
        if (entry->modelView)
        {
            entry->modelView->angles[0] = entry->modelAngles[0];
            entry->modelView->angles[1] = entry->modelAngles[1];
            entry->modelView->angles[2] = entry->modelAngles[2];
        }
        XuiClass_DynamicTexture_c_Render(texture);
    }
}

// 0x825602E0. The same block asset and buttonEntries entry.
bool ComponentEntry_Equals(const ComponentEntry* entry, const ComponentEntry* key)
{
    return Movie_SameAsset(&key->block->asset, &entry->block->asset) && key->blockEntry == entry->blockEntry;
}

// 0x82560338. By name; it never reports equal.
int ComponentEntry_CompareByName(const void* a, const void* b)
{
    const auto* const first = static_cast<const ComponentEntry*>(a);
    const auto* const second = static_cast<const ComponentEntry*>(b);
    return WString_Compare(first->block->name, second->block->name) < 0 ? -1 : 1;
}

// 0x82560378
void ComponentSelection_RegisterClasses()
{
    XuiClassInfo info{};
    info.name = u"ComponentSelection";
    info.baseName = u"XuiScene";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = ComponentSelection_CreateInstance;
    info.destroy = XuiCppScene_DestroyInstance;
    void* handle = nullptr;
    XuiRegisterClass(&info, &handle);
    g_componentSelectionClass = XuiFindClass(u"ComponentSelection");
    g_componentSelectionBaseClass = XuiFindClass(u"XuiScene");

    info = XuiClassInfo{};
    info.name = u"ComponentSelection_ListComponents";
    info.baseName = u"XuiList";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = ComponentSelection_ListComponents_CreateInstance;
    info.destroy = XuiCppList_DestroyInstance;
    XuiRegisterClass(&info, &handle);
    g_componentSelectionListClass = XuiFindClass(u"ComponentSelection_ListComponents");
    g_componentSelectionListBaseClass = XuiFindClass(u"XuiList");
}
