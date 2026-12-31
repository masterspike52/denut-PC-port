#include <cstdint>
#include <cstring>
#include <string>

#include "core/array.h"
#include "core/asset_id.h"
#include "core/inline_array.h"
#include "core/string_util.h"
#include "game/challenges.h"
#include "game/garage_block_sets.h"
#include "game/garage_ui.h"
#include "game/ingame_view.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/vehicle_editor.h"
#include "game/worlds.h"
#include "game/xui_list.h"
#include "libraries/xui.h"

void* g_garagePartsDisplayBaseClass; // 0x82E106B4
void* g_garagePartsDisplayClass;     // 0x82E106B8

namespace
{
constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);
constexpr uint32_t kMessageNotify = 14;
constexpr int32_t kNotifyFocusMoved = 4;
constexpr int32_t kNoItem = -1;
constexpr int32_t kTextSize = 2048;
constexpr size_t kKeySize = 64;
constexpr uint32_t kNoPage = ~0u;

// A part's states.
constexpr int32_t kHidden = 0;
constexpr int32_t kComingIn = 1;
constexpr int32_t kShown = 2;
constexpr int32_t kGoingOut = 3;

// off_82D8B458: the display's named frames.
constexpr const char16_t* kFrames[kGaragePartsFrameCount] = {
    u"DoNothing",
    u"MainDisplayTransInStart", u"MainDisplayTransInEnd", u"MainDisplayTransInDone",
    u"MainDisplayTransOutStart", u"MainDisplayTransOutEnd", u"MainDisplayTransOutDone",
    u"SubDisplayTransInStart", u"SubDisplayTransInEnd", u"SubDisplayTransInDone",
    u"SubDisplayTransOutStart", u"SubDisplayTransOutEnd", u"SubDisplayTransOutDone",
    u"HideStart", u"HideEnd", u"HideDone", u"ShowStart", u"ShowEnd", u"ShowDone",
    u"Sub2DisplayTransInStart", u"Sub2DisplayTransInEnd", u"Sub2DisplayTransInDone",
    u"Sub2DisplayTransOutStart", u"Sub2DisplayTransOutEnd", u"Sub2DisplayTransOutDone",
    u"Hide2Start", u"Hide2End", u"Hide2Done", u"Show2Start", u"Show2End", u"Show2Done",
    u"Hide3Start", u"Hide3End", u"Hide3Done", u"Show3Start", u"Show3End", u"Show3Done"};
constexpr int32_t kNoFrame = kGaragePartsFrameCount;
constexpr int32_t kInStart = 1;
constexpr int32_t kInEnd = 2;
constexpr int32_t kInDone = 3;
constexpr int32_t kOutStart = 4;
constexpr int32_t kOutEnd = 5;
constexpr int32_t kOutDone = 6;
constexpr int32_t kSubInStart = 7;
constexpr int32_t kSubInEnd = 8;
constexpr int32_t kSubInDone = 9;
constexpr int32_t kSubOutStart = 10;
constexpr int32_t kSubOutEnd = 11;
constexpr int32_t kSubOutDone = 12;
constexpr int32_t kHideStart = 13;
constexpr int32_t kHideEnd = 14;
constexpr int32_t kHideDone = 15;
constexpr int32_t kShowDone = 18;
constexpr int32_t kSub2InStart = 19;
constexpr int32_t kSub2InEnd = 20;
constexpr int32_t kSub2InDone = 21;
constexpr int32_t kSub2OutStart = 22;
constexpr int32_t kSub2OutEnd = 23;
constexpr int32_t kSub2OutDone = 24;
constexpr int32_t kHide2Start = 25;
constexpr int32_t kHide2End = 26;
constexpr int32_t kHide2Done = 27;
constexpr int32_t kShow2Done = 30;
constexpr int32_t kHide3Start = 31;
constexpr int32_t kHide3End = 32;
constexpr int32_t kHide3Done = 33;
constexpr int32_t kShow3Done = 36;

// The editor's cues.
constexpr int32_t kInCue = 16;
constexpr int32_t kOutCue = 17;
constexpr int32_t kMoveCue = 22;
constexpr int32_t kSubInCue = 23;
constexpr int32_t kSubOutCue = 24;
constexpr int32_t kPickCue = 26;
constexpr int32_t kPickedCue = 43;

constexpr int32_t kButtonMenu = 2;
constexpr int32_t kModeAfterParts = 1; // queued in the slot's queuedMode once the display is out
constexpr int32_t kModePlaceBlock = 6;
constexpr int32_t kNoBlockHint = 0x1B;

Profile* ScenePlayer(const UIScene* scene)
{
    return scene->userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

GaragePlayerSlot& PartsSlot(const GaragePartsDisplay* scene)
{
    return scene->garage->slots[Player_SlotFromController(scene->player)];
}

void PlayCue(const GaragePartsDisplay* scene, int32_t cue)
{
    if (!scene->muteCount)
        VehicleEditor_PlayCue(PartsSlot(scene).editor, cue, nullptr);
}

bool Moving(int32_t state)
{
    return state == kComingIn || state == kGoingOut;
}

GaragePartsDisplay_ListClasses* Classes(const GaragePartsDisplay* scene)
{
    return static_cast<GaragePartsDisplay_ListClasses*>(GaragePartsDisplay_ListClasses_c_FromHandle(scene->classList));
}

GaragePartsDisplay_ListEntries* Entries(void* list)
{
    return static_cast<GaragePartsDisplay_ListEntries*>(GaragePartsDisplay_ListEntries_c_FromHandle(list));
}

GaragePartsDisplay* SceneFromHandle(void* object)
{
    if (!g_garagePartsDisplayClass)
    {
        g_garagePartsDisplayClass = XuiFindClass(u"GaragePartsDisplay_c");
        g_garagePartsDisplayBaseClass = XuiFindClass(u"XuiScene");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<GaragePartsDisplay*>(instance);
}

const GarageBlockGroup& Group(const InlineArray& groups, int32_t index)
{
    return *reinterpret_cast<const GarageBlockGroup*>(groups.data + groups.elementSize * index);
}

const GarageClassGrouping& Grouping(void* table, int32_t index)
{
    return static_cast<const GarageClassGrouping*>(table)[index];
}

// The class list's item's grouping in g_garageClassGroupings.
const GarageClassGrouping& ClassGrouping(int32_t index)
{
    return Grouping(g_garageClassGroupings, Group(g_garageClassGroups, index).grouping);
}

// An entries list's item's grouping index, from its level's list; -1 for neither level.
int32_t EntryGroupIndex(const GaragePartsDisplay_ListEntries* list, int32_t index)
{
    if (list->level == 1)
        return Group(g_garageSub1Groups, index).grouping;
    if (list->level == 2)
        return Group(g_garageSub2Groups, index).grouping;
    return -1;
}

// The highlight shows on groupings with unseen blocks, while no tutorial runs.
int32_t ShowsHighlight(const InlineArray& groups, int32_t index, const GaragePlayerSlot& slot)
{
    return Group(groups, index).unseenCount > 0 && !slot.tutorialAsset;
}

// As _wcsupr_s in the C locale, done only for the first two languages.
void UppercaseIfLatin(char16_t* text)
{
    if (static_cast<uint32_t>(g_languageIndex) >= 2)
        return;
    for (int32_t i = 0; i < kTextSize && text[i]; ++i)
    {
        if (text[i] >= u'a' && text[i] <= u'z')
            text[i] = static_cast<char16_t>(text[i] - (u'a' - u'A'));
    }
}

// Enabled while no tutorial names a grouping, or this one is it.
int32_t AllowedBy(const char* required, const char* name)
{
    return !required[0] || std::strcmp(name, required) == 0;
}

void HidePreviewerBlock(Profile* player)
{
    const AssetId none = 0; // dword_82108278
    IngameView_PreviewerSetBlockSize(player, &none, 1);
    if (UIScene* const previewer = IngameView_GetPreviewerScene(g_app->layoutStack, player))
        XuiElementSetShow(static_cast<GaragePreviewer*>(previewer)->partSizeText, 0);
}

void ShowPreviewerBlock(GaragePartsDisplay* scene, void* list, int32_t index)
{
    if (!Entries(list))
        return;
    AssetId block = 0;
    GaragePartsDisplay_GetEntryBlockAndCount(index, scene->player, &block);
    IngameView_PreviewerSetBlockSize(scene->player, &block, 1);
    IngameView_PreviewerShowPartSize(scene->player, 1);
}

// Plays a part's due frames once it's at the end its out flag starts from.
void PlayDue(GaragePartsDisplay* scene, int32_t& state, int32_t from, int32_t to, int32_t out)
{
    if (from == kNoFrame || to == kNoFrame || state != (out ? kShown : kHidden))
        return;
    GaragePartsDisplay_c_PlayTimeline(scene, from, to);
    state = out ? kGoingOut : kComingIn;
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

// 0x825BABC8 is GaragePartsDisplay's deleting dtor: UIScene's destructor, then Mem_Free.

// 0x825BA9A8
int32_t GaragePartsDisplay::ProcessMessage(XuiMessage* message)
{
    if (message->id == kMessageNotify)
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        if (notify->kind == kNotifyFocusMoved)
            return GaragePartsDisplay_c_OnFocusMoved(this, notify->source, static_cast<const ListMoveData*>(notify->payload),
                                                    &message->isHandled);
    }
    return UIScene::ProcessMessage(message);
}

// 0x825BAC20. The title's text is a key into the garage's texts, printed with "%s_%ls" into 64 bytes.
int32_t GaragePartsDisplay::OnInit(const void* data)
{
    constexpr const char* kSection = "partsdisplay"; // off_82D8BFDC[0]
    XuiElementGetChildById(object, u"PartsClassListTitle", &classListTitle);
    XuiElementGetChildById(object, u"PartsSub1ListTitle", &sub1ListTitle);
    XuiElementGetChildById(object, u"PartsSub2ListTitle", &sub2ListTitle);
    XuiElementGetChildById(object, u"PartsClassList", &classList);
    XuiElementGetChildById(object, u"PartsSub1List", &sub1List);
    XuiElementGetChildById(object, u"PartsSub2List", &sub2List);
    XuiElementGetChildById(object, u"backButton", &backButton);
    XuiElementGetChildById(object, u"infoButton", &infoButton);
    XuiElementGetChildById(object, u"leftButton", &leftButton);
    XuiElementGetChildById(object, u"rightButton", &rightButton);
    XuiElementGetChildById(object, u"leftButtonDPad", &leftButtonDPad);
    XuiElementGetChildById(object, u"rightButtonDPad", &rightButtonDPad);
    mainStartFrame = kNoFrame;
    previewerFollows = 0;
    usesSceneStacks = 1;
    mainState = kHidden;
    sub1State = kHidden;
    sub2State = kHidden;
    pageHideState = kHidden;
    mainEndFrame = kNoFrame;
    sub1StartFrame = kNoFrame;
    sub1EndFrame = kNoFrame;
    sub2StartFrame = kNoFrame;
    sub2EndFrame = kNoFrame;
    pageStartFrame = kNoFrame;
    pageEndFrame = kNoFrame;
    const auto* const params = static_cast<const GarageDisplayParams*>(data);
    garage = params->garage;
    player = params->player;
    char16_t text[kTextSize] = {};
    const char16_t* current = XuiTextElement_GetText(classListTitle);
    if (!current)
        current = u"(null)";
    std::string key = std::string(kSection) + "_";
    for (const char16_t* c = current; *c; ++c)
        key += static_cast<char>(*c);
    if (key.size() > kKeySize - 1)
        key.resize(kKeySize - 1);
    LocTextReader_Get(&garage->locText, key.c_str(), text, kTextSize, 1);
    XuiTextElement_SetText(classListTitle, text);
    className[0] = 0;
    sub1Name[0] = 0;
    GaragePartsDisplay_FillClassList(Classes(this), garage, player, className, sub1Name);
    if (mainState == kGoingOut || mainState == kHidden)
    {
        PlayCue(this, kInCue);
        mainStartFrame = kInStart;
        mainGoesOut = 0;
        mainEndFrame = kInEnd;
        GaragePartsDisplay_c_SelectSavedClass(this);
    }
    skipsDisabledControls = 0;
    return 1;
}

// 0x825BAE80. The lists drop presses while the page part moves; the slot's partsDisplayIsBusy says whether any does.
void GaragePartsDisplay::Update(float frameTime)
{
    GaragePartsDisplay_c_SetListsBlockInput(this, pageHideState == kComingIn || pageHideState == kGoingOut || pageHideState == kShown);
    if (!foundFrames)
    {
        foundFrames = 1;
        for (int32_t i = 0; i < kGaragePartsFrameCount; ++i)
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
    if (foundFrames)
    {
        XuiTimeline* timeline = nullptr;
        if (XuiElementGetTimeline(object, &timeline) >= 0 && timeline->reachedFrame >= 0)
            GaragePartsDisplay_c_UpdateTransitions(this, timeline->namedFrames[timeline->reachedFrame].name);
    }
    if (pageHideState != kComingIn && pageHideState != kShown)
        Garage_SetWorkshopFaceButtons(garage, player, previewerFollows);
    PartsSlot(this).partsDisplayIsBusy = Moving(mainState) || Moving(sub1State) || Moving(sub2State) || Moving(pageHideState);
}

// 0x825BB0A8. Back leaves the page or the display, info shows the block, left and right move between the lists and
// an entry picks its block.
int32_t GaragePartsDisplay::OnPressing(void* source, int32_t, uint8_t user)
{
    Profile* const pressed = user == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(user);
    if (Moving(mainState) || Moving(sub1State) || Moving(sub2State) || Moving(pageHideState) || pageHideState == kShown)
        return 0;
    if (IngameView_GetComponentInfoScene(g_app->layoutStack, pressed) || page == kNoPage)
        return 0;
    PartsSlot(this).partsDisplayIsBusy = 1;
    if (buttonDelay > 0.0f)
        return 0;

    if (source == backButton)
    {
        if (PartsSlot(this).tutorialAsset)
            return 0;
        if (page == 0)
        {
            IngameView_HideButtonMenu(player, kButtonMenu, 0);
            if (mainState == kComingIn || mainState == kShown)
            {
                PlayCue(this, kOutCue);
                mainGoesOut = 1;
                mainStartFrame = kOutStart;
                mainEndFrame = kOutEnd;
            }
        }
        else if (page == 1)
        {
            GaragePartsDisplay_c_BackToClassList(this);
        }
        else if (page == 2)
        {
            GaragePartsDisplay_c_BackToEntryList(this);
        }
        return 0;
    }
    if (source == infoButton)
    {
        void* list;
        if (page == 1)
        {
            if (g_garageSub2Groups.count)
                return 0;
            list = sub1List;
        }
        else if (page == 2)
        {
            list = sub2List;
        }
        else
        {
            return 0;
        }
        const GaragePartsDisplay_ListEntries* const entries = Entries(list);
        const int32_t current = XuiList_GetCurrentItem(list);
        if (!entries)
            return 0;
        // The Xbox leaves the block unset without a current item.
        AssetId block = 0;
        int32_t count = -1;
        if (current != kNoItem)
        {
            PlayCue(this, kPickCue);
            count = GaragePartsDisplay_GetEntryBlockAndCount(current, player, &block);
        }
        if (block)
            IngameView_ShowComponentInfoForBlock(player, GaragePartsDisplay_c_OnComponentInfoClosed, this, &block, 0, count, 0,
                                                 nullptr, 0, nullptr, nullptr);
        return 0;
    }
    if (source == leftButton || source == leftButtonDPad)
    {
        if (page == 1)
            GaragePartsDisplay_c_BackToClassList(this);
        else if (page == 2)
            GaragePartsDisplay_c_BackToEntryList(this);
        return 0;
    }
    if (source == rightButton || source == rightButtonDPad)
    {
        if (page == 0)
            GaragePartsDisplay_c_OpenSelectedClass(this);
        else if (page == 1 && g_garageSub2Groups.count)
            GaragePartsDisplay_c_OpenSelectedEntry(this);
        return 0;
    }
    if (source == classList)
    {
        GaragePartsDisplay_c_OpenSelectedClass(this);
        return 0;
    }
    if (source == sub1List)
    {
        if (g_garageSub2Groups.count)
            GaragePartsDisplay_c_OpenSelectedEntry(this);
        else
            GaragePartsDisplay_c_PickSelectedBlock(this, sub1List, &pickedBlock);
        return 1;
    }
    if (source == sub2List)
    {
        GaragePartsDisplay_c_PickSelectedBlock(this, sub2List, &pickedBlock);
        return 1;
    }
    return 0;
}

// 0x825BB440. Shows the item's "arrow_left" and "arrow_right".
void GaragePartsDisplay_UpdateListItemArrows(void* list, int32_t index, int32_t left, int32_t right)
{
    XuiClassList* const items = XuiClassList_c_FromHandle(list);
    if (!items)
        return;
    void* leftArrow = nullptr;
    void* rightArrow = nullptr;
    void* visual = nullptr;
    XuiControlGetVisual(XuiList_GetItemControl(items->object, index), &visual);
    XuiElementGetChildById(visual, u"arrow_left", &leftArrow);
    XuiElementGetChildById(visual, u"arrow_right", &rightArrow);
    XuiElementSetShow(leftArrow, left);
    XuiElementSetShow(rightArrow, right);
}

// 0x825BB4D0. While the page part moves it takes the notify; a move it can't make enabled takes it too.
int32_t GaragePartsDisplay_c_OnFocusMoved(GaragePartsDisplay* scene, void* source, const ListMoveData* move,
                                         int32_t* handled)
{
    int32_t page = 2;
    const LevelDialogHint* hint = nullptr;
    if (scene->pageHideState == kComingIn || scene->pageHideState == kGoingOut || scene->pageHideState == kShown)
    {
        *handled = 1;
        return 0;
    }
    if (source == scene->classList)
    {
        int32_t index = XuiList_GetCurrentItem(scene->classList);
        if (index != kNoItem)
        {
            scene->previewerFollows = 0;
            if (!GaragePartsDisplay_c_SkipDisabledItems(scene, &scene->classList, &index, move))
            {
                *handled = 1;
                return 0;
            }
            PlayCue(scene, kMoveCue);
            if (const GarageClassGrouping* const grouping = GarageBlocks_OpenClass(index))
                String_CopyTruncated(scene->className, sizeof(scene->className), grouping->name);
            hint = &ClassGrouping(index).hint;
            GaragePartsDisplay_UpdateListItemArrows(scene->classList, index, 0, 1);
            page = 0;
        }
    }
    if (source == scene->sub1List)
    {
        int32_t index = XuiList_GetCurrentItem(scene->sub1List);
        if (index != kNoItem)
        {
            if (!GaragePartsDisplay_c_SkipDisabledItems(scene, &scene->sub1List, &index, move))
            {
                *handled = 1;
                return 0;
            }
            PlayCue(scene, kMoveCue);
            const GarageClassGrouping* const grouping = GarageBlocks_OpenGrouping(index);
            hint = &Grouping(g_garageSub1Groupings, Group(g_garageSub1Groups, index).grouping).hint;
            if (grouping)
                String_CopyTruncated(scene->sub1Name, sizeof(scene->sub1Name), grouping->name);
            const int32_t entries = g_garageSub2Groups.count;
            if (!entries)
            {
                scene->previewerFollows = 1;
                ShowPreviewerBlock(scene, scene->sub1List, index);
                if (!PartsSlot(scene).tutorialAsset)
                    GarageBlocks_MarkPickedBlockSeen(scene->player, XuiList_GetCurrentItem(scene->classList), index, -1);
            }
            else
            {
                HidePreviewerBlock(scene->player);
                scene->previewerFollows = 0;
            }
            GaragePartsDisplay_UpdateListItemArrows(scene->sub1List, index, 1, entries);
            page = 1;
        }
    }
    if (source == scene->sub2List)
    {
        int32_t index = XuiList_GetCurrentItem(scene->sub2List);
        if (index != kNoItem)
        {
            if (!GaragePartsDisplay_c_SkipDisabledItems(scene, &scene->sub2List, &index, move))
            {
                *handled = 1;
                return 0;
            }
            PlayCue(scene, kMoveCue);
            scene->previewerFollows = 1;
            hint = &Grouping(g_garageSub2Groupings, Group(g_garageSub2Groups, index).grouping).hint;
            ShowPreviewerBlock(scene, scene->sub2List, index);
            if (!PartsSlot(scene).tutorialAsset)
            {
                const int32_t sub1 = XuiList_GetCurrentItem(scene->sub1List);
                GarageBlocks_MarkPickedBlockSeen(scene->player, XuiList_GetCurrentItem(scene->classList), sub1, index);
            }
            GaragePartsDisplay_UpdateListItemArrows(scene->sub2List, index, 1, 0);
            page = 2;
        }
    }
    if (hint && !PartsSlot(scene).tutorialAsset)
        WorldLevel_SetHint(scene->garage->world->level, scene->player, hint);
    GaragePartsDisplay_c_UpdateEnabledItems(scene, page);
    if (!scene->hadSelectionChange)
        scene->hadSelectionChange = 1;
    return 0;
}

// 0x825BB978
void GaragePartsDisplay_c_OpenSelectedClass(GaragePartsDisplay* scene)
{
    if (!XuiList_IsItemEnabled(scene->classList, XuiList_GetCurrentItem(scene->classList)))
        return;
    GaragePartsDisplay_ListEntries* const entries = Entries(scene->sub1List);
    GaragePartsDisplay_ListClasses* const classes = Classes(scene);
    GaragePartsDisplay_FillEntryList(entries, scene->garage, scene->player, 1, scene->className, scene->sub1Name);
    XuiTextElement_SetText(scene->sub1ListTitle, XuiClassList_GetShownCurrentItem(classes)->columns[0].text);
    XuiElement_FocusForUser(Entries(scene->sub1List)->object, scene->userIndex);
    scene->page = 1;
    if (scene->sub1State == kGoingOut || scene->sub1State == kHidden)
    {
        PlayCue(scene, kSubInCue);
        scene->sub1StartFrame = kSubInStart;
        scene->sub1EndFrame = kSubInEnd;
        scene->sub1GoesOut = 0;
    }
}

// 0x825BBA78. Selects the class the player's tutorial names, if any.
void GaragePartsDisplay_c_SelectSavedClass(GaragePartsDisplay* scene)
{
    GaragePartsDisplay_ListClasses* const list = Classes(scene);
    for (int32_t i = 0; i < list->GetItemCount(); ++i)
    {
        const char* const saved = PartsSlot(scene).tutorialClass;
        if (!saved[0] || std::strcmp(ClassGrouping(i).name, saved) != 0)
            continue;
        XuiList_SetCurrentItem(scene->classList, i);
        if (const GarageClassGrouping* const grouping = GarageBlocks_OpenClass(i))
            String_CopyTruncated(scene->className, sizeof(scene->className), grouping->name);
        return;
    }
}

// 0x825BBBB8
void GaragePartsDisplay_c_BackToClassList(GaragePartsDisplay* scene)
{
    XuiElement_FocusForUser(Classes(scene)->object, scene->userIndex);
    scene->page = 0;
    if (scene->sub1State != kComingIn && scene->sub1State != kShown)
        return;
    PlayCue(scene, kSubOutCue);
    scene->previewerFollows = 0;
    scene->sub1StartFrame = kSubOutStart;
    scene->sub1EndFrame = kSubOutEnd;
    scene->sub1GoesOut = 1;
    GaragePartsDisplay_c_SelectSavedClass(scene);
    HidePreviewerBlock(scene->player);
}

// 0x825BBCB0
void GaragePartsDisplay_c_OpenSelectedEntry(GaragePartsDisplay* scene)
{
    if (!XuiList_IsItemEnabled(scene->sub1List, XuiList_GetCurrentItem(scene->sub1List)))
        return;
    GaragePartsDisplay_ListEntries* const second = Entries(scene->sub2List);
    GaragePartsDisplay_ListEntries* const first = Entries(scene->sub1List);
    GaragePartsDisplay_FillEntryList(second, scene->garage, scene->player, 2, scene->className, scene->sub1Name);
    XuiTextElement_SetText(scene->sub2ListTitle, XuiClassList_GetShownCurrentItem(first)->columns[0].text);
    XuiElement_FocusForUser(Entries(scene->sub2List)->object, scene->userIndex);
    scene->page = 2;
    if (scene->sub2State == kGoingOut || scene->sub2State == kHidden)
    {
        PlayCue(scene, kSubInCue);
        scene->sub2StartFrame = kSub2InStart;
        scene->sub2EndFrame = kSub2InEnd;
        scene->sub2GoesOut = 0;
    }
}

// 0x825BBDB0
void GaragePartsDisplay_c_BackToEntryList(GaragePartsDisplay* scene)
{
    XuiElement_FocusForUser(Entries(scene->sub1List)->object, scene->userIndex);
    scene->page = 1;
    if (scene->sub2State != kComingIn && scene->sub2State != kShown)
        return;
    PlayCue(scene, kSubOutCue);
    scene->sub2GoesOut = 1;
    scene->sub2StartFrame = kSub2OutStart;
    scene->sub2EndFrame = kSub2OutEnd;
    scene->previewerFollows = 0;
    HidePreviewerBlock(scene->player);
}

// 0x825BBEA0
void GaragePartsDisplay_c_HidePage(GaragePartsDisplay* scene, int32_t pick)
{
    if (scene->pageHideState != kGoingOut && scene->pageHideState != kHidden)
        return;
    switch (scene->page)
    {
    case 0:
        scene->pageStartFrame = kHide3Start;
        scene->pageEndFrame = kHide3End;
        break;
    case 1:
        scene->pageStartFrame = kHideStart;
        scene->pageEndFrame = kHideEnd;
        break;
    case 2:
        scene->pageStartFrame = kHide2Start;
        scene->pageEndFrame = kHide2End;
        break;
    default:
        break;
    }
    scene->pageComesBack = 0;
    if (!pick)
        return;
    PartsSlot(scene).spawnBlock = scene->pickedBlock;
    VehicleEditor_PlayCue(PartsSlot(scene).editor, kPickedCue, nullptr);
    Garage_SetMode(scene->garage, scene->player, kModePlaceBlock, 1);
}

// 0x825BC120. Each list's items follow the tutorial's grouping names; an entry list also opens up when its parent's
// current item is enabled and the tutorial names none at its level.
void GaragePartsDisplay_c_UpdateEnabledItems(GaragePartsDisplay* scene, int32_t page)
{
    int32_t classEnabled = 0;
    int32_t sub1Enabled = 0;
    if ((scene->mainState == kComingIn || scene->mainState == kShown) && page >= 0)
    {
        GaragePartsDisplay_ListClasses* const list = Classes(scene);
        for (int32_t i = 0; i < list->GetItemCount(); ++i)
        {
            const GaragePlayerSlot& slot = PartsSlot(scene);
            const int32_t enabled = AllowedBy(slot.tutorialClass, ClassGrouping(i).name);
            if (i == XuiList_GetCurrentItem(scene->classList))
                classEnabled = enabled;
            XuiList_SetItemEnabled(list->object, i, enabled);
            ListItem_SetEnabled(list->Item(i), enabled);
            GaragePartsDisplay_SetListItemHighlight(list, i, ShowsHighlight(g_garageClassGroups, i, PartsSlot(scene)));
        }
    }
    if ((scene->sub1State == kComingIn || scene->sub1State == kShown) && page >= 1)
    {
        GaragePartsDisplay_ListEntries* const list = Entries(scene->sub1List);
        for (int32_t i = 0; i < list->GetItemCount(); ++i)
        {
            const GaragePlayerSlot& slot = PartsSlot(scene);
            const char* const name = Grouping(g_garageSub1Groupings, EntryGroupIndex(list, i)).name;
            const int32_t enabled =
                (classEnabled && !slot.tutorialGrouping[0]) || std::strcmp(name, slot.tutorialGrouping) == 0 ? 1 : 0;
            if (i == XuiList_GetCurrentItem(scene->sub1List))
                sub1Enabled = enabled;
            XuiList_SetItemEnabled(list->object, i, enabled);
            ListItem_SetEnabled(list->Item(i), enabled);
            GaragePartsDisplay_SetListItemHighlight(list, i, ShowsHighlight(g_garageSub1Groups, i, PartsSlot(scene)));
        }
    }
    if ((scene->sub2State == kComingIn || scene->sub2State == kShown) && page >= 2)
    {
        GaragePartsDisplay_ListEntries* const list = Entries(scene->sub2List);
        for (int32_t i = 0; i < list->GetItemCount(); ++i)
        {
            const GaragePlayerSlot& slot = PartsSlot(scene);
            const char* const name = Grouping(g_garageSub2Groupings, EntryGroupIndex(list, i)).name;
            const int32_t enabled =
                (sub1Enabled && !slot.tutorialSubGrouping[0]) || std::strcmp(name, slot.tutorialSubGrouping) == 0 ? 1 : 0;
            XuiList_SetItemEnabled(list->object, i, enabled);
            ListItem_SetEnabled(list->Item(i), enabled);
            GaragePartsDisplay_SetListItemHighlight(list, i, ShowsHighlight(g_garageSub2Groups, i, PartsSlot(scene)));
        }
    }
}

// 0x825BC610. Without a move it takes nothing; failing an enabled item, the item moved from is made current again.
int32_t GaragePartsDisplay_c_SkipDisabledItems(GaragePartsDisplay* scene, void* const* list, int32_t* index,
                                                const ListMoveData* move)
{
    if (!move)
        return 1;
    int32_t found = 0;
    int32_t step = move->to - move->from;
    ++scene->muteCount;
    if (step)
        step = step > 0 ? 1 : -1;
    XuiClassList* const items = XuiClassList_c_FromHandle(*list);
    // The Xbox loops for good when the move stayed on a disabled item; this stops after the one look.
    for (int32_t i = *index; i >= 0 && i < items->GetItemCount(); i += step)
    {
        if (XuiList_IsItemEnabled(*list, i))
        {
            found = 1;
            XuiList_SetCurrentItemInView(*list, i);
            *index = i;
            break;
        }
        if (!step)
            break;
    }
    if (!found && XuiList_IsItemEnabled(*list, move->from))
        XuiList_SetCurrentItemInView(*list, move->from);
    --scene->muteCount;
    return found;
}

// 0x825BC710. Sets each list's blocksInput, which has it drop presses.
void GaragePartsDisplay_c_SetListsBlockInput(GaragePartsDisplay* scene, int32_t take)
{
    XuiClassList* const lists[] = {Classes(scene), Entries(scene->sub1List), Entries(scene->sub2List)};
    for (XuiClassList* const list : lists)
    {
        if (list)
            list->blocksInput = take ? 1 : 0;
    }
}

// 0x825BC7F8
int32_t GaragePartsDisplay_c_PlayTimeline(GaragePartsDisplay* scene, int32_t from, int32_t to)
{
    if (!scene->foundFrames)
        return 0;
    XuiElementPlayTimeline(scene->object, scene->frames[from], scene->frames[from], scene->frames[to], 0, 0);
    return 1;
}

// 0x825BC860. Moves the first part that's moving on as its frames are reached, then plays each part's due frames.
void GaragePartsDisplay_c_UpdateTransitions(GaragePartsDisplay* scene, const char16_t* frame)
{
    const auto reached = [frame](int32_t index) { return WString_Compare(kFrames[index], frame) == 0; };
    if (scene->mainState == kComingIn)
    {
        if (reached(kInDone))
        {
            scene->mainState = kShown;
            scene->mainStartFrame = kNoFrame;
            scene->mainEndFrame = kNoFrame;
            scene->page = 0;
            scene->buttonDelay = 0.0f;
            GaragePartsDisplay_c_SelectSavedClass(scene);
        }
    }
    else if (scene->mainState == kGoingOut)
    {
        if (reached(kOutDone))
        {
            scene->mainStartFrame = kNoFrame;
            scene->mainEndFrame = kNoFrame;
            scene->mainState = kHidden;
            PartsSlot(scene).queuedMode = kModeAfterParts;
        }
    }
    else if (scene->sub1State == kComingIn)
    {
        if (reached(kSubInDone))
        {
            scene->sub1State = kShown;
            scene->sub1StartFrame = kNoFrame;
            scene->sub1EndFrame = kNoFrame;
            scene->buttonDelay = 0.0f;
        }
    }
    else if (scene->sub1State == kGoingOut)
    {
        if (reached(kSubOutDone))
        {
            scene->sub1StartFrame = kNoFrame;
            scene->sub1EndFrame = kNoFrame;
            scene->sub1State = kHidden;
        }
    }
    else if (scene->sub2State == kComingIn)
    {
        if (reached(kSub2InDone))
        {
            scene->sub2State = kShown;
            scene->sub2StartFrame = kNoFrame;
            scene->sub2EndFrame = kNoFrame;
            scene->buttonDelay = 0.0f;
        }
    }
    else if (scene->sub2State == kGoingOut)
    {
        if (reached(kSub2OutDone))
        {
            scene->sub2StartFrame = kNoFrame;
            scene->sub2EndFrame = kNoFrame;
            scene->sub2State = kHidden;
        }
    }
    else if (scene->pageHideState == kComingIn)
    {
        if (reached(kHideDone) || reached(kHide2Done) || reached(kHide3Done))
        {
            scene->pageHideState = kShown;
            scene->pageStartFrame = kNoFrame;
            scene->pageEndFrame = kNoFrame;
        }
    }
    else if (scene->pageHideState == kGoingOut)
    {
        if (reached(kShowDone) || reached(kShow2Done) || reached(kShow3Done))
        {
            scene->pageStartFrame = kNoFrame;
            scene->pageEndFrame = kNoFrame;
            scene->pageHideState = kHidden;
            scene->buttonDelay = 0.0f;
        }
    }
    PlayDue(scene, scene->mainState, scene->mainStartFrame, scene->mainEndFrame, scene->mainGoesOut);
    PlayDue(scene, scene->sub1State, scene->sub1StartFrame, scene->sub1EndFrame, scene->sub1GoesOut);
    PlayDue(scene, scene->sub2State, scene->sub2StartFrame, scene->sub2EndFrame, scene->sub2GoesOut);
    PlayDue(scene, scene->pageHideState, scene->pageStartFrame, scene->pageEndFrame, scene->pageComesBack);
}

// 0x825BCC40. Picks the current entry's block when the player has one, else shows the garage's hint for none.
void GaragePartsDisplay_c_PickSelectedBlock(GaragePartsDisplay* scene, void* list, AssetId* block)
{
    Entries(list);
    const int32_t index = XuiList_GetCurrentItem(list);
    if (index == kNoItem)
        return;
    if (GaragePartsDisplay_GetEntryBlockAndCount(index, scene->player, block))
    {
        PlayCue(scene, kPickCue);
        GaragePartsDisplay_c_HidePage(scene, 1);
    }
    else
    {
        Garage_ShowHint(scene->garage, scene->player, kNoBlockHint);
    }
}

// 0x825BCCE0
GaragePartsDisplay_ListClasses::~GaragePartsDisplay_ListClasses()
{
    itemCount = 0;
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t GaragePartsDisplay_ListClasses::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x825BCD40. The class's name; it's disabled without blocks, then enabled again when the tutorial allows it.
int32_t GaragePartsDisplay_ListClasses::FillItem(int32_t index, GameListItem* item)
{
    char16_t text[kTextSize] = {};
    const int32_t group = Group(g_garageClassGroups, index).grouping;
    const GarageClassGrouping& grouping = Grouping(g_garageClassGroupings, group);
    LocTextReader_Get(&g_blockText, grouping.textKey, text, kTextSize, 1);
    const GaragePlayerSlot& slot = garage->slots[Player_SlotFromController(player)];
    GaragePartsDisplay_SetListItemHighlight(this, index, ShowsHighlight(g_garageClassGroups, index, slot));
    UppercaseIfLatin(text);
    ListItem_SetText(item, 0, text);
    const uint32_t playerSlot = Player_SlotFromController(player);
    int32_t count = 0;
    for (const GarageBlock* entry = InlineArray_Begin<GarageBlock>(g_garageBlocks);
         entry < InlineArray_End<GarageBlock>(g_garageBlocks); ++entry)
    {
        if (std::strcmp(grouping.name, entry->asset->className) == 0)
            count += entry->counts[playerSlot].remaining;
    }
    if (!count)
        ListItem_SetEnabled(item, 0);
    item->userData = reinterpret_cast<void*>(static_cast<intptr_t>(group));
    ListItem_SetEnabled(item, AllowedBy(garage->slots[Player_SlotFromController(player)].tutorialClass, grouping.name));
    return 1;
}

// Returns itemCount, as the shared slot does.
int32_t GaragePartsDisplay_ListClasses::GetItemCount()
{
    return itemCount;
}

// 0x825BCF60
void GaragePartsDisplay_FillClassList(GaragePartsDisplay_ListClasses* list, PitStopGarage* garage, Profile* player,
                                      char* className, char* sub1)
{
    if (list->itemCount)
    {
        const Array* const items = list->listItems;
        const int32_t count = static_cast<int32_t>((items->end - items->begin) / items->elementSize);
        if (count > 0)
            XuiList_DeleteItems(list->object, 0, count);
    }
    list->garage = garage;
    list->player = player;
    list->itemCount = g_garageClassGroups.count;
    list->className = className;
    list->sub1Name = sub1;
    if (list->itemCount > 0)
        XuiClassList_InsertItemsAtTop(list, list->itemCount);
    void* parent = nullptr;
    XuiElementGetParent(list->object, &parent);
    GaragePartsDisplay* const scene = SceneFromHandle(parent);
    int32_t handled = 0;
    ++scene->muteCount;
    GaragePartsDisplay_c_OnFocusMoved(scene, list->object, nullptr, &handled);
    --scene->muteCount;
}

// 0x825BD078
GaragePartsDisplay_ListEntries::~GaragePartsDisplay_ListEntries()
{
    itemCount = 0;
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t GaragePartsDisplay_ListEntries::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x825BD160. The grouping's name; it's disabled without blocks, then enabled again when the tutorial allows it.
int32_t GaragePartsDisplay_ListEntries::FillItem(int32_t index, GameListItem* item)
{
    char16_t text[kTextSize] = {};
    int32_t group = 0;
    const char* name = nullptr;
    const char* required = nullptr;
    const char* sub1 = nullptr;
    const char* sub2 = nullptr;
    int32_t highlight = 0;
    const GaragePlayerSlot& slot = garage->slots[Player_SlotFromController(player)];
    if (level == 1)
    {
        group = Group(g_garageSub1Groups, index).grouping;
        const GarageClassGrouping& grouping = Grouping(g_garageSub1Groupings, group);
        LocTextReader_Get(&g_blockText, grouping.textKey, text, kTextSize, 1);
        name = grouping.name;
        sub1 = grouping.name;
        required = slot.tutorialGrouping;
        highlight = ShowsHighlight(g_garageSub1Groups, index, slot);
    }
    else if (level == 2)
    {
        group = Group(g_garageSub2Groups, index).grouping;
        const GarageClassGrouping& grouping = Grouping(g_garageSub2Groupings, group);
        LocTextReader_Get(&g_blockText, grouping.textKey, text, kTextSize, 1);
        name = grouping.name;
        sub1 = sub1Name;
        sub2 = grouping.name;
        required = slot.tutorialSubGrouping;
        highlight = ShowsHighlight(g_garageSub2Groups, index, slot);
    }
    GaragePartsDisplay_SetListItemHighlight(this, index, highlight);
    UppercaseIfLatin(text);
    ListItem_SetText(item, 0, text);
    if (!GarageBlocks_CountRemaining(player, className, sub1, sub2))
        ListItem_SetEnabled(item, 0);
    item->userData = reinterpret_cast<void*>(static_cast<intptr_t>(group));
    ListItem_SetEnabled(item, !required || AllowedBy(required, name));
    return 1;
}

// Returns itemCount, as the shared slot does.
int32_t GaragePartsDisplay_ListEntries::GetItemCount()
{
    return itemCount;
}

// 0x825BD398. Level 1 lists g_garageSub1Groups's groupings, level 2 g_garageSub2Groups's.
void GaragePartsDisplay_FillEntryList(GaragePartsDisplay_ListEntries* list, PitStopGarage* garage, Profile* player,
                                      int32_t level, char* className, char* sub1)
{
    if (list->itemCount)
    {
        const Array* const items = list->listItems;
        const int32_t count = static_cast<int32_t>((items->end - items->begin) / items->elementSize);
        if (count > 0)
            XuiList_DeleteItems(list->object, 0, count);
    }
    list->garage = garage;
    list->level = level;
    list->player = player;
    list->className = className;
    list->sub1Name = sub1;
    if (level == 1)
        list->itemCount = g_garageSub1Groups.count;
    else if (level == 2)
        list->itemCount = g_garageSub2Groups.count;
    else
        list->itemCount = 0;
    if (list->itemCount > 0)
        XuiClassList_InsertItemsAtTop(list, list->itemCount);
    void* parent = nullptr;
    XuiElementGetParent(list->object, &parent);
    GaragePartsDisplay* const scene = SceneFromHandle(parent);
    int32_t handled = 0;
    ++scene->muteCount;
    GaragePartsDisplay_c_OnFocusMoved(scene, list->object, nullptr, &handled);
    --scene->muteCount;
}

// 0x825BD698. Once the component info scene closes: the button menu comes back and the hint closes.
int32_t GaragePartsDisplay_c_OnComponentInfoClosed(void* data, int32_t, ComponentInfoEntry*, int32_t)
{
    auto* const scene = static_cast<GaragePartsDisplay*>(data);
    Profile* const player = ScenePlayer(scene);
    IngameView_ShowButtonMenu(player, kButtonMenu);
    Garage_SetWorkshopFaceButtons(scene->garage, player, scene->previewerFollows);
    return 1;
}

// 0x825BD710. Shows the item's "highlight".
void GaragePartsDisplay_SetListItemHighlight(XuiClassList* list, int32_t index, int32_t show)
{
    void* highlight = nullptr;
    void* visual = nullptr;
    XuiControlGetVisual(XuiList_GetItemControl(list->object, index), &visual);
    XuiElementGetChildById(visual, u"highlight", &highlight);
    XuiElementSetShow(highlight, show);
}

// 0x825BA8F0
int32_t GaragePartsDisplay_c_CreateInstance(void* object, void** instance)
{
    return CreateObject(object, instance, new GaragePartsDisplay());
}

// 0x825BAA50
int32_t GaragePartsDisplay_ListClasses_c_CreateInstance(void* object, void** instance)
{
    return CreateObject(object, instance, new GaragePartsDisplay_ListClasses());
}

// 0x825BAB48
int32_t GaragePartsDisplay_ListEntries_c_CreateInstance(void* object, void** instance)
{
    return CreateObject(object, instance, new GaragePartsDisplay_ListEntries());
}

// 0x825BD4E0
void GaragePartsDisplay_c_RegisterClasses()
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
    registerClass(u"GaragePartsDisplay_c", u"XuiScene", GaragePartsDisplay_c_CreateInstance,
                  XuiCppScene_DestroyInstance);
    g_garagePartsDisplayClass = XuiFindClass(u"GaragePartsDisplay_c");
    g_garagePartsDisplayBaseClass = XuiFindClass(u"XuiScene");
    registerClass(u"GaragePartsDisplay_ListClasses_c", u"XuiList", GaragePartsDisplay_ListClasses_c_CreateInstance,
                  XuiCppList_DestroyInstance);
    g_garagePartsListClassesClass = XuiFindClass(u"GaragePartsDisplay_ListClasses_c");
    g_garagePartsListClassesBaseClass = XuiFindClass(u"XuiList");
    registerClass(u"GaragePartsDisplay_ListEntries_c", u"XuiList", GaragePartsDisplay_ListEntries_c_CreateInstance,
                  XuiCppList_DestroyInstance);
    g_garagePartsListEntriesClass = XuiFindClass(u"GaragePartsDisplay_ListEntries_c");
    g_garagePartsListEntriesBaseClass = XuiFindClass(u"XuiList");
}
