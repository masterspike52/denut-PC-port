#include "game/component_info_display.h"

#include <cstring>
#include <string>

#include "core/array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/blueprint_preview.h"
#include "game/game_callback3.h"
#include "game/garage_block_sets.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/xui.h"

void* g_componentInfoListComponentsBaseClass; // 0x82E105FC
void* g_componentInfoListComponentsClass;     // 0x82E10600
void* g_componentInfoListSettingsBaseClass;   // 0x82E10604
void* g_componentInfoListSettingsClass;       // 0x82E10608
void* g_componentInfoListCategoriesBaseClass; // 0x82E1060C
void* g_componentInfoListCategoriesClass;     // 0x82E10610
void* g_componentInfoDisplayBaseClass;        // 0x82E10614
void* g_componentInfoDisplayClass;            // 0x82E10618

namespace
{
constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);
constexpr int32_t kComponentInfoScene = 18;
constexpr uint32_t kMessageNotify = 14;
constexpr int32_t kNotifyFocusMoved = 4;
constexpr int32_t kTextSize = 2048;
constexpr size_t kKeySize = 64;
constexpr uint32_t kAllGroups = 0xFFFF;
constexpr float kPreviewTilt = 0.34906584f;       // flt_82109ABC, twenty degrees
constexpr uint32_t kDefaultColour = 0xC0C0C0FF;   // the block colour without a paint colour
constexpr int32_t kNoMenus = -1;
constexpr int32_t kInfoMenus = 256;               // OnInit's, with nothing to pick
constexpr int32_t kPickMenus = 64;                // OnInit's, with a list to pick from
constexpr int32_t kBuyMenus = 8;                  // dword_82D8BEFC, which nothing writes
constexpr int32_t kToggleMenus = 4;               // dword_82D8BEF8 is -1, which stands for 4
constexpr int32_t kSelectCue = 0;
constexpr int32_t kFocusCue = 2;
constexpr int32_t kBackCue = 7;
constexpr int32_t kProperties = 9;
constexpr int32_t kLevels = 5;
constexpr const char* kSection = "componentinfo"; // off_82D8BFF0[0]

// off_82D8AF18: each block property's text key.
constexpr const char* kPropertyNames[kProperties] = {
    "property_power",    "property_fuelcontained", "property_fuelused", "property_ammocontained", "property_ammoused",
    "property_damage",   "property_grip",          "property_strength", "property_weight",
};

// off_82103030: each property's level keys, very low to very high.
constexpr const char* kCategoryValues[kProperties][kLevels] = {
    {"category_power_verylow", "category_power_low", "category_power_medium", "category_power_high",
     "category_power_veryhigh"},
    {"category_fuelcontained_verylow", "category_fuelcontained_low", "category_fuelcontained_medium",
     "category_fuelcontained_high", "category_fuelcontained_veryhigh"},
    {"category_fuelused_verylow", "category_fuelused_low", "category_fuelused_medium", "category_fuelused_high",
     "category_fuelused_veryhigh"},
    {"category_ammocontained_verylow", "category_ammocontained_low", "category_ammocontained_medium",
     "category_ammocontained_high", "category_ammocontained_veryhigh"},
    {"category_ammoused_verylow", "category_ammoused_low", "category_ammoused_medium", "category_ammoused_high",
     "category_ammoused_veryhigh"},
    {"category_damage_verylow", "category_damage_low", "category_damage_medium", "category_damage_high",
     "category_damage_veryhigh"},
    {"category_grip_verylow", "category_grip_low", "category_grip_medium", "category_grip_high",
     "category_grip_veryhigh"},
    {"category_strength_verylow", "category_strength_low", "category_strength_medium", "category_strength_high",
     "category_strength_veryhigh"},
    {"category_weight_verylow", "category_weight_low", "category_weight_medium", "category_weight_high",
     "category_weight_veryhigh"},
};

Profile* ScenePlayer(const UIScene* scene)
{
    return scene->userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

void* InstanceFromHandle(void* object, void*& listClass, void*& baseClass, const char16_t* name,
                         const char16_t* base)
{
    if (!listClass)
    {
        listClass = XuiFindClass(name);
        baseClass = XuiFindClass(base);
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return instance;
}

// Inlined in ComponentInfoDisplay_c_ShowSelectedComponent.
ComponentInfoDisplay_ListCategories* ListCategoriesFromHandle(void* object)
{
    return static_cast<ComponentInfoDisplay_ListCategories*>(InstanceFromHandle(
        object, g_componentInfoListCategoriesClass, g_componentInfoListCategoriesBaseClass, u"ComponentInfoDisplay_ListCategories_c", u"XuiList"));
}

ComponentInfoEntry* Entry(const Array* entries, int32_t index)
{
    return reinterpret_cast<ComponentInfoEntry*>(entries->begin + entries->elementSize * index);
}

// Copies the key as the Xbox's bounded copy does, cutting it to fit.
void CopyKey(char (&key)[32], const char* text)
{
    size_t i = 0;
    for (; i < sizeof(key) - 1 && text[i]; ++i)
        key[i] = text[i];
    key[i] = 0;
}

// The Xbox prints "<section>_<text>" into 64 bytes with "%s_%ls"; the text is ASCII, narrowed one by one here.
std::string Key(const char16_t* text)
{
    std::string key = std::string(kSection) + "_";
    for (const char16_t* c = text; *c; ++c)
        key += static_cast<char>(*c);
    if (key.size() > kKeySize - 1)
        key.resize(kKeySize - 1);
    return key;
}

// The lists hand their scene a focus notify once they're filled.
void NotifyScene(XuiClassList* list)
{
    void* parent = nullptr;
    XuiElementGetParent(list->object, &parent);
    ComponentInfoDisplay* const scene = ComponentInfoDisplay_c_FromHandle(parent);
    ++scene->muteCount;
    ComponentInfoDisplay_c_OnItemFocused(scene, list->object);
    --scene->muteCount;
}

void DeleteAllItems(XuiClassList* list)
{
    const auto count = static_cast<int32_t>(Array_Count(list->listItems));
    if (count > 0)
        XuiList_DeleteItems(list->object, 0, count);
}

void ClearDialogHint(Profile* player)
{
    WorldLevel* const level = g_uiWorld->level;
    level->previousHint.dialogId = 0;
    level->hint.dialogId = 0;
    Dialog_EndHeldForPlayer(level->dialogQueue, player);
}
} // namespace

// 0x825B04B8
ComponentInfoDisplay* ComponentInfoDisplay_c_FromHandle(void* object)
{
    return static_cast<ComponentInfoDisplay*>(
        InstanceFromHandle(object, g_componentInfoDisplayClass, g_componentInfoDisplayBaseClass, u"ComponentInfoDisplay_c", u"XuiScene"));
}

// 0x825B0530
int32_t ComponentInfoDisplay_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new ComponentInfoDisplay();
    if (!scene)
        return kEOutOfMemory;
    scene->object = object;
    *instance = scene;
    return 0;
}

// Inlined in ComponentInfoDisplay_c_CreateInstance.
ComponentInfoDisplay::ComponentInfoDisplay() : UIScene(kComponentInfoScene)
{
}

// 0x825B05E8. A list's notify 4 goes to ComponentInfoDisplay_c_OnItemFocused.
int32_t ComponentInfoDisplay::ProcessMessage(XuiMessage* message)
{
    if (message->id == kMessageNotify)
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        if (notify->kind == kNotifyFocusMoved)
            return ComponentInfoDisplay_c_OnItemFocused(this, notify->source);
    }
    return UIScene::ProcessMessage(message);
}

// 0x825B0618
int32_t ComponentInfoDisplay_ListCategories_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new ComponentInfoDisplay_ListCategories();
    if (!list)
        return kEOutOfMemory;
    list->object = object;
    *instance = list;
    return 0;
}

// Inlined in ComponentInfoDisplay_ListCategories_c_CreateInstance.
ComponentInfoDisplay_ListCategories::ComponentInfoDisplay_ListCategories()
{
    InlineArray_Init(&categories, sizeof(ComponentInfoCategory), 3, 0); // 68 bytes on the Xbox
}

// 0x825B06A8
ComponentInfoDisplay_ListSettings* ComponentInfoDisplay_ListSettings_c_FromHandle(void* object)
{
    return static_cast<ComponentInfoDisplay_ListSettings*>(InstanceFromHandle(
        object, g_componentInfoListSettingsClass, g_componentInfoListSettingsBaseClass, u"ComponentInfoDisplay_ListSettings_c", u"XuiList"));
}

// 0x825B0720
int32_t ComponentInfoDisplay_ListSettings_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new ComponentInfoDisplay_ListSettings();
    if (!list)
        return kEOutOfMemory;
    list->object = object;
    *instance = list;
    return 0;
}

// 0x825B07A0
ComponentInfoDisplay_ListComponents* ComponentInfoDisplay_ListComponents_c_FromHandle(void* object)
{
    return static_cast<ComponentInfoDisplay_ListComponents*>(InstanceFromHandle(
        object, g_componentInfoListComponentsClass, g_componentInfoListComponentsBaseClass, u"ComponentInfoDisplay_ListComponents_c", u"XuiList"));
}

// 0x825B0818
int32_t ComponentInfoDisplay_ListComponents_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new ComponentInfoDisplay_ListComponents();
    if (!list)
        return kEOutOfMemory;
    list->object = object;
    *instance = list;
    return 0;
}

// 0x825B08A0 is ComponentInfoDisplay's deleting dtor: the body below, then Mem_Free.
// 0x825B08F0. Clears the level's dialog hint, then lets go of the lists, the view and the assets.
ComponentInfoDisplay::~ComponentInfoDisplay()
{
    if (g_uiWorld)
        ClearDialogHint(ScenePlayer(this));
    if (modelView)
    {
        Mem_Free(modelView);
        modelView = nullptr;
    }
    if (components)
    {
        Mem_Free(components);
        components = nullptr;
    }
    if (classComponents)
    {
        Mem_Free(classComponents);
        classComponents = nullptr;
    }
    if (blockAsset)
    {
        Asset_Release(blockAsset);
        blockAsset = nullptr;
    }
    if (model)
    {
        DelayedRelease_Schedule(model);
        model = nullptr;
    }
    if (paintColours)
    {
        Asset_Release(paintColours);
        paintColours = nullptr;
    }
}

// 0x825B09F0. Takes the ComponentInfoParams, lists the components and shows the first, with the menus that fit.
int32_t ComponentInfoDisplay::OnInit(const void* data)
{
    const auto* const params = static_cast<const ComponentInfoParams*>(data);
    Profile* const player = ScenePlayer(this);
    XuiElementGetChildById(object, u"currentSettingTitleText", &currentSettingTitleText);
    XuiElementGetChildById(object, u"currentSettingText", &currentSettingText);
    XuiElementGetChildById(object, u"advancedSettingsList", &advancedSettingsList);
    XuiElementGetChildById(object, u"blockNameText", &blockNameText);
    XuiElementGetChildById(object, u"componentsOwnedText", &componentsOwnedText);
    XuiElementGetChildById(object, u"contentsTitle", &contentsTitle);
    XuiElementGetChildById(object, u"blockPreview", &blockPreview);
    XuiElementGetChildById(object, u"numComponentsText", &numComponentsText);
    XuiElementGetChildById(object, u"categoryList", &categoryList);
    XuiElementGetChildById(object, u"componentsList", &componentsList);
    XuiElementGetChildById(object, u"componentsList2", &componentsList2);
    XuiElementGetChildById(object, u"backButton", &backButton);
    XuiElementGetChildById(object, u"toggleButton", &toggleButton);
    XuiElementGetChildById(object, u"notesHeader", &notesHeader);

    char16_t text[kTextSize] = {};
    GameText_GetIngame(Key(XuiTextElement_GetText(currentSettingTitleText)).c_str(), text, kTextSize, 1);
    XuiTextElement_SetText(currentSettingTitleText, text);

    modelAngles[0] = kPreviewTilt;
    modelAngles[1] = 0.0f;
    modelAngles[2] = 0.0f;
    blockAsset = nullptr;
    this->components = nullptr;
    classComponents = nullptr;
    usesSceneStacks = 1;
    model = nullptr;
    selectedComponent = 0;
    listsSettings = params->listsSettings;
    canToggleClass = params->canToggleClass;
    canPick = params->canPick;
    buttonMenus = kNoMenus;
    callback = params->onPicked;
    colourCallback = params->getColour;
    frameCallback = params->onFrame;
    callbackData = params->callbackData;
    AssetId id = 0;
    NamedAssets_Find("paint_colours", &id);
    paintColours = Asset_Get(&id, 0);
    modelView = DialogSceneView_Create(XuiClass_DynamicTexture_c_FromHandle(blockPreview), nullptr, nullptr, 0.0f, nullptr,
                                  nullptr);
    this->components = params->components;

    ComponentInfoDisplay_ListComponents* const components = ComponentInfoDisplay_ListComponents_c_FromHandle(componentsList);
    if (canToggleClass || canPick)
        components->showsCountInName = 1;
    ComponentInfoDisplay_ListComponents_c_SetItems(components, this->components);
    ComponentInfoDisplay_ListComponents* const contents = ComponentInfoDisplay_ListComponents_c_FromHandle(componentsList2);
    showsBlockClass = 0;
    contents->showsCountColumn = 1;
    XuiElementSetShow(contents->object, showsBlockClass);
    XuiElementSetShow(componentsOwnedText, showsBlockClass);

    const int32_t shown = ComponentInfoDisplay_c_ShowSelectedComponent(this);
    if (shown == 2)
    {
        buttonMenus = kInfoMenus;
        IngameView_ShowButtonMenu(player, kInfoMenus);
        FullButtonMenu_ClearAllTexts(player);
    }
    else if (shown == 3)
    {
        buttonMenus = kPickMenus;
        IngameView_ShowButtonMenu(player, kPickMenus);
        FullButtonMenu_ClearAllTexts(player);
        FullButtonMenu_SetALabel(player, "select");
    }
    FullButtonMenu_SetBLabel(player, listsSettings || canPick || canToggleClass ? "back" : "closeinfo");
    return 1;
}

// 0x825B0E38. Spins the model, two radians a second, and runs the frame callback while the scene shows.
void ComponentInfoDisplay::Update(float frameTime)
{
    DialogSceneView* const view = modelView;
    modelAngles[1] += frameTime * 2.0f;
    view->angles[0] = modelAngles[0];
    view->angles[1] = modelAngles[1];
    view->angles[2] = modelAngles[2];
    if (frameCallback && transitionState == 0)
        frameCallback(callbackData, currentSetting, modelView->model, frameTime);
    XuiElementSetShow(notesHeader, canPick);
}

// 0x825B0DA0. Holds the world's groups while it shows.
void ComponentInfoDisplay::OnTransitionIn()
{
    if (g_uiWorld)
        EntityGroupPauses_HoldOrRelease(&g_uiWorld->holds, kAllGroups, 0);
    if (usesSceneStacks)
        UIScene_RegisterFocus(this);
}

// 0x825B0E08
void ComponentInfoDisplay::OnTransitionedOut()
{
    if (g_uiWorld)
        EntityGroupPauses_HoldOrRelease(&g_uiWorld->holds, kAllGroups, 1);
}

// 0x825B0EE8. Back closes it, the toggle swaps the lists, and a component or setting picked goes to the callback.
int32_t ComponentInfoDisplay::OnPressing(void* source, int32_t, uint8_t user)
{
    Profile* const player = user == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(user);
    if (source == backButton)
    {
        if (callback)
            callback(callbackData, 0, nullptr, 1);
        Audio_PlayCueFromTable(g_frontendSounds, kBackCue);
        if (buttonMenus != kNoMenus)
            IngameView_HideButtonMenu(player, buttonMenus, 0);
        IngameView_HideComponentInfo(g_app->layoutStack, player);
    }
    else if (source == toggleButton)
    {
        if (canToggleClass || canPick)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kFocusCue);
            ComponentInfoDisplay_c_ToggleDisplay(this);
        }
    }
    else if (source == componentsList)
    {
        if (canPick)
        {
            const int32_t index = XuiList_GetCurrentItem(componentsList);
            ComponentInfoEntry* picked = nullptr;
            if (index != -1)
            {
                picked = Entry(ComponentInfoDisplay_ListComponents_c_FromHandle(componentsList)->components, index);
                selectedComponent = index;
            }
            if (callback)
                callback(callbackData, 0, picked, 0);
            Audio_PlayCueFromTable(g_frontendSounds, kSelectCue);
        }
    }
    else if (source == advancedSettingsList)
    {
        ComponentInfoDisplay_ListSettings* const settings = ComponentInfoDisplay_ListSettings_c_FromHandle(advancedSettingsList);
        const int32_t index = XuiList_GetCurrentItem(advancedSettingsList);
        if (index != -1)
        {
            char16_t text[kTextSize] = {};
            const ComponentInfoSetting& setting = settings->settings[index];
            GameText_GetIngame(setting.textKey, text, kTextSize, 1);
            XuiTextElement_SetText(currentSettingText, text);
            Audio_PlayCueFromTable(g_frontendSounds, kSelectCue);
            if (callback)
                callback(callbackData, setting.setting, nullptr, 0);
        }
        return 1;
    }
    return 0;
}

// 0x825B1118. A setting focused colours the model through the colour callback; a component focused is shown.
int32_t ComponentInfoDisplay_c_OnItemFocused(ComponentInfoDisplay* scene, void* source)
{
    if (source == scene->advancedSettingsList)
    {
        ComponentInfoDisplay_ListSettings* const settings = ComponentInfoDisplay_ListSettings_c_FromHandle(scene->advancedSettingsList);
        const int32_t index = XuiList_GetCurrentItem(scene->advancedSettingsList);
        if (index != -1)
        {
            scene->currentSetting = settings->settings[index].setting;
            Audio_PlayCueFromTable(g_frontendSounds, kFocusCue);
            if (scene->colourCallback)
            {
                uint32_t colour = 0;
                scene->colourCallback(scene->callbackData, scene->currentSetting, scene->modelView->model, &colour);
                scene->modelView->hasTint = 1;
                scene->modelView->tint = colour;
            }
        }
    }
    else if (source == scene->componentsList)
    {
        const int32_t index = XuiList_GetCurrentItem(scene->componentsList);
        if (index != -1)
        {
            scene->selectedComponent = index;
            ComponentInfoDisplay_c_ShowSelectedComponent(scene);
            Audio_PlayCueFromTable(g_frontendSounds, kFocusCue);
        }
    }
    if (!scene->hadSelectionChange)
        scene->hadSelectionChange = 1;
    return 0;
}

// 0x825B1228. Keeps the selection in range; with none left the preview is cleared.
int32_t ComponentInfoDisplay_RemoveComponentAndRefresh(ComponentInfoDisplay* scene, ComponentInfoEntry* component)
{
    const int32_t selected = scene->selectedComponent;
    ComponentInfoDisplay_ListComponents* const list = ComponentInfoDisplay_ListComponents_c_FromHandle(scene->componentsList);
    if (component)
        Array_RemoveElement(scene->components, component);
    ComponentInfoDisplay_ListComponents_c_SetItems(list, scene->components);
    const int32_t count = list->GetItemCount();
    int32_t index = selected < 0 ? 0 : selected;
    if (index >= count)
        index = count;
    scene->selectedComponent = index;
    if (XuiList_IsItemInView(scene->componentsList, index))
        XuiList_SetCurrentItem(scene->componentsList, scene->selectedComponent);
    else
        XuiList_SetCurrentItemInView(scene->componentsList, scene->selectedComponent);
    if (list->GetItemCount())
        return 1;
    if (XuiClassDynamicTexture* const texture = XuiClass_DynamicTexture_c_FromHandle(scene->blockPreview))
    {
        texture->draw = nullptr;
        texture->drawData = nullptr;
        XuiClassDynamicTexture_Clear(texture);
    }
    return 0;
}

// 0x825B1318. Buying shows buy, back and the toggle; browsing a class shows back and the toggle.
void ComponentInfoDisplay_SetupFaceButtons(ComponentInfoDisplay* scene, Profile* player)
{
    if (scene->canPick)
    {
        scene->buttonMenus = kBuyMenus;
        IngameView_ShowButtonMenu(player, kBuyMenus);
        FullButtonMenu_SetALabel(player, "buy");
        FullButtonMenu_SetBLabel(player, "back");
        FullButtonMenu_SetXLabel(player, "toggledisplay");
    }
    else
    {
        if (!scene->canToggleClass)
            return;
        scene->buttonMenus = kToggleMenus;
        IngameView_ShowButtonMenu(player, kToggleMenus);
        FullButtonMenu_SetALabel(player, "");
        FullButtonMenu_SetBLabel(player, "back");
        FullButtonMenu_SetXLabel(player, "toggledisplay");
    }
    FullButtonMenu_SetYLabel(player, "");
}

// 0x825B1428. Swaps the components list for the block's class and back; without the class it stays off.
void ComponentInfoDisplay_c_ToggleDisplay(ComponentInfoDisplay* scene)
{
    scene->showsBlockClass = !scene->showsBlockClass;
    if (!scene->classComponents)
        scene->showsBlockClass = 0;
    if (scene->showsBlockClass)
        ComponentInfoDisplay_ListComponents_c_SetItems(ComponentInfoDisplay_ListComponents_c_FromHandle(scene->componentsList2),
                                                       scene->classComponents);
    else
        XuiElement_FocusForUser(scene->componentsList, scene->userIndex);
    XuiElementSetShow(scene->componentsOwnedText, scene->showsBlockClass);
    XuiElementSetShow(scene->componentsList2, scene->showsBlockClass);
    XuiElementSetShow(scene->categoryList, scene->showsBlockClass == 0);
}

// 0x825B14D0. Shows the selected component's model, name, properties, settings, colour and count.
int32_t ComponentInfoDisplay_c_ShowSelectedComponent(ComponentInfoDisplay* scene)
{
    char16_t text[kTextSize] = {};
    int32_t result = 0;
    Profile* const player = ScenePlayer(scene);
    ComponentInfoEntry* const entry = Entry(scene->components, scene->selectedComponent);
    ComponentInfoDisplay_SetupFaceButtons(scene, player);
    if (scene->canToggleClass || scene->canPick)
    {
        if (scene->classComponents)
            Mem_Free(scene->classComponents);
        scene->classComponents = Array_Create(sizeof(ComponentInfoEntry), 1); // 100 bytes on the Xbox
        GarageBlocks_ListSameKind(&entry->block, &scene->classComponents, player);
        ComponentInfoDisplay_ListComponents_c_SetItems(ComponentInfoDisplay_ListComponents_c_FromHandle(scene->componentsList2),
                                                       scene->classComponents);
    }
    if (entry->hint.dialogId)
        WorldLevel_SetHint(g_uiWorld->level, player, &entry->hint);
    else
        ClearDialogHint(player);
    if (!scene->canToggleClass)
        result = 2;

    if (scene->blockAsset)
    {
        Asset_Release(scene->blockAsset);
        scene->blockAsset = nullptr;
    }
    scene->blockAsset = static_cast<GarageBlockAsset*>(Asset_Get(&entry->block, 1));
    if (scene->model)
    {
        DelayedRelease_Schedule(scene->model);
        scene->model = nullptr;
    }
    Vec4 centre{};
    float radius = 0.0f;
    scene->model = vehicleBlock_CreateDisplayModel(reinterpret_cast<const ObjCreateParams*>(scene->blockAsset), 1, &centre,
                                            &radius, 1);
    const GarageBlockAsset* const block = scene->blockAsset;
    if (scene->model)
    {
        DialogSceneView_SetModel(scene->modelView, scene->model, scene->modelAngles, nullptr, &centre, radius);
        uint32_t colour = kDefaultColour;
        if (block->paintColourName[0])
        {
            if (const auto* const paint = static_cast<const uint8_t*>(
                    PaintColours_FindByName(scene->paintColours, block->paintColourName)))
                std::memcpy(&colour, paint + 0x24, sizeof(colour));
        }
        scene->modelView->hasTint = 1;
        scene->modelView->tint = colour;
    }

    LocTextReader_Get(&g_blockText, block->textKey, text, kTextSize, 1);
    XuiTextElement_SetText(scene->blockNameText, text);
    GameText_GetIngame("componentinfo_contentstitle", text, kTextSize, 1);
    XuiTextElement_SetText(scene->contentsTitle, text);
    GameText_GetIngame("componentinfo_partsowned", text, kTextSize, 1);
    XuiTextElement_SetText(scene->componentsOwnedText, text);
    ComponentInfoDisplay_ListCategories_c_FillFromComponent(ListCategoriesFromHandle(scene->categoryList), block);

    if (scene->listsSettings)
    {
        ComponentInfoDisplay_ListSettings* const settings = ComponentInfoDisplay_ListSettings_c_FromHandle(scene->advancedSettingsList);
        const int32_t many = ComponentInfoDisplay_ListSettings_c_SetItems(settings, entry->settings, entry->settingCount);
        XuiElement_FocusForUser(scene->advancedSettingsList, scene->userIndex);
        if (many)
            result |= 1;
        int32_t found = -1;
        for (int32_t i = 0; i < settings->itemCount; ++i)
        {
            if (settings->settings[i].setting == entry->setting)
            {
                found = i;
                GameText_GetIngame(settings->settings[i].textKey, text, kTextSize, 1);
                break;
            }
        }
        if (found != -1)
        {
            XuiTextElement_SetText(scene->currentSettingText, text);
            XuiList_SetCurrentItem(scene->advancedSettingsList, found);
            XuiList_SetTopItem(scene->advancedSettingsList, found);
        }
        scene->currentSetting = entry->setting;
    }
    if (scene->colourCallback)
    {
        uint32_t colour = 0;
        scene->colourCallback(scene->callbackData, entry->setting, scene->modelView->model, &colour);
        scene->modelView->hasTint = 1;
        scene->modelView->tint = colour;
    }
    if (entry->count == -1)
    {
        XuiElementSetShow(scene->numComponentsText, 0);
    }
    else
    {
        WString_Printf(text, kTextSize, u"%d", entry->count);
        XuiElementSetShow(scene->numComponentsText, 1);
        XuiTextElement_SetText(scene->numComponentsText, text);
    }
    return result;
}

// 0x825B1910 is ComponentInfoDisplay_ListCategories's deleting dtor: the body below, then Mem_Free.
// 0x825B1960
ComponentInfoDisplay_ListCategories::~ComponentInfoDisplay_ListCategories()
{
    InlineArray_Free(&categories);
    itemCount = 0;
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t ComponentInfoDisplay_ListCategories::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x825B19B0. The property's name, then its level.
int32_t ComponentInfoDisplay_ListCategories::FillItem(int32_t index, GameListItem* item)
{
    char16_t text[kTextSize] = {};
    const ComponentInfoCategory& category = InlineArray_Begin<ComponentInfoCategory>(categories)[index];
    if (category.propertyKey[0])
        GameText_GetIngame(category.propertyKey, text, kTextSize, 1);
    ListItem_SetText(item, 0, text);
    text[0] = 0;
    if (category.levelKey[0])
        GameText_GetIngame(category.levelKey, text, kTextSize, 1);
    ListItem_SetText(item, 1, text);
    return 1;
}

// 0x8291DFD8, shared
int32_t ComponentInfoDisplay_ListCategories::GetItemCount()
{
    return itemCount;
}

// 0x825B1A78. Lists each property the block has a level of; the "block_properties" lookup finds nothing it uses.
void ComponentInfoDisplay_ListCategories_c_FillFromComponent(ComponentInfoDisplay_ListCategories* list,
                                                             const GarageBlockAsset* block)
{
    AssetId id = 0;
    NamedAssets_Find("block_properties", &id);
    if (list->itemCount)
        DeleteAllItems(list);
    list->categories.count = 0;
    list->categories.end = list->categories.data;
    list->itemCount = 0;
    void* const properties = Asset_Get(&id, 0);
    for (int32_t i = 0; i < kProperties; ++i)
    {
        const int32_t level = block->propertyLevels[i];
        if (!level)
            continue;
        auto* const category = static_cast<ComponentInfoCategory*>(InlineArray_Push(&list->categories));
        if (properties)
            CopyKey(category->levelKey, kCategoryValues[i][level - 1]);
        else
            category->levelKey[0] = 0;
        CopyKey(category->propertyKey, kPropertyNames[i]);
        category->property = i;
        ++list->itemCount;
    }
    if (properties)
        Asset_Release(properties);
    if (list->itemCount > 0)
    {
        XuiClassList_InsertItemsAtTop(list, list->itemCount);
        NotifyScene(list);
    }
}

// 0x825B1CA0 is ComponentInfoDisplay_ListSettings's deleting dtor: the body below, then XuiClassList's and
// Mem_Free.
ComponentInfoDisplay_ListSettings::~ComponentInfoDisplay_ListSettings()
{
    itemCount = 0;
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t ComponentInfoDisplay_ListSettings::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x825B1D00
int32_t ComponentInfoDisplay_ListSettings::FillItem(int32_t index, GameListItem* item)
{
    char16_t text[kTextSize] = {};
    GameText_GetIngame(settings[index].textKey, text, kTextSize, 1);
    ListItem_SetText(item, 0, text);
    return 1;
}

// 0x8291DFD8, shared
int32_t ComponentInfoDisplay_ListSettings::GetItemCount()
{
    return itemCount;
}

// 0x825B1D70. A null list of settings lists none.
int32_t ComponentInfoDisplay_ListSettings_c_SetItems(ComponentInfoDisplay_ListSettings* list,
                                                     const ComponentInfoSetting* settings, int32_t count)
{
    if (list->itemCount)
    {
        DeleteAllItems(list);
        list->itemCount = 0;
    }
    list->settings = settings;
    if (settings)
        list->itemCount = count;
    if (list->itemCount > 0)
        XuiClassList_InsertItemsAtTop(list, list->itemCount);
    NotifyScene(list);
    return list->itemCount > 1;
}

// 0x825B1E50 is ComponentInfoDisplay_ListComponents's deleting dtor: the body below, then XuiClassList's and
// Mem_Free.
ComponentInfoDisplay_ListComponents::~ComponentInfoDisplay_ListComponents()
{
    itemCount = 0;
    showsCountInName = 0;
    showsCountColumn = 0;
    unk28 = 0;
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t ComponentInfoDisplay_ListComponents::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x825B1EC0. The block's name, with its count when showsCountInName asks; then its count or its price.
int32_t ComponentInfoDisplay_ListComponents::FillItem(int32_t index, GameListItem* item)
{
    char16_t text[kTextSize] = {};
    char16_t name[kTextSize] = {};
    const ComponentInfoEntry* const entry = Entry(components, index);
    if (void* const asset = Asset_Get(&entry->block, 1))
    {
        LocTextReader_Get(&g_blockText, static_cast<const GarageBlockAsset*>(asset)->textKey, name, kTextSize,
                          1);
        Asset_Release(asset);
    }
    if (showsCountInName && entry->count > 1)
    {
        WString_Printf(text, kTextSize, u"%s %d", name, entry->count);
        ListItem_SetText(item, 0, text);
    }
    else
    {
        ListItem_SetText(item, 0, name);
    }
    if (showsCountColumn)
    {
        WString_Printf(text, kTextSize, u"%d", entry->count);
        ListItem_SetText(item, 1, text);
    }
    else if (static_cast<int32_t>(entry->price) > 0)
    {
        WString_Printf(text, kTextSize, u"%d", static_cast<int32_t>(entry->price));
        ListItem_SetText(item, 2, text);
    }
    return 1;
}

// 0x8291DFD8, shared
int32_t ComponentInfoDisplay_ListComponents::GetItemCount()
{
    return itemCount;
}

// 0x825B2010. Lists the entries; whether there's more than one.
int32_t ComponentInfoDisplay_ListComponents_c_SetItems(ComponentInfoDisplay_ListComponents* list, Array* entries)
{
    if (list->itemCount)
    {
        DeleteAllItems(list);
        list->itemCount = 0;
    }
    list->components = entries;
    list->itemCount = static_cast<int32_t>(Array_Count(entries));
    if (list->itemCount > 0)
        XuiClassList_InsertItemsAtTop(list, list->itemCount);
    NotifyScene(list);
    return list->itemCount > 1;
}

// 0x825B20F0. Registers the three lists, then the scene.
void ComponentInfoDisplay_ListCategories_c_RegisterClasses()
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
        {u"ComponentInfoDisplay_ListCategories_c", u"XuiList", ComponentInfoDisplay_ListCategories_c_CreateInstance,
         XuiCppList_DestroyInstance, &g_componentInfoListCategoriesClass, &g_componentInfoListCategoriesBaseClass},
        {u"ComponentInfoDisplay_ListSettings_c", u"XuiList", ComponentInfoDisplay_ListSettings_c_CreateInstance,
         XuiCppList_DestroyInstance, &g_componentInfoListSettingsClass, &g_componentInfoListSettingsBaseClass},
        {u"ComponentInfoDisplay_ListComponents_c", u"XuiList", ComponentInfoDisplay_ListComponents_c_CreateInstance,
         XuiCppList_DestroyInstance, &g_componentInfoListComponentsClass, &g_componentInfoListComponentsBaseClass},
        {u"ComponentInfoDisplay_c", u"XuiScene", ComponentInfoDisplay_c_CreateInstance, XuiCppScene_DestroyInstance,
         &g_componentInfoDisplayClass, &g_componentInfoDisplayBaseClass},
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
