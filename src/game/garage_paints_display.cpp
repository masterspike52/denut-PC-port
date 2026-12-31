#include "game/garage_paints_display.h"

#include <string>

#include "core/array.h"
#include "core/inline_array.h"
#include "core/string_util.h"
#include "game/challenges.h"
#include "game/entity.h"
#include "game/garage_ui.h"
#include "game/ingame_view.h"
#include "game/localization.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_editor.h"
#include "libraries/xui.h"

void* g_garagePaintsListBaseClass;    // 0x82E10694
void* g_garagePaintsListClass;        // 0x82E10698
void* g_garagePaintsDisplayBaseClass; // 0x82E1069C
void* g_garagePaintsDisplayClass;     // 0x82E106A0

namespace
{
constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);
constexpr uint32_t kMessageNotify = 14;
constexpr int32_t kNotifyFocusMoved = 4;
constexpr int32_t kNoItem = -1;
constexpr int32_t kTextSize = 2048;
constexpr size_t kKeySize = 64;
constexpr float kInDelay = 0.5f;

// displayState's states.
constexpr int32_t kHidden = 0;
constexpr int32_t kComingIn = 1;
constexpr int32_t kShown = 2;
constexpr int32_t kGoingOut = 3;
// pickState's states.
constexpr int32_t kPickIdle = 0;
constexpr int32_t kPickHiding = 1;
constexpr int32_t kPickHidden = 2;
constexpr int32_t kPickShowing = 3;

// off_82D8B4EC: the display's named frames.
constexpr const char16_t* kFrames[kGaragePaintsFrameCount] = {
    u"DoNothing",
    u"MainDisplayTransInStart", u"MainDisplayTransInEnd", u"MainDisplayTransInDone",
    u"MainDisplayTransOutStart", u"MainDisplayTransOutEnd", u"MainDisplayTransOutDone",
    u"HideStart", u"HideEnd", u"HideDone",
    u"ShowStart", u"ShowEnd", u"ShowDone"};
constexpr int32_t kNoFrame = kGaragePaintsFrameCount;
constexpr int32_t kInStart = 1;
constexpr int32_t kInEnd = 2;
constexpr int32_t kInDone = 3;
constexpr int32_t kOutStart = 4;
constexpr int32_t kOutEnd = 5;
constexpr int32_t kOutDone = 6;
constexpr int32_t kHideStart = 7;
constexpr int32_t kHideEnd = 8;
constexpr int32_t kHideDone = 9;
constexpr int32_t kShowDone = 12;

// The garage modes the display queues in the slot's queuedMode.
constexpr int32_t kModeAfterPaints = 1;
constexpr int32_t kModePaintPicked = 4;

// The editor's cues.
constexpr int32_t kInCue = 18;
constexpr int32_t kOutCue = 19;
constexpr int32_t kMoveCue = 22;
constexpr int32_t kPickCue = 26;
constexpr int32_t kNoPickCue = 27;

GaragePlayerSlot& PaintsSlot(const GaragePaintsDisplay* scene)
{
    return scene->garage->slots[Player_SlotFromController(scene->player)];
}

void PlayCue(const GaragePaintsDisplay* scene, int32_t cue)
{
    if (!scene->muteCount)
        VehicleEditor_PlayCue(PaintsSlot(scene).editor, cue, nullptr);
}

const GaragePaint& Paint(const PitStopGarage* garage, int32_t index)
{
    return *reinterpret_cast<const GaragePaint*>(garage->paintSets.data + garage->paintSets.elementSize * index);
}

GaragePaintsDisplay_ListColours* ListFromHandle(void* object)
{
    if (!g_garagePaintsListClass)
    {
        g_garagePaintsListClass = XuiFindClass(u"GaragePaintsDisplay_ListColours_c");
        g_garagePaintsListBaseClass = XuiFindClass(u"XuiList");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<GaragePaintsDisplay_ListColours*>(instance);
}

GaragePaintsDisplay* SceneFromHandle(void* object)
{
    if (!g_garagePaintsDisplayClass)
    {
        g_garagePaintsDisplayClass = XuiFindClass(u"GaragePaintsDisplay_c");
        g_garagePaintsDisplayBaseClass = XuiFindClass(u"XuiScene");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<GaragePaintsDisplay*>(instance);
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

// 0x825B9D78 is GaragePaintsDisplay's deleting dtor: UIScene's destructor, then Mem_Free.

// 0x825B9C88
int32_t GaragePaintsDisplay::ProcessMessage(XuiMessage* message)
{
    if (message->id == kMessageNotify)
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        if (notify->kind == kNotifyFocusMoved)
            return GaragePaintsDisplay_c_OnFocusMoved(this, notify->source, &message->isHandled);
    }
    return UIScene::ProcessMessage(message);
}

// 0x825B9DD0. The title's text is a key into the garage's texts, printed with "%s_%ls" into 64 bytes.
int32_t GaragePaintsDisplay::OnInit(const void* data)
{
    constexpr const char* kSection = "paintsdisplay"; // off_82D8BFE0[0]
    XuiElementGetChildById(object, u"PaintsColoursListTitle", &coloursListTitle);
    XuiElementGetChildById(object, u"PaintsColoursList", &coloursList);
    XuiElementGetChildById(object, u"backButton", &backButton);
    nextStartFrame = kNoFrame;
    nextEndFrame = kNoFrame;
    usesSceneStacks = 1;
    displayState = kHidden;
    const auto* const params = static_cast<const GarageDisplayParams*>(data);
    garage = params->garage;
    player = params->player;
    char16_t text[kTextSize] = {};
    const char16_t* current = XuiTextElement_GetText(coloursListTitle);
    if (!current)
        current = u"(null)";
    std::string key = std::string(kSection) + "_";
    for (const char16_t* c = current; *c; ++c)
        key += static_cast<char>(*c);
    if (key.size() > kKeySize - 1)
        key.resize(kKeySize - 1);
    LocTextReader_Get(&garage->locText, key.c_str(), text, kTextSize, 1);
    XuiTextElement_SetText(coloursListTitle, text);
    GaragePaintsDisplay_c_FillColourList(this);
    skipsDisabledControls = 1;
    return 1;
}

// 0x825B9ED0. Finds the named frames once, then follows the timeline's.
void GaragePaintsDisplay::Update(float frameTime)
{
    if (!foundFrames)
    {
        foundFrames = 1;
        for (int32_t i = 0; i < kGaragePaintsFrameCount; ++i)
        {
            if (XuiElementFindNamedFrame(object, kFrames[i], &frames[i]) < 0)
            {
                foundFrames = 0;
                break;
            }
        }
    }
    if (buttonDelay > 0.0f)
        buttonDelay -= frameTime;
    if (!foundFrames)
        return;
    XuiTimeline* timeline = nullptr;
    if (XuiElementGetTimeline(object, &timeline) >= 0 && timeline->reachedFrame >= 0)
        GaragePaintsDisplay_c_UpdateTransitions(this, timeline->namedFrames[timeline->reachedFrame].name);
}

// 0x825B9FB8. Back takes the display out; a paint, on a vehicle with blocks, hides it while the paint is picked.
int32_t GaragePaintsDisplay::OnPressing(void* source, int32_t, uint8_t)
{
    if (displayState == kComingIn || displayState == kGoingOut)
        return 0;
    if (pickState == kPickHiding || pickState == kPickShowing || buttonDelay > 0.0f)
        return 0;
    if (source == backButton)
    {
        IngameView_HideButtonMenu(player, 2, 0);
        if (displayState == kComingIn || displayState == kShown)
        {
            PlayCue(this, kOutCue);
            nextStartFrame = kOutStart;
            nextEndFrame = kOutEnd;
            nextGoesOut = 1;
            IngameView_HidePreviewer(player);
        }
        return 0;
    }
    if (source != coloursList)
        return 0;
    ListFromHandle(coloursList);
    if (XuiList_GetCurrentItem(coloursList) == kNoItem)
        return 1;
    // The Xbox reads the bench vehicle's grid without checking there is one.
    Entity* const bench = PaintsSlot(this).benchVehicle;
    if (bench && bench->blockGrid.sizesAreStale)
        VehicleBlockGrid_UpdateBounds(&bench->blockGrid);
    if (bench && bench->blockGrid.blockCount)
    {
        PlayCue(this, kPickCue);
        if (foundFrames)
            XuiElementPlayTimeline(object, frames[kHideStart], frames[kHideStart], frames[kHideEnd], 0, 0);
        pickState = kPickHiding;
    }
    else
    {
        PlayCue(this, kNoPickCue);
    }
    return 1;
}

// 0x825BA1D0. While a transition runs it takes the notify unless a handler already did.
int32_t GaragePaintsDisplay_c_OnFocusMoved(GaragePaintsDisplay* scene, void* source, const int32_t* handled)
{
    if (scene->displayState == kComingIn || scene->displayState == kGoingOut || scene->pickState == kPickHiding ||
        scene->pickState == kPickShowing)
        return *handled == 0;
    if (source == scene->coloursList)
    {
        const int32_t current = XuiList_GetCurrentItem(scene->coloursList);
        if (current != kNoItem)
        {
            char16_t text[kTextSize] = {};
            PlayCue(scene, kMoveCue);
            const GaragePaint& paint = Paint(scene->garage, current);
            scene->focusedColour = paint.colour;
            LocTextReader_Get(&scene->garage->locText, paint.textKey, text, kTextSize, 1);
            IngameView_PreviewerSetPaintColour(scene->player, 1, scene->focusedColour, text);
        }
    }
    if (!scene->hadSelectionChange)
        scene->hadSelectionChange = 1;
    return 0;
}

// 0x825BA328. Lists the garage's paints afresh, shows the first, and brings the display in unless it's in.
void GaragePaintsDisplay_c_FillColourList(GaragePaintsDisplay* scene)
{
    GaragePaintsDisplay_ListColours* const list = ListFromHandle(scene->coloursList);
    PitStopGarage* const garage = scene->garage;
    if (list->itemCount)
    {
        const Array* const items = list->listItems;
        const int32_t count = static_cast<int32_t>((items->end - items->begin) / items->elementSize);
        if (count > 0)
            XuiList_DeleteItems(list->object, 0, count);
    }
    list->garage = garage;
    list->itemCount = garage->paintSets.count;
    if (list->itemCount)
        XuiClassList_InsertItemsAtTop(list, list->itemCount);
    void* parentObject = nullptr;
    XuiElementGetParent(list->object, &parentObject);
    GaragePaintsDisplay* const parent = SceneFromHandle(parentObject);
    const int32_t handled = 0;
    ++parent->muteCount;
    GaragePaintsDisplay_c_OnFocusMoved(parent, list->object, &handled);
    --parent->muteCount;
    if (scene->displayState == kGoingOut || scene->displayState == kHidden)
    {
        PlayCue(scene, kInCue);
        scene->nextGoesOut = 0;
        scene->nextStartFrame = kInStart;
        scene->nextEndFrame = kInEnd;
    }
}

// 0x825BA4C8. Moves the states on as their frames are reached, then plays the frames due.
void GaragePaintsDisplay_c_UpdateTransitions(GaragePaintsDisplay* scene, const char16_t* frame)
{
    if (scene->displayState == kComingIn)
    {
        if (!WString_Compare(kFrames[kInDone], frame))
        {
            scene->displayState = kShown;
            scene->nextStartFrame = kNoFrame;
            scene->nextEndFrame = kNoFrame;
            scene->buttonDelay = kInDelay;
        }
    }
    else if (scene->displayState == kGoingOut)
    {
        if (!WString_Compare(kFrames[kOutDone], frame))
        {
            scene->nextStartFrame = kNoFrame;
            scene->nextEndFrame = kNoFrame;
            scene->displayState = kHidden;
            PaintsSlot(scene).queuedMode = kModeAfterPaints;
        }
    }
    else if (scene->pickState == kPickHiding)
    {
        if (!WString_Compare(kFrames[kHideDone], frame))
        {
            scene->pickState = kPickHidden;
            PaintsSlot(scene).pickedColor = scene->focusedColour;
            PaintsSlot(scene).queuedMode = kModePaintPicked;
        }
    }
    else if (scene->pickState == kPickShowing)
    {
        if (!WString_Compare(kFrames[kShowDone], frame))
            scene->pickState = kPickIdle;
    }
    if (scene->nextStartFrame != kNoFrame && scene->nextEndFrame != kNoFrame && scene->displayState == (scene->nextGoesOut ? kShown : kHidden))
    {
        if (scene->foundFrames)
            XuiElementPlayTimeline(scene->object, scene->frames[scene->nextStartFrame], scene->frames[scene->nextStartFrame],
                                   scene->frames[scene->nextEndFrame], 0, 0);
        scene->displayState = scene->nextGoesOut ? kGoingOut : kComingIn;
    }
}

// 0x825BA6A0
GaragePaintsDisplay_ListColours::~GaragePaintsDisplay_ListColours()
{
    itemCount = 0;
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t GaragePaintsDisplay_ListColours::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x825BA700. The paint's name in column 1, when it has one, and its swatch in column 0.
int32_t GaragePaintsDisplay_ListColours::FillItem(int32_t index, GameListItem* item)
{
    char16_t text[kTextSize] = {};
    const GaragePaint& paint = Paint(garage, index);
    LocTextReader_Get(&garage->locText, paint.textKey, text, kTextSize, 1);
    if (text[0])
        ListItem_SetText(item, 1, text);
    if (paint.swatchImage)
        ListItem_SetImageAsset(item, 0, &paint.swatchImage);
    return 1;
}

// Returns itemCount, as MultiPlayerMenuList's shared slot does.
int32_t GaragePaintsDisplay_ListColours::GetItemCount()
{
    return itemCount;
}

// 0x825B9BC0
int32_t GaragePaintsDisplay_c_CreateInstance(void* object, void** instance)
{
    return CreateObject(object, instance, new GaragePaintsDisplay());
}

// 0x825B9CB8
int32_t GaragePaintsDisplay_ListColours_c_CreateInstance(void* object, void** instance)
{
    return CreateObject(object, instance, new GaragePaintsDisplay_ListColours());
}

// 0x825BA7C0
void GaragePaintsDisplay_c_RegisterClasses()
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
    registerClass(u"GaragePaintsDisplay_c", u"XuiScene", GaragePaintsDisplay_c_CreateInstance,
                  XuiCppScene_DestroyInstance);
    g_garagePaintsDisplayClass = XuiFindClass(u"GaragePaintsDisplay_c");
    g_garagePaintsDisplayBaseClass = XuiFindClass(u"XuiScene");
    registerClass(u"GaragePaintsDisplay_ListColours_c", u"XuiList", GaragePaintsDisplay_ListColours_c_CreateInstance,
                  XuiCppList_DestroyInstance);
    g_garagePaintsListClass = XuiFindClass(u"GaragePaintsDisplay_ListColours_c");
    g_garagePaintsListBaseClass = XuiFindClass(u"XuiList");
}
