#include "game/garage_ui.h"

#include <bit>
#include <cstddef>
#include <cstring>
#include <string>

#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/io/io_command.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/achievements.h"
#include "game/blueprint_save.h"
#include "game/challenges.h"
#include "game/content_albums.h"
#include "game/content_service.h"
#include "game/entity.h"
#include "game/garage_block_sets.h"
#include "game/hud_indicators.h"
#include "game/ingame_scenes.h"
#include "game/ingame_view.h"
#include "game/level_load.h"
#include "game/load_vehicle_display.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/photos.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/system_ui.h"
#include "game/ui.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_editor.h"
#include "game/vehicle_spawn.h"
#include "game/worlds.h"
#include "game/xui_list.h"
#include "libraries/xam.h"
#include "libraries/xnet.h"
#include "libraries/xui.h"
#include "platform/platform.h"

void* g_garagePartsListEntriesBaseClass; // 0x82E106A4
void* g_garagePartsListEntriesClass;     // 0x82E106A8
void* g_garagePartsListClassesBaseClass; // 0x82E106AC
void* g_garagePartsListClassesClass;     // 0x82E106B0

namespace
{
constexpr int32_t kTextSize = 2048;
constexpr uint32_t kLitColour = 0xFFFFFFFF;   // dword_82104AAC
constexpr uint32_t kUnlitColour = 0x808080FF; // dword_82104AC4
constexpr int32_t kModeNameCount = kGarageModeNameCount;
constexpr float kPreviewTilt = 0.17453292f; // flt_82101870, ten degrees

// The table at 0x820FF6F0, a mode's text key and its two icons.
const GarageModeName kModeNames[kModeNameCount] = {
    {"mode_exit", "blueprints_icon", "paints_icon"},
    {"mode_workshop", "testtrack_icon", "blueprints_icon"},
    {"mode_testtrack", "paints_icon", "workshop_icon"},
    {"mode_paints", "exit_icon", "testtrack_icon"},
    {"mode_bandg", "workshop_icon", "exit_icon"},
    {"blueprintsdisplay_buildpart1", "", ""},
    {"blueprintsdisplay_buildpart2", "", ""},
    {"blueprintsdisplay_buildtips", "", ""},
    {"blueprintsdisplay_advancedsettings", "", ""},
    {"blueprintsdisplay_vehicleinfo", "", ""},
    {"blueprintsdisplay_vehiclemaintenance", "", ""},
};

Profile* ScenePlayer(const UIScene* scene)
{
    return scene->userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

XuiClassList* ListFromHandle(void* object, void*& listClass, void*& baseClass, const char16_t* name)
{
    if (!listClass)
    {
        listClass = XuiFindClass(name);
        baseClass = XuiFindClass(u"XuiList");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<XuiClassList*>(instance);
}

GarageBlock& Block(int32_t index)
{
    return InlineArray_Begin<GarageBlock>(g_garageBlocks)[index];
}
} // namespace

// 0x825B9758
int32_t GarageModeDisplay_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new GarageModeDisplay();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825B9838. Lets go of the icon textures OnInit loaded.
GarageModeDisplay::~GarageModeDisplay()
{
    for (int i = 0; i < kGarageModeNameCount; ++i)
    {
        if (iconAssets[i])
        {
            XuiTextureCache_Release(iconTextures[i], 1);
            Asset_Release(iconAssets[i]);
            iconAssets[i] = nullptr;
        }
    }
}

// 0x825B97E8 is the deleting form: the dtor, then Mem_Free.

// 0x825B98A0. Loads each mode's first icon as an XUI texture named after it.
int32_t GarageModeDisplay::OnInit(const void*)
{
    XuiElementGetChildById(object, u"garageModeText", &modeText);
    XuiElementGetChildById(object, u"leftIcon", &leftIcon);
    XuiElementGetChildById(object, u"rightIcon", &rightIcon);
    XuiElementGetChildById(object, u"leftArrow", &leftArrow);
    XuiElementGetChildById(object, u"rightArrow", &rightArrow);
    XuiElementGetChildById(object, u"disconnectedWarningIcon", &disconnectedWarningIcon);
    usesSceneStacks = 0;
    XuiTextElement_SetText(modeText, u"");
    for (int i = 0; i < kGarageModeNameCount; ++i)
    {
        iconAssets[i] = nullptr;
        const char* const icon = kModeNames[i].leftIcon;
        if (!*icon)
            continue;
        AssetId id{};
        NamedAssets_Find(icon, &id);
        if (!id)
            continue;
        iconAssets[i] = Asset_Get(&id, 0);
        if (!iconAssets[i])
            continue;
        char16_t text[kTextSize] = {};
        WString_Printf(text, kTextSize, u"tex://%hs", icon);
        XuiTextureCache_AddTextureRecord(static_cast<const TextureRecord*>(iconAssets[i]), text, &iconTextures[i], 0);
    }
    XuiElementSetShow(disconnectedWarningIcon, 0);
    return 1;
}

// 0x825B9A18
void* GarageModeDisplay::SaveState()
{
    auto* const state = static_cast<GarageModeDisplayState*>(Mem_Alloc(sizeof(GarageModeDisplayState)));
    state->sceneIndex = sceneIndex;
    state->mode = mode;
    state->garage = garage;
    return state;
}

// 0x825B9A68. Shows the saved mode again, lit with its icons, when there was a garage.
void GarageModeDisplay::RestoreState(const void* data)
{
    const auto* const state = static_cast<const GarageModeDisplayState*>(data);
    if (state->garage)
        GarageModeDisplay_c_SetMode(this, state->garage, state->mode, 1, 1);
}

// 0x825B9A90. Unlit modes are greyed; with icons set the mode's two icons show.
void GarageModeDisplay_c_SetMode(GarageModeDisplay* scene, PitStopGarage* garage, int32_t mode, int32_t lit,
                                 int32_t icons)
{
    char16_t text[kTextSize] = {};
    scene->mode = mode;
    scene->garage = garage;
    const GarageModeName& name = kModeNames[mode];
    LocTextReader_Get(&garage->locText, name.textKey, text, kTextSize, 1);
    XuiTextElement_SetText(scene->modeText, text);
    XuiElement_SetTextColor(&scene->modeText, lit ? kLitColour : kUnlitColour);
    if (icons)
    {
        WString_Printf(text, kTextSize, u"tex://%hs", name.leftIcon);
        XuiImageElement_SetImagePath(scene->leftIcon, text);
        WString_Printf(text, kTextSize, u"tex://%hs", name.rightIcon);
        XuiImageElement_SetImagePath(scene->rightIcon, text);
    }
    XuiElementSetShow(scene->leftIcon, icons);
    XuiElementSetShow(scene->leftArrow, icons);
    XuiElementSetShow(scene->rightIcon, icons);
    XuiElementSetShow(scene->rightArrow, icons);
}

// 0x825BD770
int32_t GaragePreviewer_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new GaragePreviewer();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825BD860
GaragePreviewer::~GaragePreviewer()
{
    if (modelView)
        Mem_Free(modelView);
}

// 0x825BD810 is the deleting form: the dtor, then Mem_Free.

// 0x825BD8B0. The model view starts empty, tilted forward; modelCentre is a register the Xbox never sets, zero here.
int32_t GaragePreviewer::OnInit(const void*)
{
    XuiElementGetChildById(object, u"preview", &preview);
    XuiElementGetChildById(object, u"partName", &partNameText);
    XuiElementGetChildById(object, u"partSize", &partSizeText);
    XuiElementGetChildById(object, u"partSetting", &partSettingText);
    XuiElementGetChildById(object, u"assignIcon", &assignIcon);
    XuiElementGetChildById(object, u"numLeftText", &numLeftText);
    XuiElementGetChildById(object, u"paintColourBack", &paintColourBack);
    XuiElementGetChildById(object, u"paintColourName", &paintColourName);
    XuiElementGetChildById(object, u"noneRemainingIcon", &noneRemainingIcon);
    usesSceneStacks = 0;
    modelAngles[0] = kPreviewTilt;
    modelAngles[1] = 0.0f;
    modelAngles[2] = 0.0f;
    modelCentre = Vec4{};
    modelView = DialogSceneView_Create(XuiClass_DynamicTexture_c_FromHandle(preview), nullptr, nullptr, 0.0f, nullptr,
                                  nullptr);
    XuiElementSetShow(assignIcon, 0);
    block = AssetId{};
    blockIndex = -1;
    return 1;
}

// 0x825BDA10. Spins the model, two radians a second.
void GaragePreviewer::Update(float frameTime)
{
    DialogSceneView* const view = modelView;
    if (!view)
        return;
    modelAngles[1] += frameTime * 2.0f;
    modelAngles[0] = kPreviewTilt;
    view->angles[0] = kPreviewTilt;
    view->angles[1] = modelAngles[1];
    view->angles[2] = modelAngles[2];
    view->centre = modelCentre;
}

// 0x825BDA70. A block with no size asset prints a value the Xbox never sets; 0 stands in for it here.
void GaragePreviewer_c_SetBlock(GaragePreviewer* scene, const AssetId* block, bool show)
{
    scene->block = *block;
    scene->blockIndex = GarageBlockSets_FindBlockIndex(block);
    if (scene->blockIndex == -1)
    {
        XuiTextElement_SetText(scene->numLeftText, u"");
        XuiElementSetShow(scene->noneRemainingIcon, 0);
        XuiTextElement_SetText(scene->partNameText, u"");
        XuiTextElement_SetText(scene->partSizeText, u"");
        XuiTextElement_SetText(scene->partSettingText, u"");
        XuiElementSetShow(scene->assignIcon, 0);
        DialogSceneView* const view = scene->modelView;
        view->model = nullptr;
        XuiClassDynamicTexture_Clear(view->target);
        return;
    }

    char16_t text[kTextSize] = {};
    const uint32_t slot = Player_SlotFromController(ScenePlayer(scene));
    const GarageBlock& entry = Block(scene->blockIndex);
    const GarageBlockAsset* const asset = entry.asset;
    const int32_t count = entry.counts[slot].remaining;
    WString_Printf(text, kTextSize, u"%d", count);
    XuiTextElement_SetText(scene->numLeftText, text);
    XuiElementSetShow(scene->noneRemainingIcon, count == 0 && show);
    LocTextReader_Get(&g_blockText, asset->textKey, text, kTextSize, 1);
    XuiTextElement_SetText(scene->partNameText, text);
    XuiElementSetShow(scene->assignIcon, asset->firstButton || asset->secondButton);

    const Vec4 center = entry.modelCentre;
    scene->modelCentre = center;
    DialogSceneView_SetModel(scene->modelView, entry.model, scene->modelAngles, nullptr, &center, entry.modelRadius);
    scene->modelView->tint = entry.colour;
    scene->modelView->hasTint = 1;

    char16_t size[256] = {};
    uint32_t packed = 0;
    if (asset->cellsAsset)
    {
        const auto* const data = static_cast<const uint32_t*>(Asset_Get(&asset->cellsAsset, 1));
        const uint32_t* const bounds = CellsAsset_GetSection(data, 1);
        packed = ((bounds[5] - bounds[2] + 1) << 11 & 0x1FF800) | ((bounds[4] - bounds[1] + 1) << 21) |
                 ((bounds[6] - bounds[3] + 1) & 0x7FF);
        Asset_Release(const_cast<uint32_t*>(data));
    }
    const auto value = static_cast<int32_t>(packed);
    WString_Printf(size, 256, u"%d x %d x %d", value >> 21, (value << 11) >> 22, (value << 21) >> 21);
    GameText_GetIngame("previewer_blocksize", text, kTextSize, 1);
    WString_AppendS(text, kTextSize, size);
    XuiTextElement_SetText(scene->partSizeText, text);
}

// 0x825BDD78
void GaragePreviewer_c_ShowCount(GaragePreviewer* scene, int32_t show)
{
    bool shown = false;
    bool none = false;
    if (show && scene->blockIndex != -1)
    {
        shown = true;
        char16_t text[kTextSize] = {};
        const uint32_t slot = Player_SlotFromController(ScenePlayer(scene));
        const int32_t count = Block(scene->blockIndex).counts[slot].remaining;
        WString_Printf(text, kTextSize, u"%d", count);
        XuiTextElement_SetText(scene->numLeftText, text);
        none = count == 0;
    }
    XuiElementSetShow(scene->noneRemainingIcon, none);
    XuiElementSetShow(scene->numLeftText, shown);
}

// 0x825BAAD0
XuiClassList* GaragePartsDisplay_ListEntries_c_FromHandle(void* object)
{
    return ListFromHandle(object, g_garagePartsListEntriesClass, g_garagePartsListEntriesBaseClass, u"GaragePartsDisplay_ListEntries_c");
}

// 0x825BA9D8
XuiClassList* GaragePartsDisplay_ListClasses_c_FromHandle(void* object)
{
    return ListFromHandle(object, g_garagePartsListClassesClass, g_garagePartsListClassesBaseClass, u"GaragePartsDisplay_ListClasses_c");
}

// 0x825BD0D8. Without g_garageSub2Groups entries the first g_garageSub1Blocks entry stands for every index.
int32_t GaragePartsDisplay_GetEntryBlockAndCount(int32_t index, Profile* player, AssetId* block)
{
    const uint32_t slot = Player_SlotFromController(player);
    const uint8_t* const data =
        g_garageSub2Groups.count ? g_garageSub1Blocks.data + g_garageSub1Blocks.elementSize * index : g_garageSub1Blocks.data;
    const auto* const entry = reinterpret_cast<const int32_t*>(data);
    const GarageBlock& found = Block(*entry);
    if (block)
        *block = found.id;
    return found.counts[slot].remaining;
}

// 0x825BBF80. Picks the next timeline for the page and points the previewer at the current entry.
void GaragePartsDisplay_c_ShowPage(GaragePartsDisplay* scene)
{
    if (scene->pageHideState != 1 && scene->pageHideState != 2)
        return;
    void* list = nullptr;
    switch (scene->page)
    {
    case 0:
        scene->pageStartFrame = 34;
        scene->pageEndFrame = 35;
        break;
    case 1:
        scene->pageStartFrame = 16;
        scene->pageEndFrame = 17;
        if (g_garageSub2Groups.count)
        {
            const AssetId none = 0; // dword_82108278
            IngameView_PreviewerSetBlockSize(scene->player, &none, 1);
            if (UIScene* const previewer = IngameView_GetPreviewerScene(g_app->layoutStack, scene->player))
                XuiElementSetShow(static_cast<GaragePreviewer*>(previewer)->partSizeText, 0);
            scene->previewerFollows = 0;
        }
        else
        {
            scene->previewerFollows = 1;
            list = scene->sub1List;
        }
        break;
    case 2:
        scene->previewerFollows = 1;
        scene->pageStartFrame = 28;
        scene->pageEndFrame = 29;
        list = scene->sub2List;
        break;
    default:
        break;
    }
    if (list && GaragePartsDisplay_ListEntries_c_FromHandle(list))
    {
        int32_t index = XuiList_GetCurrentItem(list);
        if (index == -1)
        {
            XuiList_SetCurrentItemInView(list, 0);
            index = 0;
        }
        AssetId block = 0;
        Profile* const player = scene->player;
        GaragePartsDisplay_GetEntryBlockAndCount(index, player, &block);
        IngameView_PreviewerSetBlockSize(player, &block, 1);
        IngameView_PreviewerShowPartSize(scene->player, 1);
    }
    scene->pageComesBack = 1;
    XuiClassList_ResetItems(GaragePartsDisplay_ListClasses_c_FromHandle(scene->classList));
    if (scene->page == 2)
        XuiClassList_ResetItems(GaragePartsDisplay_ListEntries_c_FromHandle(scene->sub2List));
    if (scene->page == 1 || scene->page == 2)
        XuiClassList_ResetItems(GaragePartsDisplay_ListEntries_c_FromHandle(scene->sub1List));
}

// 0x825B3C78
int32_t EditorDisplay_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new EditorDisplay();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825B3D28 is EditorDisplay's deleting dtor: UIScene's, then Mem_Free.

// 0x825B3D80. Zeroes the dials and clears the name.
int32_t EditorDisplay::OnInit(const void*)
{
    XuiElementGetChildById(object, u"powerDial", &dials[0]);
    XuiElementGetChildById(object, u"ammoDial", &dials[2]);
    XuiElementGetChildById(object, u"fuelDial", &dials[1]);
    XuiElementGetChildById(object, u"weightDial", &dials[3]);
    XuiElementGetChildById(object, u"partsDial", &dials[4]);
    XuiElementGetChildById(object, u"strengthDial", &dials[5]);
    XuiElementGetChildById(object, u"powerTitleText", &dialTitles[0]);
    XuiElementGetChildById(object, u"ammoTitleText", &dialTitles[1]);
    XuiElementGetChildById(object, u"fuelTitleText", &dialTitles[2]);
    XuiElementGetChildById(object, u"weightTitleText", &dialTitles[3]);
    XuiElementGetChildById(object, u"partsTitleText", &dialTitles[4]);
    XuiElementGetChildById(object, u"strengthTitleText", &dialTitles[5]);
    XuiElementGetChildById(object, u"vehicleNameText", &vehicleNameText);
    usesSceneStacks = 0;
    EditorDisplay_c_SetStatusDials(this, 0.0f, 0.0f, 0.0f, 0.0f, 0, 0.0f);
    XuiTextElement_SetText(vehicleNameText, u"");
    EditorDisplay_c_LocalizeTexts(this);
    return 1;
}

// The vtable holds UIScene_SaveSceneIndex itself.
void* EditorDisplay::SaveState()
{
    return UIScene_SaveSceneIndex(this);
}

// 0x825B3F10. The Xbox prints the key with "%s_%ls" into 64 bytes; the texts are ASCII, narrowed one by one here.
void EditorDisplay_c_LocalizeTexts(EditorDisplay* scene)
{
    constexpr const char* kSection = "editordisplay"; // off_82D8C000[0]
    constexpr size_t kKeySize = 64;
    for (void* const title : scene->dialTitles)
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

// 0x825B40E8. Empty without a blueprint.
void EditorDisplay_c_SetVehicleName(EditorDisplay* scene, const AssetId* blueprint)
{
    char16_t text[kTextSize] = {};
    if (blueprint && *blueprint)
        VehicleBlueprint_GetNameOrCreateNew(blueprint, text, kTextSize, ScenePlayer(scene));
    XuiTextElement_SetText(scene->vehicleNameText, text);
}

// 0x825B4198. The fifth dial takes the count.
void EditorDisplay_c_SetStatusDials(EditorDisplay* scene, float power, float fuel, float ammo, float weight,
                                    int32_t blockCount, float strength)
{
    const float values[] = {power, fuel, ammo, weight, static_cast<float>(blockCount), strength};
    for (int32_t i = 0; i < 6; ++i)
    {
        StatusDial* const dial = StatusDial_FromHandle(scene->dials[i]);
        StatusDial_ValueToNeedle(dial, values[i], &dial->targetNeedle);
        StatusDial_SetBandForValue(dial, values[i], false);
    }
}

// 0x825B91D0
int32_t GarageGuidesDisplay_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new GarageGuidesDisplay();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825B9268 is GarageGuidesDisplay's deleting dtor: UIScene's, then Mem_Free.

// 0x825B92C0. Selects the first guide button.
int32_t GarageGuidesDisplay::OnInit(const void* data)
{
    static constexpr const char16_t* kButtons[5] = {u"BuildingButton", u"FurtherEditingButton", u"PaintingButton",
                                                    u"SettingsButton", u"GameWorldsButton"};
    XuiElementGetChildById(object, u"GuidesOptionsTitle", &optionsTitle);
    for (int32_t i = 0; i < 5; ++i)
        XuiElementGetChildById(object, kButtons[i], &guideButtons[i]);
    XuiElementGetChildById(object, u"backButton", &backButton);
    usesSceneStacks = 1;
    const auto* const params = static_cast<const GarageDisplayParams*>(data);
    garage = params->garage;
    player = params->player;
    GarageGuidesDisplay_c_LocalizeTexts(this);
    buttonDelay = 0.5f;
    FullButtonMenu_SetALabel(player, "select");
    OnNavigate(guideButtons[0], nullptr);
    return 1;
}

// 0x825B93E0
void GarageGuidesDisplay::Update(float frameTime)
{
    if (buttonDelay > 0.0f)
        buttonDelay -= frameTime;
}

// 0x825B9400. Back, once the timer ran out, tells the editor and queues the garage's mode 7.
int32_t GarageGuidesDisplay::OnPressing(void* source, int32_t, uint8_t)
{
    if (buttonDelay <= 0.0f && source == backButton)
    {
        VehicleEditor_PlayCue(garage->slots[Player_SlotFromController(player)].editor, 28, nullptr);
        FullButtonMenu_SetALabel(player, "");
        garage->slots[Player_SlotFromController(player)].queuedMode = 7;
    }
    return 1;
}

// 0x825B94A0. Moving onto a guide button shows its garage hint, 0x12 on.
void* GarageGuidesDisplay::OnNavigate(void* target, void* from)
{
    for (int32_t i = 0; i < 5; ++i)
    {
        if (target == guideButtons[i])
        {
            Garage_ShowHint(garage, player, 0x12 + i);
            break;
        }
    }
    return target ? target : from;
}

// 0x825B9550. The buttons' texts and the title's are keys into the garage's texts.
void GarageGuidesDisplay_c_LocalizeTexts(GarageGuidesDisplay* scene)
{
    constexpr const char* kSection = "guidesdisplay"; // off_82D8BFF4[0]
    constexpr size_t kKeySize = 64;
    const auto localize = [scene](const char16_t* current, char16_t* text) {
        if (!current)
            current = u"(null)";
        std::string key = std::string(kSection) + "_";
        for (const char16_t* c = current; *c; ++c)
            key += static_cast<char>(*c);
        if (key.size() > kKeySize - 1)
            key.resize(kKeySize - 1);
        text[0] = 0;
        LocTextReader_Get(&scene->garage->locText, key.c_str(), text, kTextSize, 1);
    };
    char16_t text[kTextSize] = {};
    for (void* const button : scene->guideButtons)
    {
        localize(XuiSend_XM_CONTROL_GET_TEXT(button), text);
        XuiControlSetText_Inline(button, text);
    }
    localize(XuiTextElement_GetText(scene->optionsTitle), text);
    XuiTextElement_SetText(scene->optionsTitle, text);
}

GarageBlueprintsDisplay* g_openBlueprintsDisplay; // 0x82E1A900

namespace
{
// What the blueprints display opens the load vehicle display for, its pickMode.
constexpr int32_t kBlueprintsLoad = 0;
constexpr int32_t kBlueprintsSave = 1;
constexpr int32_t kBlueprintsDelete = 2;
constexpr int32_t kBlueprintsTemplates = 5;
constexpr int32_t kBlueprintsSend = 6;
constexpr int32_t kBlueprintsNone = 7;

// The send's states, sendState.
constexpr int32_t kSendIdle = 0;
constexpr int32_t kSendVerifying = 1;
constexpr int32_t kSendCounting = 2;
constexpr int32_t kSendReady = 3;

constexpr int32_t kStringVerifyProfane = static_cast<int32_t>(0x80157102u); // the profanity check's verdict
constexpr AssetId kNoBlueprint = 0;                                          // dword_82108278
constexpr uint32_t kListPage = 15;
constexpr int32_t kShortTextSize = 128;
constexpr int32_t kMessageTextSize = 256;

// The tutorial each guide button starts, and the garage hint moving onto it shows.
constexpr uint32_t kGuideTutorials[6] = {1, 2, 4, 0, 5, 6};
constexpr int32_t kGuideHints[6] = {0x13, 0x14, 0x15, 0x12, 0x16, 0x17};

int32_t GarageBlueprintsDisplay_c_SendToOutbox(GarageBlueprintsDisplay* scene);
void GarageBlueprintsDisplay_c_SetSendState(GarageBlueprintsDisplay* scene, int32_t state, int32_t quiet);
void GarageBlueprintsDisplay_c_CheckSaveFinished(GarageBlueprintsDisplay* scene);
void GarageBlueprintsDisplay_c_OpenInbox(GarageBlueprintsDisplay* scene);
void GarageBlueprintsDisplay_c_LocalizeTexts(GarageBlueprintsDisplay* scene);
void GarageBlueprintsDisplay_c_ConfirmPick(GarageBlueprintsDisplay* scene);
int32_t GarageBlueprintsDisplay_c_ContinueWithPick(GarageBlueprintsDisplay* scene);
int32_t GarageBlueprintsDisplay_c_CarryOutPick(GarageBlueprintsDisplay* scene);
void GarageBlueprintsDisplay_c_ShowServerUnavailable(GarageBlueprintsDisplay* scene);
int32_t GarageBlueprintsDisplay_c_OnVehicleChosen(void* data, const uint32_t* blueprint, uint32_t price,
                                                  int32_t closed);
bool GarageBlueprintsDisplay_c_OnNewBlueprintConfirmed(void* data, Profile* player);
bool GarageBlueprintsDisplay_c_OnInboxSearchCancel(void* data, Profile* player);
void GarageBlueprintsDisplay_c_OnInboxQueryDone(bool ok, void* data, int32_t result);
int32_t GarageBlueprintsDisplay_c_InboxListCallback(void* context, int32_t button, int32_t index, Profile* player);
int32_t FormatInboxEntryThunk(void* context, int32_t index, Profile* player, char16_t* out, int32_t capacity);
bool GarageBlueprintsDisplay_c_ReceiveInboxBlueprint(void* data, Profile* player);
bool GarageBlueprintsDisplay_c_OnReceiveCancelled(void* data, Profile* player);
void GarageBlueprintsDisplay_c_OnOutboxCounted(bool ok, void* data, int32_t result);
int32_t GarageBlueprintsDisplay_c_ChooseFriendCallback(void* context, int32_t button, int32_t index, Profile* player);
int32_t GarageBlueprintsDisplay_c_GetFriendListItemText(void* context, int32_t index, Profile* player, char16_t* out,
                                                        int32_t capacity);
void GarageBlueprintsDisplay_c_SendDoneCallback(bool ok, void* data, int32_t result);
bool GarageBlueprintsDisplay_CancelSend(void* data, Profile* player);
int32_t GarageBlueprintsDisplay_c_OutboxSlotListCallback(void* context, int32_t button, int32_t index,
                                                         Profile* player);
int32_t GarageBlueprintsDisplay_FormatOutboxEntry(void* context, int32_t index, Profile* player, char16_t* out,
                                                  int32_t capacity);
bool GarageBlueprintsDisplay_c_OverwriteOutboxConfirmCallback(void* data, Profile* player);
bool GarageBlueprintsDisplay_c_RestoreFaceButtons(void* data, Profile* player);
void GarageBlueprintsDisplay_c_OutboxSlotClearedCallback(bool ok, void* data, int32_t result);
bool GarageBlueprintsDisplay_c_OnCountingOutboxCancel(void* data, Profile* player);
bool GarageBlueprintsDisplay_c_DeleteInboxConfirmCallback(void* data, Profile* player);
void GarageBlueprintsDisplay_c_OnInboxDeleteDone(bool ok, void* data, int32_t result);
void GarageBlueprintsDisplay_c_OnSaveNameTyped(bool success, void* data);
bool GarageBlueprintsDisplay_c_OnPickConfirmed(void* data, Profile* player);
bool GarageBlueprintsDisplay_c_CloseSponsorWaitScene(void* data, Profile* player);
bool GarageBlueprintsDisplay_c_OnSaveMessageClosed(void* data, Profile* player);
void OnBlueprintSaved(IoResult* result, void* userData);

// 0x826B9BD0, shared: keeps the message box's owner as it is.
bool ReturnOne(void*, Profile*)
{
    return true;
}

GaragePlayerSlot& BlueprintsSlot(const GarageBlueprintsDisplay* scene)
{
    return scene->garage->slots[Player_SlotFromController(scene->player)];
}

void PlayCue(const GarageBlueprintsDisplay* scene, int32_t cue)
{
    VehicleEditor_PlayCue(BlueprintsSlot(scene).editor, cue, nullptr);
}

bool IsOnline(const Profile* player)
{
    return player && (player->multiplayerPrivilege == 2 || player->multiplayerPrivilege == 1);
}

bool IsOpen(const void* scene)
{
    return scene && scene == g_openBlueprintsDisplay;
}

// A request's running task is cancelled with the content service.
void CancelRequest(ContentDeleteRequest* request)
{
    if (!request->isDeleting)
        return;
    ContentService_CancelTask(ContentService_Get(), request->deleteTask);
    request->isDeleting = 0;
    request->deleteTask = 0;
}

void CloseScene(uint32_t sceneId)
{
    App_CloseScene(g_app, &sceneId, 1);
}

// Shows the owner an ingame text with an "ok" button and gives the garage its face buttons back.
void ShowOkMessage(GarageBlueprintsDisplay* scene, const char* key, bool frontEnd)
{
    char16_t text[kShortTextSize] = {};
    if (frontEnd)
        GameText_GetFrontEnd(key, text, kShortTextSize, 1);
    else
        GameText_GetIngame(key, text, kShortTextSize, 1);
    Profile* const owner = ScenePlayer(scene);
    IngameView_ShowMsgBoxOneButton(owner, text, "ok", nullptr, nullptr, 0, nullptr, nullptr);
    Garage_SetMenuFaceButtons(owner, scene->canSkipToWorkshop);
}

// The key "blueprintsdisplay_" plus the current text, read from the garage's texts.
void BlueprintsText(const GarageBlueprintsDisplay* scene, const char16_t* current, char16_t* text)
{
    constexpr const char* kSection = "blueprintsdisplay"; // off_82D8BFE4[0]
    constexpr size_t kKeySize = 64;
    if (!current)
        current = u"(null)";
    std::string key = std::string(kSection) + "_";
    for (const char16_t* c = current; *c; ++c)
        key += static_cast<char>(*c);
    if (key.size() > kKeySize - 1)
        key.resize(kKeySize - 1);
    text[0] = 0;
    LocTextReader_Get(&scene->garage->locText, key.c_str(), text, kTextSize, 1);
}

// The checks the inbox and outbox make first: the main profile, signed in, online, allowed and the service up.
bool CanShare(GarageBlueprintsDisplay* scene, Profile* owner)
{
    char16_t text[kMessageTextSize];
    if (owner != g_session.players[0])
    {
        GameText_GetIngame("notmainprofile", text, kMessageTextSize, 1);
        IngameView_ShowMsgBoxOneButton(g_session.players[0], text, "continue", nullptr, nullptr, 0, nullptr, nullptr);
        return false;
    }
    if (!owner || owner->isSignedOut)
    {
        GarageBlueprintsDisplay_ShowNoProfileMessage();
        return false;
    }
    if (!IsOnline(owner))
    {
        PlayCue(scene, 27);
        Garage_ShowHint(scene->garage, scene->player, 13);
        return false;
    }
    const char* key = nullptr;
    if (owner->isGuest || (owner->userContentPrivilege != 0 && owner->userContentPrivilege != 1))
        key = "photos_privilegeerror";
    else if (!ContentService_Get()->isRunning)
        key = "server_unavailable";
    if (!key)
        return true;
    GameText_GetFrontEnd(key, text, kMessageTextSize, 1);
    MessageBox_ShowOneButton(g_session.players[0], reinterpret_cast<void*>(scene->ownerWorld), text, "continue", nullptr,
                             nullptr);
    return false;
}

void ShowVerifyProblem(GarageBlueprintsDisplay* scene);

// Builds the upload of sentBlueprint to the friend picked, counting towards achievement 42.
bool StartUpload(GarageBlueprintsDisplay* scene, Profile* owner)
{
    BlueprintUploadParams params = {};
    params.blueprint = scene->sentBlueprint;
    params.blueprintSize = Asset_GetSize(scene->sentBlueprint);
    params.recipientXuid = scene->friendXuids[scene->pickedFriend];
    const char* const name = scene->friendNames[scene->pickedFriend];
    for (size_t i = 0; i + 1 < sizeof(params.recipientName) && name[i]; ++i)
        params.recipientName[i] = name[i];
    Player_AwardAchievement(owner, 42);
    return ContentUpload_StartUpload(BlueprintOutbox_Get(), owner, &params, GarageBlueprintsDisplay_c_SendDoneCallback,
                                       scene, false);
}

// 0x825B65E0. The inbox button's text is redone, then the entries listed are offered.
void GarageBlueprintsDisplay_c_ShowInbox(GarageBlueprintsDisplay* scene, bool ok)
{
    char16_t text[kTextSize] = {};
    Profile* const owner = ScenePlayer(scene);
    XuiControlSetText_Inline(scene->inboxButton, u"inbox");
    BlueprintsText(scene, XuiSend_XM_CONTROL_GET_TEXT(scene->inboxButton), text);
    XuiControlSetText_Inline(scene->inboxButton, text);
    IngameView_HideMsgBox(owner, 1);
    scene->isSearchingInbox = 0;
    const ContentListing* const listing = BlueprintInbox_Get();
    const int32_t count = listing->isListing ? 0 : static_cast<int32_t>(listing->totalEntries);
    if (ok && count > 0)
    {
        GameText_GetIngame("blueprints_chooseinboxblueprinttitle", text, kTextSize, 1);
        IngameView_ShowListMsgBox(owner, text, "select", "cancel", "delete", "mpfrontend_gamercard",
                                  GarageBlueprintsDisplay_c_InboxListCallback, scene, count, FormatInboxEntryThunk);
        return;
    }
    if (ok)
    {
        PlayCue(scene, 27);
        Garage_ShowHint(scene->garage, scene->player, 14);
    }
    else
    {
        GarageBlueprintsDisplay_c_ShowServerUnavailable(scene);
    }
    Garage_SetMenuFaceButtons(scene->player, scene->canSkipToWorkshop);
}

// 0x825B6798
void GarageBlueprintsDisplay_c_OnSendDone(GarageBlueprintsDisplay* scene, bool ok)
{
    Profile* const owner = ScenePlayer(scene);
    IngameView_HideMsgBox(owner, 1);
    if (!ok)
    {
        GarageBlueprintsDisplay_c_ShowServerUnavailable(scene);
        return;
    }
    char16_t text[kShortTextSize] = {};
    GameText_GetIngame("blueprints_senddone", text, kShortTextSize, 1);
    IngameView_ShowMsgBoxOneButton(owner, text, "ok", nullptr, nullptr, 0, nullptr, nullptr);
    Garage_SetMenuFaceButtons(owner, scene->canSkipToWorkshop);
}

// 0x825B6860. Once the outbox slot is cleared, uploads the blueprint.
void GarageBlueprintsDisplay_c_UploadBlueprint(GarageBlueprintsDisplay* scene, bool ok)
{
    Profile* const owner = ScenePlayer(scene);
    if (!ok || !scene->sentBlueprint || !StartUpload(scene, owner))
        GarageBlueprintsDisplay_c_ShowServerUnavailable(scene);
}

// 0x825B69D8
void GarageBlueprintsDisplay_c_ShowServerUnavailable(GarageBlueprintsDisplay* scene)
{
    ShowOkMessage(scene, "server_unavailable", true);
}

// 0x825B6A98
void GarageBlueprintsDisplay_c_ShowNetworkProblem(GarageBlueprintsDisplay* scene)
{
    char16_t text[kMessageTextSize];
    GameText_GetIngame("networkproblem", text, kMessageTextSize, 1);
    Profile* const owner = ScenePlayer(scene);
    IngameView_ShowMsgBoxOneButton(owner, text, "ok", nullptr, nullptr, 0, nullptr, nullptr);
    Garage_SetMenuFaceButtons(owner, scene->canSkipToWorkshop);
}

// 0x825B6B38
void GarageBlueprintsDisplay_c_ShowStringVerifyProblem(GarageBlueprintsDisplay* scene)
{
    ShowOkMessage(scene, "blueprints_stringverifyproblem", false);
}

// 0x825B6BF8
void GarageBlueprintsDisplay_c_ShowSendProblem(GarageBlueprintsDisplay* scene)
{
    ShowOkMessage(scene, "blueprints_sendproblem", false);
}

// The profanity check failed: profane names get their own message.
void ShowVerifyProblem(GarageBlueprintsDisplay* scene)
{
    const int32_t* const results = scene->verifyResponse->results;
    if (results && *results == kStringVerifyProfane)
        GarageBlueprintsDisplay_c_ShowStringVerifyProblem(scene);
    else
        GarageBlueprintsDisplay_c_ShowSendProblem(scene);
}

// 0x825B6CB8. A full outbox asks which entry to send over; otherwise the upload starts.
int32_t GarageBlueprintsDisplay_c_SendToOutbox(GarageBlueprintsDisplay* scene)
{
    Profile* const owner = ScenePlayer(scene);
    const ContentListing* const listing = BlueprintOutbox_Get();
    char16_t text[kTextSize] = {};
    if (listing->isListing || static_cast<int32_t>(listing->totalEntries) < static_cast<int32_t>(kListPage))
    {
        scene->isSending = 1;
        if (StartUpload(scene, owner))
        {
            GameText_GetIngame("blueprints_sendingtitle", text, kTextSize, 1);
            IngameView_ShowMsgBoxOneButton(owner, text, "cancel", GarageBlueprintsDisplay_CancelSend, scene, 1, nullptr, nullptr);
        }
        else
        {
            GarageBlueprintsDisplay_c_ShowServerUnavailable(scene);
        }
        return 1;
    }
    GameText_GetIngame("blueprints_chooseoutboxslottitle", text, kTextSize, 1);
    IngameView_ShowListMsgBox(owner, text, "select", "cancel", nullptr, "mpfrontend_gamercard",
                              GarageBlueprintsDisplay_c_OutboxSlotListCallback, scene,
                              listing->isListing ? 0 : static_cast<int32_t>(listing->totalEntries),
                              GarageBlueprintsDisplay_FormatOutboxEntry);
    return 0;
}

// 0x825B6EE8. A: the friend to send to, once the name passed and the outbox is counted; Y: their gamer card.
int32_t GarageBlueprintsDisplay_c_OnChooseFriendResult(GarageBlueprintsDisplay* scene, int32_t button, int32_t index,
                                                       Profile* player)
{
    if (button == 3)
    {
        if (player && !g_isSignOutPending && !player->profileViewingPrivilege)
            XamShowGamerCardUIForXUID(player->padIndex, scene->friendXuids[index]);
        return 0;
    }
    if (button == 1)
    {
        Garage_SetMenuFaceButtons(player, scene->canSkipToWorkshop);
        return 1;
    }
    if (button != 0)
        return 0;
    scene->pickedFriend = index;
    scene->isSending = 1;
    if (index == -1)
        return 1;
    if (!IsOnline(g_session.players[0]))
        GarageBlueprintsDisplay_c_ShowNetworkProblem(scene);
    else if (scene->isVerifying)
        GarageBlueprintsDisplay_c_SetSendState(scene, kSendVerifying, 1);
    else if (!scene->namePassed)
        ShowVerifyProblem(scene);
    else if (!scene->outboxCounted)
        GarageBlueprintsDisplay_c_SetSendState(scene, kSendCounting, 1);
    else if (!scene->outboxCountSucceeded)
        GarageBlueprintsDisplay_c_ShowServerUnavailable(scene);
    else
        return GarageBlueprintsDisplay_c_SendToOutbox(scene);
    return 1;
}

// 0x825B7068. A takes the entry, X deletes it, Y shows the sender's gamer card; the bumpers page by 15.
int32_t GarageBlueprintsDisplay_c_OnInboxListAction(GarageBlueprintsDisplay* scene, int32_t button, int32_t index,
                                                    Profile* player)
{
    BlueprintInbox* const inbox = BlueprintInbox_Get();
    const ContentListing* const listing = inbox;
    if (button == 0)
    {
        scene->pickedInboxEntry = index;
        if (scene->garage->slots[Player_SlotFromController(player)].hasUnsavedChanges)
        {
            char16_t text[kShortTextSize];
            LocTextReader_Get(&scene->garage->locText, "blueprintsdisplay_receiveconfirm", text, kShortTextSize, 1);
            IngameView_ShowMsgBoxTwoButtons(scene->player, text, "confirm",
                                            GarageBlueprintsDisplay_c_ReceiveInboxBlueprint, scene, "cancel",
                                            GarageBlueprintsDisplay_c_OnReceiveCancelled, scene);
        }
        else
        {
            GarageBlueprintsDisplay_c_ReceiveInboxBlueprint(scene, scene->player);
        }
        return 1;
    }
    if (button == 3)
    {
        if (!listing->isListing && player && !g_isSignOutPending && !player->profileViewingPrivilege)
            XamShowGamerCardUIForXUID(player->padIndex, inbox->entries[index].senderXuid);
        return 0;
    }
    if (button == 2)
    {
        scene->pickedInboxEntry = index;
        char16_t text[kTextSize] = {};
        GameText_GetIngame("blueprints_deleteinbox", text, kTextSize, 1);
        MessageBox_ShowYesNo(g_session.players[0], reinterpret_cast<void*>(scene->ownerWorld), text, "confirm",
                             GarageBlueprintsDisplay_c_DeleteInboxConfirmCallback, scene, "cancel", ReturnOne, scene,
                             nullptr, nullptr, 0);
        return 0;
    }
    if (button == 1)
    {
        Garage_SetMenuFaceButtons(player, scene->canSkipToWorkshop);
        return 1;
    }
    int32_t first = 0;
    if (button == 5)
        first = scene->firstInboxEntry + static_cast<int32_t>(kListPage);
    else if (button == 4)
        first = scene->firstInboxEntry - static_cast<int32_t>(kListPage);
    else
        return 0;
    if (first < 0 || first >= static_cast<int32_t>(listing->listedEnd))
        return 0;
    scene->firstInboxEntry = first;
    GarageBlueprintsDisplay_c_OpenInbox(scene);
    return 1;
}

// 0x825B7288. "n/total - sender - " and the blueprint's name.
int32_t GarageBlueprintsDisplay_c_FormatInboxEntry(GarageBlueprintsDisplay* scene, int32_t index, char16_t* out,
                                                   int32_t capacity)
{
    char sender[256] = {};
    char16_t name[256] = {};
    BlueprintInbox* const inbox = BlueprintInbox_Get();
    const ContentListing* const listing = inbox;
    uint32_t size = 0;
    if (!listing->isListing)
        size = inbox->entries[index].blueprintSize;
    void* const data = Mem_Alloc(size);
    BlueprintInbox_GetEntryInfo(inbox, static_cast<uint32_t>(index), sender, sizeof(sender), nullptr, data, &size);
    if (data)
    {
        VehicleBlueprint_GetDisplayName(static_cast<const VehicleBlueprint*>(data), name, 256);
        Mem_Free(data);
    }
    WString_Printf(out, static_cast<size_t>(capacity), u"%d/%d - %hs - ", scene->firstInboxEntry + index + 1,
                   static_cast<int32_t>(listing->listedEnd), sender);
    WString_AppendS(out, static_cast<size_t>(capacity), name);
    return 1;
}

// 0x825B7398. A asks to send over the entry, Y shows its recipient's gamer card.
int32_t GarageBlueprintsDisplay_c_OnOutboxSlotListAction(GarageBlueprintsDisplay* scene, int32_t button,
                                                         int32_t index, Profile* player)
{
    if (button == 3)
    {
        BlueprintOutbox* const outbox = BlueprintOutbox_Get();
        const ContentListing* const listing = outbox;
        if (!listing->isListing && player && !g_isSignOutPending && !player->profileViewingPrivilege)
            XamShowGamerCardUIForXUID(player->padIndex, outbox->entries[index].recipientXuid);
        return 0;
    }
    if (button == 1)
    {
        Garage_SetMenuFaceButtons(player, scene->canSkipToWorkshop);
    }
    else if (button == 0)
    {
        scene->replacedOutboxEntry = index;
        char16_t text[kTextSize] = {};
        GameText_GetIngame("blueprints_overwriteoutbox", text, kTextSize, 1);
        MessageBox_ShowYesNo(g_session.players[0], reinterpret_cast<void*>(scene->ownerWorld), text, "confirm",
                             GarageBlueprintsDisplay_c_OverwriteOutboxConfirmCallback, scene, "cancel",
                             GarageBlueprintsDisplay_c_RestoreFaceButtons, scene, nullptr, nullptr, 0);
    }
    else
    {
        return 0;
    }
    return 1;
}

// 0x825B74E0. Deletes the outbox entry picked; the upload follows once that's done.
bool GarageBlueprintsDisplay_c_DeleteOutboxEntry(GarageBlueprintsDisplay* scene, Profile* player)
{
    BlueprintOutbox* const outbox = BlueprintOutbox_Get();
    const uint32_t task = static_cast<ContentListing*>(outbox)->GetEntryTask(static_cast<uint32_t>(scene->replacedOutboxEntry));
    if (ContentDeleteRequest_DeleteEntry(static_cast<BlueprintDeleteRequest*>(outbox), player, task,
                      GarageBlueprintsDisplay_c_OutboxSlotClearedCallback, scene))
    {
        char16_t text[kTextSize] = {};
        GameText_GetIngame("blueprints_sendingtitle", text, kTextSize, 1);
        IngameView_ShowMsgBoxOneButton(player, text, "cancel", GarageBlueprintsDisplay_CancelSend, scene, 1, nullptr, nullptr);
    }
    else
    {
        GarageBlueprintsDisplay_c_ShowServerUnavailable(scene);
    }
    return true;
}

// 0x825B75B8
bool GarageBlueprintsDisplay_c_DeleteInboxEntry(GarageBlueprintsDisplay* scene, Profile* player)
{
    char16_t text[kTextSize] = {};
    IngameView_HideButtonMenu(player, 4094, 1);
    IngameView_HideListMsgBox(g_app->layoutStack, player, 0);
    BlueprintInbox* const inbox = BlueprintInbox_Get();
    const uint32_t task = static_cast<ContentListing*>(inbox)->GetEntryTask(static_cast<uint32_t>(scene->pickedInboxEntry));
    ContentDeleteRequest_DeleteEntry(static_cast<BlueprintDeleteRequest*>(inbox), player, task, GarageBlueprintsDisplay_c_OnInboxDeleteDone, scene);
    GameText_GetIngame("blueprints_deleteinboxtitle", text, kTextSize, 1);
    IngameView_ShowMsgBoxText(player, text, nullptr);
    return true;
}

// 0x825B78F0. Asks to confirm the load, save or delete; a guest's sponsor confirms for them.
void GarageBlueprintsDisplay_c_ConfirmPick(GarageBlueprintsDisplay* scene)
{
    if (scene->pickedBlueprint && scene->pickedBlueprint <= 1000 && !Storage_ContainsAsset(&scene->pickedBlueprint, scene->player, false, false))
    {
        GarageBlueprintsDisplay_c_OnPickConfirmed(scene, scene->player);
        return;
    }
    char16_t text[kShortTextSize] = {};
    char16_t guestText[kShortTextSize] = {};
    const char* yes = nullptr;
    const char* no = nullptr;
    const bool forGuest =
        Garage_GetConfirmTexts(scene->pickMode, text, &yes, &no, guestText, kShortTextSize, scene->player);
    if (!scene->player->isGuest || !forGuest)
    {
        IngameView_ShowMsgBoxTwoButtons(scene->player, text, yes, GarageBlueprintsDisplay_c_OnPickConfirmed, scene, no, nullptr, nullptr);
        return;
    }
    char16_t wait[kTextSize] = {};
    GameText_GetFrontEnd("storage_waitforsponsor", wait, kTextSize, 1);
    void* const world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    scene->sponsorWaitSceneId = MessageBox_ShowWithoutButtons(scene->player, world, wait);
    ++UIScene_FromObject(App_FindScene(g_app, scene->sponsorWaitSceneId))->hideCount;
    const int32_t sponsorPad = scene->player->sponsorPad;
    Profile* const sponsor = sponsorPad == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(sponsorPad);
    scene->sponsorPromptSceneId = static_cast<uint32_t>(MessageBox_ShowYesNo(sponsor, world, guestText, yes, GarageBlueprintsDisplay_c_OnPickConfirmed,
                                                               scene, no, GarageBlueprintsDisplay_c_CloseSponsorWaitScene,
                                                               scene, nullptr, nullptr, 0));
}

// 0x825B7AE0
void GarageBlueprintsDisplay_c_ShowSaveNameKeyboard(GarageBlueprintsDisplay* scene, const char16_t* defaultText)
{
    LocTextReader* const texts = &scene->garage->locText;
    if (!scene->muteCount)
        PlayCue(scene, 26);
    char16_t title[kShortTextSize] = {};
    char16_t description[kShortTextSize] = {};
    LocTextReader_Get(texts, "blueprintsdisplay_savetitle", title, kShortTextSize, 0);
    LocTextReader_Get(texts, "blueprintsdisplay_savename", description, kShortTextSize, 0);
    SystemUI_ShowKeyboard(scene->player, defaultText, title, description, scene->saveName, 64,
                          GarageBlueprintsDisplay_c_OnSaveNameTyped, scene);
}

// 0x825B7B90. Each title's and button's text is a key into the garage's texts.
void GarageBlueprintsDisplay_c_LocalizeTexts(GarageBlueprintsDisplay* scene)
{
    char16_t text[kTextSize] = {};
    const auto title = [scene, &text](void* element) {
        BlueprintsText(scene, XuiTextElement_GetText(element), text);
        XuiTextElement_SetText(element, text);
    };
    const auto button = [scene, &text](void* element) {
        BlueprintsText(scene, XuiSend_XM_CONTROL_GET_TEXT(element), text);
        XuiControlSetText_Inline(element, text);
    };
    title(scene->optionsTitle);
    for (void* const element : scene->optionButtons)
        button(element);
    title(scene->guidesTitle);
    for (void* const element : scene->guideButtons)
        button(element);
    title(scene->sharingTitle);
    button(scene->outboxButton);
    button(scene->inboxButton);
}

// 0x825B8090. Leaving the verifying or counting state takes its box down unless quiet.
void GarageBlueprintsDisplay_c_SetSendState(GarageBlueprintsDisplay* scene, int32_t state, int32_t quiet)
{
    char16_t text[kTextSize] = {};
    if (state == scene->sendState)
        return;
    if ((scene->sendState == kSendVerifying || scene->sendState == kSendCounting) && g_session.hasFirstPlayer && !quiet)
        IngameView_HideMsgBox(g_session.players[0], 1);
    scene->sendState = state;
    switch (state)
    {
    case kSendVerifying:
        if (g_session.hasFirstPlayer)
        {
            GameText_GetIngame("blueprints_stringverifying", text, kTextSize, 1);
            IngameView_ShowMsgBoxText(g_session.players[0], text, nullptr);
        }
        break;
    case kSendCounting:
        if (g_session.hasFirstPlayer)
        {
            GameText_GetIngame("blueprints_countingoutbox", text, kTextSize, 1);
            IngameView_ShowMsgBoxOneButton(g_session.players[0], text, "cancel", GarageBlueprintsDisplay_c_OnCountingOutboxCancel,
                                 scene, 1, nullptr, nullptr);
        }
        break;
    case kSendReady:
        GarageBlueprintsDisplay_c_SendToOutbox(scene);
        break;
    default:
        break;
    }
}

// 0x825B81C8. Once the save's callback reported, closes the progress box and says how it went.
void GarageBlueprintsDisplay_c_CheckSaveFinished(GarageBlueprintsDisplay* scene)
{
    if (!scene->saveFinished.load(std::memory_order_acquire))
        return;
    char16_t text[kTextSize] = {};
    if (scene->saveProgressSceneId != ~0u)
    {
        CloseScene(scene->saveProgressSceneId);
        scene->saveProgressSceneId = ~0u;
    }
    GameText_GetIngame(scene->saveSucceeded ? "blueprints_saved" : "saving_failed_title", text, kTextSize, 1);
    IngameView_ShowMsgBoxOneButton(scene->player, text, "ok", GarageBlueprintsDisplay_c_OnSaveMessageClosed, scene, 0,
                         GarageBlueprintsDisplay_c_OnSaveMessageClosed, scene);
    FullButtonMenu_SetXLabel(scene->player, "skip_to_workshop");
    scene->saveSucceeded = 0;
    scene->canSkipToWorkshop = 1;
    scene->saveFinished = 0;
}

// 0x825B82D8. What the load vehicle display's pick goes on to; sending checks the name and lists the friends.
int32_t GarageBlueprintsDisplay_c_ContinueWithPick(GarageBlueprintsDisplay* scene)
{
    if (Movie_SameAsset(&scene->pickedBlueprint, &kNoBlueprint))
        return 0;
    switch (scene->pickMode)
    {
    case kBlueprintsLoad:
    case kBlueprintsTemplates:
        if (BlueprintsSlot(scene).hasUnsavedChanges)
            GarageBlueprintsDisplay_c_ConfirmPick(scene);
        else
            GarageBlueprintsDisplay_c_CarryOutPick(scene);
        return 1;

    case kBlueprintsSave:
    {
        char16_t name[64] = {};
        if (!VehicleBlueprint_GetNameOrCreateNew(&scene->pickedBlueprint, name, 64, scene->player))
        {
            const Entity* const bench = BlueprintsSlot(scene).benchVehicle;
            if (bench && WString_Length(bench->displayName) > 0)
                WString_CopyN(name, 64, bench->displayName, 63);
        }
        GarageBlueprintsDisplay_c_ShowSaveNameKeyboard(scene, name);
        return 1;
    }

    case kBlueprintsDelete:
        GarageBlueprintsDisplay_c_ConfirmPick(scene);
        return 0;

    case kBlueprintsSend:
    {
        char16_t text[kTextSize] = {};
        if (scene->sentBlueprint)
        {
            Asset_Release(scene->sentBlueprint);
            scene->sentBlueprint = nullptr;
        }
        scene->sentBlueprint = Storage_LoadAssetSync(&scene->pickedBlueprint, g_session.players[0], 0, 0, 0);
        Profile* const owner = ScenePlayer(scene);
        if (scene->isVerifying)
        {
            XCancelOverlapped(&scene->verifyOverlapped);
            scene->isVerifying = 0;
        }
        scene->namePassed = 0;
        VehicleBlueprint_GetNameOrCreateNew(&scene->pickedBlueprint, scene->sendName, 64, owner);
        scene->sendNameText = scene->sendName;
        scene->sendNameLength = static_cast<uint16_t>(WString_Length(scene->sendName));
        std::memset(scene->verifyResponse, 0, scene->verifyResponseSize);
        // The Xbox leaves results cleared here; the port points it back at firstResult as the constructor did.
        scene->verifyResponse->results = &scene->verifyResponse->firstResult;
        std::memset(&scene->verifyOverlapped, 0, sizeof(scene->verifyOverlapped));
        const uint32_t language = platform::GetLanguage();
        const uint32_t result = XStringVerify(0, g_verifyLocales[language < 10 ? language : 0], 1, &scene->sendNameLength,
                                              scene->verifyResponseSize, scene->verifyResponse, &scene->verifyOverlapped);
        if (result != kErrorIoPending && result != 0)
        {
            GarageBlueprintsDisplay_c_ShowSendProblem(scene);
            return 1;
        }
        scene->isVerifying = 1;
        if (scene->friendNames)
        {
            Mem_Free(scene->friendNames);
            scene->friendNames = nullptr;
        }
        if (scene->friendXuids)
        {
            Mem_Free(scene->friendXuids);
            scene->friendXuids = nullptr;
        }
        scene->friendCount = 0;
        Friends_EnumerateAccepted(static_cast<uint32_t>(owner->padIndex), &scene->friendXuids, &scene->friendNames, &scene->friendCount);
        GameText_GetIngame("blueprints_choosefriendtitle", text, kTextSize, 1);
        IngameView_ShowListMsgBox(owner, text, "select", "cancel", nullptr, "mpfrontend_gamercard",
                                  GarageBlueprintsDisplay_c_ChooseFriendCallback, scene,
                                  static_cast<int32_t>(scene->friendCount), GarageBlueprintsDisplay_c_GetFriendListItemText);
        return 1;
    }

    default:
        return 1;
    }
}

// 0x825B85F0. Carries out the confirmed load, save or delete.
int32_t GarageBlueprintsDisplay_c_CarryOutPick(GarageBlueprintsDisplay* scene)
{
    switch (scene->pickMode)
    {
    case kBlueprintsLoad:
    case kBlueprintsTemplates:
    {
        IngameView_ShowButtonMenu(scene->player, 2);
        FullButtonMenu_ClearAllTexts(scene->player);
        FullButtonMenu_SetBLabel(scene->player, "garagemenu");
        Garage_TakeBackVehicle(scene->garage, scene->player, 1);
        Garage_TakeBackOtherVehicles(scene->garage, scene->player);
        if (g_isOnline)
        {
            const uint32_t slot = Player_SlotFromController(scene->player);
            for (GarageBlock* entry = InlineArray_Begin<GarageBlock>(g_garageBlocks);
                 entry < InlineArray_End<GarageBlock>(g_garageBlocks); ++entry)
            {
                entry->counts[slot].remaining = entry->counts[slot].total;
            }
        }
        Garage_LoadBlueprintOntoBench(scene->garage, scene->player, &scene->pickedBlueprint);
        FullButtonMenu_SetXLabel(scene->player, "skip_to_workshop");
        scene->canSkipToWorkshop = 1;
        return 1;
    }

    case kBlueprintsSave:
    {
        IngameView_ShowButtonMenu(scene->player, 2);
        FullButtonMenu_ClearAllTexts(scene->player);
        FullButtonMenu_SetBLabel(scene->player, "garagemenu");
        scene->saveCallbackDisplay = static_cast<GarageBlueprintsDisplay**>(Mem_Alloc(sizeof(GarageBlueprintsDisplay*)));
        if (Garage_SaveBenchVehicle(scene->garage, scene->player, &scene->pickedBlueprint, scene->saveName, OnBlueprintSaved,
                                   scene->saveCallbackDisplay))
        {
            char16_t text[kTextSize] = {};
            GameText_GetIngame("savegameinprogress", text, kTextSize, 1);
            *scene->saveCallbackDisplay = scene;
            scene->saveProgressSceneId = MessageBox_ShowWithoutButtons(scene->player, nullptr, text);
        }
        else
        {
            Mem_Free(scene->saveCallbackDisplay);
            scene->saveCallbackDisplay = nullptr;
        }
        return 0;
    }

    case kBlueprintsDelete:
    {
        Garage_DeleteBlueprint(scene->garage, scene->player, &scene->pickedBlueprint);
        auto* const display = static_cast<IngameLoadVehicleDisplay*>(
            IngameView_GetLoadVehicleScene(g_app->layoutStack, scene->player));
        if (!display || !LoadVehicleDisplay_RefillAfterDelete(display))
            IngameView_CloseLoadVehicle(scene->player);
        return 1;
    }

    default:
        return 1;
    }
}

// 0x825B8818. Backing out of the load vehicle display gives the garage its face buttons back.
int32_t GarageBlueprintsDisplay_c_OnVehicleChosen(void* data, const uint32_t* blueprint, uint32_t, int32_t)
{
    auto* const scene = static_cast<GarageBlueprintsDisplay*>(data);
    if (Movie_SameAsset(blueprint, &kNoBlueprint))
        Garage_SetMenuFaceButtons(ScenePlayer(scene), scene->canSkipToWorkshop);
    scene->pickedBlueprint = *blueprint;
    const int32_t result = GarageBlueprintsDisplay_c_ContinueWithPick(scene);
    if (result && scene->pickMode != kBlueprintsSend)
        Garage_SetMenuFaceButtons(ScenePlayer(scene), scene->canSkipToWorkshop);
    return result;
}

// 0x825B88C8
void GarageBlueprintsDisplay_c_OnSaveNameTyped(bool success, void* data)
{
    if (success)
        GarageBlueprintsDisplay_c_ConfirmPick(static_cast<GarageBlueprintsDisplay*>(data));
}

// 0x825B88E0
bool GarageBlueprintsDisplay_c_OnPickConfirmed(void* data, Profile*)
{
    auto* const scene = static_cast<GarageBlueprintsDisplay*>(data);
    if (scene->sponsorWaitSceneId != ~0u)
    {
        CloseScene(scene->sponsorWaitSceneId);
        scene->sponsorWaitSceneId = ~0u;
    }
    GarageBlueprintsDisplay_c_CarryOutPick(scene);
    return true;
}

// 0x825B8948
bool GarageBlueprintsDisplay_c_CloseSponsorWaitScene(void* data, Profile*)
{
    auto* const scene = static_cast<GarageBlueprintsDisplay*>(data);
    if (scene->sponsorWaitSceneId != ~0u)
    {
        CloseScene(scene->sponsorWaitSceneId);
        scene->sponsorWaitSceneId = ~0u;
    }
    return true;
}

// 0x825B89A8. Clears the bench and puts the garage back in the workshop.
bool GarageBlueprintsDisplay_c_OnNewBlueprintConfirmed(void* data, Profile*)
{
    if (!IsOpen(data))
        return true;
    auto* const scene = static_cast<GarageBlueprintsDisplay*>(data);
    Profile* const player = ScenePlayer(scene);
    Garage_TakeBackVehicle(scene->garage, player, 1);
    Garage_TakeBackOtherVehicles(scene->garage, player);
    Garage_PutEmptyVehicleOnBench(scene->garage, player);
    scene->garage->slots[Player_SlotFromController(player)].queuedMode = 5;
    return true;
}

// 0x825B8A58. The scene can be gone by the time the inbox answers.
void GarageBlueprintsDisplay_c_OnInboxQueryDone(bool ok, void* data, int32_t)
{
    if (IsOpen(data))
        GarageBlueprintsDisplay_c_ShowInbox(static_cast<GarageBlueprintsDisplay*>(data), ok);
}

// 0x825B8A88
bool GarageBlueprintsDisplay_c_OnInboxSearchCancel(void* data, Profile* player)
{
    if (IsOpen(data))
    {
        auto* const scene = static_cast<GarageBlueprintsDisplay*>(data);
        ContentListing_CancelQuery(BlueprintInbox_Get());
        Garage_SetMenuFaceButtons(player, scene->canSkipToWorkshop);
        scene->isSearchingInbox = 0;
    }
    return true;
}

// 0x825B8AF8
int32_t GarageBlueprintsDisplay_c_InboxListCallback(void* context, int32_t button, int32_t index, Profile* player)
{
    if (!IsOpen(context))
        return 1;
    return GarageBlueprintsDisplay_c_OnInboxListAction(static_cast<GarageBlueprintsDisplay*>(context), button, index,
                                                       player);
}

// The unnamed thunk at 0x825B8B20: the list's item text callback for the inbox.
int32_t FormatInboxEntryThunk(void* context, int32_t index, Profile*, char16_t* out, int32_t capacity)
{
    return GarageBlueprintsDisplay_c_FormatInboxEntry(static_cast<GarageBlueprintsDisplay*>(context), index, out,
                                                      capacity);
}

// 0x825B8B30. Puts the inbox entry's blueprint on the bench.
bool GarageBlueprintsDisplay_c_ReceiveInboxBlueprint(void* data, Profile* player)
{
    auto* const scene = static_cast<GarageBlueprintsDisplay*>(data);
    BlueprintInbox* const inbox = BlueprintInbox_Get();
    const ContentListing* const listing = inbox;
    const auto index = static_cast<uint32_t>(scene->pickedInboxEntry);
    uint32_t size = 0;
    if (!listing->isListing)
        size = inbox->entries[index].blueprintSize;
    void* const blueprint = Mem_Alloc(size);
    BlueprintInbox_GetEntryInfo(inbox, index, nullptr, 0, nullptr, blueprint, &size);
    if (blueprint)
    {
        Garage_TakeBackVehicle(scene->garage, player, 1);
        Garage_TakeBackOtherVehicles(scene->garage, player);
        Garage_PutReceivedBlueprintOnBench(scene->garage, player,
                                                                 static_cast<const VehicleBlueprint*>(blueprint));
        Mem_Free(blueprint);
    }
    Garage_SetMenuFaceButtons(player, scene->canSkipToWorkshop);
    return true;
}

// 0x825B8BF8
bool GarageBlueprintsDisplay_c_OnReceiveCancelled(void* data, Profile* player)
{
    Garage_SetMenuFaceButtons(player, static_cast<GarageBlueprintsDisplay*>(data)->canSkipToWorkshop);
    return true;
}

// 0x825B8C28. The outbox count's answer.
void GarageBlueprintsDisplay_c_OnOutboxCounted(bool ok, void* data, int32_t)
{
    if (IsOpen(data) && g_session.hasFirstPlayer)
    {
        auto* const scene = static_cast<GarageBlueprintsDisplay*>(data);
        scene->outboxCountSucceeded = ok;
        scene->outboxCounted = 1;
    }
}

// 0x825B8C68
int32_t GarageBlueprintsDisplay_c_ChooseFriendCallback(void* context, int32_t button, int32_t index, Profile* player)
{
    if (!IsOpen(context) || !g_session.hasFirstPlayer)
        return 1;
    return GarageBlueprintsDisplay_c_OnChooseFriendResult(static_cast<GarageBlueprintsDisplay*>(context), button,
                                                          index, player);
}

// 0x825B8CA0
int32_t GarageBlueprintsDisplay_c_GetFriendListItemText(void* context, int32_t index, Profile*, char16_t* out,
                                                        int32_t capacity)
{
    if (IsOpen(context))
    {
        String_AsciiToWide(out, static_cast<GarageBlueprintsDisplay*>(context)->friendNames[index],
                           static_cast<uint32_t>(capacity));
    }
    return 1;
}

// 0x825B8CF8
void GarageBlueprintsDisplay_c_SendDoneCallback(bool ok, void* data, int32_t)
{
    if (IsOpen(data) && g_session.hasFirstPlayer)
        GarageBlueprintsDisplay_c_OnSendDone(static_cast<GarageBlueprintsDisplay*>(data), ok);
}

// 0x825B8D38. Stops the outbox delete and the upload, whichever runs.
bool GarageBlueprintsDisplay_CancelSend(void*, Profile*)
{
    BlueprintOutbox* const outbox = BlueprintOutbox_Get();
    CancelRequest(static_cast<BlueprintDeleteRequest*>(outbox));
    if (static_cast<ContentUpload*>(outbox)->isUploading)
        ContentUpload_CancelUpload(outbox);
    return true;
}

// 0x825B8DB8
int32_t GarageBlueprintsDisplay_c_OutboxSlotListCallback(void* context, int32_t button, int32_t index,
                                                         Profile* player)
{
    if (!IsOpen(context) || !g_session.hasFirstPlayer)
        return 1;
    return GarageBlueprintsDisplay_c_OnOutboxSlotListAction(static_cast<GarageBlueprintsDisplay*>(context), button,
                                                            index, player);
}

// 0x825B8DF0. "recipient - day/month/year hour:minute:second".
int32_t GarageBlueprintsDisplay_FormatOutboxEntry(void*, int32_t index, Profile*, char16_t* out, int32_t capacity)
{
    BlueprintOutbox* const outbox = BlueprintOutbox_Get();
    const ContentListing* const listing = outbox;
    char name[100] = "?";
    XSystemTime date = {};
    if (!listing->isListing)
    {
        const BlueprintOutboxEntry& entry = outbox->entries[index];
        WString_ToAscii(name, entry.recipientName, sizeof(name));
        date = entry.date;
    }
    WString_Printf(out, static_cast<size_t>(capacity), u"%hs - %d/%d/%d %d:%d:%d\n", name, date.day, date.month,
                   date.year, date.hour, date.minute, date.second);
    return 1;
}

// 0x825B8ED0
bool GarageBlueprintsDisplay_c_OverwriteOutboxConfirmCallback(void* data, Profile* player)
{
    if (!IsOpen(data))
        return true;
    return GarageBlueprintsDisplay_c_DeleteOutboxEntry(static_cast<GarageBlueprintsDisplay*>(data), player);
}

// 0x825B8EF8
bool GarageBlueprintsDisplay_c_RestoreFaceButtons(void* data, Profile* player)
{
    if (IsOpen(data))
        Garage_SetMenuFaceButtons(player, static_cast<GarageBlueprintsDisplay*>(data)->canSkipToWorkshop);
    return true;
}

// 0x825B8F40
void GarageBlueprintsDisplay_c_OutboxSlotClearedCallback(bool ok, void* data, int32_t)
{
    if (IsOpen(data) && g_session.hasFirstPlayer)
        GarageBlueprintsDisplay_c_UploadBlueprint(static_cast<GarageBlueprintsDisplay*>(data), ok);
}

// 0x825B8F80
bool GarageBlueprintsDisplay_c_OnCountingOutboxCancel(void* data, Profile* player)
{
    if (IsOpen(data) && g_session.hasFirstPlayer)
    {
        auto* const scene = static_cast<GarageBlueprintsDisplay*>(data);
        ContentListing_CancelQuery(BlueprintOutbox_Get());
        GarageBlueprintsDisplay_c_SetSendState(scene, kSendIdle, 1);
        Garage_SetMenuFaceButtons(player, scene->canSkipToWorkshop);
    }
    return true;
}

// 0x825B9010
bool GarageBlueprintsDisplay_c_DeleteInboxConfirmCallback(void* data, Profile* player)
{
    if (IsOpen(data))
        GarageBlueprintsDisplay_c_DeleteInboxEntry(static_cast<GarageBlueprintsDisplay*>(data), player);
    return true;
}

// 0x825B9050
void GarageBlueprintsDisplay_c_OnInboxDeleteDone(bool ok, void* data, int32_t)
{
    if (!IsOpen(data) || !g_session.hasFirstPlayer)
        return;
    char16_t text[kShortTextSize] = {};
    GameText_GetIngame(ok ? "blueprints_deleteinboxok" : "blueprints_deleteinboxproblem", text, kShortTextSize, 1);
    IngameView_ShowMsgBoxOneButton(ScenePlayer(static_cast<GarageBlueprintsDisplay*>(data)), text, "ok",
                         GarageBlueprintsDisplay_c_RestoreFaceButtons, data, 0, nullptr, nullptr);
}

// The unnamed save callback at 0x825B9120: reports through the holder, which the scene clears if it goes first.
void OnBlueprintSaved(IoResult* result, void* userData)
{
    auto* const holder = static_cast<GarageBlueprintsDisplay**>(userData);
    std::atomic_thread_fence(std::memory_order_acquire);
    if (GarageBlueprintsDisplay* const scene = *holder)
    {
        scene->saveSucceeded = result->status == 0;
        scene->saveCallbackDisplay = nullptr;
        scene->saveFinished.store(1, std::memory_order_release);
    }
    Mem_Free(holder);
}

// 0x825B9168. The saved message's button lets the garage close again.
bool GarageBlueprintsDisplay_c_OnSaveMessageClosed(void* data, Profile*)
{
    auto* const scene = static_cast<GarageBlueprintsDisplay*>(data);
    scene->garage->slots[Player_SlotFromController(ScenePlayer(scene))].isSaving = 0;
    return true;
}

// 0x825B6390. Searches the inbox from firstInboxEntry on, with a box that can cancel it.
void GarageBlueprintsDisplay_c_OpenInbox(GarageBlueprintsDisplay* scene)
{
    Profile* const owner = ScenePlayer(scene);
    if (!CanShare(scene, owner))
        return;
    char16_t text[kTextSize] = {};
    PlayCue(scene, 26);
    scene->isSearchingInbox = 1;
    GameText_GetIngame("blueprints_searchinginboxtitle", text, kTextSize, 1);
    IngameView_ShowMsgBoxOneButton(owner, text, "cancel", GarageBlueprintsDisplay_c_OnInboxSearchCancel, scene, 1, nullptr,
                         nullptr);
    ContentListing_StartQuery(BlueprintInbox_Get(), owner, nullptr, static_cast<uint32_t>(scene->firstInboxEntry), kListPage,
                       GarageBlueprintsDisplay_c_OnInboxQueryDone, scene);
}
} // namespace

// 0x825B6970
void GarageBlueprintsDisplay_ShowNoProfileMessage()
{
    char16_t text[kMessageTextSize];
    GameText_GetIngame("noprofile", text, kMessageTextSize, 1);
    IngameView_ShowMsgBoxOneButton(g_session.players[0], text, "continue", nullptr, nullptr, 0, nullptr, nullptr);
}

// 0x825B5490
int32_t GarageBlueprintsDisplay_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new GarageBlueprintsDisplay();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825B5510. The profanity check's results live as long as the scene.
GarageBlueprintsDisplay::GarageBlueprintsDisplay() : UIScene(63)
{
    verifyResponseSize = sizeof(PhotosVerifyResponse);
    verifyResponse = static_cast<PhotosVerifyResponse*>(Mem_Alloc(verifyResponseSize));
    verifyResponse->results = &verifyResponse->firstResult;
    g_openBlueprintsDisplay = this;
}

// 0x825B55F8 is GarageBlueprintsDisplay's deleting dtor: the destructor, then Mem_Free.

// 0x825B5648. Closes its boxes and cancels what the inbox and outbox still run.
GarageBlueprintsDisplay::~GarageBlueprintsDisplay()
{
    if (sponsorPromptSceneId != ~0u)
    {
        CloseScene(sponsorPromptSceneId);
        sponsorPromptSceneId = 0;
    }
    if (sponsorWaitSceneId != ~0u)
    {
        CloseScene(sponsorWaitSceneId);
        sponsorWaitSceneId = 0;
    }
    if (saveCallbackDisplay)
        *saveCallbackDisplay = nullptr;
    if (saveProgressSceneId != ~0u)
        CloseScene(saveProgressSceneId);
    if (sentBlueprint)
    {
        Asset_Release(sentBlueprint);
        sentBlueprint = nullptr;
    }
    if (friendNames)
    {
        Mem_Free(friendNames);
        friendNames = nullptr;
    }
    if (friendXuids)
    {
        Mem_Free(friendXuids);
        friendXuids = nullptr;
    }
    BlueprintOutbox* const outbox = BlueprintOutbox_Get();
    ContentListing_CancelQuery(outbox);
    ContentUpload_CancelUpload(outbox);
    CancelRequest(static_cast<BlueprintDeleteRequest*>(outbox));
    BlueprintInbox* const inbox = BlueprintInbox_Get();
    ContentListing_CancelQuery(inbox);
    CancelRequest(static_cast<BlueprintDeleteRequest*>(inbox));
    if (isVerifying)
    {
        XCancelOverlapped(&verifyOverlapped);
        isVerifying = 0;
    }
    Mem_Free(verifyResponse);
    if (g_openBlueprintsDisplay == this)
        g_openBlueprintsDisplay = nullptr;
}

// 0x825B57D8. The guide buttons only work in the hub outside multiplayer; only the main profile shares.
int32_t GarageBlueprintsDisplay::OnInit(const void* data)
{
    static constexpr const char16_t* kOptions[5] = {u"LoadBPButton", u"SaveBPButton", u"DeleteBPButton",
                                                    u"NewBPButton", u"TemplatesButton"};
    static constexpr const char16_t* kGuides[6] = {u"BuildPart1Button",       u"BuildPart2Button",
                                                   u"BuildTipsButton",        u"AdvancedSettingsButton",
                                                   u"VehicleInfoButton",      u"VehicleMaintenanceButton"};
    XuiElementGetChildById(object, u"BlueprintsOptionsTitle", &optionsTitle);
    for (int32_t i = 0; i < 5; ++i)
        XuiElementGetChildById(object, kOptions[i], &optionButtons[i]);
    XuiElementGetChildById(object, u"GuidesTitleText", &guidesTitle);
    for (int32_t i = 0; i < 6; ++i)
        XuiElementGetChildById(object, kGuides[i], &guideButtons[i]);
    XuiElementGetChildById(object, u"SharingTitleText", &sharingTitle);
    XuiElementGetChildById(object, u"OutboxButton", &outboxButton);
    XuiElementGetChildById(object, u"InboxButton", &inboxButton);
    XuiElementGetChildById(object, u"backButton", &backButton);
    XuiElementGetChildById(object, u"workshopButton", &workshopButton);
    usesSceneStacks = 1;
    const auto* const params = static_cast<const GarageDisplayParams*>(data);
    garage = params->garage;
    buttonDelay = 0.5f;
    player = params->player;
    isSearchingInbox = 0;
    canSkipToWorkshop = 0;
    FullButtonMenu_SetALabel(player, "select");
    if (canSkipToWorkshop)
        FullButtonMenu_SetXLabel(player, "skip_to_workshop");
    guidesEnabled = !g_isOnline && g_leftLevel.levelKind == 1;
    if (!guidesEnabled)
    {
        for (void* const button : guideButtons)
            XuiSend_XM_CONTROL_SET_ENABLE(button, 0);
    }
    if (userIndex != kSharedSceneSlot && g_session.players[0] != Profile_FindLocal(userIndex))
    {
        XuiSend_XM_CONTROL_SET_ENABLE(inboxButton, 0);
        XuiSend_XM_CONTROL_SET_ENABLE(outboxButton, 0);
    }
    GarageBlueprintsDisplay_c_LocalizeTexts(this);
    OnNavigate(optionButtons[0], nullptr);
    return 1;
}

// 0x825B5AC0. Collects the profanity check's answer and moves the send along.
void GarageBlueprintsDisplay::Update(float frameTime)
{
    if (buttonDelay > 0.0f)
        buttonDelay -= frameTime;
    GarageBlueprintsDisplay_c_CheckSaveFinished(this);
    if (isVerifying && verifyOverlapped.state != kErrorIoPending)
    {
        const uint32_t result = XGetOverlappedResult(&verifyOverlapped, nullptr, false);
        isVerifying = 0;
        if (!result && !*verifyResponse->results)
            namePassed = 1;
        CloseHandle(verifyOverlapped.event);
    }
    switch (sendState)
    {
    case kSendVerifying:
        if (isVerifying)
            return;
        if (!namePassed)
        {
            GarageBlueprintsDisplay_c_SetSendState(this, kSendIdle, 0);
            ShowVerifyProblem(this);
        }
        else if (!IsOnline(g_session.players[0]))
        {
            GarageBlueprintsDisplay_c_SetSendState(this, kSendIdle, 0);
            GarageBlueprintsDisplay_c_ShowNetworkProblem(this);
        }
        else if (!outboxCounted)
        {
            GarageBlueprintsDisplay_c_SetSendState(this, kSendCounting, 0);
        }
        else if (!outboxCountSucceeded)
        {
            GarageBlueprintsDisplay_c_SetSendState(this, kSendIdle, 0);
            GarageBlueprintsDisplay_c_ShowServerUnavailable(this);
        }
        else
        {
            GarageBlueprintsDisplay_c_SetSendState(this, kSendReady, 0);
        }
        break;

    case kSendCounting:
        if (!outboxCounted)
            return;
        if (!outboxCountSucceeded)
        {
            GarageBlueprintsDisplay_c_SetSendState(this, kSendIdle, 0);
            GarageBlueprintsDisplay_c_ShowServerUnavailable(this);
        }
        else if (IsOnline(g_session.players[0]))
        {
            GarageBlueprintsDisplay_c_SetSendState(this, kSendReady, 0);
        }
        else
        {
            GarageBlueprintsDisplay_c_SetSendState(this, kSendIdle, 0);
            GarageBlueprintsDisplay_c_ShowNetworkProblem(this);
        }
        break;

    case kSendReady:
        GarageBlueprintsDisplay_c_SetSendState(this, kSendIdle, 0);
        break;

    default:
        break;
    }
}

// 0x825B5D00. Load, save, delete and templates open the load vehicle display; the guides start a tutorial.
int32_t GarageBlueprintsDisplay::OnPressing(void* source, int32_t, uint8_t)
{
    if (buttonDelay > 0.0f || isSearchingInbox)
        return 0;
    Profile* const owner = ScenePlayer(this);
    GaragePlayerSlot& slot = BlueprintsSlot(this);
    int32_t mode = kBlueprintsNone;
    const AssetId* select = nullptr;
    if (source == backButton)
    {
        PlayCue(this, 28);
        FullButtonMenu_SetALabel(player, "");
        slot.queuedMode = 1;
    }
    else if (source == workshopButton)
    {
        if (canSkipToWorkshop)
        {
            PlayCue(this, 26);
            slot.lastExitPage = 3;
            slot.queuedMode = 5;
        }
    }
    else if (source == optionButtons[0] || source == optionButtons[4])
    {
        mode = source == optionButtons[0] ? kBlueprintsLoad : kBlueprintsTemplates;
        select = &slot.blueprintId;
    }
    else if (source == optionButtons[1])
    {
        if (!owner || owner->isSignedOut)
        {
            GarageBlueprintsDisplay_ShowNoProfileMessage();
            return 0;
        }
        Entity* const bench = slot.benchVehicle;
        if (bench && bench->blockGrid.sizesAreStale)
            VehicleBlockGrid_UpdateBounds(&bench->blockGrid);
        if (!bench || !bench->blockGrid.blockCount)
        {
            PlayCue(this, 27);
            Garage_ShowHint(garage, player, 1);
        }
        else
        {
            mode = kBlueprintsSave;
            select = &slot.blueprintId;
        }
    }
    else if (source == optionButtons[2])
    {
        if (!owner || owner->isSignedOut)
        {
            GarageBlueprintsDisplay_ShowNoProfileMessage();
            return 0;
        }
        mode = kBlueprintsDelete;
    }
    else if (source == optionButtons[3])
    {
        Entity* const bench = slot.benchVehicle;
        PlayCue(this, 26);
        if (bench && bench->blockGrid.sizesAreStale)
            VehicleBlockGrid_UpdateBounds(&bench->blockGrid);
        if (bench && bench->blockGrid.blockCount)
        {
            char16_t text[kShortTextSize];
            LocTextReader_Get(&garage->locText, "blueprintsdisplay_newconfirm", text, kShortTextSize, 1);
            IngameView_ShowMsgBoxTwoButtons(player, text, "confirm", GarageBlueprintsDisplay_c_OnNewBlueprintConfirmed,
                                            this, "cancel", nullptr, nullptr);
        }
        else
        {
            GarageBlueprintsDisplay_c_OnNewBlueprintConfirmed(this, player);
        }
    }
    else if (source == outboxButton)
    {
        if (CanShare(this, owner))
        {
            isSending = 0;
            ContentListing* const listing = BlueprintOutbox_Get();
            if (listing->isListing)
                ContentListing_CancelQuery(listing);
            outboxCounted = 0;
            ContentListing_StartQuery(listing, owner, nullptr, 0, kListPage, GarageBlueprintsDisplay_c_OnOutboxCounted, this);
            mode = kBlueprintsSend;
        }
    }
    else if (source == inboxButton)
    {
        firstInboxEntry = 0;
        GarageBlueprintsDisplay_c_OpenInbox(this);
    }
    else
    {
        int32_t guide = 0;
        while (guide < 6 && source != guideButtons[guide])
            ++guide;
        if (guide == 6)
            return 0;
        if (guidesEnabled)
        {
            PlayCue(this, 26);
            Garage_StartTutorial(garage, player, kGuideTutorials[guide], 1);
            IngameView_UnfocusGarage(player, 0, 1);
        }
        else
        {
            PlayCue(this, 27);
        }
    }

    if (mode != kBlueprintsNone)
    {
        // The Xbox reads the bench vehicle's block count without checking there is one.
        const Entity* const bench = slot.benchVehicle;
        const uint32_t blocks = bench ? bench->blockCount : 0;
        PlayCue(this, 26);
        IngameView_ShowLoadVehicle(player, GarageBlueprintsDisplay_c_OnVehicleChosen, this, static_cast<uint32_t>(mode),
                                   select,
                                   static_cast<int32_t>(blocks * sizeof(VehicleBlueprintBlock) +
                                                        offsetof(VehicleBlueprint, blocks)));
        pickMode = mode;
    }
    Dialog_StopCurrent(g_uiWorld->level->dialogQueue, -1);
    return 1;
}

// 0x825B7688. Clears the dialog queue's delays and shows the garage hint for the button moved onto.
void* GarageBlueprintsDisplay::OnNavigate(void* target, void* from)
{
    if (isSearchingInbox)
        return from;
    for (DialogQueueTimer& delayed : g_uiWorld->level->dialogQueue->timers)
    {
        delayed.dialogId = 0;
        delayed.timeLeft = 0.0f;
    }
    static constexpr int32_t kOptionHints[5] = {0xB, 0x10, 8, 0xC, 0x11};
    int32_t hint = -1;
    for (int32_t i = 0; i < 5; ++i)
    {
        if (target == optionButtons[i])
            hint = kOptionHints[i];
    }
    if (hint < 0 && target == outboxButton)
        hint = 0x18;
    else if (hint < 0 && target == inboxButton)
        hint = 0x19;
    for (int32_t i = 0; hint < 0 && i < 6; ++i)
    {
        if (target != guideButtons[i])
            continue;
        if (!guidesEnabled)
        {
            Garage_ShowHint(garage, player, 0xA);
            PlayCue(this, 27);
            return from;
        }
        hint = kGuideHints[i];
    }
    if (hint >= 0)
        Garage_ShowHint(garage, player, hint);
    if (!target)
        return from;
    PlayCue(this, 22);
    return target;
}
